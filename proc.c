#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "common.h"

extern char **environ;

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} Buffer;

typedef struct {
	int err[2];
	int status[2];
	pid_t pid;
	int spawn_errno;
	int code;
	int wstatus;
	int reaped;
} Stage;

typedef struct {
	char ***argvs;
	int count;
	Stage *stages;
	int (*link)[2];
	int in_pipe[2];
	int out_pipe[2];
	int devnull;
	int in_w;
	size_t in_off;
	int out_r;
	const char *cwd;
	char **envp;
	const char *input;
	size_t input_len;
	int has_input;
	double timeout;
	double deadline;
	int timed_out;
	int attempts_left;
	int index;
	int name_ref;
	int on_line;
	size_t out_scan;
	size_t err_scan;
	Buffer out_buf;
	Buffer err_buf;
} Job;

typedef enum { WATCH_ERR, WATCH_OUT, WATCH_IN } WatchKind;

typedef struct {
	Job *job;
	WatchKind kind;
	int stage;
} Watch;

static void buffer_append(Buffer *b, const char *data, size_t n) {
	if (b->len + n > b->cap) {
		size_t cap = b->cap ? b->cap : 1024;
		while (cap < b->len + n) cap *= 2;
		char *p = realloc(b->data, cap);
		if (!p) {
			fprintf(stderr, "Out of memory!\n");
			exit(1);
		}
		b->data = p;
		b->cap = cap;
	}
	memcpy(b->data + b->len, data, n);
	b->len += n;
}

static void drain(int *fd, Buffer *b) {
	char chunk[4096];
	ssize_t r = read(*fd, chunk, sizeof(chunk));
	if (r > 0) {
		buffer_append(b, chunk, r);
	} else if (r == 0 || errno != EINTR) {
		close(*fd);
		*fd = -1;
	}
}

static double now_seconds(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void make_pipe(int fds[2]) {
	if (pipe(fds) != 0) {
		fprintf(stderr, "Error: pipe failed: %s\n", strerror(errno));
		exit(1);
	}
	fcntl(fds[0], F_SETFD, FD_CLOEXEC);
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
}

static const char *checked_string(lua_State *L, int idx, const char *what) {
	size_t len;
	const char *s = lua_tolstring(L, idx, &len);
	if (!s) luaL_error(L, "%s must be a string", what);
	if (strlen(s) != len) luaL_error(L, "%s must not contain NUL bytes", what);
	return s;
}

static char **parse_argv(lua_State *L, int idx) {
	luaL_checktype(L, idx, LUA_TTABLE);
	lua_Integer n = luaL_len(L, idx);
	if (n < 1) luaL_error(L, "command needs at least a program name");

	char **argv = lua_newuserdatauv(L, (n + 1) * sizeof(char *), 0);
	for (lua_Integer i = 1; i <= n; i++) {
		lua_rawgeti(L, idx, i);
		argv[i - 1] = (char *)checked_string(L, -1, "argv entry");
		lua_pop(L, 1);
	}
	argv[n] = NULL;
	return argv;
}

static char **build_env(lua_State *L, int idx) {
	luaL_checktype(L, idx, LUA_TTABLE);

	int count = 0;
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		count++;
		lua_pop(L, 1);
	}

	char **envp = lua_newuserdatauv(L, (count + 1) * sizeof(char *), 0);
	lua_newtable(L);
	int strs = lua_gettop(L);

	int i = 0;
	lua_pushnil(L);
	while (lua_next(L, idx)) {
		if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "env keys must be strings");
		const char *key = checked_string(L, -2, "env key");
		const char *val = checked_string(L, -1, "env value");
		if (strchr(key, '=')) luaL_error(L, "env key must not contain '='");

		envp[i] = (char *)lua_pushfstring(L, "%s=%s", key, val);
		lua_rawseti(L, strs, i + 1);
		i++;
		lua_pop(L, 1);
	}
	envp[i] = NULL;
	return envp;
}

