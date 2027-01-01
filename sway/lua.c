#include <fcntl.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <lua.h>
#include <lauxlib.h>
#include <json.h>
#include "sway/log.h"
#include "sway/lua.h"
#include "sway/commands.h"
#include "sway/tree/view.h"
#include "sway/tree/container.h"
#include "sway/tree/workspace.h"
#include "sway/tree/arrange.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/node.h"
#include "sway/output.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/launcher.h"
#include "sway/ipc-server.h"
#include "sway/ipc-json.h"
#include "sway/tree/space.h"
#include "sway/tree/tiler.h"
#include "sway/desktop/transaction.h"
#include "sway/server.h"
#include "stringop.h"

#if 0
static void print_table(lua_State *L, int index);

static void print_value(lua_State *L, int i) {
	//sway_log(SWAY_DEBUG, "%d\t%s", i, luaL_typename(L, i));
	switch (lua_type(L, i)) {
	case LUA_TNUMBER:
		sway_log(SWAY_DEBUG, "%g", lua_tonumber(L, i));
		break;
	case LUA_TSTRING:
		sway_log(SWAY_DEBUG, "%s", lua_tostring(L, i));
		break;
	case LUA_TBOOLEAN:
		sway_log(SWAY_DEBUG, "%s", lua_toboolean(L, i) ? "true" : "false");
		break;
	case LUA_TNIL:
		sway_log(SWAY_DEBUG, "%s", "nil");
		break;
	case LUA_TTABLE:
		print_table(L, i);
		break;
	default:
		sway_log(SWAY_DEBUG, "%p", lua_topointer(L, i));
		break;
	}
}

static void print_table(lua_State *L, int index) {
	lua_pushnil(L);  // first key
	while (lua_next(L, index) != 0) {
		// uses 'key' (at index -2) and 'value' (at index -1)
		int top = lua_gettop(L);
		print_value(L, top - 1);
		print_value(L, top);
		// removes 'value'; keeps 'key' for next iteration
		lua_pop(L, 1);
     }
}

static void print_stack(lua_State *L) {
	int top = lua_gettop(L);
	sway_log(SWAY_DEBUG, "Printing Lua stack...");
	for (int i = 1; i <= top; ++i) {
		print_value(L, i);
	}
}
#endif

static const int STACK_MIN = 5;

static int scroll_log(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1) {
		return 0;
	}
	const char *str = luaL_checkstring(L, -1);
	if (str) {
		sway_log(SWAY_DEBUG, "%s", str);
	}
	return 0;
}

static int scroll_log_get_verbosity(lua_State *L) {
	sway_log_importance_t verbosity = sway_log_get_verbosity();
	switch (verbosity) {
		case SWAY_SILENT:
			lua_pushstring(L, "silent");
			break;
		case SWAY_ERROR:
			lua_pushstring(L, "error");
			break;
		case SWAY_INFO:
			lua_pushstring(L, "info");
			break;
		case SWAY_DEBUG:
			lua_pushstring(L, "debug");
			break;
		default:
			lua_pushstring(L, "invalid");
			break;
	}
	return 1;
}

static int scroll_log_set_verbosity(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1) {
		return 0;
	}
	const char *str = luaL_checkstring(L, -1);
	if (str) {
		if (strcmp(str, "silent") == 0) {
			sway_log_set_verbosity(SWAY_SILENT);
		} else if (strcmp(str, "error") == 0) {
			sway_log_set_verbosity(SWAY_ERROR);
		} else if (strcmp(str, "info") == 0) {
			sway_log_set_verbosity(SWAY_INFO);
		} else if (strcmp(str, "debug") == 0) {
			sway_log_set_verbosity(SWAY_DEBUG);
		}
	}
	return 0;
}

static void safe_pcall(lua_State *L, int nargs) {
	int err = lua_pcall(L, nargs, 0, 0);
	if (err != LUA_OK) {
		const char *msg = lua_tostring(L, -1);
		sway_log(SWAY_ERROR, "Lua error: %s", msg ? msg : "unknown error");
		lua_pop(L, 1);
	}
}

// Calls the callbacks of the list with the `nargs` values at the top of the
// stack, followed by the data of each callback, and pops the values
// Callbacks can add and remove callbacks, themselves included, so it walks a
// copy of the list, skipping the ones that don't exist any more
static void call_callbacks(lua_State *L, list_t *callbacks, int nargs) {
	const int args = lua_gettop(L) - nargs + 1;
	lua_checkstack(L, STACK_MIN);
	list_t *current = create_list();
	list_cat(current, callbacks);
	for (int i = 0; i < current->length; ++i) {
		struct sway_lua_closure *closure = current->items[i];
		if (list_find(callbacks, closure) < 0) {
			continue;
		}
		lua_rawgeti(L, LUA_REGISTRYINDEX, closure->cb_function);
		for (int n = 0; n < nargs; ++n) {
			lua_pushvalue(L, args + n);
		}
		lua_rawgeti(L, LUA_REGISTRYINDEX, closure->cb_data);
		safe_pcall(L, nargs + 1);
	}
	list_free(current);
	lua_pop(L, nargs);
}

static int scroll_state_get_value(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_lua_script *script = lua_touserdata(L, -2);
	const char *key = luaL_checkstring(L, -1);
	if (!script || !key) {
		lua_pushnil(L);
		return 1;
	}
	for (int i = 0; i < config->lua.scripts->length; ++i) {
		if (script == config->lua.scripts->items[i]) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, script->state);
			lua_getfield(L, -1, key);
			return 1;
		}
	}
	lua_pushnil(L);
	return 1;
}

static int scroll_state_set_value(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 3) {
		return 0;
	}
	struct sway_lua_script *script = lua_touserdata(L, -3);
	const char *key = luaL_checkstring(L, -2);
	if (!script || !key) {
		return 0;
	}
	for (int i = 0; i < config->lua.scripts->length; ++i) {
		if (script == config->lua.scripts->items[i]) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, script->state);
			lua_pushvalue(L, -2);
			lua_setfield(L, -2, key);
		}
	}
	return 0;
}

static bool lua_is_array(lua_State *L, int index) {
	lua_pushnil(L);
	int n = 0;
	while (lua_next(L, index) != 0) {
		int top = lua_gettop(L);
		if (lua_type(L, top - 1) != LUA_TNUMBER || lua_tointeger(L, top - 1) != ++n) {
			lua_pop(L, 2);
			return false;
		}
		lua_pop(L, 1);
	}
	return true;
}

static json_object *lua_table_to_json(lua_State *L, int index);

static json_object *lua_value_to_json(lua_State *L, int i) {
	switch (lua_type(L, i)) {
	case LUA_TNIL:
		return json_object_new_null();
	case LUA_TNUMBER:
		if (lua_isinteger(L, i)) {
			return json_object_new_int(lua_tointeger(L, i));
		} else {
			return json_object_new_double(lua_tonumber(L, i));
		}
	case LUA_TBOOLEAN:
		return json_object_new_boolean(lua_toboolean(L, i));
	case LUA_TSTRING:
		return json_object_new_string(lua_tostring(L, i));
	case LUA_TTABLE:
		return lua_table_to_json(L, i);
	case LUA_TFUNCTION: {
		char *buffer = format_str("function: %p", lua_topointer(L, i));
		json_object *obj = json_object_new_string(buffer);
		free(buffer);
		return obj;
	}
	case LUA_TUSERDATA: {
		char *buffer = format_str("userdata: %p", lua_topointer(L, i));
		json_object *obj = json_object_new_string(buffer);
		free(buffer);
		return obj;
	}
	case LUA_TTHREAD: {
		char *buffer = format_str("thread: %p", lua_topointer(L, i));
		json_object *obj = json_object_new_string(buffer);
		free(buffer);
		return obj;
	}
	case LUA_TLIGHTUSERDATA: {
		char *buffer = format_str("lightuserdata: %p", lua_topointer(L, i));
		json_object *obj = json_object_new_string(buffer);
		free(buffer);
		return obj;
	}
	default:
		return NULL;
	}
}

