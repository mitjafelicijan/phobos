#include <stdio.h>
#include <getopt.h>
#include <stdlib.h>
#include <string.h>

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "stdlib/json.h"
#include "stdlib/helpers.h"
#include "stdlib/csv.h"
#include "stdlib/ini.h"
#include "stdlib/cli.h"
#include "stdlib/logging.h"
#include "stdlib/text.h"
#include "stdlib/glob.h"
#include "stdlib/diff.h"
#include "stdlib/output.h"
#include "stdlib/checksum.h"
#include "stdlib/prompt.h"

#include "common.h"
#include "man.h"

#define VERSION "1.0"

static int debug_mode = 0;

static int load_embedded_module(lua_State *L, const char *module_code, size_t code_len, const char *module_name) {
	if (luaL_loadbuffer(L, module_code, code_len, module_name) || lua_pcall(L, 0, 1, 0)) {
		fprintf(stderr, "Error loading %s: %s\n", module_name, lua_tostring(L, -1));
		return 0;
	}
	lua_setglobal(L, module_name);
	if (debug_mode) {
		fprintf(stderr, "[debug] loaded module %s\n", module_name);
	}
	return 1;
}

static char *trim(char *s) {
	while (*s == ' ' || *s == '\t') s++;
	char *end = s + strlen(s);
	while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;
	*end = '\0';
	return s;
}

int load_env_file(lua_State *L, const char *path) {
	FILE *f = fopen(path, "r");
	if (!f) return 0;

	lua_newtable(L);

	char line[4096];
	while (fgets(line, sizeof(line), f)) {
		char *p = trim(line);
		if (*p == '\0' || *p == '#') continue;

		if (strncmp(p, "export ", 7) == 0) p = trim(p + 7);

		char *eq = strchr(p, '=');
		if (!eq) continue;
		*eq = '\0';

		char *key = trim(p);
		char *val = trim(eq + 1);
		size_t len = strlen(val);
		if (len >= 2 && (val[0] == '"' || val[0] == '\'') && val[len - 1] == val[0]) {
			val[len - 1] = '\0';
			val++;
		}

		if (*key == '\0') continue;
		lua_pushstring(L, val);
		lua_setfield(L, -2, key);
	}

	fclose(f);
	return 1;
}

static int valid_log_level(const char *s) {
	return strcmp(s, "debug") == 0 || strcmp(s, "info") == 0 || strcmp(s, "warn") == 0 || strcmp(s, "error") == 0;
}

static void help(const char *argv0) {
	printf("Usage: %s [options] script.lua [-- args...]\n"
			"\nAvailable options:\n"
			"  -e,--env=file.env       load env file into the 'env' table\n"
			"  -d,--debug              prints debug information\n"
			"  -h,--help               this help\n"
			"  -v,--version            show version\n"
			"  --log-level=LEVEL       debug, info, warn or error (default info)\n"
			"  --log-file=file.log     also write log messages to a file\n"
			"  -man                    print the full manual\n",
			argv0);
}

static void version(const char *argv0) {
	printf("%s version %s\n", argv0, VERSION);
}

