#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "microtar.h"
#include "common.h"

#define CHUNK 8192
#define MAX_NAME 99

static int push_error(lua_State *L, const char *path, const char *msg) {
	lua_pushnil(L);
	lua_pushfstring(L, "%s: %s", path, msg);
	return 2;
}

static const char *open_error(int err) {
	return err == MTAR_EOPENFAIL ? strerror(errno) : mtar_strerror(err);
}

static char *join_path(const char *a, const char *b) {
	size_t la = strlen(a), lb = strlen(b);
	int slash = la > 0 && a[la - 1] != '/';
	char *out = malloc(la + slash + lb + 1);
	if (!out) {
		fprintf(stderr, "Out of memory!\n");
		exit(1);
	}
	memcpy(out, a, la);
	la += slash;
	if (slash) out[la - 1] = '/';
	memcpy(out + la, b, lb + 1);
	return out;
}

static char *dir_of(const char *path) {
	const char *slash = strrchr(path, '/');
	if (!slash) return strdup(".");
	if (slash == path) return strdup("/");
	return strndup(path, slash - path);
}

static int make_dirs(const char *path) {
	if (path[0] == '\0') return 0;
	char *p = strdup(path);
	int status = 0;
	for (char *c = p + 1; *c; c++) {
		if (*c != '/') continue;
		*c = '\0';
		if (mkdir(p, 0755) != 0 && errno != EEXIST) {
			status = -1;
			break;
		}
		*c = '/';
	}
	if (status == 0 && mkdir(p, 0755) != 0 && errno != EEXIST) status = -1;
	if (status == 0) {
		struct stat st;
		if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) {
			errno = ENOTDIR;
			status = -1;
		}
	}
	free(p);
	return status;
}

static int safe_name(const char *name) {
	if (name[0] == '\0' || name[0] == '/') return 0;
	const char *p = name;
	while (1) {
		const char *end = strchr(p, '/');
		size_t len = end ? (size_t)(end - p) : strlen(p);
		if (len == 2 && p[0] == '.' && p[1] == '.') return 0;
		if (!end) break;
		p = end + 1;
	}
	return 1;
}

static char *make_temp(const char *path) {
	char *dir = dir_of(path);
	char *tmpl = join_path(dir, ".phobos-tar-XXXXXX");
	free(dir);
	int fd = mkstemp(tmpl);
	if (fd < 0) {
		free(tmpl);
		return NULL;
	}
	close(fd);
	return tmpl;
}

static int finish(lua_State *L, char *tmp, const char *path, const char *msg) {
	if (!msg && rename(tmp, path) != 0) msg = strerror(errno);
	if (msg) {
		unlink(tmp);
		free(tmp);
		return push_error(L, path, msg);
	}
	free(tmp);
	lua_pushboolean(L, 1);
	return 1;
}

static const char *type_name(unsigned type) {
	switch (type) {
		case MTAR_TREG:
		case 0:
			return "file";
		case MTAR_TDIR:
			return "dir";
		case MTAR_TLNK:
			return "link";
		case MTAR_TSYM:
			return "symlink";
		default:
			return "other";
	}
}

static void push_entry(lua_State *L, const mtar_header_t *h) {
	lua_createtable(L, 0, 5);
	lua_pushstring(L, h->name);
	lua_setfield(L, -2, "name");
	lua_pushinteger(L, (lua_Integer)h->size);
	lua_setfield(L, -2, "size");
	lua_pushstring(L, type_name(h->type));
	lua_setfield(L, -2, "type");
	lua_pushinteger(L, (lua_Integer)h->mtime);
	lua_setfield(L, -2, "mtime");
	lua_pushinteger(L, (lua_Integer)h->mode);
	lua_setfield(L, -2, "mode");
}

static int l_list(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	mtar_t tar;
	int err = mtar_open(&tar, path, "r");
	if (err == MTAR_ENULLRECORD) {
		lua_newtable(L);
		return 1;
	}
	if (err) return push_error(L, path, open_error(err));

	lua_newtable(L);
	lua_Integer n = 0;
	mtar_header_t h;
	while ((err = mtar_read_header(&tar, &h)) == MTAR_ESUCCESS) {
		push_entry(L, &h);
		lua_rawseti(L, -2, ++n);
		if ((err = mtar_next(&tar)) != MTAR_ESUCCESS) break;
	}
	mtar_close(&tar);

	if (err != MTAR_ENULLRECORD) return push_error(L, path, mtar_strerror(err));
	return 1;
}

static int l_read(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	const char *name = luaL_checkstring(L, 2);
	mtar_t tar;
	mtar_header_t h;

	int err = mtar_open(&tar, path, "r");
	if (err == MTAR_ENULLRECORD) err = MTAR_ENOTFOUND;
	if (err) return luaL_error(L, "tar.read %s: %s", path, open_error(err));

	err = mtar_find(&tar, name, &h);
	if (err) {
		mtar_close(&tar);
		return luaL_error(L, "tar.read %s: %s: %s", path, name, mtar_strerror(err));
	}

	luaL_Buffer b;
	char *p = luaL_buffinitsize(L, &b, h.size);
	if (h.size > 0) err = mtar_read_data(&tar, p, h.size);
	mtar_close(&tar);
	if (err) return luaL_error(L, "tar.read %s: %s: %s", path, name, mtar_strerror(err));

	luaL_pushresultsize(&b, h.size);
	return 1;
}

