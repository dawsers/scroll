#ifndef _SWAY_LUA_H
#define _SWAY_LUA_H

#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
#include <json.h>

#include "list.h"

struct sway_lua_script {
	char *name;
	int state;
};

struct sway_lua_closure {
	int cb_function;
	int cb_data;
};

struct sway_lua {
	lua_State *state;
	list_t *scripts;
	list_t *cbs_view_map;
	list_t *cbs_view_unmap;
	list_t *cbs_view_urgent;
	list_t *cbs_view_focus;
	list_t *cbs_view_float;
	list_t *cbs_workspace_create;
	list_t *cbs_workspace_focus;
	list_t *cbs_ipc_view;
	list_t *cbs_ipc_workspace;
	list_t *cbs_jump_end;
	int command_data;
	list_t *cbs_command_end;
	size_t context_container;
};

int luaopen_scroll(lua_State *L);

// Evaluate a Lua string, returning a JSON object with the format:
// {
//   success: true/false,
//   error: "Error message if success is false",
//   results: [ Array of results if success is true ]
//   stdout: "String with the contents of stdout while the evaluation happens"
// }
json_object *lua_eval(const char *buf);

// Takes whatever Lua object is top of the stack and assigns it to command_data
void lua_command_data_create();

struct sway_view;
struct sway_container;
struct sway_workspace;

// Lua callbacks are queued to avoid re-entrancy problems, like destroying nodes
// a caller may need later on. Callbacks are run either from the event loop or
// using lua_flush_events()
void lua_execute_view_map_cbs(struct sway_view *view);
void lua_execute_view_unmap_cbs(struct sway_view *view);
void lua_execute_view_urgent_cbs(struct sway_view *view);
void lua_execute_view_focus_cbs(struct sway_view *view);
void lua_execute_view_float_cbs(struct sway_view *view);
void lua_execute_workspace_create_cbs(struct sway_workspace *workspace);
void lua_execute_workspace_focus_cbs(struct sway_workspace *workspace);
void lua_execute_ipc_view_cbs(struct sway_view *view, const char *change);
void lua_execute_ipc_workspace_cbs(struct sway_workspace *old_ws,
	struct sway_workspace *new_ws, const char *change);
void lua_execute_jump_end_cbs(struct sway_container *container);

// Run the callbacks already on the queue. Call it when it is safe to do so.
void lua_flush_events(void);

// Before running commands: delivers the events that happened earlier, unless
// it is one of their callbacks that runs the commands (it goes first).
void lua_flush_earlier_events(void);

#endif
