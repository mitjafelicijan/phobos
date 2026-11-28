#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

#include "toml.h"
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

static void push_table(lua_State *L, const toml_table_t *tab);

static void push_raw(lua_State *L, const char *raw) {
	if (raw[0] == '"' || raw[0] == '\'') {
		char *s = NULL;
		int rc = toml_rtos(raw, &s);
		if (rc != 0) {
			free(s);
			luaL_error(L, "toml: bad string '%s'", raw);
		}
		lua_pushstring(L, s);
		free(s);
		return;
	}
	if (strcmp(raw, "true") == 0 || strcmp(raw, "false") == 0) {
		lua_pushboolean(L, strcmp(raw, "true") == 0);
		return;
	}
	int64_t i;
	if (toml_rtoi(raw, &i) == 0) {
		lua_pushinteger(L, (lua_Integer)i);
		return;
	}
	double d;
	if (toml_rtod(raw, &d) == 0) {
		lua_pushnumber(L, d);
		return;
	}
	toml_timestamp_t ts;
	if (toml_rtots(raw, &ts) == 0) {
		lua_pushstring(L, raw);
		return;
	}
	luaL_error(L, "toml: unknown value '%s'", raw);
}

static void push_array(lua_State *L, const toml_array_t *arr) {
	int n = toml_array_nelem(arr);
	lua_createtable(L, n, 0);
	int t = lua_gettop(L);
	for (int i = 0; i < n; i++) {
		const char *raw = toml_raw_at(arr, i);
		const toml_array_t *sub = toml_array_at(arr, i);
		const toml_table_t *tab = toml_table_at(arr, i);
		if (raw) push_raw(L, raw);
		else if (sub) push_array(L, sub);
		else if (tab) push_table(L, tab);
		else luaL_error(L, "toml: bad array element");
		lua_rawseti(L, t, i + 1);
	}
}

static void push_table(lua_State *L, const toml_table_t *tab) {
	lua_createtable(L, 0, 0);
	int t = lua_gettop(L);
	for (int i = 0; ; i++) {
		const char *key = toml_key_in(tab, i);
		if (!key) break;

		const char *raw = toml_raw_in(tab, key);
		const toml_array_t *arr = toml_array_in(tab, key);
		const toml_table_t *sub = toml_table_in(tab, key);
		if (raw) push_raw(L, raw);
		else if (arr) push_array(L, arr);
		else if (sub) push_table(L, sub);
		else luaL_error(L, "toml: bad value for key '%s'", key);
		lua_setfield(L, t, key);
	}
}

static int l_decode(lua_State *L) {
	size_t len;
	const char *s = luaL_checklstring(L, 1, &len);
	if (strlen(s) != len) {
		lua_pushnil(L);
		lua_pushstring(L, "text contains a NUL byte");
		return 2;
	}

	char *conf = malloc(len + 1);
	if (!conf) return luaL_error(L, "Out of memory!");
	memcpy(conf, s, len + 1);

	char err[256];
	toml_table_t *root = toml_parse(conf, err, sizeof(err));
	free(conf);
	if (!root) {
		lua_pushnil(L);
		lua_pushstring(L, err);
		return 2;
	}

	push_table(L, root);
	toml_free(root);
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

static int is_sequence(lua_State *L, int idx) {
	if (!lua_istable(L, idx)) return 0;
	lua_Integer n = (lua_Integer)lua_rawlen(L, idx);
	if (n == 0) return 0;

	size_t count = 0;
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		count++;
		lua_pop(L, 1);
	}
	if (count != (size_t)n) return 0;

	for (lua_Integer i = 1; i <= n; i++) {
		lua_rawgeti(L, idx, i);
		int missing = lua_isnil(L, -1);
		lua_pop(L, 1);
		if (missing) return 0;
	}
	return 1;
}

static int is_section(lua_State *L, int idx) {
	return lua_istable(L, idx) && !is_sequence(L, idx);
}

static int is_table_array(lua_State *L, int idx) {
	if (!is_sequence(L, idx)) return 0;
	lua_Integer n = (lua_Integer)lua_rawlen(L, idx);
	for (lua_Integer i = 1; i <= n; i++) {
		lua_rawgeti(L, idx, i);
		int ok = is_section(L, lua_gettop(L));
		lua_pop(L, 1);
		if (!ok) return 0;
	}
	return 1;
}

static int cmp_keys(const void *a, const void *b) {
	return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static const char **sorted_keys(lua_State *L, int idx, size_t *count) {
	size_t n = 0;
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "toml: table keys must be strings");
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
	while (lua_next(L, idx)) {
		keys[i++] = lua_tostring(L, -2);
		lua_pop(L, 1);
	}
	qsort(keys, n, sizeof(*keys), cmp_keys);
	*count = n;
	return keys;
}

static void write_string(Buf *b, const char *s, size_t n) {
	buf_str(b, "\"");
	for (size_t i = 0; i < n; i++) {
		unsigned char c = (unsigned char)s[i];
		switch (c) {
		case '"': buf_str(b, "\\\""); break;
		case '\\': buf_str(b, "\\\\"); break;
		case '\b': buf_str(b, "\\b"); break;
		case '\t': buf_str(b, "\\t"); break;
		case '\n': buf_str(b, "\\n"); break;
		case '\f': buf_str(b, "\\f"); break;
		case '\r': buf_str(b, "\\r"); break;
		default:
			if (c < 0x20 || c == 0x7f) {
				char esc[8];
				snprintf(esc, sizeof(esc), "\\u%04X", c);
				buf_str(b, esc);
			} else {
				buf_add(b, s + i, 1);
			}
		}
	}
	buf_str(b, "\"");
}

