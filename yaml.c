#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

#include "yaml.h"
#include "common.h"

#define MAX_DEPTH 512
#define ERRLEN 256

enum { K_STR, K_NULL, K_BOOL, K_INT, K_FLOAT };

static char null_marker;

static const char *const true_names[] = {"true", "True", "TRUE", NULL};
static const char *const false_names[] = {"false", "False", "FALSE", NULL};
static const char *const true11[] = {"y", "Y", "yes", "Yes", "YES", "on", "On", "ON", NULL};
static const char *const false11[] = {"n", "N", "no", "No", "NO", "off", "Off", "OFF", NULL};
static const char *const inf_names[] = {".inf", ".Inf", ".INF", "+.inf", "+.Inf", "+.INF", NULL};
static const char *const ninf_names[] = {"-.inf", "-.Inf", "-.INF", NULL};
static const char *const nan_names[] = {".nan", ".NaN", ".NAN", NULL};

static int in_list(const char *s, const char *const *list) {
	for (; *list; list++) {
		if (strcmp(s, *list) == 0) return 1;
	}
	return 0;
}

static int resolve_number(const char *b, long long *iv, double *dv) {
	char *end = NULL;
	const char *p = b;
	if (p[0] == '0' && p[1] == 'x' && p[2]) {
		errno = 0;
		*iv = strtoll(p + 2, &end, 16);
		if (*end == '\0' && errno == 0) return K_INT;
		return K_STR;
	}
	if (p[0] == '0' && p[1] == 'o' && p[2]) {
		errno = 0;
		*iv = strtoll(p + 2, &end, 8);
		if (*end == '\0' && errno == 0) return K_INT;
		return K_STR;
	}

	const char *q = p;
	int digits = 0, frac = 0, hasdot = 0, expo = 0;
	if (*q == '+' || *q == '-') q++;
	while (isdigit((unsigned char)*q)) { q++; digits++; }
	if (*q == '.') {
		hasdot = 1;
		q++;
		while (isdigit((unsigned char)*q)) { q++; frac++; }
	}
	if (digits + frac == 0) return K_STR;
	if (*q == 'e' || *q == 'E') {
		expo = 1;
		q++;
		if (*q == '+' || *q == '-') q++;
		int ed = 0;
		while (isdigit((unsigned char)*q)) { q++; ed++; }
		if (ed == 0) return K_STR;
	}
	if (*q != '\0') return K_STR;

	if (!hasdot && !expo) {
		errno = 0;
		*iv = strtoll(b, &end, 10);
		if (errno == 0) return K_INT;
	}
	*dv = strtod(b, NULL);
	return K_FLOAT;
}

static int resolve(const char *s, size_t n, int yaml11, long long *iv, double *dv, int *bv) {
	char b[64];
	if (n == 0) return K_NULL;
	if (n >= sizeof b) return K_STR;
	memcpy(b, s, n);
	b[n] = '\0';

	if (strcmp(b, "~") == 0 || strcmp(b, "null") == 0 || strcmp(b, "Null") == 0 || strcmp(b, "NULL") == 0) {
		return K_NULL;
	}
	if (in_list(b, true_names) || (yaml11 && in_list(b, true11))) {
		*bv = 1;
		return K_BOOL;
	}
	if (in_list(b, false_names) || (yaml11 && in_list(b, false11))) {
		*bv = 0;
		return K_BOOL;
	}
	if (in_list(b, inf_names)) { *dv = INFINITY; return K_FLOAT; }
	if (in_list(b, ninf_names)) { *dv = -INFINITY; return K_FLOAT; }
	if (in_list(b, nan_names)) { *dv = NAN; return K_FLOAT; }
	return resolve_number(b, iv, dv);
}

typedef struct {
	lua_State *L;
	yaml_parser_t parser;
	int yaml11;
	int depth;
	int anchors;
	char err[ERRLEN];
} Dec;

static void set_err(Dec *d, const char *msg) {
	snprintf(d->err, sizeof d->err, "%s", msg);
}