static void check_files(lua_State *L, int files) {
	lua_Integer n = luaL_len(L, files);
	for (lua_Integer i = 1; i <= n; i++) {
		lua_rawgeti(L, files, i);
		luaL_checktype(L, -1, LUA_TTABLE);

		lua_getfield(L, -1, "name");
		size_t nlen;
		const char *name = luaL_checklstring(L, -1, &nlen);
		if (nlen == 0 || nlen > MAX_NAME || strlen(name) != nlen || !safe_name(name)) {
			luaL_error(L, "tar.write: invalid entry name '%s'", name);
		}

		lua_getfield(L, -2, "data");
		size_t dlen;
		luaL_checklstring(L, -1, &dlen);
		if (dlen > 0xFFFFFFFFu) luaL_error(L, "tar.write: entry '%s' is too large", name);

		lua_pop(L, 3);
	}
}

static const char *write_entries(lua_State *L, mtar_t *tar, int files) {
	lua_Integer n = luaL_len(L, files);
	for (lua_Integer i = 1; i <= n; i++) {
		lua_rawgeti(L, files, i);
		lua_getfield(L, -1, "name");
		const char *name = lua_tostring(L, -1);
		lua_getfield(L, -2, "data");
		size_t len;
		const char *data = lua_tolstring(L, -1, &len);
		lua_getfield(L, -3, "mode");
		unsigned mode = lua_isnil(L, -1) ? 0644 : (unsigned)lua_tointeger(L, -1);

		mtar_header_t h;
		memset(&h, 0, sizeof(h));
		strcpy(h.name, name);
		h.size = (unsigned)len;
		h.type = MTAR_TREG;
		h.mode = mode & 07777;
		h.mtime = (unsigned)time(NULL);

		int err = mtar_write_header(tar, &h);
		if (!err && len > 0) err = mtar_write_data(tar, data, (unsigned)len);
		lua_pop(L, 4);
		if (err) return mtar_strerror(err);
	}
	return NULL;
}

static int l_write(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	luaL_checktype(L, 2, LUA_TTABLE);
	check_files(L, 2);

	char *tmp = make_temp(path);
	if (!tmp) return push_error(L, path, strerror(errno));

	mtar_t tar;
	int err = mtar_open(&tar, tmp, "w");
	if (err) return finish(L, tmp, path, open_error(err));

	const char *msg = write_entries(L, &tar, 2);
	if (!msg) {
		err = mtar_finalize(&tar);
		if (err) msg = mtar_strerror(err);
	}
	mtar_close(&tar);
	return finish(L, tmp, path, msg);
}

static const char *add_dir(mtar_t *tar, const char *rel, const char *full) {
	struct stat st;
	if (stat(full, &st) != 0) return strerror(errno);

	mtar_header_t h;
	memset(&h, 0, sizeof(h));
	if (snprintf(h.name, sizeof(h.name), "%s/", rel) >= (int)sizeof(h.name)) return "name too long";
	h.type = MTAR_TDIR;
	h.mode = st.st_mode & 07777;
	h.mtime = (unsigned)st.st_mtime;

	int err = mtar_write_header(tar, &h);
	return err ? mtar_strerror(err) : NULL;
}

static const char *add_file(mtar_t *tar, const char *rel, const char *full) {
	if (strlen(rel) > MAX_NAME) return "name too long";

	FILE *f = fopen(full, "rb");
	if (!f) return strerror(errno);

	struct stat st;
	if (fstat(fileno(f), &st) != 0) {
		fclose(f);
		return strerror(errno);
	}

	mtar_header_t h;
	memset(&h, 0, sizeof(h));
	strcpy(h.name, rel);
	h.size = (unsigned)st.st_size;
	h.type = MTAR_TREG;
	h.mode = st.st_mode & 07777;
	h.mtime = (unsigned)st.st_mtime;

	int err = mtar_write_header(tar, &h);
	char buf[CHUNK];
	size_t total = 0;
	while (!err && total < h.size) {
		size_t want = h.size - total;
		if (want > sizeof(buf)) want = sizeof(buf);
		size_t n = fread(buf, 1, want, f);
		if (n == 0) break;
		err = mtar_write_data(tar, buf, (unsigned)n);
		total += n;
	}

	int read_failed = ferror(f);
	fclose(f);
	if (read_failed) return "read failed";
	if (err) return mtar_strerror(err);
	if (total != h.size) return "file changed while packing";
	return NULL;
}

