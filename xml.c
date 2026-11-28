#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libxml/parser.h>
#include <libxml/tree.h>

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} Buf;

static void buf_add(Buf *b, const char *p, size_t n) {
	if (b->len + n > b->cap) {
		size_t cap = b->cap ? b->cap : 1024;
		while (cap < b->len + n) cap *= 2;
		char *d = realloc(b->data, cap);
		if (!d) {
			fprintf(stderr, "Out of memory!\n");
			exit(1);
		}
		b->data = d;
		b->cap = cap;
	}
	memcpy(b->data + b->len, p, n);
	b->len += n;
}

static void buf_str(Buf *b, const char *s) {
	buf_add(b, s, strlen(s));
}

static void buf_escape(Buf *b, const char *s, int attr) {
	for (const char *p = s; *p; p++) {
		switch (*p) {
		case '&': buf_str(b, "&amp;"); break;
		case '<': buf_str(b, "&lt;"); break;
		case '>': buf_str(b, "&gt;"); break;
		case '"':
			if (attr) buf_str(b, "&quot;");
			else buf_add(b, p, 1);
			break;
		default: buf_add(b, p, 1);
		}
	}
}

static void quiet_error(void *ctx, const char *msg, ...) {
	(void)ctx;
	(void)msg;
}

static void push_name(lua_State *L, xmlNsPtr ns, const xmlChar *name) {
	if (ns && ns->prefix) lua_pushfstring(L, "%s:%s", (const char *)ns->prefix, (const char *)name);
	else lua_pushstring(L, (const char *)name);
}

static void push_element(lua_State *L, xmlNodePtr node) {
	lua_createtable(L, 0, 0);
	int t = lua_gettop(L);

	push_name(L, node->ns, node->name);
	lua_setfield(L, t, "tag");

	if (node->nsDef || node->properties) {
		lua_newtable(L);
		int a = lua_gettop(L);
		for (xmlNsPtr ns = node->nsDef; ns; ns = ns->next) {
			if (ns->prefix) lua_pushfstring(L, "xmlns:%s", (const char *)ns->prefix);
			else lua_pushstring(L, "xmlns");
			lua_pushstring(L, ns->href ? (const char *)ns->href : "");
			lua_settable(L, a);
		}
		for (xmlAttrPtr p = node->properties; p; p = p->next) {
			push_name(L, p->ns, p->name);
			xmlChar *v = xmlNodeGetContent((xmlNodePtr)p);
			lua_pushstring(L, v ? (const char *)v : "");
			xmlFree(v);
			lua_settable(L, a);
		}
		lua_setfield(L, t, "attrs");
	}

	Buf text = { 0 };
	int n = 0;
	for (xmlNodePtr c = node->children; c; c = c->next) {
		if (c->type == XML_ELEMENT_NODE) {
			push_element(L, c);
			lua_rawseti(L, t, ++n);
		} else if ((c->type == XML_TEXT_NODE || c->type == XML_CDATA_SECTION_NODE) && c->content) {
			buf_str(&text, (const char *)c->content);
		}
	}
	if (text.data) {
		lua_pushlstring(L, text.data, text.len);
		lua_setfield(L, t, "text");
	}
	free(text.data);
}

static int l_decode(lua_State *L) {
	size_t len;
	const char *s = luaL_checklstring(L, 1, &len);
	if (len > INT_MAX) return luaL_error(L, "xml.decode: document too large");

	xmlDocPtr doc = xmlReadMemory(s, (int)len, NULL, NULL, XML_PARSE_NOBLANKS | XML_PARSE_NONET);
	if (!doc) {
		const xmlError *e = xmlGetLastError();
		const char *msg = e && e->message ? e->message : "parse failed";
		size_t n = strlen(msg);
		while (n > 0 && msg[n - 1] == '\n') n--;
		lua_pushnil(L);
		lua_pushlstring(L, msg, n);
		xmlResetLastError();
		return 2;
	}

	xmlNodePtr root = xmlDocGetRootElement(doc);
	if (!root) {
		xmlFreeDoc(doc);
		lua_pushnil(L);
		lua_pushstring(L, "no root element");
		return 2;
	}

	push_element(L, root);
	xmlFreeDoc(doc);
	return 1;
}

