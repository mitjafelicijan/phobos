#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

#define MAX_RANDOM (1 << 20)
#define MAX_KEY (1 << 16)
#define FILE_CHUNK 65536

static void to_hex(const unsigned char *in, size_t n, char *out) {
	static const char digits[] = "0123456789abcdef";
	for (size_t i = 0; i < n; i++) {
		out[2 * i] = digits[in[i] >> 4];
		out[2 * i + 1] = digits[in[i] & 15];
	}
}

static int push_bytes(lua_State *L, const unsigned char *in, size_t n, int raw) {
	if (raw) {
		lua_pushlstring(L, (const char *)in, n);
		return 1;
	}
	char *out = malloc(n * 2 + 1);
	if (!out) return luaL_error(L, "out of memory");
	to_hex(in, n, out);
	lua_pushlstring(L, out, n * 2);
	free(out);
	return 1;
}

static EVP_MD *fetch_digest(lua_State *L, const char *algo) {
	EVP_MD *md = EVP_MD_fetch(NULL, algo, NULL);
	if (!md) luaL_error(L, "unknown digest algorithm '%s'", algo);
	return md;
}

static int digest(lua_State *L, const char *algo, const char *data, size_t len, int raw) {
	EVP_MD *md = fetch_digest(L, algo);
	EVP_MD_CTX *ctx = EVP_MD_CTX_new();
	unsigned char out[EVP_MAX_MD_SIZE];
	unsigned int n = 0;
	int ok = ctx && EVP_DigestInit_ex(ctx, md, NULL) && EVP_DigestUpdate(ctx, data, len)
		&& EVP_DigestFinal_ex(ctx, out, &n);
	EVP_MD_CTX_free(ctx);
	EVP_MD_free(md);
	if (!ok) return luaL_error(L, "digest failed");
	return push_bytes(L, out, n, raw);
}

static int l_digest(lua_State *L) {
	const char *algo = luaL_checkstring(L, 1);
	size_t len = 0;
	const char *data = luaL_checklstring(L, 2, &len);
	return digest(L, algo, data, len, lua_toboolean(L, 3));
}

static int l_named_digest(lua_State *L) {
	const char *algo = lua_tostring(L, lua_upvalueindex(1));
	size_t len = 0;
	const char *data = luaL_checklstring(L, 1, &len);
	return digest(L, algo, data, len, lua_toboolean(L, 2));
}

static int l_hmac(lua_State *L) {
	const char *algo = luaL_checkstring(L, 1);
	size_t klen = 0, dlen = 0;
	const char *key = luaL_checklstring(L, 2, &klen);
	const char *data = luaL_checklstring(L, 3, &dlen);
	int raw = lua_toboolean(L, 4);

	EVP_MD *md = fetch_digest(L, algo);
	EVP_MD_free(md);

	EVP_MAC *mac = EVP_MAC_fetch(NULL, "HMAC", NULL);
	if (!mac) return luaL_error(L, "HMAC is not available");
	EVP_MAC_CTX *ctx = EVP_MAC_CTX_new(mac);
	OSSL_PARAM params[2] = {
		OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_DIGEST, (char *)algo, 0),
		OSSL_PARAM_construct_end(),
	};
	unsigned char out[EVP_MAX_MD_SIZE];
	size_t n = 0;
	int ok = ctx && EVP_MAC_init(ctx, (const unsigned char *)key, klen, params)
		&& EVP_MAC_update(ctx, (const unsigned char *)data, dlen)
		&& EVP_MAC_final(ctx, out, &n, sizeof out);
	EVP_MAC_CTX_free(ctx);
	EVP_MAC_free(mac);
	if (!ok) return luaL_error(L, "hmac failed");
	return push_bytes(L, out, n, raw);
}

static int l_pbkdf2(lua_State *L) {
	size_t plen = 0, slen = 0;
	const char *pass = luaL_checklstring(L, 1, &plen);
	const char *salt = luaL_checklstring(L, 2, &slen);
	lua_Integer iter = luaL_checkinteger(L, 3);
	lua_Integer length = luaL_checkinteger(L, 4);
	const char *algo = luaL_optstring(L, 5, "sha256");
	int raw = lua_toboolean(L, 6);
	if (iter < 1) return luaL_argerror(L, 3, "iterations must be at least 1");
	if (length < 1 || length > MAX_KEY) return luaL_argerror(L, 4, "length out of range");

	EVP_MD *md = fetch_digest(L, algo);
	unsigned char *out = malloc((size_t)length);
	if (!out) {
		EVP_MD_free(md);
		return luaL_error(L, "out of memory");
	}
	int ok = PKCS5_PBKDF2_HMAC(pass, (int)plen, (const unsigned char *)salt, (int)slen, (int)iter, md,
		(int)length, out);
	EVP_MD_free(md);
	if (!ok) {
		free(out);
		return luaL_error(L, "pbkdf2 failed");
	}
	int n = push_bytes(L, out, (size_t)length, raw);
	free(out);
	return n;
}

