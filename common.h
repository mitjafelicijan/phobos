#ifndef COMMON_H
#define COMMON_H

#include "lua.h"

void open_datetime(lua_State *L);
void open_codec(lua_State *L);
void open_crypto(lua_State *L);
void open_fs(lua_State *L);
void open_http(lua_State *L);
void open_proc(lua_State *L);
void open_sys(lua_State *L);
void open_tar(lua_State *L);
void open_toml(lua_State *L);
void open_xml(lua_State *L);
void open_yaml(lua_State *L);

void interrupt_install(void);
void interrupt_hook_install(lua_State *L);
void interrupt_hook_remove(lua_State *L);
int interrupt_pending(void);
void interrupt_check(lua_State *L);
int interrupt_exit_code(void);
void run_at_exit(lua_State *L);
int load_env_file(lua_State *L, const char *path);

#endif