static json_object *lua_table_to_json(lua_State *L, int index) {
	json_object *result;
	bool is_array = lua_is_array(L, index);
	if (is_array) {
		result = json_object_new_array();
	} else {
		result = json_object_new_object();
	}
	lua_pushnil(L);
	while (lua_next(L, index) != 0) {
		int top = lua_gettop(L);
		// uses 'key' (at top - 1) and 'value' (at top)
		if (is_array) {
			json_object_array_add(result, lua_value_to_json(L, top));
		} else {
			if (lua_type(L, top - 1) == LUA_TSTRING) {
				json_object_object_add(result, lua_tostring(L, top - 1), lua_value_to_json(L, top));
			} else if (lua_type(L, top - 1) == LUA_TNUMBER) {
				char idx[32];
				sprintf(idx, "%lld", lua_tointeger(L, top - 1));
				json_object_object_add(result, idx, lua_value_to_json(L, top));
			}
		}
		lua_pop(L, 1);
	}
	return result;
}

static int scroll_ipc_send(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		return 0;
	}
	const char *id = lua_tostring(L, 1);
	if (!id || !lua_istable(L, 2)) {
		return 0;
	}
	json_object *data = lua_table_to_json(L, 2);
	ipc_event_lua(id, data);
	return 0;
}

static void json_to_lua(lua_State *L, struct json_object *obj) {
	if (!obj) {
		lua_pushnil(L);
		return;
	}
	switch (json_object_get_type(obj)) {
	case json_type_null:
		lua_pushnil(L);
		break;
	case json_type_boolean:
		lua_pushboolean(L, json_object_get_boolean(obj));
		break;
	case json_type_double:
		lua_pushnumber(L, json_object_get_double(obj));
		break;
	case json_type_int:
		lua_pushinteger(L, json_object_get_int64(obj));
		break;
	case json_type_string:
		lua_pushstring(L, json_object_get_string(obj));
		break;
	case json_type_array: {
		size_t len = json_object_array_length(obj);
		lua_createtable(L, (int)len, 0);
		for (size_t i = 0; i < len; ++i) {
			json_to_lua(L, json_object_array_get_idx(obj, i));
			lua_rawseti(L, -2, (int)(i + 1));
		}
		break;
	}
	case json_type_object: {
		lua_createtable(L, 0, 0);
		json_object_object_foreach(obj, key, val) {
			json_to_lua(L, val);
			lua_setfield(L, -2, key);
		}
		break;
	}
	}
}

static int scroll_json_to_lua(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1) {
		lua_pushnil(L);
		return 1;
	}
	const char *str = luaL_checkstring(L, -1);
	if (str) {
		struct json_object *obj = json_tokener_parse(str);
		json_to_lua(L, obj);
		json_object_put(obj);
	} else {
		lua_pushnil(L);
	}
	return 1;
}

static int scroll_lua_to_json(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1 || !lua_istable(L, 1)) {
		lua_pushnil(L);
		return 1;
	}
	json_object *obj = lua_table_to_json(L, 1);
	const char *json_string = json_object_to_json_string(obj);
	lua_pushstring(L, json_string);
	json_object_put(obj);
	return 1;
}

static int scroll_animations_get_enabled(lua_State *L) {
	struct sway_animation_config *config = animation_get_config();
	lua_pushboolean(L, config->enabled);
	return 1;
}

static int scroll_animations_set_enabled(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1) {
		return 0;
	}
	bool enabled = lua_toboolean(L, 1);
	struct sway_animation_config *config = animation_get_config();
	config->enabled = enabled;
	return 0;
}

static void command_error(lua_State *L, const char *error) {
	luaL_error(L, "%s", error);
}

static struct sway_node *lua_to_node(lua_State *L, int index) {
	if (lua_isnil(L, index)) {
		return NULL;
	}
	if (!lua_isinteger(L, index)) {
		return NULL;
	}
	size_t id = lua_tointeger(L, index);
	// Invalidate destroying nodes
	struct sway_node *node = node_by_id(id);
	return (node && !node->destroying) ? node : NULL;
}

static struct sway_container *lua_to_container(lua_State *L, int index) {
	struct sway_node *node = lua_to_node(L, index);
	return (node && node->type == N_CONTAINER) ? node->sway_container : NULL;
}

static struct sway_workspace *lua_to_workspace(lua_State *L, int index) {
	struct sway_node *node = lua_to_node(L, index);
	return (node && node->type == N_WORKSPACE) ? node->sway_workspace : NULL;
}

static struct sway_output *lua_to_output(lua_State *L, int index) {
	struct sway_node *node = lua_to_node(L, index);
	return (node && node->type == N_OUTPUT) ? node->sway_output : NULL;
}

static struct sway_view *lua_to_view(lua_State *L, int index) {
	struct sway_container *con = lua_to_container(L, index);
	return con ? con->view : NULL;
}

static void lua_push_node(lua_State *L, struct sway_node *node) {
	if (node) {
		lua_pushinteger(L, node->id);
	} else {
		lua_pushnil(L);
	}
}

static int scroll_node_get_type(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_node *node = lua_to_node(L, -1);
	if (!node) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, node_type_to_str(node->type));
	return 1;
}

void lua_command_data_create() {
	luaL_unref(config->lua.state, LUA_REGISTRYINDEX, config->lua.command_data);
	config->lua.command_data = luaL_ref(config->lua.state, LUA_REGISTRYINDEX);
}

// scroll.command(container|workspace|nil, command, [opts])
static int scroll_command(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		command_error(L, "Error: scroll.command() received a wrong number of arguments");
		return 0;
	}
	bool commit;
	if (argc >= 3) {
		if (!lua_istable(L, 3)) {
			command_error(L, "Error: scroll.command() 'opts' argument should be a table");
			return 0;
		}
		int ctype = lua_getfield(L, 3, "commit");
		if (ctype == LUA_TBOOLEAN) {
			commit = lua_toboolean(L, 4);
		} else if (ctype == LUA_TNIL){
			commit = true;
		} else {
			lua_pop(L, 1);
			command_error(L, "Error: scroll.command() 'opts.commit' argument should be boolean");
			return 0;
		}
		lua_pop(L, 1);
	} else {
		commit = true;
	}
	struct sway_container *container = NULL;
	struct sway_workspace *workspace = NULL;
	struct sway_seat *seat = input_manager_current_seat();

	if (!lua_isnil(L, 1)) {
		struct sway_node *node = lua_to_node(L, 1);
		if (!node) {
			command_error(L, "Error: scroll.command() received an argument that does not exist or is invalid");
			return 0;
		}
		if (node->type == N_CONTAINER) {
			container = node->sway_container;
			if (!container->view) {
				command_error(L, "Error: scroll.command() received a container argument that does not have a view");
				return 0;
			}
			seat = NULL;
		} else if (node->type == N_WORKSPACE) {
			workspace = node->sway_workspace;
			seat_set_raw_focus(seat, &workspace->node);
		} else {
			command_error(L, "Error: scroll.command() received an argument that is neither a container nor a workspace");
			return 0;
		}
	} else {
		seat = NULL;
	}
	// Remove command_data
	luaL_unref(config->lua.state, LUA_REGISTRYINDEX, config->lua.command_data);
	config->lua.command_data = LUA_NOREF;
	const char *lua_cmd = luaL_checkstring(L, 2);
	char *cmd = strdup(lua_cmd);
	list_t *results = execute_command(cmd, seat, container);
	lua_checkstack(L, results->length + STACK_MIN);
	lua_createtable(L, results->length, 0);
	for (int i = 0; i < results->length; ++i) {
		struct cmd_results *result = results->items[i];
		if (result->error) {
			lua_pushstring(L, result->error);
		} else {
			lua_pushinteger(L, result->status);
		}
		lua_rawseti(L, -2, i + 1);
		free_cmd_results(result);
	}
	list_free(results);
	free(cmd);
	if (commit) {
		transaction_commit_dirty();
	}

	// Lua callback: "command_end" only applies to commands executed from Lua scripts
	lua_rawgeti(config->lua.state, LUA_REGISTRYINDEX, config->lua.command_data);
	call_callbacks(config->lua.state, config->lua.cbs_command_end, 1);
	return 1;
}

