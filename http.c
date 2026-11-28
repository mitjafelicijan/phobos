#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <curl/curl.h>

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

#define DEFAULT_TIMEOUT 30.0
#define MAX_REDIRECTS 20
#define USER_AGENT "phobos"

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

static size_t body_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
	size_t n = size * nmemb;
	buf_add(ud, ptr, n);
	return n;
}

static size_t header_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
	size_t n = size * nmemb;
	Buf *b = ud;
	if (n >= 5 && strncmp(ptr, "HTTP/", 5) == 0) b->len = 0;
	buf_add(b, ptr, n);
	return n;
}

static size_t file_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
	return fwrite(ptr, size, nmemb, ud);
}

static void set_header(lua_State *L, int t, const char *name, const char *val, size_t vlen) {
	lua_getfield(L, t, name);
	int exists = lua_isstring(L, -1);
	if (exists) {
		lua_pushliteral(L, ", ");
		lua_concat(L, 2);
	} else {
		lua_pop(L, 1);
	}
	lua_pushlstring(L, val, vlen);
	if (exists) lua_concat(L, 2);
	lua_setfield(L, t, name);
}

static void push_headers(lua_State *L, const Buf *h) {
	lua_newtable(L);
	int t = lua_gettop(L);
	if (!h->data) return;

	const char *p = h->data;
	const char *end = h->data + h->len;
	while (p < end) {
		const char *eol = memchr(p, '\n', end - p);
		if (!eol) eol = end;

		const char *colon = memchr(p, ':', eol - p);
		if (colon) {
			char name[128];
			size_t nl = colon - p;
			if (nl >= sizeof(name)) nl = sizeof(name) - 1;
			for (size_t i = 0; i < nl; i++) name[i] = (char)tolower((unsigned char)p[i]);
			name[nl] = '\0';

			const char *v = colon + 1;
			while (v < eol && (*v == ' ' || *v == '\t')) v++;
			const char *ve = eol;
			while (ve > v && (ve[-1] == '\r' || ve[-1] == ' ' || ve[-1] == '\t')) ve--;

			set_header(L, t, name, v, ve - v);
		}
		p = eol + 1;
	}
}

static void check_headers(lua_State *L, int headers, int *has_content_type) {
	if (!headers || lua_isnil(L, headers)) return;
	luaL_checktype(L, headers, LUA_TTABLE);

	lua_pushnil(L);
	while (lua_next(L, headers)) {
		if (lua_type(L, -2) != LUA_TSTRING || lua_type(L, -1) != LUA_TSTRING) {
			luaL_error(L, "http: header names and values must be strings");
		}
		if (strcasecmp(lua_tostring(L, -2), "Content-Type") == 0) *has_content_type = 1;
		lua_pop(L, 1);
	}
}

static struct curl_slist *build_headers(lua_State *L, int headers, int json_body) {
	int has_content_type = 0;
	check_headers(L, headers, &has_content_type);

	struct curl_slist *list = NULL;
	if (headers && !lua_isnil(L, headers)) {
		lua_pushnil(L);
		while (lua_next(L, headers)) {
			lua_pushfstring(L, "%s: %s", lua_tostring(L, -2), lua_tostring(L, -1));
			list = curl_slist_append(list, lua_tostring(L, -1));
			lua_pop(L, 2);
		}
	}
	if (json_body && !has_content_type) {
		list = curl_slist_append(list, "Content-Type: application/json");
	}
	return list;
}

static void opt_field(lua_State *L, int opts, const char *key) {
	if (opts && lua_istable(L, opts)) lua_getfield(L, opts, key);
	else lua_pushnil(L);
}

static void pause_seconds(double secs) {
	struct timespec ts;
	ts.tv_sec = (time_t)secs;
	ts.tv_nsec = (long)((secs - (double)ts.tv_sec) * 1e9);
	while (nanosleep(&ts, &ts) != 0 && errno == EINTR && !interrupt_pending());
}