static int l_hkdf(lua_State *L) {
	const char *algo = luaL_checkstring(L, 1);
	size_t ilen = 0, slen = 0, nlen = 0;
	const char *ikm = luaL_checklstring(L, 2, &ilen);
	const char *salt = luaL_checklstring(L, 3, &slen);
	const char *info = luaL_checklstring(L, 4, &nlen);
	lua_Integer length = luaL_checkinteger(L, 5);
	int raw = lua_toboolean(L, 6);
	if (length < 1 || length > MAX_KEY) return luaL_argerror(L, 5, "length out of range");

	EVP_MD *md = fetch_digest(L, algo);
	EVP_MD_free(md);

	EVP_KDF *kdf = EVP_KDF_fetch(NULL, "HKDF", NULL);
	if (!kdf) return luaL_error(L, "HKDF is not available");
	EVP_KDF_CTX *ctx = EVP_KDF_CTX_new(kdf);
	OSSL_PARAM params[5] = {
		OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, (char *)algo, 0),
		OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, (void *)ikm, ilen),
		OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *)salt, slen),
		OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_INFO, (void *)info, nlen),
		OSSL_PARAM_construct_end(),
	};
	unsigned char *out = malloc((size_t)length);
	int ok = out && ctx && EVP_KDF_derive(ctx, out, (size_t)length, params) == 1;
	EVP_KDF_CTX_free(ctx);
	EVP_KDF_free(kdf);
	if (!ok) {
		free(out);
		return luaL_error(L, "hkdf failed");
	}
	int n = push_bytes(L, out, (size_t)length, raw);
	free(out);
	return n;
}

static int fill_random(unsigned char *buf, size_t n) {
	return n == 0 || RAND_bytes(buf, (int)n) == 1;
}

static int l_random_bytes(lua_State *L) {
	lua_Integer n = luaL_checkinteger(L, 1);
	if (n < 0 || n > MAX_RANDOM) return luaL_argerror(L, 1, "length out of range");
	unsigned char *buf = malloc(n ? (size_t)n : 1);
	if (!buf) return luaL_error(L, "out of memory");
	if (!fill_random(buf, (size_t)n)) {
		free(buf);
		return luaL_error(L, "random source failed");
	}
	lua_pushlstring(L, (const char *)buf, (size_t)n);
	free(buf);
	return 1;
}

static int l_random_hex(lua_State *L) {
	lua_Integer n = luaL_checkinteger(L, 1);
	if (n < 0 || n > MAX_RANDOM) return luaL_argerror(L, 1, "length out of range");
	unsigned char *buf = malloc(n ? (size_t)n : 1);
	if (!buf) return luaL_error(L, "out of memory");
	if (!fill_random(buf, (size_t)n)) {
		free(buf);
		return luaL_error(L, "random source failed");
	}
	int r = push_bytes(L, buf, (size_t)n, 0);
	free(buf);
	return r;
}

static int l_random_int(lua_State *L) {
	lua_Integer min = luaL_checkinteger(L, 1);
	lua_Integer max = luaL_checkinteger(L, 2);
	if (max < min) return luaL_argerror(L, 2, "max must be at least min");
	uint64_t range = (uint64_t)max - (uint64_t)min + 1;
	uint64_t r = 0;
	if (range == 0) {
		if (!fill_random((unsigned char *)&r, sizeof r)) return luaL_error(L, "random source failed");
		lua_pushinteger(L, (lua_Integer)r);
		return 1;
	}
	uint64_t limit = (UINT64_MAX / range) * range;
	do {
		if (!fill_random((unsigned char *)&r, sizeof r)) return luaL_error(L, "random source failed");
	} while (r >= limit);
	lua_pushinteger(L, (lua_Integer)((uint64_t)min + r % range));
	return 1;
}

