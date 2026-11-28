#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <netdb.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <libproc.h>
#endif

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

static int push_error(lua_State *L, const char *what) {
	int e = errno;
	lua_pushnil(L);
	lua_pushfstring(L, "%s: %s", what, strerror(e));
	return 2;
}

static int is_alive(pid_t pid) {
	return kill(pid, 0) == 0 || errno == EPERM;
}

static const struct {
	const char *name;
	int sig;
} SIGNALS[] = {
	{ "HUP", SIGHUP },
	{ "INT", SIGINT },
	{ "QUIT", SIGQUIT },
	{ "KILL", SIGKILL },
	{ "USR1", SIGUSR1 },
	{ "USR2", SIGUSR2 },
	{ "STOP", SIGSTOP },
	{ "CONT", SIGCONT },
	{ "TERM", SIGTERM },
	{ NULL, 0 },
};

static int signal_arg(lua_State *L, int idx) {
	if (lua_isinteger(L, idx)) return (int)lua_tointeger(L, idx);

	const char *name = luaL_checkstring(L, idx);
	size_t n = strlen(name);
	if (n >= 16) return -1;

	char buf[16];
	for (size_t i = 0; i <= n; i++) buf[i] = (char)toupper((unsigned char)name[i]);
	const char *s = strncmp(buf, "SIG", 3) == 0 ? buf + 3 : buf;

	for (int i = 0; SIGNALS[i].name; i++) {
		if (strcmp(s, SIGNALS[i].name) == 0) return SIGNALS[i].sig;
	}
	return -1;
}

static int l_pid(lua_State *L) {
	lua_pushinteger(L, (lua_Integer)getpid());
	return 1;
}

static int l_ppid(lua_State *L) {
	lua_pushinteger(L, (lua_Integer)getppid());
	return 1;
}

static int l_kill(lua_State *L) {
	pid_t pid = (pid_t)luaL_checkinteger(L, 1);
	int sig = lua_isnoneornil(L, 2) ? SIGTERM : signal_arg(L, 2);
	if (sig < 0) return luaL_error(L, "sys.kill: unknown signal '%s'", lua_tostring(L, 2));
	if (kill(pid, sig) != 0) return push_error(L, "sys.kill");
	lua_pushboolean(L, 1);
	return 1;
}

static int l_alive(lua_State *L) {
	lua_pushboolean(L, is_alive((pid_t)luaL_checkinteger(L, 1)));
	return 1;
}

static int l_access(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	const char *what = luaL_checkstring(L, 2);
	int mode;
	if (strcmp(what, "read") == 0) mode = R_OK;
	else if (strcmp(what, "write") == 0) mode = W_OK;
	else if (strcmp(what, "exec") == 0) mode = X_OK;
	else return luaL_error(L, "sys.access: mode must be read, write or exec");
	lua_pushboolean(L, access(path, mode) == 0);
	return 1;
}

static int l_chmod(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	mode_t mode = (mode_t)luaL_checkinteger(L, 2);
	if (chmod(path, mode) != 0) return push_error(L, path);
	lua_pushboolean(L, 1);
	return 1;
}

static int l_umask(lua_State *L) {
	mode_t old;
	if (lua_isnoneornil(L, 1)) {
		old = umask(0);
		umask(old);
	} else {
		old = umask((mode_t)luaL_checkinteger(L, 1));
	}
	lua_pushinteger(L, (lua_Integer)old);
	return 1;
}

static void push_passwd(lua_State *L, const struct passwd *pw) {
	lua_createtable(L, 0, 5);
	lua_pushstring(L, pw->pw_name);
	lua_setfield(L, -2, "name");
	lua_pushinteger(L, (lua_Integer)pw->pw_uid);
	lua_setfield(L, -2, "uid");
	lua_pushinteger(L, (lua_Integer)pw->pw_gid);
	lua_setfield(L, -2, "gid");
	lua_pushstring(L, pw->pw_dir);
	lua_setfield(L, -2, "home");
	lua_pushstring(L, pw->pw_shell);
	lua_setfield(L, -2, "shell");
}

static int l_user(lua_State *L) {
	uid_t uid = getuid();
	struct passwd *pw = getpwuid(uid);
	if (!pw) {
		lua_pushnil(L);
		lua_pushfstring(L, "sys.user: no account for uid %d", (int)uid);
		return 2;
	}
	push_passwd(L, pw);
	return 1;
}