static int get_event(Dec *d, yaml_event_t *ev) {
	if (yaml_parser_parse(&d->parser, ev)) return 1;
	const char *problem = d->parser.problem ? d->parser.problem : "syntax error";
	snprintf(d->err, sizeof d->err, "line %lu column %lu: %s",
		(unsigned long)d->parser.problem_mark.line + 1,
		(unsigned long)d->parser.problem_mark.column + 1, problem);
	return 0;
}

static void deep_copy(lua_State *L, int idx) {
	idx = lua_absindex(L, idx);
	if (!lua_istable(L, idx)) {
		lua_pushvalue(L, idx);
		return;
	}
	lua_newtable(L);
	int dst = lua_gettop(L);
	lua_pushnil(L);
	while (lua_next(L, idx) != 0) {
		lua_pushvalue(L, -2);
		deep_copy(L, -2);
		lua_settable(L, dst);
		lua_pop(L, 1);
	}
}

static int push_scalar(Dec *d, yaml_event_t *ev) {
	lua_State *L = d->L;
	const char *s = (const char *)ev->data.scalar.value;
	size_t n = ev->data.scalar.length;
	int plain = ev->data.scalar.style == YAML_PLAIN_SCALAR_STYLE;
	if (ev->data.scalar.tag && strcmp((const char *)ev->data.scalar.tag, "tag:yaml.org,2002:str") == 0) {
		plain = 0;
	}
	long long iv = 0;
	double dv = 0;
	int bv = 0;
	int kind = plain ? resolve(s, n, d->yaml11, &iv, &dv, &bv) : K_STR;
	switch (kind) {
	case K_NULL:
		lua_pushlightuserdata(L, &null_marker);
		break;
	case K_BOOL:
		lua_pushboolean(L, bv);
		break;
	case K_INT:
		lua_pushinteger(L, (lua_Integer)iv);
		break;
	case K_FLOAT:
		lua_pushnumber(L, (lua_Number)dv);
		break;
	default:
		lua_pushlstring(L, s, n);
		break;
	}
	return 1;
}

static const yaml_char_t *node_anchor(yaml_event_t *ev) {
	switch (ev->type) {
	case YAML_SCALAR_EVENT: return ev->data.scalar.anchor;
	case YAML_SEQUENCE_START_EVENT: return ev->data.sequence_start.anchor;
	case YAML_MAPPING_START_EVENT: return ev->data.mapping_start.anchor;
	default: return NULL;
	}
}

static int parse_node(Dec *d, yaml_event_t *ev);

static int parse_seq(Dec *d) {
	lua_State *L = d->L;
	lua_newtable(L);
	int t = lua_gettop(L);
	if (++d->depth > MAX_DEPTH) {
		set_err(d, "nesting too deep");
		return 0;
	}
	for (;;) {
		yaml_event_t ev;
		if (!get_event(d, &ev)) return 0;
		if (ev.type == YAML_SEQUENCE_END_EVENT) {
			yaml_event_delete(&ev);
			break;
		}
		if (!parse_node(d, &ev)) return 0;
		lua_rawseti(L, t, lua_rawlen(L, t) + 1);
	}
	d->depth--;
	return 1;
}