static void uuid_format(const unsigned char b[16], char out[37]) {
	snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
		b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static int l_uuid(lua_State *L) {
	unsigned char b[16];
	if (!fill_random(b, sizeof b)) return luaL_error(L, "random source failed");
	b[6] = (b[6] & 0x0f) | 0x40;
	b[8] = (b[8] & 0x3f) | 0x80;
	char text[37];
	uuid_format(b, text);
	lua_pushstring(L, text);
	return 1;
}

static int l_uuid7(lua_State *L) {
	unsigned char b[16];
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) != 0) return luaL_error(L, "clock unavailable");
	uint64_t ms = (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
	for (int i = 0; i < 6; i++) {
		b[i] = (unsigned char)(ms >> (8 * (5 - i)));
	}
	if (!fill_random(b + 6, 10)) return luaL_error(L, "random source failed");
	b[6] = (b[6] & 0x0f) | 0x70;
	b[8] = (b[8] & 0x3f) | 0x80;
	char text[37];
	uuid_format(b, text);
	lua_pushstring(L, text);
	return 1;
}

static int l_equal(lua_State *L) {
	size_t alen = 0, blen = 0;
	const char *a = luaL_checklstring(L, 1, &alen);
	const char *b = luaL_checklstring(L, 2, &blen);
	int same = alen == blen && CRYPTO_memcmp(a, b, alen) == 0;
	lua_pushboolean(L, same);
	return 1;
}

static uint32_t crc_table[256];
static int crc_ready = 0;

static void crc_init(void) {
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++) {
			c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
		}
		crc_table[i] = c;
	}
	crc_ready = 1;
}

static int l_crc32(lua_State *L) {
	size_t len = 0;
	const unsigned char *data = (const unsigned char *)luaL_checklstring(L, 1, &len);
	if (!crc_ready) crc_init();
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; i++) {
		crc = crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	}
	lua_pushinteger(L, (lua_Integer)(crc ^ 0xFFFFFFFFu));
	return 1;
}

static int l_file_hash(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	const char *algo = luaL_checkstring(L, 2);
	int raw = lua_toboolean(L, 3);

	EVP_MD *md = fetch_digest(L, algo);
	FILE *f = fopen(path, "rb");
	if (!f) {
		EVP_MD_free(md);
		lua_pushnil(L);
		lua_pushfstring(L, "%s: %s", path, strerror(errno));
		return 2;
	}

	unsigned char *buf = malloc(FILE_CHUNK);
	EVP_MD_CTX *ctx = EVP_MD_CTX_new();
	int ok = buf && ctx && EVP_DigestInit_ex(ctx, md, NULL);
	size_t got = 0;
	while (ok && (got = fread(buf, 1, FILE_CHUNK, f)) > 0) {
		ok = EVP_DigestUpdate(ctx, buf, got);
	}
	int read_err = ferror(f);
	fclose(f);

	unsigned char out[EVP_MAX_MD_SIZE];
	unsigned int n = 0;
	ok = ok && !read_err && EVP_DigestFinal_ex(ctx, out, &n);
	EVP_MD_CTX_free(ctx);
	EVP_MD_free(md);
	free(buf);

	if (!ok) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: read or hash failed", path);
		return 2;
	}
	return push_bytes(L, out, n, raw);
}

static const luaL_Reg crypto_funcs[] = {
	{ "digest", l_digest },
	{ "hmac", l_hmac },
	{ "pbkdf2", l_pbkdf2 },
	{ "hkdf", l_hkdf },
	{ "random_bytes", l_random_bytes },
	{ "random_hex", l_random_hex },
	{ "random_int", l_random_int },
	{ "uuid", l_uuid },
	{ "uuid7", l_uuid7 },
	{ "equal", l_equal },
	{ "crc32", l_crc32 },
	{ "file_hash", l_file_hash },
	{ NULL, NULL },
};

static const struct {
	const char *name;
	const char *algo;
} named_digests[] = {
	{ "md5", "MD5" },
	{ "sha1", "SHA1" },
	{ "sha224", "SHA224" },
	{ "sha256", "SHA256" },
	{ "sha384", "SHA384" },
	{ "sha512", "SHA512" },
	{ "sha512_256", "SHA512-256" },
	{ "sha3_256", "SHA3-256" },
	{ "sha3_384", "SHA3-384" },
	{ "sha3_512", "SHA3-512" },
	{ "blake2b512", "BLAKE2B-512" },
	{ "blake2s256", "BLAKE2S-256" },
	{ "ripemd160", "RIPEMD160" },
};

void open_crypto(lua_State *L) {
	luaL_newlib(L, crypto_funcs);
	for (size_t i = 0; i < sizeof named_digests / sizeof named_digests[0]; i++) {
		lua_pushstring(L, named_digests[i].algo);
		lua_pushcclosure(L, l_named_digest, 1);
		lua_setfield(L, -2, named_digests[i].name);
	}
	lua_setglobal(L, "crypto");
}