static int is_bare(char c) {
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

static void write_key(Buf *b, const char *k) {
	size_t n = strlen(k);
	int bare = n > 0;
	for (size_t i = 0; bare && i < n; i++) bare = is_bare(k[i]);
	if (bare) buf_add(b, k, n);
	else write_string(b, k, n);
}

static void write_float(Buf *b, double d) {
	if (isnan(d)) {
		buf_str(b, "nan");
		return;
	}
	if (isinf(d)) {
		buf_str(b, d < 0 ? "-inf" : "inf");
		return;
	}
	char tmp[64];
	for (int prec = 15; prec <= 17; prec++) {
		snprintf(tmp, sizeof(tmp), "%.*g", prec, d);
		if (strtod(tmp, NULL) == d) break;
	}
	if (!strpbrk(tmp, ".eE")) strcat(tmp, ".0");
	buf_str(b, tmp);
}

static void write_value(lua_State *L, int idx, Buf *b) {
	switch (lua_type(L, idx)) {
	case LUA_TSTRING: {
		size_t n;
		const char *s = lua_tolstring(L, idx, &n);
		write_string(b, s, n);
		break;
	}
	case LUA_TBOOLEAN:
		buf_str(b, lua_toboolean(L, idx) ? "true" : "false");
		break;
	case LUA_TNUMBER:
		if (lua_isinteger(L, idx)) {
			char tmp[32];
			snprintf(tmp, sizeof(tmp), "%lld", (long long)lua_tointeger(L, idx));
			buf_str(b, tmp);
		} else {
			write_float(b, lua_tonumber(L, idx));
		}
		break;
	case LUA_TTABLE:
		if (is_sequence(L, idx)) {
			lua_Integer n = (lua_Integer)lua_rawlen(L, idx);
			buf_str(b, "[");
			for (lua_Integer i = 1; i <= n; i++) {
				if (i > 1) buf_str(b, ", ");
				lua_rawgeti(L, idx, i);
				write_value(L, lua_gettop(L), b);
				lua_pop(L, 1);
			}
			buf_str(b, "]");
		} else {
			size_t n;
			const char **keys = sorted_keys(L, idx, &n);
			buf_str(b, n ? "{ " : "{");
			for (size_t i = 0; i < n; i++) {
				if (i > 0) buf_str(b, ", ");
				write_key(b, keys[i]);
				buf_str(b, " = ");
				lua_getfield(L, idx, keys[i]);
				write_value(L, lua_gettop(L), b);
				lua_pop(L, 1);
			}
			buf_str(b, n ? " }" : "}");
			free(keys);
		}
		break;
	default:
		luaL_error(L, "toml: unsupported value type '%s'", luaL_typename(L, idx));
	}
}

static size_t path_push(Buf *path, const char *key) {
	size_t old = path->len;
	if (old) buf_str(path, ".");
	write_key(path, key);
	return old;
}

static void write_header(Buf *out, const Buf *path, int array) {
	if (out->len) buf_str(out, "\n");
	buf_str(out, array ? "[[" : "[");
	buf_add(out, path->data, path->len);
	buf_str(out, array ? "]]\n" : "]\n");
}

static void write_table(lua_State *L, int idx, Buf *out, Buf *path) {
	size_t n;
	const char **keys = sorted_keys(L, idx, &n);

	for (size_t i = 0; i < n; i++) {
		lua_getfield(L, idx, keys[i]);
		int top = lua_gettop(L);
		if (!is_section(L, top) && !is_table_array(L, top)) {
			write_key(out, keys[i]);
			buf_str(out, " = ");
			write_value(L, top, out);
			buf_str(out, "\n");
		}
		lua_pop(L, 1);
	}

	for (size_t i = 0; i < n; i++) {
		lua_getfield(L, idx, keys[i]);
		int top = lua_gettop(L);
		if (is_section(L, top)) {
			size_t old = path_push(path, keys[i]);
			write_header(out, path, 0);
			write_table(L, top, out, path);
			path->len = old;
		} else if (is_table_array(L, top)) {
			lua_Integer count = (lua_Integer)lua_rawlen(L, top);
			for (lua_Integer j = 1; j <= count; j++) {
				size_t old = path_push(path, keys[i]);
				lua_rawgeti(L, top, j);
				write_header(out, path, 1);
				write_table(L, lua_gettop(L), out, path);
				lua_pop(L, 1);
				path->len = old;
			}
		}
		lua_pop(L, 1);
	}

	free(keys);
}

static int l_encode(lua_State *L) {
	luaL_checktype(L, 1, LUA_TTABLE);
	if (is_sequence(L, 1)) return luaL_error(L, "toml: top-level value must be a table");

	Buf out = { 0 };
	Buf path = { 0 };
	write_table(L, 1, &out, &path);
	free(path.data);

	lua_pushlstring(L, out.data ? out.data : "", out.len);
	free(out.data);
	return 1;
}

static int l_write(lua_State *L) {
	luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	lua_pushcfunction(L, l_encode);
	lua_pushvalue(L, 2);
	lua_call(L, 1, 1);

	int text = lua_gettop(L);
	int fs = text + 1;
	lua_getglobal(L, "fs");
	lua_getfield(L, fs, "write");
	lua_pushvalue(L, 1);
	lua_pushvalue(L, text);
	lua_call(L, 2, LUA_MULTRET);
	return lua_gettop(L) - fs;
}

static const luaL_Reg toml_funcs[] = {
	{ "decode", l_decode },
	{ "encode", l_encode },
	{ "read", l_read },
	{ "write", l_write },
	{ NULL, NULL },
};

void open_toml(lua_State *L) {
	luaL_newlib(L, toml_funcs);
	lua_setglobal(L, "toml");
}