static void parse_opts(lua_State *L, int idx, Job *job) {
	if (lua_isnoneornil(L, idx)) return;
	luaL_checktype(L, idx, LUA_TTABLE);

	lua_getfield(L, idx, "timeout");
	if (!lua_isnil(L, -1)) {
		job->timeout = luaL_checknumber(L, -1);
		if (job->timeout <= 0) luaL_error(L, "timeout must be greater than 0");
	}

	lua_getfield(L, idx, "cwd");
	if (!lua_isnil(L, -1)) job->cwd = checked_string(L, -1, "cwd");

	lua_getfield(L, idx, "stdin");
	if (!lua_isnil(L, -1)) {
		if (!lua_isstring(L, -1)) luaL_error(L, "stdin must be a string");
		job->input = lua_tolstring(L, -1, &job->input_len);
		job->has_input = 1;
	}

	lua_getfield(L, idx, "env");
	if (!lua_isnil(L, -1)) job->envp = build_env(L, lua_gettop(L));

	lua_getfield(L, idx, "on_line");
	if (!lua_isnil(L, -1)) {
		luaL_checktype(L, -1, LUA_TFUNCTION);
		job->on_line = lua_gettop(L);
	}
}

static void stop_children(Stage *st, int n) {
	for (int i = 0; i < n; i++) {
		if (st[i].pid > 0) kill(st[i].pid, SIGTERM);
	}
	double deadline = now_seconds() + 2.0;
	int alive = 1;
	while (alive && now_seconds() < deadline) {
		alive = 0;
		for (int i = 0; i < n; i++) {
			if (st[i].pid <= 0 || st[i].reaped) continue;
			if (waitpid(st[i].pid, &st[i].wstatus, WNOHANG) == 0) {
				alive = 1;
			} else {
				st[i].reaped = 1;
			}
		}
		if (alive) {
			struct timespec ts = { 0, 50000000 };
			nanosleep(&ts, NULL);
		}
	}
	for (int i = 0; i < n; i++) {
		if (st[i].pid > 0 && !st[i].reaped) kill(st[i].pid, SIGKILL);
	}
}

static void child_run(char **argv, int in, int out, int err, int status, const char *cwd, char **envp) {
	signal(SIGPIPE, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGTERM, SIG_DFL);
	dup2(in, 0);
	dup2(out, 1);
	dup2(err, 2);
	for (int fd = 0; fd < 3; fd++) fcntl(fd, F_SETFD, 0);

	int e = 0;
	if (cwd && chdir(cwd) != 0) e = errno;
	if (!e) {
		if (envp) environ = envp;
		execvp(argv[0], argv);
		e = errno;
	}
	write(status, &e, sizeof(e));
	_exit(127);
}

static void start_job(Job *j) {
	int n = j->count;
	Stage *st = calloc(n, sizeof(Stage));
	int (*link)[2] = calloc(n, sizeof(int[2]));
	j->stages = st;
	j->link = link;
	j->in_pipe[0] = j->in_pipe[1] = -1;
	j->out_pipe[0] = j->out_pipe[1] = -1;
	j->devnull = -1;
	j->in_w = -1;
	j->out_r = -1;
	j->in_off = 0;
	j->out_scan = 0;
	j->err_scan = 0;
	j->timed_out = 0;

	for (int i = 0; i < n; i++) {
		make_pipe(st[i].err);
		make_pipe(st[i].status);
		if (i < n - 1) make_pipe(link[i]);
	}
	if (j->has_input) make_pipe(j->in_pipe);
	make_pipe(j->out_pipe);
	if (!j->has_input) j->devnull = open("/dev/null", O_RDONLY | O_CLOEXEC);

	for (int i = 0; i < n; i++) {
		int in = i > 0 ? link[i - 1][0] : (j->has_input ? j->in_pipe[0] : j->devnull);
		int dst = i < n - 1 ? link[i][1] : j->out_pipe[1];
		pid_t pid = fork();
		if (pid == 0) child_run(j->argvs[i], in, dst, st[i].err[1], st[i].status[1], j->cwd, j->envp);
		if (pid < 0) st[i].spawn_errno = errno;
		st[i].pid = pid;
	}

	if (j->has_input) close(j->in_pipe[0]);
	if (j->devnull >= 0) close(j->devnull);
	close(j->out_pipe[1]);
	for (int i = 0; i < n; i++) {
		close(st[i].err[1]);
		close(st[i].status[1]);
		if (i < n - 1) {
			close(link[i][0]);
			close(link[i][1]);
		}
	}

	for (int i = 0; i < n; i++) {
		if (st[i].pid <= 0) continue;
		int e = 0;
		if (read(st[i].status[0], &e, sizeof(e)) == sizeof(e)) st[i].spawn_errno = e;
	}
	for (int i = 0; i < n; i++) close(st[i].status[0]);

	if (j->has_input) {
		j->in_w = j->in_pipe[1];
		fcntl(j->in_w, F_SETFL, fcntl(j->in_w, F_GETFL) | O_NONBLOCK);
		if (j->input_len == 0) {
			close(j->in_w);
			j->in_w = -1;
		}
	}
	j->out_r = j->out_pipe[0];
	j->deadline = j->timeout > 0 ? now_seconds() + j->timeout : 0;
}

