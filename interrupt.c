#define _POSIX_C_SOURCE 200809L

#include <signal.h>
#include <string.h>

#include "lua.h"
#include "lauxlib.h"

#include "common.h"

static volatile sig_atomic_t pending = 0;
static int received = 0;

static void on_signal(int sig) {
	pending = sig;
}

void interrupt_install(void) {
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sa.sa_flags = SA_RESETHAND;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
}

int interrupt_pending(void) {
	return pending != 0;
}

void interrupt_check(lua_State *L) {
	int sig = pending;
	if (!sig) return;
	pending = 0;
	received = sig;
	luaL_error(L, "interrupted by %s", sig == SIGINT ? "SIGINT" : "SIGTERM");
}

int interrupt_exit_code(void) {
	return received ? 128 + received : 0;
}

static void hook(lua_State *L, lua_Debug *ar) {
	(void)ar;
	interrupt_check(L);
}

void interrupt_hook_install(lua_State *L) {
	lua_sethook(L, hook, LUA_MASKCOUNT, 1000);
}

void interrupt_hook_remove(lua_State *L) {
	lua_sethook(L, NULL, 0, 0);
}