static int scroll_exec_process(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}

	const char *cmd = luaL_checkstring(L, 1);
	struct launcher_ctx *ctx = launcher_ctx_create_internal();

	// Fork process
	pid_t child = fork();
	if (child == 0) {
		setsid();

		if (ctx) {
			const char *token = launcher_ctx_get_token_name(ctx);
			setenv("XDG_ACTIVATION_TOKEN", token, 1);
			setenv("DESKTOP_STARTUP_ID", token, 1);
		}

		execlp("sh", "sh", "-c", cmd, (void*)NULL);
		sway_log_errno(SWAY_ERROR, "execve failed");
		_exit(0); // Close child process
	} else if (child < 0) {
		launcher_ctx_destroy(ctx);
		lua_pushnil(L);
		return 1;
	}

	if (ctx != NULL) {
		ctx->pid = child;
		lua_newtable(L);
		lua_pushinteger(L, ctx->pid);
		lua_setfield(L, -2, "pid");
		if (ctx->token) {
			lua_pushstring(L, launcher_ctx_get_token_name(ctx));
		} else {
			lua_pushnil(L);
		}
		lua_setfield(L, -2, "activation_token");
	} else {
		lua_pushnil(L);
	}
	return 1;
}

static struct sway_node *get_focused_node() {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *node = seat_get_focus_inactive(seat, &root->node);
	return node;
}

static int scroll_focused_view(lua_State *L) {
	struct sway_node *node = get_focused_node();
	struct sway_container *container = (node && node->type == N_CONTAINER) ?
		node->sway_container : NULL;
	lua_push_node(L, (container && container->view) ? &container->node : NULL);
	return 1;
}

static int scroll_focused_container(lua_State *L) {
	struct sway_node *node = get_focused_node();
	struct sway_container *container = (node && node->type == N_CONTAINER) ?
		node->sway_container : NULL;
	lua_push_node(L, container ? &container->node : NULL);
	return 1;
}

static int scroll_context_container(lua_State *L) {
	struct sway_container *container = container_get_by_id(config->lua.context_container);
	lua_push_node(L, container ? &container->node : NULL);
	return 1;
}

static int scroll_focused_workspace(lua_State *L) {
	struct sway_node *node = get_focused_node();
	struct sway_workspace *workspace = NULL;
	if (node) {
		if (node->type == N_WORKSPACE) {
			workspace = node->sway_workspace;
		} else if (node->type == N_CONTAINER) {
			workspace = node->sway_container->pending.workspace;
		}
	}
	lua_push_node(L, workspace ? &workspace->node : NULL);
	return 1;
}

static bool find_urgent(struct sway_container *container, void *data) {
	return (container->view && view_is_urgent(container->view));
}

static int scroll_urgent_view(lua_State *L) {
	struct sway_container *container = root_find_container(find_urgent, NULL);
	lua_push_node(L, (container && container->view) ? &container->node : NULL);
	return 1;
}

static int scroll_view_mapped(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	lua_pushboolean(L, (view && view->lua.mapped) ? 1 : 0);
	return 1;
}

static int scroll_view_get_container(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *con = lua_to_container(L, -1);
	lua_push_node(L, con ? &con->node : NULL);
	return 1;
}

static int scroll_view_get_app_id(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	const char *app_id = view_get_app_id(view);
	lua_pushstring(L, app_id);
	return 1;
}

static int scroll_view_get_class(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	const char *app_id = view_get_class(view);
	lua_pushstring(L, app_id);
	return 1;
}

static int scroll_view_get_title(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	const char *app_id = view_get_title(view);
	lua_pushstring(L, app_id);
	return 1;
}

static int scroll_view_get_pid(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, view->pid);
	return 1;
}

static char *get_env_from_proc(int pid, const char *name) {
	char path[64];
	snprintf(path, sizeof(path), "/proc/%d/environ", pid);

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return NULL;
	}

	size_t name_len = strlen(name);
	const size_t chunk_size = 4096;
	char *buf = malloc(sizeof(char) * chunk_size + 1);
	if (!buf) {
		close(fd);
		return NULL;
	}

	char *entry_start = buf;
	ssize_t n;

	while ((n = read(fd, buf, chunk_size)) > 0) {
		for (ssize_t i = 0; i < n; ++i) {
			if (i == 0 || buf[i - 1] == '\0') {
				entry_start = &buf[i];
				if ((size_t)(n - i) >= name_len &&
					strncmp(entry_start, name, name_len) == 0 &&
					entry_start[name_len] == '=') {

					char *value = strdup(entry_start + name_len + 1);
					free(buf);
					close(fd);
					return value;
				}
			}
		}
	}
	free(buf);
	close(fd);
	return NULL;
}

static int scroll_view_get_env(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		lua_pushnil(L);
		return 1;
	}
	const char *var = lua_tostring(L, 2);
	struct sway_view *view = lua_to_view(L, 1);
	if (!var || !view) {
		lua_pushnil(L);
		return 1;
	}
	char *env = get_env_from_proc(view->pid, var);
	if (env == NULL) {
		lua_pushnil(L);
	} else {
		lua_pushstring(L, env);
		free(env);
	}
	return 1;
}

static pid_t get_parent_pid(pid_t pid) {
	unsigned int v = 0;
	FILE *f;
	char buf[256];
	snprintf(buf, sizeof(buf) - 1, "/proc/%u/stat", (unsigned) pid);
	if (!(f = fopen(buf, "r")))
		return 0;
	fscanf(f, "%*u %*s %*c %u", &v);
	fclose(f);
	return (pid_t) v;
}

static bool find_pid(struct sway_container *container, void *data) {
	pid_t *pid = data;
	return (container->view && container->view->pid == *pid);
}

static int scroll_view_get_parent_view(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	pid_t pid = view->pid;
	struct sway_container *container = NULL;
	while (true) {
		pid = get_parent_pid(pid);
		if (pid == 0) {
			break;
		}
		// Search for a view with pid
		container = root_find_container(find_pid, &pid);
		if (container) {
			break;
		}
	};
	lua_push_node(L, (container && container->view) ? &container->node : NULL);
	return 1;
}

static int scroll_view_get_urgent(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushboolean(L, view_is_urgent(view));
	return 1;
}

static int scroll_view_set_urgent(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		return 0;
	}
	bool urgent = lua_toboolean(L, 2);
	struct sway_view *view = lua_to_view(L, 1);
	if (view) {
		view_set_urgent(view, urgent);
		lua_flush_events();
	}
	return 0;
}

static int scroll_view_get_shell(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	const char *shell = view_get_shell(view);
	lua_pushstring(L, shell);
	return 1;
}

static int scroll_view_get_tag(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (!view) {
		lua_pushnil(L);
		return 1;
	}
	const char *tag = view_get_tag(view);
	if (tag) {
		lua_pushstring(L, tag);
	} else {
		lua_pushnil(L);
	}
	return 1;
}

static int scroll_view_close(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		return 0;
	}
	struct sway_view *view = lua_to_view(L, -1);
	if (view) {
		view_close(view);
	}
	return 0;
}

static int scroll_container_set_focus(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		return 0;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		return 0;
	}
	struct sway_seat *seat = input_manager_current_seat();
	seat_set_focus_container(seat, container);
	seat_consider_warp_to_focus(seat);
	lua_flush_events();
	return 0;
}

static int scroll_container_get_workspace(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	lua_push_node(L, (container && container->pending.workspace) ?
			&container->pending.workspace->node : NULL);
	return 1;
}

static int scroll_container_get_marks(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	lua_checkstack(L, container->marks->length + STACK_MIN);
	lua_createtable(L, container->marks->length, 0);
	for (int i = 0; i < container->marks->length; ++i) {
		char *mark = container->marks->items[i];
		lua_pushstring(L, mark);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_container_get_floating(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, container_is_floating(container));
	return 1;
}

static int scroll_container_get_opacity(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnil(L);
		return 1;
	}
	double alpha = container->pending.alpha;
	if (container->animation.a.animating) {
		alpha = container->animation.a.value;
	}
	lua_pushnumber(L, alpha);
	return 1;
}