static void close_job_fds(Job *j) {
	if (j->stages) {
		for (int i = 0; i < j->count; i++) {
			if (j->stages[i].err[0] >= 0) {
				close(j->stages[i].err[0]);
				j->stages[i].err[0] = -1;
			}
		}
	}
	if (j->out_r >= 0) {
		close(j->out_r);
		j->out_r = -1;
	}
	if (j->in_w >= 0) {
		close(j->in_w);
		j->in_w = -1;
	}
}

static int job_open(Job *j) {
	if (j->out_r >= 0 || j->in_w >= 0) return 1;
	for (int i = 0; i < j->count; i++) {
		if (j->stages[i].err[0] >= 0) return 1;
	}
	return 0;
}

static void kill_job(Job *j, int sig) {
	for (int i = 0; i < j->count; i++) {
		if (j->stages[i].pid > 0 && !j->stages[i].reaped) kill(j->stages[i].pid, sig);
	}
}

static void reap_job(Job *j) {
	for (int i = 0; i < j->count; i++) {
		Stage *st = &j->stages[i];
		if (st->pid <= 0) {
			st->code = 127;
			continue;
		}
		if (!st->reaped) {
			while (waitpid(st->pid, &st->wstatus, 0) < 0 && errno == EINTR);
			st->reaped = 1;
		}
		if (WIFEXITED(st->wstatus)) st->code = WEXITSTATUS(st->wstatus);
		else if (WIFSIGNALED(st->wstatus)) st->code = 128 + WTERMSIG(st->wstatus);
		else st->code = 1;
		if (st->spawn_errno) st->code = 127;
	}
}

static int job_ok(Job *j) {
	int code = 0, spawn_errno = 0;
	for (int i = 0; i < j->count; i++) {
		Stage *st = &j->stages[i];
		if (st->spawn_errno && !spawn_errno) spawn_errno = st->spawn_errno;
		if (st->code != 0 && code == 0) code = st->code;
	}
	if (j->timed_out) code = 124;
	return code == 0 && !j->timed_out && !spawn_errno;
}

static void release_job(Job *j) {
	close_job_fds(j);
	free(j->stages);
	j->stages = NULL;
	free(j->link);
	j->link = NULL;
	free(j->out_buf.data);
	memset(&j->out_buf, 0, sizeof(Buffer));
	free(j->err_buf.data);
	memset(&j->err_buf, 0, sizeof(Buffer));
}

static void abort_jobs(Job **active, int n) {
	for (int a = 0; a < n; a++) {
		if (active[a]->stages) stop_children(active[a]->stages, active[a]->count);
		release_job(active[a]);
	}
}

static void watch_add(struct pollfd *pf, Watch *w, int *n, Job *j, WatchKind kind, int stage, int fd, short events) {
	pf[*n].fd = fd;
	pf[*n].events = events;
	pf[*n].revents = 0;
	w[*n].job = j;
	w[*n].kind = kind;
	w[*n].stage = stage;
	(*n)++;
}

static void feed_input(Job *j) {
	ssize_t w = write(j->in_w, j->input + j->in_off, j->input_len - j->in_off);
	if (w > 0) j->in_off += (size_t)w;
	if ((w < 0 && errno != EAGAIN && errno != EINTR) || (w >= 0 && j->in_off == j->input_len)) {
		close(j->in_w);
		j->in_w = -1;
	}
}

