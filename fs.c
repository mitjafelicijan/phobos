#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "common.h"

static int push_error(lua_State *L, const char *path) {
	int e = errno;
	lua_pushnil(L);
	lua_pushfstring(L, "%s: %s", path, strerror(e));
	return 2;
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

static int write_all(int fd, const char *data, size_t len) {
	while (len > 0) {
		ssize_t w = write(fd, data, len);
		if (w < 0) {
			if (errno == EINTR) continue;
			return -1;
		}
		data += w;
		len -= w;
	}
	return 0;
}

static int l_read(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	FILE *f = fopen(path, "rb");
	if (!f) return luaL_error(L, "fs.read %s: %s", path, strerror(errno));

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	size_t n;
	do {
		char *p = luaL_prepbuffsize(&b, 4096);
		n = fread(p, 1, 4096, f);
		luaL_addsize(&b, n);
	} while (n == 4096);

	int failed = ferror(f);
	fclose(f);
	if (failed) return luaL_error(L, "fs.read %s: read failed", path);
	luaL_pushresult(&b);
	return 1;
}

static int write_file(const char *path, const char *data, size_t len) {
	char *dir = dir_of(path);
	char *tmpl = join_path(dir, ".phobos-XXXXXX");
	free(dir);

	int fd = mkstemp(tmpl);
	if (fd < 0) {
		free(tmpl);
		return -1;
	}

	int ok = write_all(fd, data, len) == 0 && fchmod(fd, 0644) == 0 && fsync(fd) == 0;
	int e = ok ? 0 : errno;
	if (close(fd) != 0 && ok) {
		ok = 0;
		e = errno;
	}
	if (ok && rename(tmpl, path) != 0) {
		ok = 0;
		e = errno;
	}
	if (!ok) {
		unlink(tmpl);
		free(tmpl);
		errno = e;
		return -1;
	}

	free(tmpl);
	return 0;
}

static int l_write(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	size_t len;
	const char *data = luaL_checklstring(L, 2, &len);
	if (write_file(path, data, len) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_append(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	size_t len;
	const char *data = luaL_checklstring(L, 2, &len);

	int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return push_error(L, path);

	int ok = write_all(fd, data, len) == 0;
	int e = ok ? 0 : errno;
	if (close(fd) != 0 && ok) {
		ok = 0;
		e = errno;
	}
	if (!ok) {
		errno = e;
		return push_error(L, path);
	}
	lua_pushboolean(L, 1);
	return 1;
}

static int l_exists(lua_State *L) {
	struct stat st;
	lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0);
	return 1;
}

static int l_is_dir(lua_State *L) {
	struct stat st;
	lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0 && S_ISDIR(st.st_mode));
	return 1;
}

static int l_is_file(lua_State *L) {
	struct stat st;
	lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0 && S_ISREG(st.st_mode));
	return 1;
}

static int l_stat(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	struct stat st, lst;
	if (stat(path, &st) != 0) return push_error(L, path);
	if (lstat(path, &lst) != 0) return push_error(L, path);

	lua_createtable(L, 0, 6);
	lua_pushinteger(L, (lua_Integer)st.st_size);
	lua_setfield(L, -2, "size");
	lua_pushinteger(L, (lua_Integer)st.st_mtime);
	lua_setfield(L, -2, "mtime");
	lua_pushinteger(L, st.st_mode & 07777);
	lua_setfield(L, -2, "mode");
	lua_pushboolean(L, S_ISDIR(st.st_mode));
	lua_setfield(L, -2, "is_dir");
	lua_pushboolean(L, S_ISREG(st.st_mode));
	lua_setfield(L, -2, "is_file");
	lua_pushboolean(L, S_ISLNK(lst.st_mode));
	lua_setfield(L, -2, "is_link");
	return 1;
}

