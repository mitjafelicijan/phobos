#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

static const char b64_std[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char b64_url[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static const char b32_alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static int opt_bool(lua_State *L, int idx, const char *key, int def) {
	if (!lua_istable(L, idx)) return def;
	lua_getfield(L, idx, key);
	int v = lua_isnil(L, -1) ? def : lua_toboolean(L, -1);
	lua_pop(L, 1);
	return v;
}

static int b64_value(unsigned char c) {
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+' || c == '-') return 62;
	if (c == '/' || c == '_') return 63;
	return -1;
}

static int l_base64_encode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	int url = opt_bool(L, 2, "url", 0);
	int pad = opt_bool(L, 2, "pad", 1);
	const char *alpha = url ? b64_url : b64_std;

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (size_t i = 0; i < len; i += 3) {
		size_t rem = len - i;
		unsigned v = (unsigned)in[i] << 16;
		if (rem > 1) v |= (unsigned)in[i + 1] << 8;
		if (rem > 2) v |= in[i + 2];
		luaL_addchar(&b, alpha[(v >> 18) & 63]);
		luaL_addchar(&b, alpha[(v >> 12) & 63]);
		if (rem > 1) {
			luaL_addchar(&b, alpha[(v >> 6) & 63]);
		} else if (pad) {
			luaL_addchar(&b, '=');
		}
		if (rem > 2) {
			luaL_addchar(&b, alpha[v & 63]);
		} else if (pad) {
			luaL_addchar(&b, '=');
		}
	}
	luaL_pushresult(&b);
	return 1;
}

static int l_base64_decode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	unsigned acc = 0;
	int nbits = 0, count = 0, pad = 0;

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = in[i];
		if (isspace(c)) continue;
		if (c == '=') {
			pad++;
			continue;
		}
		if (pad) {
			lua_pushnil(L);
			lua_pushstring(L, "invalid base64: data after padding");
			return 2;
		}
		int v = b64_value(c);
		if (v < 0) {
			lua_pushnil(L);
			lua_pushfstring(L, "invalid base64 character at byte %d", (int)(i + 1));
			return 2;
		}
		count++;
		acc = (acc << 6) | (unsigned)v;
		nbits += 6;
		if (nbits >= 8) {
			nbits -= 8;
			luaL_addchar(&b, (char)((acc >> nbits) & 0xFF));
			acc &= (1u << nbits) - 1;
		}
	}
	if (count % 4 == 1 || (pad && (count + pad) % 4 != 0) || pad > 2) {
		lua_pushnil(L);
		lua_pushliteral(L, "invalid base64 length");
		return 2;
	}
	luaL_pushresult(&b);
	return 1;
}

static int l_hex_encode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	const char *digits = lua_toboolean(L, 2) ? "0123456789ABCDEF" : "0123456789abcdef";

	luaL_Buffer b;
	luaL_buffinitsize(L, &b, len * 2);
	for (size_t i = 0; i < len; i++) {
		luaL_addchar(&b, digits[in[i] >> 4]);
		luaL_addchar(&b, digits[in[i] & 15]);
	}
	luaL_pushresult(&b);
	return 1;
}

static int hex_nibble(unsigned char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static int l_hex_decode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	int high = -1;

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = in[i];
		if (isspace(c) || c == ':') continue;
		int v = hex_nibble(c);
		if (v < 0) {
			lua_pushnil(L);
			lua_pushfstring(L, "invalid hex character at byte %d", (int)(i + 1));
			return 2;
		}
		if (high < 0) {
			high = v;
		} else {
			luaL_addchar(&b, (char)((high << 4) | v));
			high = -1;
		}
	}
	if (high >= 0) {
		lua_pushnil(L);
		lua_pushliteral(L, "invalid hex length");
		return 2;
	}
	luaL_pushresult(&b);
	return 1;
}

static int l_base32_encode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	int pad = opt_bool(L, 2, "pad", 1);

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	unsigned acc = 0;
	int nbits = 0;
	size_t written = 0;
	for (size_t i = 0; i < len; i++) {
		acc = (acc << 8) | in[i];
		nbits += 8;
		while (nbits >= 5) {
			nbits -= 5;
			luaL_addchar(&b, b32_alpha[(acc >> nbits) & 31]);
			written++;
		}
		acc &= (1u << nbits) - 1;
	}
	if (nbits > 0) {
		luaL_addchar(&b, b32_alpha[(acc << (5 - nbits)) & 31]);
		written++;
	}
	if (pad) {
		while (written % 8 != 0) {
			luaL_addchar(&b, '=');
			written++;
		}
	}
	luaL_pushresult(&b);
	return 1;
}

static int b32_value(unsigned char c) {
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a';
	if (c >= '2' && c <= '7') return c - '2' + 26;
	return -1;
}

static int l_base32_decode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	unsigned acc = 0;
	int nbits = 0, count = 0;

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = in[i];
		if (isspace(c) || c == '=') continue;
		int v = b32_value(c);
		if (v < 0) {
			lua_pushnil(L);
			lua_pushfstring(L, "invalid base32 character at byte %d", (int)(i + 1));
			return 2;
		}
		count++;
		acc = (acc << 5) | (unsigned)v;
		nbits += 5;
		if (nbits >= 8) {
			nbits -= 8;
			luaL_addchar(&b, (char)((acc >> nbits) & 0xFF));
			acc &= (1u << nbits) - 1;
		}
	}
	if (count % 8 == 1 || count % 8 == 3 || count % 8 == 6) {
		lua_pushnil(L);
		lua_pushliteral(L, "invalid base32 length");
		return 2;
	}
	luaL_pushresult(&b);
	return 1;
}

static int l_url_encode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	static const char hex[] = "0123456789ABCDEF";

	luaL_Buffer b;
	luaL_buffinitsize(L, &b, len * 3);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = in[i];
		if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
			luaL_addchar(&b, (char)c);
		} else {
			luaL_addchar(&b, '%');
			luaL_addchar(&b, hex[c >> 4]);
			luaL_addchar(&b, hex[c & 15]);
		}
	}
	luaL_pushresult(&b);
	return 1;
}

static int l_url_decode(lua_State *L) {
	size_t len = 0;
	const unsigned char *in = (const unsigned char *)luaL_checklstring(L, 1, &len);
	int plus = opt_bool(L, 2, "plus", 0);

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	for (size_t i = 0; i < len; i++) {
		unsigned char c = in[i];
		if (c == '+' && plus) {
			luaL_addchar(&b, ' ');
		} else if (c == '%') {
			int hi = i + 1 < len ? hex_nibble(in[i + 1]) : -1;
			int lo = i + 2 < len ? hex_nibble(in[i + 2]) : -1;
			if (hi < 0 || lo < 0) {
				lua_pushnil(L);
				lua_pushfstring(L, "invalid percent escape at byte %d", (int)(i + 1));
				return 2;
			}
			luaL_addchar(&b, (char)((hi << 4) | lo));
			i += 2;
		} else {
			luaL_addchar(&b, (char)c);
		}
	}
	luaL_pushresult(&b);
	return 1;
}

static const luaL_Reg codec_funcs[] = {
	{ "base64_encode", l_base64_encode },
	{ "base64_decode", l_base64_decode },
	{ "base32_encode", l_base32_encode },
	{ "base32_decode", l_base32_decode },
	{ "hex_encode", l_hex_encode },
	{ "hex_decode", l_hex_decode },
	{ "url_encode", l_url_encode },
	{ "url_decode", l_url_decode },
	{ NULL, NULL },
};

void open_codec(lua_State *L) {
	luaL_newlib(L, codec_funcs);
	lua_setglobal(L, "codec");
}