static int apply_merge(lua_State *L, int t, int src) {
	lua_pushnil(L);
	while (lua_next(L, src) != 0) {
		lua_pushvalue(L, -2);
		lua_rawget(L, t);
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			lua_pushvalue(L, -2);
			lua_pushvalue(L, -2);
			lua_rawset(L, t);
		} else {
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	return 1;
}

static int parse_map(Dec *d) {
	lua_State *L = d->L;
	lua_newtable(L);
	int t = lua_gettop(L);
	lua_newtable(L);
	int merges = t + 1;
	if (++d->depth > MAX_DEPTH) {
		set_err(d, "nesting too deep");
		return 0;
	}
	for (;;) {
		yaml_event_t kev;
		if (!get_event(d, &kev)) return 0;
		if (kev.type == YAML_MAPPING_END_EVENT) {
			yaml_event_delete(&kev);
			break;
		}
		if (kev.type != YAML_SCALAR_EVENT) {
			yaml_event_delete(&kev);
			set_err(d, "mapping keys must be scalars");
			return 0;
		}
		int is_merge = kev.data.scalar.style == YAML_PLAIN_SCALAR_STYLE
			&& kev.data.scalar.length == 2
			&& memcmp(kev.data.scalar.value, "<<", 2) == 0;
		if (!is_merge) {
			lua_pushlstring(L, (const char *)kev.data.scalar.value, kev.data.scalar.length);
		}
		yaml_event_delete(&kev);

		yaml_event_t vev;
		if (!get_event(d, &vev)) return 0;
		if (!parse_node(d, &vev)) return 0;

		if (is_merge) {
			lua_rawseti(L, merges, lua_rawlen(L, merges) + 1);
			continue;
		}
		lua_pushvalue(L, -2);
		lua_rawget(L, t);
		int dup = !lua_isnil(L, -1);
		lua_pop(L, 1);
		if (dup) {
			snprintf(d->err, sizeof d->err, "duplicate key '%s'", lua_tostring(L, -2));
			return 0;
		}
		lua_rawset(L, t);
	}

	int n = (int)lua_rawlen(L, merges);
	for (int i = 1; i <= n; i++) {
		lua_rawgeti(L, merges, i);
		if (!lua_istable(L, -1)) {
			set_err(d, "merge value must be a mapping or a list of mappings");
			return 0;
		}
		if (lua_rawlen(L, -1) > 0) {
			int list = lua_gettop(L);
			int m = (int)lua_rawlen(L, list);
			for (int j = 1; j <= m; j++) {
				lua_rawgeti(L, list, j);
				if (!lua_istable(L, -1)) {
					set_err(d, "merge value must be a mapping or a list of mappings");
					return 0;
				}
				apply_merge(L, t, lua_gettop(L));
				lua_pop(L, 1);
			}
		} else {
			apply_merge(L, t, lua_gettop(L));
		}
		lua_pop(L, 1);
	}
	lua_settop(L, t);
	d->depth--;
	return 1;
}

static int parse_node(Dec *d, yaml_event_t *ev) {
	lua_State *L = d->L;
	int ok = 1;
	const yaml_char_t *anchor = node_anchor(ev);
	switch (ev->type) {
	case YAML_SCALAR_EVENT:
		ok = push_scalar(d, ev);
		break;
	case YAML_ALIAS_EVENT:
		lua_getfield(L, d->anchors, (const char *)ev->data.alias.anchor);
		if (lua_isnil(L, -1)) {
			lua_pop(L, 1);
			snprintf(d->err, sizeof d->err, "undefined alias '%s'", (const char *)ev->data.alias.anchor);
			ok = 0;
		} else {
			int top = lua_gettop(L);
			deep_copy(L, top);
			lua_replace(L, top);
		}
		break;
	case YAML_SEQUENCE_START_EVENT:
		ok = parse_seq(d);
		break;
	case YAML_MAPPING_START_EVENT:
		ok = parse_map(d);
		break;
	default:
		set_err(d, "unexpected event");
		ok = 0;
		break;
	}
	if (ok && anchor) {
		lua_pushvalue(L, -1);
		lua_setfield(L, d->anchors, (const char *)anchor);
	}
	yaml_event_delete(ev);
	return ok;
}

static int next_document(Dec *d) {
	lua_State *L = d->L;
	yaml_event_t ev;
	if (!get_event(d, &ev)) return -1;
	if (ev.type == YAML_STREAM_END_EVENT) {
		yaml_event_delete(&ev);
		return 0;
	}
	if (ev.type != YAML_DOCUMENT_START_EVENT) {
		yaml_event_delete(&ev);
		set_err(d, "expected a document");
		return -1;
	}
	yaml_event_delete(&ev);

	lua_newtable(L);
	lua_replace(L, d->anchors);

	yaml_event_t vev;
	if (!get_event(d, &vev)) return -1;
	if (!parse_node(d, &vev)) return -1;

	if (!get_event(d, &ev)) return -1;
	if (ev.type != YAML_DOCUMENT_END_EVENT) {
		yaml_event_delete(&ev);
		set_err(d, "expected end of document");
		return -1;
	}
	yaml_event_delete(&ev);
	return 1;
}

static int read_options(lua_State *L, int idx) {
	int yaml11 = 0;
	if (lua_istable(L, idx)) {
		lua_getfield(L, idx, "yaml11");
		yaml11 = lua_toboolean(L, -1);
		lua_pop(L, 1);
	}
	return yaml11;
}

static int decode_common(lua_State *L, int all) {
	size_t len = 0;
	const char *text = luaL_checklstring(L, 1, &len);
	int yaml11 = read_options(L, 2);
	int base = lua_gettop(L);

	Dec d;
	memset(&d, 0, sizeof d);
	d.L = L;
	d.yaml11 = yaml11;
	if (!yaml_parser_initialize(&d.parser)) {
		lua_pushnil(L);
		lua_pushliteral(L, "out of memory");
		return 2;
	}
	yaml_parser_set_input_string(&d.parser, (const unsigned char *)text, len);

	lua_newtable(L);
	d.anchors = lua_gettop(L);
	lua_newtable(L);
	int docs = lua_gettop(L);

	int ok = 1;
	yaml_event_t ev;
	if (!get_event(&d, &ev)) {
		ok = 0;
	} else {
		if (ev.type != YAML_STREAM_START_EVENT) {
			set_err(&d, "expected a stream");
			ok = 0;
		}
		yaml_event_delete(&ev);
	}

	while (ok) {
		int r = next_document(&d);
		if (r < 0) {
			ok = 0;
			break;
		}
		if (r == 0) break;
		lua_rawseti(L, docs, lua_rawlen(L, docs) + 1);
	}

	yaml_parser_delete(&d.parser);

	if (!ok) {
		lua_settop(L, base);
		lua_pushnil(L);
		lua_pushstring(L, d.err);
		return 2;
	}
	if (all) {
		lua_pushvalue(L, docs);
		return 1;
	}
	if (lua_rawlen(L, docs) > 1) {
		lua_settop(L, base);
		lua_pushnil(L);
		lua_pushliteral(L, "stream has several documents; use yaml.decode_all");
		return 2;
	}
	lua_rawgeti(L, docs, 1);
	return 1;
}

static int l_decode(lua_State *L) {
	return decode_common(L, 0);
}

static int l_decode_all(lua_State *L) {
	return decode_common(L, 1);
}

typedef struct {
	lua_State *L;
	yaml_emitter_t emitter;
	char *buf;
	size_t len;
	size_t cap;
	int depth;
	char err[ERRLEN];
} Enc;

typedef struct {
	const char *s;
	int idx;
} KeyRef;

static int write_handler(void *data, unsigned char *buffer, size_t size) {
	Enc *e = data;
	if (e->len + size > e->cap) {
		size_t cap = e->cap ? e->cap : 256;
		while (cap < e->len + size) cap *= 2;
		char *nb = realloc(e->buf, cap);
		if (!nb) return 0;
		e->buf = nb;
		e->cap = cap;
	}
	memcpy(e->buf + e->len, buffer, size);
	e->len += size;
	return 1;
}

static int emit(Enc *e, yaml_event_t *ev) {
	if (yaml_emitter_emit(&e->emitter, ev)) return 1;
	snprintf(e->err, sizeof e->err, "%s", e->emitter.problem ? e->emitter.problem : "emit failed");
	return 0;
}

static int emit_string(Enc *e, const char *s, size_t n) {
	yaml_event_t ev;
	yaml_scalar_style_t style = YAML_ANY_SCALAR_STYLE;
	long long iv = 0;
	double dv = 0;
	int bv = 0;
	if (resolve(s, n, 0, &iv, &dv, &bv) != K_STR || resolve(s, n, 1, &iv, &dv, &bv) != K_STR) {
		style = YAML_DOUBLE_QUOTED_SCALAR_STYLE;
	}
	yaml_scalar_event_initialize(&ev, NULL, NULL, (const yaml_char_t *)s, (int)n, 1, 1, style);
	return emit(e, &ev);
}

static int emit_number(Enc *e, const char *text) {
	yaml_event_t ev;
	yaml_scalar_event_initialize(&ev, NULL, NULL, (const yaml_char_t *)text, (int)strlen(text), 1, 1,
		YAML_PLAIN_SCALAR_STYLE);
	return emit(e, &ev);
}

static int emit_float(Enc *e, double v) {
	char buf[64];
	if (isinf(v)) return emit_number(e, v > 0 ? ".inf" : "-.inf");
	if (isnan(v)) return emit_number(e, ".nan");
	snprintf(buf, sizeof buf, "%.15g", v);
	if (strtod(buf, NULL) != v) snprintf(buf, sizeof buf, "%.17g", v);
	if (!strpbrk(buf, ".eE")) strcat(buf, ".0");
	return emit_number(e, buf);
}

static int emit_value(Enc *e, int idx);

static int cmp_keyref(const void *a, const void *b) {
	return strcmp(((const KeyRef *)a)->s, ((const KeyRef *)b)->s);
}

static int emit_table(Enc *e, int idx) {
	lua_State *L = e->L;
	yaml_event_t ev;
	idx = lua_absindex(L, idx);

	lua_Integer count = 0;
	lua_pushnil(L);
	while (lua_next(L, idx) != 0) {
		count++;
		lua_pop(L, 1);
	}
	lua_Integer n = (lua_Integer)lua_rawlen(L, idx);

	if (n > 0 && count == n) {
		yaml_sequence_start_event_initialize(&ev, NULL, NULL, 1, YAML_BLOCK_SEQUENCE_STYLE);
		if (!emit(e, &ev)) return 0;
		for (lua_Integer i = 1; i <= n; i++) {
			lua_rawgeti(L, idx, i);
			int ok = emit_value(e, -1);
			lua_pop(L, 1);
			if (!ok) return 0;
		}
		yaml_sequence_end_event_initialize(&ev);
		return emit(e, &ev);
	}

	int kt = lua_gettop(L) + 1;
	lua_newtable(L);
	int m = 0;
	lua_pushnil(L);
	while (lua_next(L, idx) != 0) {
		lua_pop(L, 1);
		int t = lua_type(L, -1);
		if (t != LUA_TSTRING && t != LUA_TNUMBER) {
			snprintf(e->err, sizeof e->err, "unsupported key type '%s'", lua_typename(L, t));
			return 0;
		}
		lua_pushvalue(L, -1);
		lua_tolstring(L, -1, NULL);
		lua_rawseti(L, kt, ++m);
	}

	KeyRef *refs = malloc(sizeof(KeyRef) * (m ? m : 1));
	if (!refs) {
		snprintf(e->err, sizeof e->err, "out of memory");
		return 0;
	}
	for (int i = 1; i <= m; i++) {
		lua_rawgeti(L, kt, i);
		refs[i - 1].s = lua_tostring(L, -1);
		refs[i - 1].idx = i;
		lua_pop(L, 1);
	}
	qsort(refs, m, sizeof(KeyRef), cmp_keyref);

	yaml_mapping_style_t style = m ? YAML_BLOCK_MAPPING_STYLE : YAML_FLOW_MAPPING_STYLE;
	yaml_mapping_start_event_initialize(&ev, NULL, NULL, 1, style);
	if (!emit(e, &ev)) {
		free(refs);
		return 0;
	}
	for (int i = 0; i < m; i++) {
		if (i > 0 && strcmp(refs[i - 1].s, refs[i].s) == 0) {
			snprintf(e->err, sizeof e->err, "duplicate key '%s'", refs[i].s);
			free(refs);
			return 0;
		}
		size_t klen = strlen(refs[i].s);
		if (!emit_string(e, refs[i].s, klen)) {
			free(refs);
			return 0;
		}
		lua_rawgeti(L, kt, refs[i].idx);
		lua_pushvalue(L, -1);
		lua_rawget(L, idx);
		lua_remove(L, -2);
		int ok = emit_value(e, -1);
		lua_pop(L, 1);
		if (!ok) {
			free(refs);
			return 0;
		}
	}
	free(refs);
	yaml_mapping_end_event_initialize(&ev);
	return emit(e, &ev);
}

static int emit_value(Enc *e, int idx) {
	lua_State *L = e->L;
	idx = lua_absindex(L, idx);

	if (++e->depth > MAX_DEPTH) {
		snprintf(e->err, sizeof e->err, "nesting too deep (cycle?)");
		return 0;
	}
	int ok = 1;
	char buf[64];
	switch (lua_type(L, idx)) {
	case LUA_TNIL:
		ok = emit_number(e, "null");
		break;
	case LUA_TBOOLEAN:
		ok = emit_number(e, lua_toboolean(L, idx) ? "true" : "false");
		break;
	case LUA_TNUMBER:
		if (lua_isinteger(L, idx)) {
			snprintf(buf, sizeof buf, "%lld", (long long)lua_tointeger(L, idx));
			ok = emit_number(e, buf);
		} else {
			ok = emit_float(e, lua_tonumber(L, idx));
		}
		break;
	case LUA_TSTRING: {
		size_t n = 0;
		const char *s = lua_tolstring(L, idx, &n);
		ok = emit_string(e, s, n);
		break;
	}
	case LUA_TLIGHTUSERDATA:
		if (lua_touserdata(L, idx) == &null_marker) {
			ok = emit_number(e, "null");
		} else {
			snprintf(e->err, sizeof e->err, "unsupported value type");
			ok = 0;
		}
		break;
	case LUA_TTABLE:
		ok = emit_table(e, idx);
		break;
	default:
		snprintf(e->err, sizeof e->err, "unsupported value type '%s'", lua_typename(L, lua_type(L, idx)));
		ok = 0;
		break;
	}
	e->depth--;
	return ok;
}

static int l_encode(lua_State *L) {
	Enc e;
	memset(&e, 0, sizeof e);
	e.L = L;
	lua_settop(L, 1);
	if (!yaml_emitter_initialize(&e.emitter)) return luaL_error(L, "yaml: out of memory");
	yaml_emitter_set_output(&e.emitter, write_handler, &e);
	yaml_emitter_set_unicode(&e.emitter, 1);
	yaml_emitter_set_width(&e.emitter, -1);

	yaml_event_t ev;
	int ok = 1;
	yaml_stream_start_event_initialize(&ev, YAML_UTF8_ENCODING);
	ok = emit(&e, &ev);
	if (ok) {
		yaml_document_start_event_initialize(&ev, NULL, NULL, NULL, 1);
		ok = emit(&e, &ev);
	}
	if (ok) ok = emit_value(&e, 1);
	if (ok) {
		yaml_document_end_event_initialize(&ev, 1);
		ok = emit(&e, &ev);
	}
	if (ok) {
		yaml_stream_end_event_initialize(&ev);
		ok = emit(&e, &ev);
	}

	yaml_emitter_delete(&e.emitter);
	if (!ok) {
		free(e.buf);
		return luaL_error(L, "yaml: %s", e.err);
	}
	lua_pushlstring(L, e.buf ? e.buf : "", e.len);
	free(e.buf);
	return 1;
}

static int l_read(lua_State *L) {
	luaL_checkstring(L, 1);
	lua_getglobal(L, "fs");
	lua_getfield(L, -1, "read");
	lua_pushvalue(L, 1);
	lua_call(L, 1, 1);
	lua_replace(L, 1);
	lua_settop(L, 2);
	return l_decode(L);
}

static int l_write(lua_State *L) {
	luaL_checkstring(L, 1);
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

static const luaL_Reg yaml_funcs[] = {
	{ "decode", l_decode },
	{ "decode_all", l_decode_all },
	{ "encode", l_encode },
	{ "read", l_read },
	{ "write", l_write },
	{ NULL, NULL },
};

void open_yaml(lua_State *L) {
	luaL_newlib(L, yaml_funcs);
	lua_pushlightuserdata(L, &null_marker);
	lua_setfield(L, -2, "null");
	lua_setglobal(L, "yaml");
}