static int perform(lua_State *L, const char *method, int url, int body, int opts, const char *dest) {
	const char *u = luaL_checkstring(L, url);
	if (opts && !lua_isnil(L, opts)) luaL_checktype(L, opts, LUA_TTABLE);

	opt_field(L, opts, "timeout");
	double timeout = lua_isnil(L, -1) ? DEFAULT_TIMEOUT : luaL_checknumber(L, -1);

	opt_field(L, opts, "follow");
	long follow = lua_isnil(L, -1) ? 1 : lua_toboolean(L, -1);

	opt_field(L, opts, "insecure");
	int insecure = lua_toboolean(L, -1);

	opt_field(L, opts, "user_agent");
	const char *agent = lua_isnil(L, -1) ? USER_AGENT : luaL_checkstring(L, -1);

	opt_field(L, opts, "auth");
	const char *user = NULL, *pass = NULL;
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "user");
		user = luaL_checkstring(L, -1);
		lua_getfield(L, -2, "pass");
		pass = luaL_checkstring(L, -1);
	}

	opt_field(L, opts, "retries");
	lua_Integer retries = 0;
	if (!lua_isnil(L, -1)) {
		retries = luaL_checkinteger(L, -1);
		if (retries < 0) return luaL_error(L, "http: retries must not be negative");
	}

	opt_field(L, opts, "retry_delay");
	double retry_delay = lua_isnil(L, -1) ? 1.0 : luaL_checknumber(L, -1);
	if (retry_delay < 0) return luaL_error(L, "http: retry_delay must not be negative");

	opt_field(L, opts, "headers");
	int headers = lua_gettop(L);

	int json_body = body && lua_type(L, body) == LUA_TTABLE;
	if (json_body) {
		lua_getglobal(L, "json");
		lua_getfield(L, -1, "encode");
		lua_pushvalue(L, body);
		lua_call(L, 1, 1);
		body = lua_gettop(L);
	}
	const char *body_ptr = NULL;
	size_t body_len = 0;
	if (body && !lua_isnil(L, body)) body_ptr = luaL_checklstring(L, body, &body_len);

	struct curl_slist *list = build_headers(L, headers, json_body);

	Buf body_out = { 0 }, headers_out = { 0 };
	long status = 0;
	double elapsed = 0;
	CURLcode res = CURLE_FAILED_INIT;
	const char *error_text = NULL;
	int attempts = 0;
	int has_handle = 0;

	for (int attempt = 1;; attempt++) {
		FILE *out = NULL;
		if (dest) {
			out = fopen(dest, "wb");
			if (!out) {
				curl_slist_free_all(list);
				free(body_out.data);
				free(headers_out.data);
				return luaL_error(L, "http: cannot write %s", dest);
			}
		}
		free(body_out.data);
		free(headers_out.data);
		memset(&body_out, 0, sizeof(body_out));
		memset(&headers_out, 0, sizeof(headers_out));

		CURL *h = curl_easy_init();
		status = 0;
		elapsed = 0;
		res = CURLE_FAILED_INIT;
		attempts = attempt;
		has_handle = h != NULL;
		if (h) {
			curl_easy_setopt(h, CURLOPT_URL, u);
			if (strcmp(method, "HEAD") == 0) {
				curl_easy_setopt(h, CURLOPT_NOBODY, 1L);
			} else if (strcmp(method, "GET") != 0) {
				curl_easy_setopt(h, CURLOPT_CUSTOMREQUEST, method);
			}
			if (body_ptr) {
				curl_easy_setopt(h, CURLOPT_POSTFIELDS, body_ptr);
				curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
			}
			if (out) {
				curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, file_cb);
				curl_easy_setopt(h, CURLOPT_WRITEDATA, out);
			} else {
				curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, body_cb);
				curl_easy_setopt(h, CURLOPT_WRITEDATA, &body_out);
			}
			curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, header_cb);
			curl_easy_setopt(h, CURLOPT_HEADERDATA, &headers_out);
			if (list) curl_easy_setopt(h, CURLOPT_HTTPHEADER, list);
			curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, (long)(timeout * 1000));
			curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, follow);
			curl_easy_setopt(h, CURLOPT_MAXREDIRS, (long)MAX_REDIRECTS);
			curl_easy_setopt(h, CURLOPT_USERAGENT, agent);
			if (insecure) {
				curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 0L);
				curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 0L);
			}
			if (user) {
				curl_easy_setopt(h, CURLOPT_USERNAME, user);
				curl_easy_setopt(h, CURLOPT_PASSWORD, pass);
			}

			res = curl_easy_perform(h);
			curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
			curl_easy_getinfo(h, CURLINFO_TOTAL_TIME, &elapsed);
			error_text = curl_easy_strerror(res);
			curl_easy_cleanup(h);
		}

		if (out) {
			fclose(out);
			if (res != CURLE_OK || status < 200 || status >= 300) unlink(dest);
		}

		int retryable = res != CURLE_OK || status == 429 || status >= 500;
		if (!retryable || attempt > retries || interrupt_pending()) break;
		pause_seconds(retry_delay * (double)(1L << (attempt - 1 < 30 ? attempt - 1 : 30)));
	}

	curl_slist_free_all(list);
	if (interrupt_pending()) {
		free(body_out.data);
		free(headers_out.data);
		interrupt_check(L);
	}

	lua_newtable(L);
	int t = lua_gettop(L);
	if (res != CURLE_OK) {
		lua_pushboolean(L, 0);
		lua_setfield(L, t, "ok");
		lua_pushinteger(L, 0);
		lua_setfield(L, t, "status");
		lua_pushstring(L, has_handle ? error_text : "could not initialise curl");
		lua_setfield(L, t, "error");
	} else {
		lua_pushboolean(L, status >= 200 && status < 300);
		lua_setfield(L, t, "ok");
		lua_pushinteger(L, (lua_Integer)status);
		lua_setfield(L, t, "status");
		if (!dest) {
			lua_pushlstring(L, body_out.data ? body_out.data : "", body_out.len);
			lua_setfield(L, t, "body");
		}
	}
	lua_pushnumber(L, elapsed);
	lua_setfield(L, t, "elapsed");
	lua_pushinteger(L, attempts);
	lua_setfield(L, t, "attempts");
	push_headers(L, &headers_out);
	lua_setfield(L, t, "headers");

	free(body_out.data);
	free(headers_out.data);
	return 1;
}