static int scroll_container_get_sticky(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, container->is_sticky);
	return 1;
}

static int scroll_container_get_floating_on_top(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, container->floating_on_top);
	return 1;
}

static int scroll_container_get_scratchpad(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, container->scratchpad);
	return 1;
}

static int scroll_container_get_width_fraction(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	lua_pushnumber(L, container->width_fraction);
	return 1;
}

static int scroll_container_get_height_fraction(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	lua_pushnumber(L, container->height_fraction);
	return 1;
}

static int scroll_container_get_width(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	lua_pushnumber(L, container->pending.width);
	return 1;
}

static int scroll_container_get_height(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnumber(L, 0.0);
		return 1;
	}
	lua_pushnumber(L, container->pending.height);
	return 1;
}

static int scroll_container_get_geometry(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 4);
	struct sway_layout_transform transform;
	layout_transform_container_get(container, false, &transform);
	lua_pushnumber(L, layout_transform_x(&transform, container->pending.x));
	lua_setfield(L, -2, "x");
	lua_pushnumber(L, layout_transform_y(&transform, container->pending.y));
	lua_setfield(L, -2, "y");
	lua_pushnumber(L, container->pending.width);
	lua_setfield(L, -2, "width");
	lua_pushnumber(L, container->pending.height);
	lua_setfield(L, -2, "height");
	return 1;
}

static int scroll_container_get_animated_geometry(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 4);
	double lx, ly;
	if (container->scene_tree && wlr_scene_node_coords(&container->scene_tree->node, &lx, &ly)) {
		lua_pushnumber(L, lx);
		lua_setfield(L, -2, "x");
		lua_pushnumber(L, ly);
		lua_setfield(L, -2, "y");
	} else {
		lua_pushnumber(L, container->current.x);
		lua_setfield(L, -2, "x");
		lua_pushnumber(L, container->current.y);
		lua_setfield(L, -2, "y");
	}

	if (animation_animating()) {
		lua_pushnumber(L, container->animation.w.value);
		lua_setfield(L, -2, "width");
		lua_pushnumber(L, container->animation.h.value);
		lua_setfield(L, -2, "height");
	} else {
		lua_pushnumber(L, container->current.width);
		lua_setfield(L, -2, "width");
		lua_pushnumber(L, container->current.height);
		lua_setfield(L, -2, "height");
	}
	return 1;
}

static int scroll_container_get_animated_values(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 4);
	lua_pushnumber(L, container->animation.x.value);
	lua_setfield(L, -2, "x");
	lua_pushnumber(L, container->animation.y.value);
	lua_setfield(L, -2, "y");
	lua_pushnumber(L, container->animation.w.value);
	lua_setfield(L, -2, "width");
	lua_pushnumber(L, container->animation.h.value);
	lua_setfield(L, -2, "height");
	lua_pushboolean(L, container->animation.x.animating ||
		container->animation.y.animating || container->animation.w.animating ||
		container->animation.h.animating);
	lua_setfield(L, -2, "animating");
	return 1;
}

static int scroll_container_get_fullscreen_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushstring(L, "none");
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushstring(L, "none");
		return 1;
	}
	switch (container->pending.fullscreen_mode) {
	case FULLSCREEN_NONE:
		lua_pushstring(L, "none");
		break;
	case FULLSCREEN_WORKSPACE:
		lua_pushstring(L, "workspace");
		break;
	case FULLSCREEN_GLOBAL:
		lua_pushstring(L, "global");
		break;
	}
	return 1;
}

static int scroll_container_get_fullscreen_app_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	switch (container->pending.fullscreen_application) {
	case FULLSCREEN_DISABLED:
		lua_pushstring(L, "disabled");
		break;
	case FULLSCREEN_ENABLED:
		lua_pushstring(L, "enabled");
		break;
	}
	return 1;
}

static int scroll_container_get_fullscreen_view_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	switch (container->pending.fullscreen_container) {
	case FULLSCREEN_DISABLED:
		lua_pushstring(L, "disabled");
		break;
	case FULLSCREEN_ENABLED:
		lua_pushstring(L, "enabled");
		break;
	}
	return 1;
}

static int scroll_container_get_fullscreen_layout_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container) {
		lua_pushstring(L, "disabled");
		return 1;
	}
	switch (container->pending.fullscreen_layout) {
	case FULLSCREEN_DISABLED:
		lua_pushstring(L, "disabled");
		break;
	case FULLSCREEN_ENABLED:
		lua_pushstring(L, "enabled");
		break;
	}
	return 1;
}

static int scroll_container_get_pin_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushstring(L, "none");
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container || !container->pending.workspace) {
		lua_pushstring(L, "none");
		return 1;
	}
	struct sway_workspace *workspace = container->pending.workspace;
	if (workspace->layout.pin.container != container) {
		lua_pushstring(L, "none");
		return 1;
	}
	switch (workspace->layout.pin.pos) {
	case PIN_BEGINNING:
		lua_pushstring(L, "beginning");
		break;
	case PIN_END:
		lua_pushstring(L, "end");
		break;
	}
	return 1;
}

static int scroll_container_get_layout_kind(lua_State *L) {
	struct sway_container *container = lua_gettop(L) ? lua_to_container(L, -1) : NULL;
	lua_pushstring(L, container ? tiler_kind_name(tiler_kind(container)) : NULL);
	return 1;
}

static int scroll_container_get_parent(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	lua_push_node(L, (container && container->pending.parent) ?
			&container->pending.parent->node : NULL);
	return 1;
}

static int scroll_container_get_children(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container || container->pending.children == NULL) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	int len = container->pending.children->length;
	lua_checkstack(L, len + STACK_MIN);
	lua_createtable(L, len, 0);
	for (int i = 0; i < len; ++i) {
		struct sway_container *con = container->pending.children->items[i];
		lua_push_node(L, con ? &con->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static void add_container_views(lua_State *L, struct sway_container *container,
		int *count) {
	if (container->view) {
		lua_push_node(L, &container->node);
		lua_rawseti(L, -2, ++*count);
		return;
	}
	for (int i = 0; i < container->pending.children->length; ++i) {
		add_container_views(L, container->pending.children->items[i], count);
	}
}

static int scroll_container_get_views(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	lua_checkstack(L, STACK_MIN);
	lua_createtable(L, 0, 0);
	if (container) {
		int count = 0;
		add_container_views(L, container, &count);
	}
	return 1;
}

static int scroll_container_get_id(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_container *container = lua_to_container(L, -1);
	lua_push_node(L, container ? &container->node : NULL);
	return 1;
}


static int scroll_workspace_set_focus(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		return 0;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		return 0;
	}
	struct sway_seat *seat = input_manager_current_seat();
	seat_set_focus_workspace(seat, workspace);
	struct sway_node *focus = seat_get_focus_inactive(seat, &workspace->node);
	if (focus != NULL) {
		seat_set_focus(seat, focus);
	}
	seat_consider_warp_to_focus(seat);
	lua_flush_events();
	return 0;
}

static int scroll_workspace_get_name(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	// Instead of querying the node using lua_to_node(), as usual, we access
	// the node by id directly, in case the workspace is being destroyed,
	// because we still want to be able to return the name of a destroying
	// workspace
	struct sway_node *node = lua_isinteger(L, -1) ?
		node_by_id(lua_tointeger(L, -1)) : NULL;
	if (!node || node->type != N_WORKSPACE) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, node->sway_workspace->name);
	return 1;
}