static int emit_lines(lua_State *L, Job *j, Buffer *b, size_t *scan, const char *kind, int flush) {
	while (*scan < b->len) {
		size_t start = *scan;
		size_t end = start;
		while (end < b->len && b->data[end] != '\n') end++;
		if (end == b->len && !flush) break;
		size_t next = end < b->len ? end + 1 : end;
		size_t n = end - start;
		if (n > 0 && b->data[start + n - 1] == '\r') n--;
		lua_pushvalue(L, j->on_line);
		lua_pushlstring(L, b->data + start, n);
		lua_pushstring(L, kind);
		*scan = next;
		if (lua_pcall(L, 2, 0, 0) != LUA_OK) return LUA_ERRRUN;
	}
	return LUA_OK;
}

static int flush_lines(lua_State *L, Job *j, int flush) {
	if (!j->on_line) return LUA_OK;
	if (emit_lines(L, j, &j->out_buf, &j->out_scan, "stdout", flush) != LUA_OK) return LUA_ERRRUN;
	return emit_lines(L, j, &j->err_buf, &j->err_scan, "stderr", flush);
}

static void push_output(lua_State *L, Buffer *b) {
	size_t len = b->len;
	if (len > 0 && b->data[len - 1] == '\n') len--;
	lua_pushlstring(L, b->data ? b->data : "", len);
}

static void push_result(lua_State *L, Job *job) {
	int code = 0;
	int spawn_errno = 0;
	for (int i = 0; i < job->count; i++) {
		Stage *st = &job->stages[i];
		if (st->spawn_errno && !spawn_errno) spawn_errno = st->spawn_errno;
		if (st->code != 0 && code == 0) code = st->code;
	}
	if (job->timed_out) code = 124;
	int ok = code == 0 && !job->timed_out && !spawn_errno;

	lua_createtable(L, 0, 6);
	lua_pushboolean(L, ok);
	lua_setfield(L, -2, "ok");
	lua_pushinteger(L, code);
	lua_setfield(L, -2, "code");
	push_output(L, &job->out_buf);
	lua_setfield(L, -2, "stdout");
	push_output(L, &job->err_buf);
	lua_setfield(L, -2, "stderr");
	if (job->timed_out) {
		lua_pushboolean(L, 1);
		lua_setfield(L, -2, "timed_out");
	}
	if (spawn_errno) {
		lua_pushstring(L, strerror(spawn_errno));
		lua_setfield(L, -2, "error");
	}
}

static void push_identity(lua_State *L, Job *j) {
	lua_pushinteger(L, j->index);
	lua_setfield(L, -2, "index");
	if (j->name_ref) {
		lua_pushvalue(L, j->name_ref);
		lua_setfield(L, -2, "name");
	}
}

static void push_cancelled(lua_State *L, Job *j) {
	lua_createtable(L, 0, 7);
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "ok");
	lua_pushinteger(L, 125);
	lua_setfield(L, -2, "code");
	lua_pushliteral(L, "");
	lua_setfield(L, -2, "stdout");
	lua_pushliteral(L, "");
	lua_setfield(L, -2, "stderr");
	lua_pushliteral(L, "cancelled");
	lua_setfield(L, -2, "error");
	push_identity(L, j);
}

/* Stores the result table on top of the stack at results[index] and calls on_done.
   Leaves the stack as it was on success. On error the error message is on top. */
static int deliver(lua_State *L, int results, int on_done, int index) {
	int rpos = lua_gettop(L);
	lua_pushvalue(L, rpos);
	lua_rawseti(L, results, index);
	if (on_done) {
		lua_pushvalue(L, on_done);
		lua_pushinteger(L, index);
		lua_pushvalue(L, rpos);
		if (lua_pcall(L, 2, 0, 0) != LUA_OK) return LUA_ERRRUN;
	}
	lua_settop(L, rpos - 1);
	return LUA_OK;
}

/* Runs jobs with at most max in flight. Returns 0 with the results table on top,
   1 when interrupted (the caller raises), or 2 with an error message on top. */