static int l_getuser(lua_State *L) {
	struct passwd *pw;
	if (lua_isinteger(L, 1)) {
		pw = getpwuid((uid_t)lua_tointeger(L, 1));
	} else {
		pw = getpwnam(luaL_checkstring(L, 1));
	}
	if (!pw) {
		lua_pushnil(L);
		lua_pushfstring(L, "sys.getuser: no such user '%s'", lua_tostring(L, 1));
		return 2;
	}
	push_passwd(L, pw);
	return 1;
}

static int l_groups(lua_State *L) {
	int n = getgroups(0, NULL);
	if (n < 0) return push_error(L, "sys.groups");

	gid_t *list = n > 0 ? malloc(n * sizeof(gid_t)) : NULL;
	if (n > 0 && !list) return luaL_error(L, "Out of memory!");
	if (n > 0) n = getgroups(n, list);

	lua_newtable(L);
	for (int i = 0; i < n; i++) {
		struct group *gr = getgrgid(list[i]);
		if (gr) lua_pushstring(L, gr->gr_name);
		else lua_pushfstring(L, "%d", (int)list[i]);
		lua_rawseti(L, -2, i + 1);
	}
	free(list);
	return 1;
}

static int l_uid(lua_State *L) {
	lua_pushinteger(L, (lua_Integer)getuid());
	return 1;
}

static int l_gid(lua_State *L) {
	lua_pushinteger(L, (lua_Integer)getgid());
	return 1;
}

static int l_is_root(lua_State *L) {
	lua_pushboolean(L, geteuid() == 0);
	return 1;
}

static int l_hostname(lua_State *L) {
	char buf[256];
	if (gethostname(buf, sizeof(buf)) != 0) return push_error(L, "sys.hostname");
	buf[sizeof(buf) - 1] = '\0';
	lua_pushstring(L, buf);
	return 1;
}

static int l_uname(lua_State *L) {
	struct utsname u;
	if (uname(&u) != 0) return push_error(L, "sys.uname");
	lua_createtable(L, 0, 3);
	lua_pushstring(L, u.sysname);
	lua_setfield(L, -2, "sysname");
	lua_pushstring(L, u.release);
	lua_setfield(L, -2, "release");
	lua_pushstring(L, u.machine);
	lua_setfield(L, -2, "machine");
	return 1;
}

static int l_port_open(lua_State *L) {
	const char *host = luaL_checkstring(L, 1);
	lua_Integer port = luaL_checkinteger(L, 2);
	lua_Number timeout = luaL_optnumber(L, 3, 1.0);
	int ms = (int)(timeout * 1000);
	if (ms < 0) ms = 0;

	char portstr[16];
	snprintf(portstr, sizeof(portstr), "%d", (int)port);

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;

	struct addrinfo *res;
	if (getaddrinfo(host, portstr, &hints, &res) != 0) {
		lua_pushboolean(L, 0);
		return 1;
	}

	int ok = 0;
	for (struct addrinfo *ai = res; ai && !ok; ai = ai->ai_next) {
		int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
		if (fd < 0) continue;

		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
		if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
			ok = 1;
		} else if (errno == EINPROGRESS) {
			struct pollfd p = { fd, POLLOUT, 0 };
			if (poll(&p, 1, ms) > 0) {
				int err = 0;
				socklen_t len = sizeof(err);
				getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
				ok = err == 0;
			}
		}
		close(fd);
	}
	freeaddrinfo(res);

	lua_pushboolean(L, ok);
	return 1;
}

static int l_process_running(lua_State *L) {
	const char *name = luaL_checkstring(L, 1);
	char target[16];
	strncpy(target, name, sizeof(target) - 1);
	target[sizeof(target) - 1] = '\0';

#ifdef __APPLE__
	int found = 0;
	int count = proc_listallpids(NULL, 0);
	if (count <= 0) return push_error(L, "sys.process_running");
	pid_t *pids = malloc((size_t)count * sizeof(pid_t));
	if (!pids) return luaL_error(L, "Out of memory!");
	count = proc_listallpids(pids, count * (int)sizeof(pid_t));
	for (int i = 0; i < count && !found; i++) {
		char comm[17] = { 0 };
		if (pids[i] <= 0 || proc_name(pids[i], comm, sizeof(comm)) <= 0) continue;
		found = strncmp(comm, target, 15) == 0;
	}
	free(pids);
	lua_pushboolean(L, found);
	return 1;
#else
	DIR *d = opendir("/proc");
	if (!d) return push_error(L, "sys.process_running");

	int found = 0;
	struct dirent *e;
	while (!found && (e = readdir(d))) {
		if (!isdigit((unsigned char)e->d_name[0])) continue;

		char path[64];
		snprintf(path, sizeof(path), "/proc/%s/comm", e->d_name);
		FILE *f = fopen(path, "r");
		if (!f) continue;

		char comm[64] = { 0 };
		if (fgets(comm, sizeof(comm), f)) {
			comm[strcspn(comm, "\n")] = '\0';
			found = strcmp(comm, target) == 0;
		}
		fclose(f);
	}
	closedir(d);

	lua_pushboolean(L, found);
	return 1;
#endif
}