static int scroll_workspace_get_tiling(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace || workspace->tiling->length == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	lua_checkstack(L, workspace->tiling->length + STACK_MIN);
	lua_createtable(L, workspace->tiling->length, 0);
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *container = workspace->tiling->items[i];
		lua_push_node(L, container ? &container->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_workspace_get_floating(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace || workspace->floating->length == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	lua_checkstack(L, workspace->floating->length + STACK_MIN);
	lua_createtable(L, workspace->floating->length, 0);
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *container = workspace->floating->items[i];
		lua_push_node(L, container ? &container->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_workspace_get_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	lua_newtable(L);
	enum sway_container_layout mode = layout_modifiers_get_mode(workspace);
	switch (mode) {
	case L_NONE:
		lua_pushstring(L, "none");
		break;
	case L_HORIZ:
		lua_pushstring(L, "horizontal");
		break;
	case L_VERT:
		lua_pushstring(L, "vertical");
		break;
	}
	lua_setfield(L, -2, "mode");

	enum sway_layout_insert insert = layout_modifiers_get_insert(workspace);
	switch (insert) {
	case INSERT_BEFORE:
		lua_pushstring(L, "before");
		break;
	case INSERT_AFTER:
		lua_pushstring(L, "after");
		break;
	case INSERT_BEGINNING:
		lua_pushstring(L, "beginning");
		break;
	case INSERT_END:
		lua_pushstring(L, "end");
		break;
	}
	lua_setfield(L, -2, "insert");

	enum sway_layout_fit fit = layout_modifiers_get_fit(workspace);
	switch (fit) {
	case FIT_NONE:
		lua_pushstring(L, "nofit");
		break;
	case FIT_SPLIT:
		lua_pushstring(L, "fitsplit");
		break;
	case FIT_FRACTION:
		lua_pushstring(L, "fitfraction");
		break;
	}
	lua_setfield(L, -2, "fit");

	enum sway_layout_reorder reorder = layout_modifiers_get_reorder(workspace);
	switch (reorder) {
	case REORDER_AUTO:
		lua_pushstring(L, "auto");
		break;
	case REORDER_LAZY:
		lua_pushstring(L, "lazy");
		break;
	}
	lua_setfield(L, -2, "reorder");

	lua_pushboolean(L, layout_modifiers_get_focus(workspace) ? 1 : 0);
	lua_setfield(L, -2, "focus");

	lua_pushboolean(L, layout_modifiers_get_center_horizontal(workspace) ? 1 : 0);
	lua_setfield(L, -2, "center_horizontal");
	
	lua_pushboolean(L, layout_modifiers_get_center_vertical(workspace) ? 1 : 0);
	lua_setfield(L, -2, "center_vertical");

	lua_pushboolean(L, layout_modifiers_get_floating(workspace) ? 1 : 0);
	lua_setfield(L, -2, "floating");

	lua_pushboolean(L, layout_modifiers_get_infinite(workspace) ? 1 : 0);
	lua_setfield(L, -2, "infinite");

	lua_pushstring(L, tiler_kind_name(layout_modifiers_get_layout(workspace)));
	lua_setfield(L, -2, "layout");

	return 1;
}

static int scroll_workspace_set_mode(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		return 0;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, 1);
	if (!workspace) {
		return 0;
	}
	if (lua_getfield(L, 2, "mode") == LUA_TSTRING) {
		const char *mode = lua_tostring(L, 3);
		if (strcmp(mode, "vertical") == 0) {
			layout_modifiers_set_mode(workspace, L_VERT);
		} else if (strcmp(mode, "horizontal") == 0) {
			layout_modifiers_set_mode(workspace, L_HORIZ);
		}
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "insert") == LUA_TSTRING) {
		const char *mode = lua_tostring(L, 3);
		if (strcmp(mode, "before") == 0) {
			layout_modifiers_set_insert(workspace, INSERT_BEFORE);
		} else if (strcmp(mode, "after") == 0) {
			layout_modifiers_set_insert(workspace, INSERT_AFTER);
		} else if (strcmp(mode, "beginning") == 0) {
			layout_modifiers_set_insert(workspace, INSERT_BEGINNING);
		} else if (strcmp(mode, "end") == 0) {
			layout_modifiers_set_insert(workspace, INSERT_END);
		}
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "fit") == LUA_TSTRING) {
		const char *mode = lua_tostring(L, 3);
		if (strcmp(mode, "nofit") == 0) {
			layout_modifiers_set_fit(workspace, FIT_NONE);
		} else if (strcmp(mode, "fitsplit") == 0) {
			layout_modifiers_set_fit(workspace, FIT_SPLIT);
		} else if (strcmp(mode, "fitfraction") == 0) {
			layout_modifiers_set_fit(workspace, FIT_FRACTION);
		}
	}
	lua_pop(L, 1);
	
	if (lua_getfield(L, 2, "reorder") == LUA_TSTRING) {
		const char *mode = lua_tostring(L, 3);
		if (strcmp(mode, "auto") == 0) {
			layout_modifiers_set_reorder(workspace, REORDER_AUTO);
		} else if (strcmp(mode, "lazy") == 0) {
			layout_modifiers_set_reorder(workspace, REORDER_LAZY);
		}
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "focus") == LUA_TBOOLEAN) {
		layout_modifiers_set_focus(workspace, lua_toboolean(L, 3));
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "center_horizontal") == LUA_TBOOLEAN) {
		layout_modifiers_set_center_horizontal(workspace, lua_toboolean(L, 3));
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "center_vertical") == LUA_TBOOLEAN) {
		layout_modifiers_set_center_vertical(workspace, lua_toboolean(L, 3));
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "floating") == LUA_TBOOLEAN) {
		layout_modifiers_set_floating(workspace, lua_toboolean(L, 3));
	}
	lua_pop(L, 1);

	if (lua_getfield(L, 2, "infinite") == LUA_TBOOLEAN) {
		layout_modifiers_set_infinite(workspace, lua_toboolean(L, 3));
	}
	lua_pop(L, 1);

	enum sway_layout_kind kind;
	if (lua_getfield(L, 2, "layout") == LUA_TSTRING &&
			tiler_kind_parse(lua_tostring(L, 3), &kind)) {
		layout_modifiers_set_layout(workspace, kind);
	}
	lua_pop(L, 1);

	return 0;
}

static int scroll_workspace_get_layout_type(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		lua_pushnil(L);
		return 1;
	}
	enum sway_container_layout type = layout_get_type(workspace);
	switch (type) {
	case L_HORIZ:
		lua_pushstring(L, "horizontal");
		break;
	case L_VERT:
		lua_pushstring(L, "vertical");
		break;
	default:
		lua_pushnil(L);
		break;
	}
	return 1;
}

static int scroll_workspace_set_layout_type(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 2) {
		return 0;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, 1);
	if (!workspace) {
		return 0;
	}
	const char *layout = luaL_checkstring(L, 2);
	if (strcmp(layout, "horizontal") == 0) {
		layout_set_type(workspace, L_HORIZ);
	} else if (strcmp(layout, "vertical") == 0) {
		layout_set_type(workspace, L_VERT);
	}
	return 0;
}

static int scroll_workspace_get_width(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, workspace->width);
	return 1;
}

static int scroll_workspace_get_height(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushinteger(L, workspace->height);
	return 1;
}

static int scroll_workspace_get_output(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	lua_push_node(L, (workspace && workspace->output) ? &workspace->output->node : NULL);
	return 1;
}

static int scroll_workspace_get_pin(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	lua_push_node(L, (workspace && workspace->layout.pin.container) ?
			&workspace->layout.pin.container->node : NULL);
	return 1;
}

static int scroll_workspace_get_special(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_workspace *workspace = lua_to_workspace(L, -1);
	if (!workspace) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushboolean(L, workspace->special);
	return 1;
}