static int run_jobs(lua_State *L, Job *jobs, int n, int max, int fail_fast, int on_done, int named) {
	lua_newtable(L);
	int results = lua_gettop(L);
	Job **active = calloc(n > 0 ? n : 1, sizeof(Job *));
	int nactive = 0, next = 0, failed = 0;

	while (nactive > 0 || (next < n && !(fail_fast && failed))) {
		while (nactive < max && next < n && !(fail_fast && failed)) {
			Job *j = &jobs[next++];
			start_job(j);
			active[nactive++] = j;
		}
		if (interrupt_pending()) {
			abort_jobs(active, nactive);
			free(active);
			return 1;
		}
		if (nactive == 0) break;

		int total = 0;
		for (int a = 0; a < nactive; a++) total += active[a]->count + 2;
		struct pollfd *pf = calloc(total, sizeof(struct pollfd));
		Watch *w = calloc(total, sizeof(Watch));
		int nfd = 0;
		double now = now_seconds();
		double wait = 0.1;
		for (int a = 0; a < nactive; a++) {
			Job *j = active[a];
			for (int i = 0; i < j->count; i++) {
				if (j->stages[i].err[0] >= 0) watch_add(pf, w, &nfd, j, WATCH_ERR, i, j->stages[i].err[0], POLLIN);
			}
			if (j->out_r >= 0) watch_add(pf, w, &nfd, j, WATCH_OUT, 0, j->out_r, POLLIN);
			if (j->in_w >= 0) watch_add(pf, w, &nfd, j, WATCH_IN, 0, j->in_w, POLLOUT);
			if (j->deadline > 0 && j->deadline - now < wait) wait = j->deadline - now;
		}
		if (wait < 0) wait = 0;
		int ms = (int)(wait * 1000) + (wait > 0 ? 1 : 0);
		if (poll(pf, nfd, ms) > 0) {
			for (int k = 0; k < nfd; k++) {
				if (!pf[k].revents) continue;
				Job *j = w[k].job;
				if (w[k].kind == WATCH_ERR) drain(&j->stages[w[k].stage].err[0], &j->err_buf);
				else if (w[k].kind == WATCH_OUT) drain(&j->out_r, &j->out_buf);
				else feed_input(j);
			}
		}
		free(pf);
		free(w);

		for (int a = 0; a < nactive; a++) {
			if (flush_lines(L, active[a], 0) != LUA_OK) goto fail;
		}

		now = now_seconds();
		for (int a = 0; a < nactive;) {
			Job *j = active[a];
			int finished = 0;
			if (!job_open(j)) {
				finished = 1;
			} else if (j->deadline > 0 && now >= j->deadline) {
				j->timed_out = 1;
				kill_job(j, SIGKILL);
				close_job_fds(j);
				finished = 1;
			}
			if (!finished) {
				a++;
				continue;
			}
			reap_job(j);
			if (flush_lines(L, j, 1) != LUA_OK) goto fail;
			if (!job_ok(j) && j->attempts_left > 0 && !interrupt_pending()) {
				j->attempts_left--;
				release_job(j);
				start_job(j);
				a++;
				continue;
			}
			if (!job_ok(j)) failed = 1;
			push_result(L, j);
			if (named) push_identity(L, j);
			if (deliver(L, results, on_done, j->index) != LUA_OK) goto fail;
			release_job(j);
			active[a] = active[--nactive];
		}
	}

	for (int k = next; k < n; k++) {
		push_cancelled(L, &jobs[k]);
		if (deliver(L, results, on_done, jobs[k].index) != LUA_OK) goto fail;
	}
	free(active);
	return 0;

fail:
	abort_jobs(active, nactive);
	free(active);
	return 2;
}

static int run_stages(lua_State *L, char ***argvs, int count, int opts_idx) {
	Job job;
	memset(&job, 0, sizeof(job));
	job.argvs = argvs;
	job.count = count;
	job.index = 1;
	parse_opts(L, opts_idx, &job);

	void (*old_sigpipe)(int) = signal(SIGPIPE, SIG_IGN);
	int status = run_jobs(L, &job, 1, 1, 0, 0, 0);
	signal(SIGPIPE, old_sigpipe);

	if (status == 1) interrupt_check(L);
	if (status == 2) return lua_error(L);
	lua_rawgeti(L, -1, 1);
	return 1;
}

static int l_proc_run(lua_State *L) {
	lua_settop(L, 2);
	char **argv = parse_argv(L, 1);
	char ***argvs = lua_newuserdatauv(L, sizeof(char **), 0);
	argvs[0] = argv;
	return run_stages(L, argvs, 1, 2);
}