static int l_get(lua_State *L) {
	lua_settop(L, 2);
	return perform(L, "GET", 1, 0, 2, NULL);
}

static int l_head(lua_State *L) {
	lua_settop(L, 2);
	return perform(L, "HEAD", 1, 0, 2, NULL);
}

static int l_post(lua_State *L) {
	lua_settop(L, 3);
	return perform(L, "POST", 1, 2, 3, NULL);
}

static int l_put(lua_State *L) {
	lua_settop(L, 3);
	return perform(L, "PUT", 1, 2, 3, NULL);
}

static int l_delete(lua_State *L) {
	lua_settop(L, 2);
	return perform(L, "DELETE", 1, 0, 2, NULL);
}

static int l_request(lua_State *L) {
	const char *method = luaL_checkstring(L, 1);
	lua_settop(L, 3);
	opt_field(L, 3, "body");
	int body = lua_gettop(L);
	return perform(L, method, 2, lua_isnil(L, body) ? 0 : body, 3, NULL);
}

static int l_download(lua_State *L) {
	lua_settop(L, 3);
	const char *path = luaL_checkstring(L, 2);
	return perform(L, "GET", 1, 0, 3, path);
}

static const luaL_Reg http_funcs[] = {
	{ "get", l_get },
	{ "head", l_head },
	{ "post", l_post },
	{ "put", l_put },
	{ "delete", l_delete },
	{ "request", l_request },
	{ "download", l_download },
	{ NULL, NULL },
};

void open_http(lua_State *L) {
	curl_global_init(CURL_GLOBAL_DEFAULT);
	luaL_newlib(L, http_funcs);
	lua_setglobal(L, "http");
}