int main(int argc, char *argv[]) {
	if (argc > 1 && strcmp(argv[1], "-man") == 0) {
		fwrite(man, 1, man_len, stdout);
		return 0;
	}

	const char *env_file = NULL;
	const char *log_level = NULL;
	const char *log_file = NULL;

	const char short_options[] = "+e:dhv";
	const struct option long_options[] = {
		{ "env", 1, NULL, 'e' },
		{ "debug", 0, NULL, 'd' },
		{ "help", 0, NULL, 'h' },
		{ "version", 0, NULL, 'v' },
		{ "log-level", 1, NULL, 1000 },
		{ "log-file", 1, NULL, 1001 },
		{ 0 },
	};

	int opt;
	while ((opt = getopt_long(argc, argv, short_options, long_options, NULL)) != -1) {
		switch (opt) {
			case 'e':
				env_file = optarg;
				break;
			case 'd':
				debug_mode = 1;
				break;
			case 'h':
				help(argv[0]);
				return 0;
			case 'v':
				version(argv[0]);
				return 0;
			case 1000:
				log_level = optarg;
				break;
			case 1001:
				log_file = optarg;
				break;
			default:
				fprintf(stdout, "Missing options. Check help.\n");
				return 0;
		}
	}

	if (optind >= argc) {
		help(argv[0]);
		return 1;
	}

	if (!log_level && debug_mode) log_level = "debug";
	if (log_level && !valid_log_level(log_level)) {
		fprintf(stderr, "Error: unknown log level '%s' (use debug, info, warn or error)\n", log_level);
		return 1;
	}

	const char *script = argv[optind];

	lua_State *L = luaL_newstate();
	luaL_openlibs(L);

	// Loading embedded modules into Lua state.
	if (!load_embedded_module(L, json, json_len, "json")) return 1;
	if (!load_embedded_module(L, helpers, helpers_len, "helpers")) return 1;
	if (!load_embedded_module(L, csv, csv_len, "csv")) return 1;
	if (!load_embedded_module(L, ini, ini_len, "ini")) return 1;
	if (!load_embedded_module(L, cli, cli_len, "cli")) return 1;
	if (!load_embedded_module(L, logging, logging_len, "log")) return 1;
	if (!load_embedded_module(L, text, text_len, "text")) return 1;
	if (!load_embedded_module(L, glob, glob_len, "glob")) return 1;
	if (!load_embedded_module(L, diff, diff_len, "diff")) return 1;
	if (!load_embedded_module(L, output, output_len, "output")) return 1;
	if (!load_embedded_module(L, checksum, checksum_len, "checksum")) return 1;
	if (!load_embedded_module(L, prompt, prompt_len, "prompt")) return 1;
	open_proc(L);
	open_fs(L);
	open_tar(L);
	open_sys(L);
	open_http(L);
	open_xml(L);
	open_toml(L);
	open_datetime(L);
	open_yaml(L);
	open_crypto(L);
	open_codec(L);

	// Env file values, exposed as the global `env` table.
	if (env_file) {
		if (!load_env_file(L, env_file)) {
			fprintf(stderr, "Error: cannot open env file: %s\n", env_file);
			lua_close(L);
			return 1;
		}
		lua_setglobal(L, "env");
	}

	if (log_level) {
		lua_getglobal(L, "log");
		lua_pushstring(L, log_level);
		lua_setfield(L, -2, "level");
		lua_pop(L, 1);
	}
	if (log_file) {
		lua_getglobal(L, "log");
		lua_getfield(L, -1, "file");
		lua_pushstring(L, log_file);
		lua_call(L, 1, 2);
		if (lua_isnil(L, -2)) {
			fprintf(stderr, "Error: %s\n", lua_tostring(L, -1));
			lua_close(L);
			return 1;
		}
		lua_pop(L, 3);
	}

	// Script arguments, arg[0] is the script name. A "--" right after the script name is removed.
	int first = optind + 1;
	if (first < argc && strcmp(argv[first], "--") == 0) first++;
	lua_createtable(L, argc - first + 1, 0);
	lua_pushstring(L, script);
	lua_rawseti(L, -2, 0);
	for (int i = first; i < argc; i++) {
		lua_pushstring(L, argv[i]);
		lua_rawseti(L, -2, i - first + 1);
	}
	lua_setglobal(L, "arg");

	// Modules next to the script are found first, whatever the working directory.
	{
		const char *slash = strrchr(script, '/');
		int top = lua_gettop(L);
		const char *dir = ".";
		if (slash) {
			lua_pushlstring(L, script, slash - script);
			dir = lua_tostring(L, -1);
		}
		lua_getglobal(L, "package");
		lua_getfield(L, -1, "path");
		lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s", dir, dir, lua_tostring(L, -1));
		lua_setfield(L, -3, "path");
		lua_settop(L, top);
	}

	// Interpreting and running Lua script. SIGINT and SIGTERM raise a Lua error so cleanup can run.
	interrupt_install();
	interrupt_hook_install(L);
	int status = luaL_loadfile(L, script) || lua_pcall(L, 0, 0, 0);
	if (status) fprintf(stderr, "Error: %s\n", lua_tostring(L, -1));

	interrupt_hook_remove(L);
	run_at_exit(L);
	lua_close(L);

	int code = interrupt_exit_code();
	if (code) return code;
	return status ? 1 : 0;
}