static int l_pidfile_alive(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	FILE *f = fopen(path, "r");
	if (!f) return push_error(L, path);

	long pid = 0;
	int ok = fscanf(f, "%ld", &pid) == 1;
	fclose(f);
	if (!ok) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: no pid in file", path);
		return 2;
	}

	lua_pushboolean(L, pid > 0 && is_alive((pid_t)pid));
	return 1;
}

static int l_isatty(lua_State *L) {
	int fd = (int)luaL_optinteger(L, 1, 1);
	lua_pushboolean(L, isatty(fd));
	return 1;
}

static int l_check_interrupt(lua_State *L) {
	interrupt_check(L);
	return 0;
}

static int l_sleep(lua_State *L) {
	double secs = luaL_checknumber(L, 1);
	if (secs < 0) return luaL_error(L, "sys.sleep: seconds must not be negative");
	struct timespec ts;
	ts.tv_sec = (time_t)secs;
	ts.tv_nsec = (long)((secs - (double)ts.tv_sec) * 1e9);
	while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
		interrupt_check(L);
	}
	return 0;
}

static int l_load_env(lua_State *L) {
	const char *path = luaL_checkstring(L, 1);
	if (!load_env_file(L, path)) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: cannot read env file", path);
		return 2;
	}
	return 1;
}

static int l_echo(lua_State *L) {
	int fd = STDIN_FILENO;
	struct termios t;
	if (tcgetattr(fd, &t) != 0) return push_error(L, "sys.echo");
	if (lua_toboolean(L, 1)) {
		t.c_lflag |= ECHO;
	} else {
		t.c_lflag &= ~(tcflag_t)ECHO;
	}
	if (tcsetattr(fd, TCSANOW, &t) != 0) return push_error(L, "sys.echo");
	lua_pushboolean(L, 1);
	return 1;
}

static const luaL_Reg sys_funcs[] = {
	{ "pid", l_pid },
	{ "ppid", l_ppid },
	{ "kill", l_kill },
	{ "alive", l_alive },
	{ "access", l_access },
	{ "chmod", l_chmod },
	{ "umask", l_umask },
	{ "user", l_user },
	{ "getuser", l_getuser },
	{ "groups", l_groups },
	{ "uid", l_uid },
	{ "gid", l_gid },
	{ "is_root", l_is_root },
	{ "hostname", l_hostname },
	{ "uname", l_uname },
	{ "port_open", l_port_open },
	{ "process_running", l_process_running },
	{ "pidfile_alive", l_pidfile_alive },
	{ "isatty", l_isatty },
	{ "echo", l_echo },
	{ "check_interrupt", l_check_interrupt },
	{ "sleep", l_sleep },
	{ "load_env", l_load_env },
	{ NULL, NULL },
};

#define AT_EXIT_KEY "phobos.at_exit"

static int l_at_exit(lua_State *L) {
	luaL_checktype(L, 1, LUA_TFUNCTION);
	lua_getfield(L, LUA_REGISTRYINDEX, AT_EXIT_KEY);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		lua_newtable(L);
		lua_pushvalue(L, -1);
		lua_setfield(L, LUA_REGISTRYINDEX, AT_EXIT_KEY);
	}
	lua_pushvalue(L, 1);
	lua_rawseti(L, -2, luaL_len(L, -2) + 1);
	return 0;
}

void run_at_exit(lua_State *L) {
	lua_getfield(L, LUA_REGISTRYINDEX, AT_EXIT_KEY);
	if (lua_istable(L, -1)) {
		for (lua_Integer i = luaL_len(L, -1); i >= 1; i--) {
			lua_rawgeti(L, -1, i);
			if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
				fprintf(stderr, "Error in sys.at_exit: %s\n", lua_tostring(L, -1));
				lua_pop(L, 1);
			}
		}
	}
	lua_pop(L, 1);
	lua_pushnil(L);
	lua_setfield(L, LUA_REGISTRYINDEX, AT_EXIT_KEY);
}

void open_sys(lua_State *L) {
	luaL_newlib(L, sys_funcs);
	lua_pushcfunction(L, l_at_exit);
	lua_setfield(L, -2, "at_exit");
	lua_setglobal(L, "sys");
}