static int scroll_scratchpad_get_containers(lua_State *L) {
	lua_checkstack(L, root->scratchpad->length + STACK_MIN);
	lua_createtable(L, root->scratchpad->length, 0);
	for (int i = 0; i < root->scratchpad->length; ++i) {
		struct sway_container *container = root->scratchpad->items[i];
		lua_push_node(L, container ? &container->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_scratchpad_show(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		return 0;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container || !container->scratchpad) {
		return 0;
	}
	root_scratchpad_show(container);
	seat_consider_warp_to_focus(input_manager_current_seat());
	lua_flush_events();
	return 0;
}

static int scroll_scratchpad_hide(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		return 0;
	}
	struct sway_container *container = lua_to_container(L, -1);
	if (!container || !container->scratchpad) {
		return 0;
	}
	root_scratchpad_hide(container);
	seat_consider_warp_to_focus(input_manager_current_seat());
	lua_flush_events();
	return 0;
}

static int scroll_output_get_active_workspace(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_output *output = lua_to_output(L, -1);
	lua_push_node(L, (output && output->current.active_workspace) ?
			&output->current.active_workspace->node : NULL);
	return 1;
}

static void lua_push_box(lua_State *L, const struct wlr_box *box) {
	lua_createtable(L, 0, 4);
	lua_pushinteger(L, box->x);
	lua_setfield(L, -2, "x");
	lua_pushinteger(L, box->y);
	lua_setfield(L, -2, "y");
	lua_pushinteger(L, box->width);
	lua_setfield(L, -2, "width");
	lua_pushinteger(L, box->height);
	lua_setfield(L, -2, "height");
}

static int scroll_output_get_virtual_outputs(lua_State *L) {
	int argc = lua_gettop(L);
	struct sway_output *output = argc ? lua_to_output(L, -1) : NULL;
	lua_createtable(L, 0, 0);
	if (!output || !output->virtual_outputs) {
		return 1;
	}

	struct sway_virtual_output *active = output_virtual_outputs_get_active(output);
	int count = 0;
	for (int i = 0; i < output->virtual_outputs->length; ++i) {
		struct sway_virtual_output *vo = output->virtual_outputs->items[i];
		if (!vo || vo->children[0]) {
			continue;
		}
		int nworkspaces = vo->workspaces ? vo->workspaces->length : 0;
		if (!lua_checkstack(L, STACK_MIN + 8)) {
			break;
		}

		lua_createtable(L, 0, 10);
		lua_pushstring(L, vo->name ? vo->name : "");
		lua_setfield(L, -2, "name");
		lua_pushboolean(L, virtual_output_is_visible(vo));
		lua_setfield(L, -2, "visible");
		lua_pushboolean(L, vo == active);
		lua_setfield(L, -2, "active");

		lua_push_box(L, &vo->output_area);
		lua_setfield(L, -2, "rect");
		lua_push_box(L, &vo->split_area);
		lua_setfield(L, -2, "split_rect");
		lua_push_box(L, &vo->usable_area);
		lua_setfield(L, -2, "usable_rect");

		struct sway_workspace *active_ws =
			virtual_output_get_active_workspace(vo);
		lua_push_node(L, active_ws ? &active_ws->node : NULL);
		lua_setfield(L, -2, "active_workspace");

		// As in the rest of the Lua API, workspaces are returned as node IDs.
		lua_createtable(L, nworkspaces, 0);
		int n = 0;
		for (int j = 0; j < nworkspaces; ++j) {
			struct sway_workspace *ws = vo->workspaces->items[j];
			if (!ws) {
				continue;
			}
			lua_push_node(L, &ws->node);
			lua_rawseti(L, -2, ++n);
		}
		lua_setfield(L, -2, "workspaces");

		lua_createtable(L, nworkspaces, 0);
		n = 0;
		for (int j = 0; j < nworkspaces; ++j) {
			struct sway_workspace *ws = vo->workspaces->items[j];
			if (!ws) {
				continue;
			}
			lua_pushstring(L, ws->name ? ws->name : "");
			lua_rawseti(L, -2, ++n);
		}
		lua_setfield(L, -2, "workspace_names");

		lua_pushboolean(L, output->maximize_virtual_output);
		lua_setfield(L, -2, "maximized");

		lua_rawseti(L, -2, ++count);
	}
	return 1;
}

static int scroll_output_get_enabled(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushboolean(L, 0);
		return 1;
	}
	struct sway_output *output = lua_to_output(L, -1);
	if (!output) {
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, output->enabled);
	return 1;
}

static int scroll_output_get_name(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_output *output = lua_to_output(L, -1);
	if (!output) {
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, output->wlr_output->name);
	return 1;
}