static int l_mkdir(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	if (path[0] == '\0') {
		errno = ENOENT;
		return push_error(L, path);
	}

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

	if (status != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_list(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	DIR *d = opendir(path);
	if (!d) return push_error(L, path);

	lua_newtable(L);
	lua_Integer n = 0;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
		lua_pushstring(L, e->d_name);
		lua_rawseti(L, -2, ++n);
	}
	closedir(d);
	return 1;
}

static const char *entry_type(mode_t mode) {
	if (S_ISLNK(mode)) return "link";
	if (S_ISDIR(mode)) return "dir";
	if (S_ISREG(mode)) return "file";
	return "other";
}

static int walk_dir(lua_State *L, int result, const char *base, const char *rel) {
	char *full = rel[0] ? join_path(base, rel) : strdup(base);
	DIR *d = opendir(full);
	if (!d) {
		int e = errno;
		free(full);
		errno = e;
		return -1;
	}

	int rc = 0;
	struct dirent *ent;
	while ((ent = readdir(d))) {
		if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;

		char *child_rel = rel[0] ? join_path(rel, ent->d_name) : strdup(ent->d_name);
		char *child_full = join_path(full, ent->d_name);
		struct stat st;
		if (lstat(child_full, &st) != 0) {
			rc = -1;
			free(child_rel);
			free(child_full);
			break;
		}

		lua_createtable(L, 0, 2);
		lua_pushstring(L, child_rel);
		lua_setfield(L, -2, "path");
		lua_pushstring(L, entry_type(st.st_mode));
		lua_setfield(L, -2, "type");
		lua_rawseti(L, result, (lua_Integer)lua_rawlen(L, result) + 1);

		if (S_ISDIR(st.st_mode) && walk_dir(L, result, base, child_rel) != 0) rc = -1;

		free(child_rel);
		free(child_full);
		if (rc != 0) break;
	}

	int e = errno;
	closedir(d);
	free(full);
	errno = e;
	return rc;
}

static int l_walk(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	lua_newtable(L);
	int result = lua_gettop(L);
	if (walk_dir(L, result, path, "") != 0) return push_error(L, path);
	return 1;
}

static int l_remove(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	struct stat st;
	int rc = lstat(path, &st) == 0 && S_ISDIR(st.st_mode) ? rmdir(path) : unlink(path);
	if (rc != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int remove_tree(const char *path) {
	struct stat st;
	if (lstat(path, &st) != 0) return -1;
	if (!S_ISDIR(st.st_mode)) return unlink(path);

	DIR *d = opendir(path);
	if (!d) return -1;

	int rc = 0;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
		char *child = join_path(path, e->d_name);
		rc = remove_tree(child);
		free(child);
		if (rc != 0) break;
	}

	int saved = errno;
	closedir(d);
	if (rc != 0) {
		errno = saved;
		return -1;
	}
	return rmdir(path);
}

static int l_remove_all(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	if (remove_tree(path) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_move(lua_State *L) {
	const char *from = luaL_checkstring(L, 1);
	const char *to = luaL_checkstring(L, 2);
	if (rename(from, to) != 0) return push_error(L, from);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_copy(lua_State *L) {
	const char *from = luaL_checkstring(L, 1);
	const char *to = luaL_checkstring(L, 2);

	int in = open(from, O_RDONLY | O_CLOEXEC);
	if (in < 0) return push_error(L, from);

	struct stat st;
	if (fstat(in, &st) != 0) {
		int e = errno;
		close(in);
		errno = e;
		return push_error(L, from);
	}

	int out = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (out < 0) {
		int e = errno;
		close(in);
		errno = e;
		return push_error(L, to);
	}

	char buf[8192];
	int ok = 1;
	int e = 0;
	ssize_t r;
	while ((r = read(in, buf, sizeof(buf))) != 0) {
		if (r < 0) {
			if (errno == EINTR) continue;
			ok = 0;
			e = errno;
			break;
		}
		if (write_all(out, buf, (size_t)r) != 0) {
			ok = 0;
			e = errno;
			break;
		}
	}
	if (ok && fchmod(out, st.st_mode & 07777) != 0) {
		ok = 0;
		e = errno;
	}
	if (close(out) != 0 && ok) {
		ok = 0;
		e = errno;
	}
	close(in);

	if (!ok) {
		errno = e;
		return push_error(L, to);
	}
	lua_pushboolean(L, 1);
	return 1;
}

static char *make_temp(int as_dir) {
	const char *base = getenv("TMPDIR");
	if (!base || !*base) base = "/tmp";
	char *tmpl = join_path(base, "phobos-XXXXXX");

	if (as_dir) {
		if (!mkdtemp(tmpl)) {
			free(tmpl);
			return NULL;
		}
	} else {
		int fd = mkstemp(tmpl);
		if (fd < 0) {
			free(tmpl);
			return NULL;
		}
		close(fd);
	}
	return tmpl;
}

static int l_tmpfile(lua_State *L) {
	char *p = make_temp(0);
	if (!p) return push_error(L, "tmpfile");
	lua_pushstring(L, p);
	free(p);
	return 1;
}

static int l_tmpdir(lua_State *L) {
	char *p = make_temp(1);
	if (!p) return push_error(L, "tmpdir");
	lua_pushstring(L, p);
	free(p);
	return 1;
}

static int lines_next(lua_State *L) {
	FILE **fp = lua_touserdata(L, lua_upvalueindex(1));
	if (!*fp) return 0;
	char *buf = NULL;
	size_t cap = 0;
	ssize_t n = getline(&buf, &cap, *fp);
	if (n < 0) {
		free(buf);
		fclose(*fp);
		*fp = NULL;
		return 0;
	}
	if (n > 0 && buf[n - 1] == '\n') n--;
	if (n > 0 && buf[n - 1] == '\r') n--;
	lua_pushlstring(L, buf, n);
	free(buf);
	return 1;
}

static int lines_gc(lua_State *L) {
	FILE **fp = luaL_checkudata(L, 1, "phobos.lines");
	if (*fp) fclose(*fp);
	*fp = NULL;
	return 0;
}

static int l_lines(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	FILE *f = fopen(path, "r");
	if (!f) return luaL_error(L, "fs.lines %s: %s", path, strerror(errno));
	FILE **fp = lua_newuserdatauv(L, sizeof(FILE *), 0);
	*fp = f;
	if (luaL_newmetatable(L, "phobos.lines")) {
		lua_pushcfunction(L, lines_gc);
		lua_setfield(L, -2, "__gc");
	}
	lua_setmetatable(L, -2);
	lua_pushcclosure(L, lines_next, 1);
	return 1;
}

static int l_with_tmpdir(lua_State *L) {
	luaL_checktype(L, 1, LUA_TFUNCTION);
	char *dir = make_temp(1);
	if (!dir) return push_error(L, "tmpdir");

	lua_pushvalue(L, 1);
	lua_pushstring(L, dir);
	int status = lua_pcall(L, 1, 0, 0);

	remove_tree(dir);
	free(dir);
	if (status != LUA_OK) return lua_error(L);
	return 0;
}

static int l_join(lua_State *L) {
	char *p = join_path(luaL_checkstring(L, 1), luaL_checkstring(L, 2));
	lua_pushstring(L, p);
	free(p);
	return 1;
}

static int l_dirname(lua_State *L) {
	char *d = dir_of(luaL_checkstring(L, 1));
	lua_pushstring(L, d);
	free(d);
	return 1;
}

static int l_chmod(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	mode_t mode;
	if (lua_type(L, 2) == LUA_TSTRING) {
		const char *s = lua_tostring(L, 2);
		char *end;
		long v = strtol(s, &end, 8);
		if (end == s || *end != '\0' || v < 0 || v > 07777) return luaL_error(L, "fs.chmod: bad mode '%s'", s);
		mode = (mode_t)v;
	} else {
		mode = (mode_t)(luaL_checkinteger(L, 2) & 07777);
	}
	if (chmod(path, mode) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_touch(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	if (utimensat(AT_FDCWD, path, NULL, 0) == 0) {
		lua_pushboolean(L, 1);
		return 1;
	}
	if (errno != ENOENT) return push_error(L, path);

	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (fd < 0) return push_error(L, path);
	if (close(fd) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_symlink(lua_State *L) {
	const char *target = luaL_checkstring(L, 1);
	const char *path = luaL_checkstring(L, 2);
	if (symlink(target, path) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_readlink(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	char buf[4096];
	ssize_t n = readlink(path, buf, sizeof(buf));
	if (n < 0) return push_error(L, path);
	if ((size_t)n == sizeof(buf)) {
		errno = ENAMETOOLONG;
		return push_error(L, path);
	}
	lua_pushlstring(L, buf, (size_t)n);
	return 1;
}

static int l_basename(lua_State *L) {
	const char *p = luaL_checkstring(L, 1);
	size_t len = strlen(p);
	while (len > 1 && p[len - 1] == '/') len--;
	size_t start = 0;
	for (size_t i = 0; i < len; i++) {
		if (p[i] == '/') start = i + 1;
	}
	lua_pushlstring(L, p + start, len - start);
	return 1;
}

static int string_call(lua_State *L, const char *fn, int nargs, int nres) {
	lua_getglobal(L, "string");
	lua_getfield(L, -1, fn);
	lua_remove(L, -2);
	lua_insert(L, -nargs - 1);
	return lua_pcall(L, nargs, nres, 0);
}

static int line_matches(lua_State *L, const char *line, size_t len, const char *pattern, size_t plen, int plain, int *hit) {
	lua_pushlstring(L, line, len);
	lua_pushlstring(L, pattern, plen);
	lua_pushinteger(L, 1);
	lua_pushboolean(L, plain);
	if (string_call(L, "find", 4, 1) != LUA_OK) return -1;
	*hit = !lua_isnil(L, -1);
	lua_pop(L, 1);
	return 0;
}

static int grep_file(lua_State *L, const char *path, const char *pattern, size_t plen, int plain, int out, lua_Integer *n) {
	FILE *f = fopen(path, "rb");
	if (!f) return 1;

	char head[8000];
	size_t got = fread(head, 1, sizeof(head), f);
	if (memchr(head, '\0', got)) {
		fclose(f);
		return 0;
	}
	fseek(f, 0, SEEK_SET);

	char *buf = NULL;
	size_t cap = 0;
	ssize_t len;
	lua_Integer lineno = 0;
	int rc = 0;
	while ((len = getline(&buf, &cap, f)) >= 0) {
		lineno++;
		size_t text_len = (size_t)len;
		if (text_len > 0 && buf[text_len - 1] == '\n') text_len--;
		if (text_len > 0 && buf[text_len - 1] == '\r') text_len--;

		int hit = 0;
		if (line_matches(L, buf, text_len, pattern, plen, plain, &hit) != 0) {
			rc = -1;
			break;
		}
		if (hit) {
			lua_createtable(L, 0, 3);
			lua_pushstring(L, path);
			lua_setfield(L, -2, "path");
			lua_pushinteger(L, lineno);
			lua_setfield(L, -2, "line");
			lua_pushlstring(L, buf, text_len);
			lua_setfield(L, -2, "text");
			lua_rawseti(L, out, ++*n);
		}
	}
	free(buf);
	fclose(f);
	return rc;
}

static int l_grep(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	size_t plen;
	const char *pattern = luaL_checklstring(L, 2, &plen);
	int plain = 0;
	if (!lua_isnoneornil(L, 3)) {
		luaL_checktype(L, 3, LUA_TTABLE);
		lua_getfield(L, 3, "plain");
		plain = lua_toboolean(L, -1);
		lua_pop(L, 1);
	}

	struct stat st;
	if (stat(path, &st) != 0) return push_error(L, path);

	lua_newtable(L);
	int out = lua_gettop(L);
	lua_Integer n = 0;

	if (!S_ISDIR(st.st_mode)) {
		int rc = grep_file(L, path, pattern, plen, plain, out, &n);
		if (rc == 1) return push_error(L, path);
		if (rc < 0) return lua_error(L);
		return 1;
	}

	lua_newtable(L);
	int entries = lua_gettop(L);
	if (walk_dir(L, entries, path, "") != 0) return push_error(L, path);

	lua_newtable(L);
	int files = lua_gettop(L);
	lua_Integer nf = 0;
	lua_Integer total = (lua_Integer)lua_rawlen(L, entries);
	for (lua_Integer i = 1; i <= total; i++) {
		lua_rawgeti(L, entries, i);
		lua_getfield(L, -1, "type");
		int is_file = strcmp(lua_tostring(L, -1), "file") == 0;
		lua_pop(L, 1);
		if (is_file) {
			lua_getfield(L, -1, "path");
			lua_rawseti(L, files, ++nf);
		}
		lua_pop(L, 1);
	}

	lua_getglobal(L, "table");
	lua_getfield(L, -1, "sort");
	lua_remove(L, -2);
	lua_pushvalue(L, files);
	if (lua_pcall(L, 1, 0, 0) != LUA_OK) return lua_error(L);

	for (lua_Integer i = 1; i <= nf; i++) {
		lua_rawgeti(L, files, i);
		char *full = join_path(path, lua_tostring(L, -1));
		lua_pop(L, 1);
		int rc = grep_file(L, full, pattern, plen, plain, out, &n);
		free(full);
		if (rc < 0) return lua_error(L);
	}

	lua_settop(L, out);
	return 1;
}

static int l_replace(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	size_t olen;
	const char *old = luaL_checklstring(L, 2, &olen);
	size_t rlen_in;
	const char *repl = luaL_checklstring(L, 3, &rlen_in);
	if (olen == 0) return luaL_error(L, "fs.replace: old must be a non-empty string");
	int as_pattern = 0;
	if (!lua_isnoneornil(L, 4)) {
		luaL_checktype(L, 4, LUA_TTABLE);
		lua_getfield(L, 4, "pattern");
		as_pattern = lua_toboolean(L, -1);
		lua_pop(L, 1);
	}

	struct stat st;
	if (stat(path, &st) != 0) return push_error(L, path);
	FILE *f = fopen(path, "rb");
	if (!f) return push_error(L, path);

	luaL_Buffer b;
	luaL_buffinit(L, &b);
	size_t got;
	do {
		char *p = luaL_prepbuffsize(&b, 4096);
		got = fread(p, 1, 4096, f);
		luaL_addsize(&b, got);
	} while (got == 4096);
	int failed = ferror(f);
	fclose(f);
	if (failed) {
		errno = EIO;
		return push_error(L, path);
	}
	luaL_pushresult(&b);

	luaL_buffinit(L, &b);
	if (as_pattern) {
		luaL_addlstring(&b, old, olen);
	} else {
		for (size_t i = 0; i < olen; i++) {
			unsigned char c = (unsigned char)old[i];
			if (!isalnum(c)) luaL_addchar(&b, '%');
			luaL_addchar(&b, (char)c);
		}
	}
	luaL_pushresult(&b);

	luaL_buffinit(L, &b);
	if (as_pattern) {
		luaL_addlstring(&b, repl, rlen_in);
	} else {
		for (size_t i = 0; i < rlen_in; i++) {
			if (repl[i] == '%') luaL_addchar(&b, '%');
			luaL_addchar(&b, repl[i]);
		}
	}
	luaL_pushresult(&b);

	if (string_call(L, "gsub", 3, 2) != LUA_OK) return lua_error(L);
	lua_Integer count = lua_tointeger(L, -1);
	if (count == 0) {
		lua_pushinteger(L, 0);
		return 1;
	}

	size_t rlen;
	const char *result = lua_tolstring(L, -2, &rlen);
	if (write_file(path, result, rlen) != 0) return push_error(L, path);
	if (chmod(path, st.st_mode & 07777) != 0) return push_error(L, path);

	lua_pushinteger(L, count);
	return 1;
}

static const luaL_Reg fs_funcs[] = {
	{ "read", l_read },
	{ "write", l_write },
	{ "append", l_append },
	{ "exists", l_exists },
	{ "is_dir", l_is_dir },
	{ "is_file", l_is_file },
	{ "stat", l_stat },
	{ "chmod", l_chmod },
	{ "touch", l_touch },
	{ "symlink", l_symlink },
	{ "readlink", l_readlink },
	{ "mkdir", l_mkdir },
	{ "list", l_list },
	{ "walk", l_walk },
	{ "remove", l_remove },
	{ "remove_all", l_remove_all },
	{ "move", l_move },
	{ "copy", l_copy },
	{ "tmpfile", l_tmpfile },
	{ "tmpdir", l_tmpdir },
	{ "with_tmpdir", l_with_tmpdir },
	{ "lines", l_lines },
	{ "grep", l_grep },
	{ "replace", l_replace },
	{ "join", l_join },
	{ "dirname", l_dirname },
	{ "basename", l_basename },
	{ NULL, NULL },
};

void open_fs(lua_State *L) {
	luaL_newlib(L, fs_funcs);
	lua_setglobal(L, "fs");
}