static const char *pack_entries(lua_State *L, mtar_t *tar, const char *dir, int entries, char *errbuf, size_t errlen) {
	lua_Integer n = luaL_len(L, entries);
	for (lua_Integer i = 1; i <= n; i++) {
		int top = lua_gettop(L);
		lua_rawgeti(L, entries, i);
		lua_getfield(L, -1, "path");
		const char *rel = lua_tostring(L, -1);
		lua_getfield(L, -2, "type");
		const char *type = lua_tostring(L, -1);

		char *full = join_path(dir, rel);
		const char *msg = NULL;
		if (strcmp(type, "dir") == 0) msg = add_dir(tar, rel, full);
		else if (strcmp(type, "file") == 0) msg = add_file(tar, rel, full);
		free(full);

		if (msg) {
			snprintf(errbuf, errlen, "%s: %s", rel, msg);
			return errbuf;
		}
		lua_settop(L, top);
	}
	return NULL;
}

static int l_pack(lua_State *L) {
	const char *dir = luaL_checkstring(L, 1);
	const char *archive = luaL_checkstring(L, 2);

	lua_getglobal(L, "fs");
	lua_getfield(L, -1, "walk");
	lua_pushvalue(L, 1);
	lua_call(L, 1, 2);
	if (lua_isnil(L, -2)) {
		lua_pushnil(L);
		lua_pushvalue(L, -2);
		return 2;
	}
	int entries = lua_gettop(L) - 1;

	char *tmp = make_temp(archive);
	if (!tmp) return push_error(L, archive, strerror(errno));

	mtar_t tar;
	int err = mtar_open(&tar, tmp, "w");
	if (err) return finish(L, tmp, archive, open_error(err));

	char errbuf[512];
	const char *msg = pack_entries(L, &tar, dir, entries, errbuf, sizeof(errbuf));
	if (!msg) {
		err = mtar_finalize(&tar);
		if (err) msg = mtar_strerror(err);
	}
	mtar_close(&tar);
	return finish(L, tmp, archive, msg);
}

static const char *extract_file(mtar_t *tar, const mtar_header_t *h, const char *target) {
	char *parent = dir_of(target);
	int made = make_dirs(parent);
	free(parent);
	if (made != 0) return strerror(errno);

	FILE *f = fopen(target, "wb");
	if (!f) return strerror(errno);

	const char *msg = NULL;
	char buf[CHUNK];
	unsigned left = h->size;
	while (left > 0) {
		unsigned n = left < CHUNK ? left : CHUNK;
		int err = mtar_read_data(tar, buf, n);
		if (err) {
			msg = mtar_strerror(err);
			break;
		}
		if (fwrite(buf, 1, n, f) != n) {
			msg = "write failed";
			break;
		}
		left -= n;
	}

	if (fclose(f) != 0 && !msg) msg = strerror(errno);
	if (!msg) chmod(target, h->mode & 0777);
	return msg;
}

static const char *extract_all(mtar_t *tar, const char *dest, char *errbuf, size_t errlen) {
	if (make_dirs(dest) != 0) return strerror(errno);

	mtar_header_t h;
	int err;
	while ((err = mtar_read_header(tar, &h)) == MTAR_ESUCCESS) {
		if (!safe_name(h.name)) {
			snprintf(errbuf, errlen, "unsafe entry name '%s'", h.name);
			return errbuf;
		}

		char *target = join_path(dest, h.name);
		const char *msg = NULL;
		if (h.type == MTAR_TDIR) {
			if (make_dirs(target) != 0) msg = strerror(errno);
		} else if (h.type == MTAR_TREG || h.type == 0) {
			msg = extract_file(tar, &h, target);
		}
		free(target);

		if (msg) {
			snprintf(errbuf, errlen, "%s: %s", h.name, msg);
			return errbuf;
		}
		if ((err = mtar_next(tar)) != MTAR_ESUCCESS) break;
	}

	if (err != MTAR_ENULLRECORD) return mtar_strerror(err);
	return NULL;
}

static int l_extract(lua_State *L) {
	const char *archive = luaL_checkstring(L, 1);
	const char *dest = luaL_checkstring(L, 2);

	mtar_t tar;
	int err = mtar_open(&tar, archive, "r");
	if (err == MTAR_ENULLRECORD) {
		make_dirs(dest);
		lua_pushboolean(L, 1);
		return 1;
	}
	if (err) return push_error(L, archive, open_error(err));

	char errbuf[512];
	const char *msg = extract_all(&tar, dest, errbuf, sizeof(errbuf));
	mtar_close(&tar);
	if (msg) return push_error(L, archive, msg);

	lua_pushboolean(L, 1);
	return 1;
}

static const luaL_Reg tar_funcs[] = {
	{ "list", l_list },
	{ "read", l_read },
	{ "write", l_write },
	{ "pack", l_pack },
	{ "extract", l_extract },
	{ NULL, NULL },
};

void open_tar(lua_State *L) {
	luaL_newlib(L, tar_funcs);
	lua_setglobal(L, "tar");
}