static int scroll_output_get_workspaces(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc == 0) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	struct sway_output *output = lua_to_output(L, -1);
	if (!output) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	lua_checkstack(L, output->workspaces->length + STACK_MIN);
	lua_createtable(L, output->workspaces->length, 0);
	for (int i = 0; i < output->workspaces->length; ++i) {
		struct sway_workspace *workspace = output->workspaces->items[i];
		lua_push_node(L, workspace ? &workspace->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_root_get_outputs(lua_State *L) {
	lua_checkstack(L, root->outputs->length + STACK_MIN);
	lua_createtable(L, root->outputs->length, 0);
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		lua_push_node(L, output ? &output->node : NULL);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_root_get_spaces(lua_State *L) {
	lua_checkstack(L, STACK_MIN);
	lua_createtable(L, root->spaces->length, 0);
	for (int i = 0; i < root->spaces->length; ++i) {
		struct sway_space *space = root->spaces->items[i];
		lua_pushstring(L, space->name);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int scroll_space_get(lua_State *L) {
	int argc = lua_gettop(L);
	const char *name = argc > 0 ? lua_tostring(L, -1) : NULL;
	struct sway_space *space = name ? space_find(name) : NULL;
	if (!space) {
		lua_pushnil(L);
		return 1;
	}
	// Use the same description as IPC GET_SPACES, so both always match.
	json_object *obj = ipc_json_describe_space(space);
	json_to_lua(L, obj);
	json_object_put(obj);
	return 1;
}

static int scroll_space_get_json(lua_State *L) {
	int argc = lua_gettop(L);
	const char *name = argc > 0 ? lua_tostring(L, -1) : NULL;
	struct sway_space *space = name ? space_find(name) : NULL;
	if (!space) {
		lua_pushnil(L);
		return 1;
	}
	json_object *obj = ipc_json_describe_space(space);
	lua_pushstring(L, json_object_to_json_string(obj));
	json_object_put(obj);
	return 1;
}

// The callbacks of an event, or NULL if there is no such event
static list_t *event_callbacks(const char *event) {
	const struct {
		const char *event;
		list_t *callbacks;
	} events[] = {
		{ "view_map", config->lua.cbs_view_map },
		{ "view_unmap", config->lua.cbs_view_unmap },
		{ "view_urgent", config->lua.cbs_view_urgent },
		{ "view_focus", config->lua.cbs_view_focus },
		{ "view_float", config->lua.cbs_view_float },
		{ "workspace_create", config->lua.cbs_workspace_create },
		{ "workspace_focus", config->lua.cbs_workspace_focus },
		{ "ipc_view", config->lua.cbs_ipc_view },
		{ "ipc_workspace", config->lua.cbs_ipc_workspace },
		{ "jump_end", config->lua.cbs_jump_end },
		{ "command_end", config->lua.cbs_command_end },
	};
	for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); ++i) {
		if (strcmp(event, events[i].event) == 0) {
			return events[i].callbacks;
		}
	}
	return NULL;
}

// local id = scroll.add_callback(event, on_create, data)
static int scroll_add_callback(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 3) {
		lua_pushnil(L);
		return 1;
	}
	struct sway_lua_closure *closure = malloc(sizeof(struct sway_lua_closure));
	closure->cb_data = luaL_ref(L, LUA_REGISTRYINDEX);
	closure->cb_function = luaL_ref(L, LUA_REGISTRYINDEX);
	list_t *callbacks = event_callbacks(luaL_checkstring(L, 1));
	if (!callbacks) {
		free(closure);
		lua_pushnil(L);
		return 1;
	}
	list_add(callbacks, closure);
	lua_pushlightuserdata(L, closure);
	return 1;
}

//scroll.remove_callback(id)
static int scroll_remove_callback(lua_State *L) {
	int argc = lua_gettop(L);
	if (argc < 1) {
		return 0;
	}
	struct sway_lua_closure *closure = lua_touserdata(L, 1);
	for (int i = 0; i < config->lua.cbs_view_map->length; ++i) {
		if (config->lua.cbs_view_map->items[i] == closure) {
			list_del(config->lua.cbs_view_map, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_view_unmap->length; ++i) {
		if (config->lua.cbs_view_unmap->items[i] == closure) {
			list_del(config->lua.cbs_view_unmap, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_view_urgent->length; ++i) {
		if (config->lua.cbs_view_urgent->items[i] == closure) {
			list_del(config->lua.cbs_view_urgent, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_view_focus->length; ++i) {
		if (config->lua.cbs_view_focus->items[i] == closure) {
			list_del(config->lua.cbs_view_focus, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_view_float->length; ++i) {
		if (config->lua.cbs_view_float->items[i] == closure) {
			list_del(config->lua.cbs_view_float, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_workspace_create->length; ++i) {
		if (config->lua.cbs_workspace_create->items[i] == closure) {
			list_del(config->lua.cbs_workspace_create, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_workspace_focus->length; ++i) {
		if (config->lua.cbs_workspace_focus->items[i] == closure) {
			list_del(config->lua.cbs_workspace_focus, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_ipc_view->length; ++i) {
		if (config->lua.cbs_ipc_view->items[i] == closure) {
			list_del(config->lua.cbs_ipc_view, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_ipc_workspace->length; ++i) {
		if (config->lua.cbs_ipc_workspace->items[i] == closure) {
			list_del(config->lua.cbs_ipc_workspace, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_jump_end->length; ++i) {
		if (config->lua.cbs_jump_end->items[i] == closure) {
			list_del(config->lua.cbs_jump_end, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	for (int i = 0; i < config->lua.cbs_command_end->length; ++i) {
		if (config->lua.cbs_command_end->items[i] == closure) {
			list_del(config->lua.cbs_command_end, i);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_function);
			luaL_unref(config->lua.state, LUA_REGISTRYINDEX, closure->cb_data);
			free(closure);
			return 0;
		}
	}
	return 0;
}

static int scroll_animating(lua_State *L) {
	lua_pushboolean(L, animation_animating());
	return 1;
}

static int scroll_pending_transactions(lua_State *L) {
	bool pending = server.queued_transaction != NULL || server.pending_transaction != NULL ||
			server.dirty_nodes->length > 0;
	lua_pushboolean(L, pending);
	return 1;
}

// Module functions
/* clang-format off */
static luaL_Reg const scroll_lib[] = {
	{ "log", scroll_log },
	{ "log_get_verbosity", scroll_log_get_verbosity },
	{ "log_set_verbosity", scroll_log_set_verbosity },
	{ "state_set_value", scroll_state_set_value },
	{ "state_get_value", scroll_state_get_value },
	{ "ipc_send", scroll_ipc_send },
	{ "json_to_lua", scroll_json_to_lua },
	{ "lua_to_json", scroll_lua_to_json },
	{ "animations_get_enabled", scroll_animations_get_enabled },
	{ "animations_set_enabled", scroll_animations_set_enabled },
	{ "exec_process", scroll_exec_process },
	{ "command", scroll_command },
	{ "node_get_type", scroll_node_get_type },
	{ "focused_view", scroll_focused_view },
	{ "focused_container", scroll_focused_container },
	{ "context_container", scroll_context_container },
	{ "focused_workspace", scroll_focused_workspace },
	{ "urgent_view", scroll_urgent_view },
	{ "view_mapped", scroll_view_mapped },
	{ "view_get_container", scroll_view_get_container },
	{ "view_get_app_id", scroll_view_get_app_id },
	{ "view_get_class", scroll_view_get_class },
	{ "view_get_title", scroll_view_get_title },
	{ "view_get_pid", scroll_view_get_pid },
	{ "view_get_env", scroll_view_get_env },
	{ "view_get_parent_view", scroll_view_get_parent_view },
	{ "view_get_urgent", scroll_view_get_urgent },
	{ "view_set_urgent", scroll_view_set_urgent },
	{ "view_get_shell", scroll_view_get_shell },
	{ "view_get_tag", scroll_view_get_tag },
	{ "view_close", scroll_view_close },
	{ "container_set_focus", scroll_container_set_focus },
	{ "container_get_workspace", scroll_container_get_workspace },
	{ "container_get_marks", scroll_container_get_marks },
	{ "container_get_floating", scroll_container_get_floating },
	{ "container_get_opacity", scroll_container_get_opacity },
	{ "container_get_sticky", scroll_container_get_sticky },
	{ "container_get_floating_on_top", scroll_container_get_floating_on_top },
	{ "container_get_scratchpad", scroll_container_get_scratchpad },
	{ "container_get_width_fraction", scroll_container_get_width_fraction },
	{ "container_get_height_fraction", scroll_container_get_height_fraction },
	{ "container_get_width", scroll_container_get_width },
	{ "container_get_height", scroll_container_get_height },
	{ "container_get_geometry", scroll_container_get_geometry },
	{ "container_get_animated_geometry", scroll_container_get_animated_geometry },
	{ "container_get_animated_values", scroll_container_get_animated_values },
	{ "container_get_fullscreen_mode", scroll_container_get_fullscreen_mode },
	{ "container_get_fullscreen_app_mode", scroll_container_get_fullscreen_app_mode },
	{ "container_get_fullscreen_view_mode", scroll_container_get_fullscreen_view_mode },
	{ "container_get_fullscreen_layout_mode", scroll_container_get_fullscreen_layout_mode },
	{ "container_get_pin_mode", scroll_container_get_pin_mode },
	{ "container_get_layout_kind", scroll_container_get_layout_kind },
	{ "container_get_parent", scroll_container_get_parent },
	{ "container_get_children", scroll_container_get_children },
	{ "container_get_views", scroll_container_get_views },
	{ "container_get_id", scroll_container_get_id },
	{ "workspace_set_focus", scroll_workspace_set_focus },
	{ "workspace_get_name", scroll_workspace_get_name },
	{ "workspace_get_tiling", scroll_workspace_get_tiling },
	{ "workspace_get_floating", scroll_workspace_get_floating },
	{ "workspace_get_mode", scroll_workspace_get_mode },
	{ "workspace_set_mode", scroll_workspace_set_mode },
	{ "workspace_get_layout_type", scroll_workspace_get_layout_type },
	{ "workspace_set_layout_type", scroll_workspace_set_layout_type },
	{ "workspace_get_width", scroll_workspace_get_width },
	{ "workspace_get_height", scroll_workspace_get_height },
	{ "workspace_get_output", scroll_workspace_get_output },
	{ "workspace_get_pin", scroll_workspace_get_pin },
	{ "workspace_get_special", scroll_workspace_get_special },
	{ "output_get_enabled", scroll_output_get_enabled },
	{ "output_get_name", scroll_output_get_name },
	{ "output_get_active_workspace", scroll_output_get_active_workspace },
	{ "output_get_virtual_outputs", scroll_output_get_virtual_outputs },
	{ "output_get_workspaces", scroll_output_get_workspaces },
	{ "root_get_outputs", scroll_root_get_outputs },
	{ "root_get_spaces", scroll_root_get_spaces },
	{ "space_get", scroll_space_get },
	{ "space_get_json", scroll_space_get_json },
	{ "scratchpad_get_containers", scroll_scratchpad_get_containers },
	{ "scratchpad_show", scroll_scratchpad_show },
	{ "scratchpad_hide", scroll_scratchpad_hide },
	{ "add_callback", scroll_add_callback },
	{ "remove_callback", scroll_remove_callback },
	{ "animating", scroll_animating },
	{ "pending_transactions", scroll_pending_transactions },
	{ NULL, NULL }
};
/* clang-format on */

// Module Loader
int luaopen_scroll(lua_State *L) {
	luaL_newlib(L, scroll_lib);
	return 1;
}

// Lua callbacks can run any command, and a command may change the tree and
// commit transactions, freeing nodes that were destroyed. C callers may be
// keeping pointers to nodes and expect the tree to stay as it was, so the
// callbacks are queued until it is safe to execute them either by forcing
// lua_flush_events(), or within the event loop when the compositor is not
// running any operation.
struct sway_lua_event {
	const char *name;
	int nnodes;
	struct sway_node *nodes[2];	// referenced, NULL is nil
	char *change;
};

// Events that the callbacks of a flush can cause
#define LUA_EVENTS_MAX 256

static list_t *pending_events = NULL;
// Enabled while there are events waiting
static struct wl_event_source *flush_source = NULL;

static void arrange_after_callbacks(struct sway_node *node) {
	struct sway_workspace *workspace = NULL;
	if (node && node->type == N_WORKSPACE) {
		workspace = node->sway_workspace;
	} else if (node && node->type == N_CONTAINER) {
		workspace = node->sway_container->pending.workspace;
	}
	if (workspace && !workspace->node.destroying) {
		arrange_workspace(workspace);
	}
}

// Commands and API functions run from a callback flush when they end
static int flush_depth = 0;

void lua_flush_earlier_events(void) {
	if (flush_depth == 0) {
		lua_flush_events();
	}
}

void lua_flush_events(void) {
	static int first = 0, budget = 0;
	if (!pending_events) {
		return;
	}
	const int begin = first;
	if (flush_depth++ == 0) {
		// Avoid infinite ping-pong on a script error
		budget = pending_events->length + LUA_EVENTS_MAX;
	}
	for (int i = begin; i < pending_events->length; ++i) {
		struct sway_lua_event *event = pending_events->items[i];
		if (budget > 0) {
			--budget;
			first = pending_events->length;
			lua_State *L = config->lua.state;
			lua_checkstack(L, STACK_MIN);
			for (int n = 0; n < event->nnodes; ++n) {
				lua_push_node(L, event->nodes[n]);
			}
			if (event->change) {
				lua_pushstring(L, event->change);
			}
			call_callbacks(L, event_callbacks(event->name),
				event->nnodes + (event->change ? 1 : 0));
			for (int n = 0; n < event->nnodes; ++n) {
				arrange_after_callbacks(event->nodes[n]);
			}
		} else if (budget-- == 0) {
			sway_log(SWAY_ERROR, "Lua callbacks keep causing events, "
				"dropping them");
		}
		for (int n = 0; n < event->nnodes; ++n) {
			if (event->nodes[n]) {
				node_unref(event->nodes[n]);
			}
		}
		free(event->change);
		free(event);
	}
	pending_events->length = first = begin;
	--flush_depth;
}

static int handle_flush(int fd, uint32_t mask, void *data) {
	wl_event_source_fd_update(flush_source, 0);
	lua_flush_events();
	transaction_commit_dirty();
	return 0;
}

static void queue_event(const char *name, int nnodes, struct sway_node *first,
		struct sway_node *second, const char *change) {
	if (event_callbacks(name)->length == 0) {
		return;
	}
	struct sway_lua_event *event = calloc(1, sizeof(struct sway_lua_event));
	if (!event) {
		sway_log(SWAY_ERROR, "Unable to allocate a Lua event");
		return;
	}
	event->name = name;
	event->nnodes = nnodes;
	event->nodes[0] = first;
	event->nodes[1] = second;
	for (int n = 0; n < nnodes; ++n) {
		// Reference the nodes in case they are destroyed, to avoid freeing
		// their memory
		if (event->nodes[n]) {
			node_ref(event->nodes[n]);
		}
	}
	event->change = change ? strdup(change) : NULL;
	if (!pending_events) {
		pending_events = create_list();
	}
	list_add(pending_events, event);
	if (!flush_source && server.wl_event_loop) {
		const int fd = eventfd(1, EFD_CLOEXEC);
		flush_source = wl_event_loop_add_fd(server.wl_event_loop, fd, 0,
			handle_flush, NULL);
		close(fd);
	}
	if (flush_source) {
		wl_event_source_fd_update(flush_source, WL_EVENT_READABLE);
	}
}

static struct sway_node *view_node(struct sway_view *view) {
	return (view && view->container) ? &view->container->node : NULL;
}

void lua_execute_view_map_cbs(struct sway_view *view) {
	queue_event("view_map", 1, view_node(view), NULL, NULL);
}

void lua_execute_view_unmap_cbs(struct sway_view *view) {
	queue_event("view_unmap", 1, view_node(view), NULL, NULL);
}

void lua_execute_view_urgent_cbs(struct sway_view *view) {
	queue_event("view_urgent", 1, view_node(view), NULL, NULL);
}

void lua_execute_view_focus_cbs(struct sway_view *view) {
	queue_event("view_focus", 1, view_node(view), NULL, NULL);
}

void lua_execute_view_float_cbs(struct sway_view *view) {
	queue_event("view_float", 1, view_node(view), NULL, NULL);
}

void lua_execute_workspace_create_cbs(struct sway_workspace *workspace) {
	queue_event("workspace_create", 1, workspace ? &workspace->node : NULL,
		NULL, NULL);
}

void lua_execute_workspace_focus_cbs(struct sway_workspace *workspace) {
	queue_event("workspace_focus", 1, workspace ? &workspace->node : NULL,
		NULL, NULL);
}

void lua_execute_ipc_view_cbs(struct sway_view *view, const char *change) {
	if (view) {
		queue_event("ipc_view", 1, view_node(view), NULL, change);
	}
}

void lua_execute_ipc_workspace_cbs(struct sway_workspace *old_ws,
		struct sway_workspace *new_ws, const char *change) {
	queue_event("ipc_workspace", 2, old_ws ? &old_ws->node : NULL,
		new_ws ? &new_ws->node : NULL, change);
}

void lua_execute_jump_end_cbs(struct sway_container *container) {
	queue_event("jump_end", 1, container ? &container->node : NULL, NULL, NULL);
}

static void execute_buffer(json_object *obj, const char *buf) {
	char *buffer = NULL;
	size_t len = 0;
	FILE *old_stdout, *stream = open_memstream(&buffer, &len);
	bool capturing = stream != NULL;
	if (capturing) {
		old_stdout = stdout;
		stdout = stream;
	}

	int top = lua_gettop(config->lua.state);
	int err = lua_pcall(config->lua.state, 0, LUA_MULTRET, 0);

	if (capturing) {
		stdout = old_stdout;
		fflush(stream);
		fclose(stream);
		json_object_object_add(obj, "stdout", json_object_new_string(buffer));
		free(buffer);
	}
	if (err != LUA_OK) {
		const char *msg = lua_tostring(config->lua.state, -1);
		json_object_object_add(obj, "success", json_object_new_boolean(false));
		json_object_object_add(obj, "error",
			json_object_new_string(msg ? msg : "unknown error"));
		lua_pop(config->lua.state, 1);
	} else {
		json_object_object_add(obj, "success", json_object_new_boolean(true));
		int nresults = lua_gettop(config->lua.state) - top + 1;
		json_object *results = json_object_new_array();
		for (int i = 0; i < nresults; ++i) {
			json_object_array_add(results, lua_value_to_json(config->lua.state, top + i));
		}
		lua_settop(config->lua.state, top - 1);
		json_object_object_add(obj, "results", results);
	}
}

json_object *lua_eval(const char *buf) {
	json_object *obj = json_object_new_object();
	char *buffer = format_str("return %s", buf);
	int err = luaL_loadbuffer(config->lua.state, buffer, strlen(buffer), NULL);
	if (err == LUA_OK) {
		execute_buffer(obj, buffer);
	} else {
		lua_pop(config->lua.state, 1);
		err = luaL_loadbuffer(config->lua.state, buf, strlen(buf), NULL);
		if (err != LUA_OK) {
			json_object_object_add(obj, "success", json_object_new_boolean(false));
			json_object_object_add(obj, "error",
				json_object_new_string(lua_tostring(config->lua.state, -1)));
			lua_pop(config->lua.state, 1);
		} else {
			execute_buffer(obj, buf);
		}
	}
	free(buffer);
	return obj;
}