static int l_proc_pipe(lua_State *L) {
	lua_settop(L, 2);
	luaL_checktype(L, 1, LUA_TTABLE);
	lua_Integer n = luaL_len(L, 1);
	if (n < 1) return luaL_error(L, "pipe needs at least one stage");
	luaL_checkstack(L, (int)n * 3 + 10, "too many pipeline stages");

	char ***argvs = lua_newuserdatauv(L, n * sizeof(char **), 0);
	for (lua_Integer i = 0; i < n; i++) {
		lua_rawgeti(L, 1, i + 1);
		argvs[i] = parse_argv(L, lua_gettop(L));
	}
	return run_stages(L, argvs, (int)n, 2);
}

static int l_proc_parallel(lua_State *L) {
	lua_settop(L, 2);
	luaL_checktype(L, 1, LUA_TTABLE);
	if (lua_isnil(L, 2)) {
		lua_pop(L, 1);
		lua_newtable(L);
	}
	luaL_checktype(L, 2, LUA_TTABLE);
	lua_Integer n = luaL_len(L, 1);

	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	int max = cpus > 0 ? (int)cpus : 1;
	int fail_fast = 0, on_done = 0, retries = 0;

	lua_getfield(L, 2, "max");
	if (!lua_isnil(L, -1)) {
		lua_Integer m = luaL_checkinteger(L, -1);
		if (m < 1) return luaL_error(L, "max must be at least 1");
		max = (int)m;
	}
	lua_pop(L, 1);

	lua_getfield(L, 2, "fail_fast");
	fail_fast = lua_toboolean(L, -1);
	lua_pop(L, 1);

	lua_getfield(L, 2, "retries");
	if (!lua_isnil(L, -1)) {
		lua_Integer r = luaL_checkinteger(L, -1);
		if (r < 0) return luaL_error(L, "retries must not be negative");
		retries = (int)r;
	}
	lua_pop(L, 1);

	lua_getfield(L, 2, "on_done");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
	} else {
		luaL_checktype(L, -1, LUA_TFUNCTION);
		on_done = lua_gettop(L);
	}

	luaL_checkstack(L, (int)n * 16 + 64, "too many jobs");
	Job *jobs = lua_newuserdatauv(L, (size_t)(n > 0 ? n : 1) * sizeof(Job), 0);
	memset(jobs, 0, (size_t)(n > 0 ? n : 1) * sizeof(Job));
	for (lua_Integer i = 0; i < n; i++) {
		Job *j = &jobs[i];
		lua_rawgeti(L, 1, i + 1);
		int spec = lua_gettop(L);
		if (lua_type(L, spec) != LUA_TTABLE) {
			return luaL_error(L, "job %d must be a table or an argv list", (int)(i + 1));
		}

		lua_getfield(L, spec, "argv");
		int argv_idx = lua_gettop(L);
		if (lua_isnil(L, argv_idx)) {
			lua_pop(L, 1);
			argv_idx = spec;
		}
		char **argv = parse_argv(L, argv_idx);
		char ***holder = lua_newuserdatauv(L, sizeof(char **), 0);
		holder[0] = argv;
		j->argvs = holder;
		j->count = 1;
		j->index = (int)i + 1;
		j->attempts_left = retries;
		parse_opts(L, spec, j);

		lua_getfield(L, spec, "name");
		j->name_ref = lua_isnil(L, -1) ? 0 : lua_gettop(L);

		lua_getfield(L, spec, "retries");
		if (!lua_isnil(L, -1)) {
			lua_Integer r = luaL_checkinteger(L, -1);
			if (r < 0) return luaL_error(L, "retries must not be negative");
			j->attempts_left = (int)r;
		}
	}

	void (*old_sigpipe)(int) = signal(SIGPIPE, SIG_IGN);
	int status = run_jobs(L, jobs, (int)n, max, fail_fast, on_done, 1);
	signal(SIGPIPE, old_sigpipe);

	if (status == 1) interrupt_check(L);
	if (status == 2) return lua_error(L);
	return 1;
}

void open_proc(lua_State *L) {
	lua_newtable(L);
	lua_pushcfunction(L, l_proc_run);
	lua_setfield(L, -2, "run");
	lua_pushcfunction(L, l_proc_pipe);
	lua_setfield(L, -2, "pipe");
	lua_pushcfunction(L, l_proc_parallel);
	lua_setfield(L, -2, "parallel");
	lua_setglobal(L, "proc");
}