static int cmp_keys(const void *a, const void *b) {
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static void write_attrs(lua_State *L, int idx, Buf *b) {
	lua_getfield(L, idx, "attrs");
	int a = lua_gettop(L);
	if (lua_isnil(L, a)) {
		lua_pop(L, 1);
		return;
	}
	luaL_checktype(L, a, LUA_TTABLE);

	size_t n = 0;
	lua_pushnil(L);
	while (lua_next(L, a)) {
		if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "xml: attribute names must be strings");
		if (lua_type(L, -1) != LUA_TSTRING && lua_type(L, -1) != LUA_TNUMBER) {
			luaL_error(L, "xml: attribute values must be strings or numbers");
		}
		n++;
		lua_pop(L, 1);
	}

	const char **keys = malloc((n ? n : 1) * sizeof(*keys));
	if (!keys) {
		fprintf(stderr, "Out of memory!\n");
		exit(1);
	}
	size_t i = 0;
	lua_pushnil(L);
	while (lua_next(L, a)) {
		keys[i++] = lua_tostring(L, -2);
		lua_pop(L, 1);
	}
	qsort(keys, n, sizeof(*keys), cmp_keys);

	for (i = 0; i < n; i++) {
		lua_getfield(L, a, keys[i]);
		buf_add(b, " ", 1);
		buf_str(b, keys[i]);
		buf_str(b, "=\"");
		buf_escape(b, lua_tostring(L, -1), 1);
		buf_add(b, "\"", 1);
		lua_pop(L, 1);
	}
	free(keys);
	lua_pop(L, 1);
}

static void newline(Buf *b, int indent, int depth) {
	buf_add(b, "\n", 1);
	for (int i = 0; i < indent * depth; i++) buf_add(b, " ", 1);
}

static void write_element(lua_State *L, int idx, Buf *b, int indent, int depth) {
	if (!lua_istable(L, idx)) luaL_error(L, "xml: element must be a table");

	lua_getfield(L, idx, "tag");
	if (lua_type(L, -1) != LUA_TSTRING) luaL_error(L, "xml: element needs a string 'tag'");
	const char *tag = lua_tostring(L, -1);

	if (indent > 0 && depth > 0) newline(b, indent, depth);
	buf_add(b, "<", 1);
	buf_str(b, tag);
	write_attrs(L, idx, b);

	lua_getfield(L, idx, "text");
	int has_text = !lua_isnil(L, -1);
	if (has_text && !lua_tostring(L, -1)) luaL_error(L, "xml: 'text' must be a string or number");

	lua_rawgeti(L, idx, 1);
	int has_child = !lua_isnil(L, -1);
	lua_pop(L, 1);

	if (!has_text && !has_child) {
		buf_str(b, "/>");
		lua_pop(L, 2);
		return;
	}

	buf_add(b, ">", 1);
	if (has_text) buf_escape(b, lua_tostring(L, -1), 0);

	for (lua_Integer i = 1; has_child; i++) {
		lua_rawgeti(L, idx, i);
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			break;
		}
		write_element(L, lua_gettop(L), b, indent, depth + 1);
		lua_pop(L, 1);
	}

	if (has_child && indent > 0) newline(b, indent, depth);
	buf_str(b, "</");
	buf_str(b, tag);
	buf_add(b, ">", 1);
	lua_pop(L, 2);
}

static void encode_doc(lua_State *L, int doc, int opts) {
	int indent = 2;
	int decl = 1;
	if (!lua_isnoneornil(L, opts)) {
		luaL_checktype(L, opts, LUA_TTABLE);
		lua_getfield(L, opts, "indent");
		if (!lua_isnil(L, -1)) indent = (int)luaL_checkinteger(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, opts, "declaration");
		if (!lua_isnil(L, -1)) decl = lua_toboolean(L, -1);
		lua_pop(L, 1);
	}
	if (indent < 0) luaL_error(L, "xml: indent must be 0 or more");

	Buf b = { 0 };
	if (decl) {
		buf_str(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
		if (indent > 0) buf_add(&b, "\n", 1);
	}
	write_element(L, doc, &b, indent, 0);
	if (indent > 0) buf_add(&b, "\n", 1);

	lua_pushlstring(L, b.data ? b.data : "", b.len);
	free(b.data);
}

static int l_encode(lua_State *L) {
	luaL_checktype(L, 1, LUA_TTABLE);
	encode_doc(L, 1, 2);
	return 1;
}

static int l_read(lua_State *L) {
	luaL_checkstring(L, 1);
	lua_getglobal(L, "fs");
	lua_getfield(L, -1, "read");
	lua_pushvalue(L, 1);
	lua_call(L, 1, 1);
	lua_replace(L, 1);
	lua_settop(L, 1);
	return l_decode(L);
}

static int l_write(lua_State *L) {
	luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	encode_doc(L, 2, 3);

	int text = lua_gettop(L);
	int fs = text + 1;
	lua_getglobal(L, "fs");
	lua_getfield(L, fs, "write");
	lua_pushvalue(L, 1);
	lua_pushvalue(L, text);
	lua_call(L, 2, LUA_MULTRET);
	return lua_gettop(L) - fs;
}

static const luaL_Reg xml_funcs[] = {
	{ "decode", l_decode },
	{ "encode", l_encode },
	{ "read", l_read },
	{ "write", l_write },
	{ NULL, NULL },
};

void open_xml(lua_State *L) {
	xmlSetGenericErrorFunc(NULL, quiet_error);
	luaL_newlib(L, xml_funcs);
	lua_setglobal(L, "xml");
}
