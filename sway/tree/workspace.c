#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <wlr/types/wlr_ext_workspace_v1.h>
#include "stringop.h"
#include "sway/input/input-manager.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/output.h"
#include "sway/scene_descriptor.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/filter.h"
#include "sway/tree/node.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/desktop/transaction.h"
#include "sway/desktop/animate.h"
#include "list.h"
#include "sway/log.h"
#include "util.h"

static const uint32_t WORKSPACE_CAPABILITIES =
	EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE |
	EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ASSIGN;

static const uint32_t GROUP_CAPABILITIES =
	EXT_WORKSPACE_GROUP_HANDLE_V1_GROUP_CAPABILITIES_CREATE_WORKSPACE;

// Helper to find the output associated with a workspace group.
static struct sway_output *group_to_output(
		struct wlr_ext_workspace_group_handle_v1 *group) {
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *output = root->outputs->items[i];
		if (output->ext_workspace_group == group) {
			return output;
		}
	}
	abort(); // unreachable
}

// Callback for ext-workspace-v1 commit events.
static void handle_commit(struct wl_listener *listener, void *data) {
	struct sway_server *server =
		wl_container_of(listener, server, workspace_manager_v1_commit);
	struct wlr_ext_workspace_v1_commit_event *event = data;

	struct wlr_ext_workspace_v1_request *req, *tmp;
	wl_list_for_each_safe(req, tmp, event->requests, link) {
		switch (req->type) {
		case WLR_EXT_WORKSPACE_V1_REQUEST_ACTIVATE:
			if (req->activate.workspace) {
				workspace_switch(req->activate.workspace->data);
			}
			break;
		case WLR_EXT_WORKSPACE_V1_REQUEST_CREATE_WORKSPACE:;
			struct sway_output *output = group_to_output(req->create_workspace.group);
			sway_assert(output, "NULL output given to create_workspace");

			char *name;
			if (req->create_workspace.name) {
				if (workspace_by_name(req->create_workspace.name)) {
					sway_log(SWAY_ERROR, "Refusing to create workspace with duplicate name.");
					break; // Already exists.
				}
				name = strdup(req->create_workspace.name);
			} else {
				name = workspace_next_name(output->wlr_output->name);
			}

			struct sway_workspace *new_ws = workspace_create(output, name);
			if (new_ws) {
				workspace_switch(new_ws);
			}
			free(name);
			break;
		case WLR_EXT_WORKSPACE_V1_REQUEST_ASSIGN:;
			if (!req->assign.workspace || !req->assign.group) break;

			struct sway_workspace *ws = req->assign.workspace->data;
			struct sway_output *new_output = group_to_output(req->assign.group);
			struct sway_output *old_output = ws->output;
			workspace_move_to_output(ws, new_output);
			arrange_output(old_output);
			arrange_output(new_output);
			break;
		case WLR_EXT_WORKSPACE_V1_REQUEST_DEACTIVATE:
			// Only special workspaces can be deactivated (it hides them)
			if (req->deactivate.workspace) {
				workspace_special_hide(req->deactivate.workspace->data);
			}
			break;
		case WLR_EXT_WORKSPACE_V1_REQUEST_REMOVE:
			break; // No-op.
		}
	}

	transaction_commit_dirty();
}

// Initialize ext-workspace. Must be called once at startup.
bool sway_ext_workspace_init(void) {
	server.workspace_manager_v1 =
		wlr_ext_workspace_manager_v1_create(server.wl_display, 1);
	if (!server.workspace_manager_v1) {
		sway_log(SWAY_ERROR, "Failed to create ext_workspace_manager_v1");
		return false;
	}

	server.workspace_manager_v1_commit.notify = handle_commit;
	wl_signal_add(&server.workspace_manager_v1->events.commit,
		&server.workspace_manager_v1_commit);
	return true;
}

// Must be called whenever an output is enabled.
void sway_ext_workspace_output_enable(struct sway_output *output) {
	if (!output->wlr_output) {
		return;
	}

	output->ext_workspace_group =
		wlr_ext_workspace_group_handle_v1_create(
			server.workspace_manager_v1, GROUP_CAPABILITIES);
	if (!output->ext_workspace_group) {
		sway_log(SWAY_ERROR, "Failed to create workspace group for output '%s'",
			output->wlr_output->name);
		return;
	}

	wlr_ext_workspace_group_handle_v1_output_enter(
		output->ext_workspace_group, output->wlr_output);
}

// Must be called whenever an output is disabled.
void sway_ext_workspace_output_disable(struct sway_output *output) {
	if (!output->ext_workspace_group) {
		return;
	}

	wlr_ext_workspace_group_handle_v1_destroy(output->ext_workspace_group);
	output->ext_workspace_group = NULL;
}

struct workspace_config *workspace_find_config(const char *ws_name) {
	for (int i = 0; i < config->workspace_configs->length; ++i) {
		struct workspace_config *wsc = config->workspace_configs->items[i];
		if (strcmp(wsc->workspace, ws_name) == 0) {
			return wsc;
		}
	}
	return NULL;
}

// Returns the first available output of a list of names, and if it is a virtual
// output, returns it in vo, too
static struct sway_output *first_available_output(list_t *names,
		struct sway_virtual_output **vo) {
	*vo = NULL;
	for (int i = 0; i < names->length; i++) {
		const char *name = names->items[i];
		*vo = virtual_output_by_name(name);
		struct sway_output *output =
			*vo ? (*vo)->output : output_by_name_or_id(name);
		if (output) {
			return output;
		}
	}
	return NULL;
}

struct sway_output *workspace_get_assigned_output(const char *ws_name,
		struct sway_virtual_output **vo) {
	*vo = NULL;
	struct workspace_config *wsc = workspace_find_config(ws_name);
	return wsc ? first_available_output(wsc->outputs, vo) : NULL;
}

struct sway_output *workspace_get_initial_output(const char *name) {
	// Check workspace configs for a workspace<->output pair
	struct sway_virtual_output *vo;
	struct sway_output *output = workspace_get_assigned_output(name, &vo);
	if (output) {
		return output;
	}
	// Otherwise try to put it on the focused output
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *focus = seat_get_focus_inactive(seat, &root->node);
	if (focus && focus->type == N_WORKSPACE) {
		return focus->sway_workspace->output;
	} else if (focus && focus->type == N_CONTAINER) {
		return focus->sway_container->pending.workspace->output;
	}
	// Fallback to the first output or the headless output
	return root->outputs->length ? root->outputs->items[0] : root->fallback_output;
}

struct sway_workspace *workspace_create(struct sway_output *output,
		const char *name) {
	sway_assert(name, "NULL name given to workspace_create");

	struct sway_virtual_output *vo = NULL;
	if (output == NULL) {
		output = workspace_get_assigned_output(name, &vo);
		if (!output) {
			output = workspace_get_initial_output(name);
		}
	}
	// A new workspace of an output goes to its active virtual output
	return workspace_create_in_virtual_output(
			vo ? vo : output_virtual_outputs_get_active(output), name);
}

struct sway_workspace *workspace_create_in_virtual_output(
		struct sway_virtual_output *vo, const char *name) {
	struct sway_output *output = vo->output;
	sway_log(SWAY_DEBUG, "Adding workspace %s for output %s", name, vo->name);

	struct sway_workspace *ws = calloc(1, sizeof(struct sway_workspace));
	if (!ws) {
		sway_log(SWAY_ERROR, "Unable to allocate sway_workspace");
		return NULL;
	}

	const bool special = workspace_name_is_special(name);
	ws->ext_workspace = wlr_ext_workspace_handle_v1_create(
		server.workspace_manager_v1, NULL, WORKSPACE_CAPABILITIES |
		(special ? EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_DEACTIVATE : 0));
	if (!ws->ext_workspace) {
		sway_log(SWAY_ERROR, "Failed to create ext_workspace for '%s'", name);
		free(ws);
		return NULL;
	}
	ws->ext_workspace->data = ws;

	node_init(&ws->node, N_WORKSPACE, ws);
	animated_variable_init(&ws->animation.s, server.animation_manager, 1.0, ANIMATED_VARIABLE_NONE);
	animated_variable_init(&ws->animation.off, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&ws->animation.pan_x, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&ws->animation.pan_y, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);

	bool failed = false;
	ws->layers.tiling = alloc_scene_tree(root->staging, &failed);
	ws->layers.fullscreen = alloc_scene_tree(root->staging, &failed);
	ws->jump.text_tree = alloc_scene_tree(root->staging, &failed);
	ws->jump.name_tree = alloc_scene_tree(root->staging, &failed);
	if (special && !failed) {
		ws->layers.dim = wlr_scene_rect_create(root->staging, 0, 0,
			(float[4]){0.0f, 0.0f, 0.0f, 0.0f});
		failed = !ws->layers.dim || !scene_descriptor_assign(&ws->layers.dim->node,	SWAY_SCENE_DESC_SPECIAL_DIM, ws);
	}

	if (failed) {
		wlr_scene_node_destroy(&ws->layers.tiling->node);
		wlr_scene_node_destroy(&ws->layers.fullscreen->node);
		wlr_scene_node_destroy(&ws->jump.text_tree->node);
		wlr_scene_node_destroy(&ws->jump.name_tree->node);
		if (ws->layers.dim) {
			wlr_scene_node_destroy(&ws->layers.dim->node);
		}
		wlr_ext_workspace_handle_v1_destroy(ws->ext_workspace);
		node_map_remove(&ws->node);
		free(ws);
		return NULL;
	}

	ws->name = strdup(name);
	ws->special = special;
	ws->floating = create_list();
	ws->tiling = create_list();
	ws->output_priority = create_list();

	ws->gaps_outer = config->gaps_outer;
	ws->gaps_inner = config->gaps_inner;
	if (name) {
		struct workspace_config *wsc = workspace_find_config(name);
		if (wsc) {
			if (wsc->gaps_outer.top != INT_MIN) {
				ws->gaps_outer.top = wsc->gaps_outer.top;
			}
			if (wsc->gaps_outer.right != INT_MIN) {
				ws->gaps_outer.right = wsc->gaps_outer.right;
			}
			if (wsc->gaps_outer.bottom != INT_MIN) {
				ws->gaps_outer.bottom = wsc->gaps_outer.bottom;
			}
			if (wsc->gaps_outer.left != INT_MIN) {
				ws->gaps_outer.left = wsc->gaps_outer.left;
			}
			if (wsc->gaps_inner != INT_MIN) {
				ws->gaps_inner = wsc->gaps_inner;
			}

			// Add output priorities
			for (int i = 0; i < wsc->outputs->length; ++i) {
				char *name = wsc->outputs->items[i];
				if (strcmp(name, "*") != 0) {
					list_add(ws->output_priority, strdup(name));
				}
			}
		}
	}

	// If not already added, add the output to the lowest priority
	workspace_output_add_priority(ws, output);

	virtual_output_attach_workspace(vo, ws);
	output_add_workspace(output, ws);
	output_sort_workspaces(output);

	struct wlr_box *area = workspace_get_output_usable_area(ws);
	ws->width = area->width;
	ws->height = area->height;
	ws->x = output->lx + area->x;
	ws->y = output->ly + area->y;
	workspace_add_gaps(ws);

	ws->scale = -1.0;

	wlr_ext_workspace_handle_v1_set_name(ws->ext_workspace, ws->name);
	if (ws->output && ws->output->ext_workspace_group) {
		wlr_ext_workspace_handle_v1_set_group(ws->ext_workspace,
			ws->output->ext_workspace_group);
	}
	wlr_ext_workspace_handle_v1_set_active(ws->ext_workspace,
		workspace_is_visible_settled(ws));
	wlr_ext_workspace_handle_v1_set_hidden(ws->ext_workspace, ws->special);
	layout_init(ws);
	ipc_event_workspace(NULL, ws, "init");
	wl_signal_emit_mutable(&root->events.new_node, &ws->node);
	ipc_event_scroller("new", ws);

	if (layout_overview_workspaces_enabled()) {
		// Re-do workspaces overview when creating a new workspace
		layout_overview_workspaces_recompute_scale();
	}

	// Lua callbacks
	lua_execute_workspace_create_cbs(ws);

	return ws;
}

void workspace_destroy(struct sway_workspace *workspace) {
	if (!sway_assert(workspace->node.destroying,
				"Tried to free workspace which wasn't marked as destroying")) {
		return;
	}
	if (!sway_assert(workspace->node.refs == 0, "Tried to free workspace "
				"which is still referenced")) {
		return;
	}
	animated_variable_release(&workspace->animation.s);
	animated_variable_release(&workspace->animation.off);
	animated_variable_release(&workspace->animation.pan_x);
	animated_variable_release(&workspace->animation.pan_y);
	node_map_remove(&workspace->node);
	wlr_scene_node_info_reset_workspace(&root->root_scene->tree.node, workspace);

	scene_node_disown_children(workspace->layers.tiling);
	scene_node_disown_children(workspace->layers.fullscreen);
	scene_node_disown_children(workspace->jump.text_tree);
	scene_node_disown_children(workspace->jump.name_tree);
	wlr_scene_node_destroy(&workspace->layers.tiling->node);
	wlr_scene_node_destroy(&workspace->layers.fullscreen->node);
	wlr_scene_node_destroy(&workspace->jump.text_tree->node);
	wlr_scene_node_destroy(&workspace->jump.name_tree->node);
	if (workspace->layers.dim) {
		wlr_scene_node_destroy(&workspace->layers.dim->node);
	}

	free(workspace->name);
	free(workspace->representation);
	list_free_items_and_destroy(workspace->output_priority);
	list_free(workspace->floating);
	list_free(workspace->tiling);
	list_free(workspace->current.floating);
	list_free(workspace->current.tiling);
	free(workspace);
}

void workspace_begin_destroy(struct sway_workspace *workspace) {
	if (workspace->node.destroying) {
		return;
	}
	sway_log(SWAY_DEBUG, "Destroying workspace '%s'", workspace->name);
	ipc_event_workspace(NULL, workspace, "empty"); // intentional
	wl_signal_emit_mutable(&workspace->node.events.destroy, &workspace->node);

	wlr_ext_workspace_handle_v1_destroy(workspace->ext_workspace);
	workspace->ext_workspace = NULL;

	if (workspace->layers.dim) {
		wlr_scene_node_set_enabled(&workspace->layers.dim->node, false);
	}

	if (workspace->output) {
		workspace_detach(workspace);
	}
	node_set_dirty(&workspace->node);
	workspace->node.destroying = true;
}

void workspace_consider_destroy(struct sway_workspace *ws) {
	if (layout_overview_workspaces_enabled()) {
		return;
	}

	if (ws->tiling->length || ws->floating->length) {
		return;
	}

	if (ws->output && output_get_active_workspace(ws->output) == ws) {
		return;
	}

	if (workspace_virtual_output_shows(ws)) {
		return;
	}

	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		struct sway_node *node = seat_get_focus_inactive(seat, &root->node);
		if (node == &ws->node) {
			return;
		}
	}

	workspace_begin_destroy(ws);
}

static bool workspace_valid_on_output(struct sway_virtual_output *vo,
		const char *ws_name) {
	if (workspace_name_is_special(ws_name)) {
		return false;
	}
	if (!workspace_find_config(ws_name)) {
		return true;
	}
	// Assigned to the physical output, it can be in any of its virtual outputs
	struct sway_virtual_output *ws_vo;
	return workspace_get_assigned_output(ws_name, &ws_vo) == vo->output &&
		(!ws_vo || ws_vo == vo);
}

static void workspace_name_from_binding(const struct sway_binding * binding,
		struct sway_virtual_output *vo, int *min_order, char **earliest_name) {
	char *cmdlist = strdup(binding->command);
	char *dup = cmdlist;
	char *name = NULL;

	// workspace n
	char *cmd = argsep(&cmdlist, " ", NULL);
	if (cmdlist) {
		name = argsep(&cmdlist, ",;", NULL);
	}

	// TODO: support "move container to workspace" bindings as well

	if (strcmp("workspace", cmd) == 0 && name) {
		char *_target = strdup(name);
		_target = do_var_replacement(_target);
		strip_quotes(_target);
		sway_log(SWAY_DEBUG, "Got valid workspace command for target: '%s'",
				_target);

		// Make sure that the command references an actual workspace
		// not a command about workspaces
		if (strcmp(_target, "next") == 0 ||
				strcmp(_target, "prev") == 0 ||
				strcmp(_target, "next_on_output") == 0 ||
				strcmp(_target, "prev_on_output") == 0 ||
				strcmp(_target, "number") == 0 ||
				strcmp(_target, "back_and_forth") == 0 ||
				strcmp(_target, "current") == 0) {
			free(_target);
			free(dup);
			return;
		}

		// If the command is workspace number <name>, isolate the name
		if (has_prefix(_target, "number ")) {
			size_t length = strlen(_target) - strlen("number ") + 1;
			char *temp = malloc(length);
			strncpy(temp, _target + strlen("number "), length - 1);
			temp[length - 1] = '\0';
			free(_target);
			_target = temp;
			sway_log(SWAY_DEBUG, "Isolated name from workspace number: '%s'", _target);

			// Make sure the workspace number doesn't already exist
			if (isdigit(_target[0]) && workspace_by_number(_target)) {
				free(_target);
				free(dup);
				return;
			}
		}

		// Make sure that the workspace doesn't already exist
		if (workspace_by_name(_target)) {
			free(_target);
			free(dup);
			return;
		}

		// make sure that the workspace can appear on the given
		// output
		if (!workspace_valid_on_output(vo, _target)) {
			free(_target);
			free(dup);
			return;
		}

		if (binding->order < *min_order) {
			*min_order = binding->order;
			free(*earliest_name);
			*earliest_name = _target;
			sway_log(SWAY_DEBUG, "Workspace: Found free name %s", _target);
		} else {
			free(_target);
		}
	}
	free(dup);
}

char *workspace_next_name_in_virtual_output(struct sway_virtual_output *vo) {
	sway_log(SWAY_DEBUG, "Workspace: Generating new workspace name for output %s",
			vo->name);
	// Scan for available workspace names by looking through output-workspace
	// assignments primarily, falling back to bindings and numbers.
	list_t *sources = config->current_mode->sources;

	int order = INT_MAX;
	char *target = NULL;
	for (int m = 0; m < sources->length; ++m) {
		struct sway_mode *mode = sources->items[m];
		for (int i = 0; i < mode->keysym_bindings->length; ++i) {
			workspace_name_from_binding(mode->keysym_bindings->items[i],
					vo, &order, &target);
		}
		for (int i = 0; i < mode->keycode_bindings->length; ++i) {
			workspace_name_from_binding(mode->keycode_bindings->items[i],
					vo, &order, &target);
		}
	}
	for (int i = 0; i < config->workspace_configs->length; ++i) {
		// Unlike with bindings, this does not guarantee order
		const struct workspace_config *wsc = config->workspace_configs->items[i];
		if (workspace_by_name(wsc->workspace)) {
			continue;
		}
		if (workspace_valid_on_output(vo, wsc->workspace)) {
			free(target);
			target = strdup(wsc->workspace);
			break;
		}
	}
	if (target != NULL) {
		return target;
	}
	// As a fall back, use the next available number
	char name[12] = "";
	unsigned int ws_num = 1;
	do {
		snprintf(name, sizeof(name), "%u", ws_num++);
	} while (workspace_by_number(name));
	return strdup(name);
}

char *workspace_next_name(const char *output_name) {
	// A new workspace of an output goes to its active virtual output
	struct sway_virtual_output *vo = output_virtual_outputs_get_active(
			output_by_name_or_id(output_name));
	return vo ? workspace_next_name_in_virtual_output(vo) : NULL;
}

static bool _workspace_by_number(struct sway_workspace *ws, void *data) {
	char *name = data;
	char *ws_name = ws->name;
	while (isdigit(*name)) {
		if (*name++ != *ws_name++) {
			return false;
		}
	}
	return !isdigit(*ws_name);
}

struct sway_workspace *workspace_by_number(const char* name) {
	return root_find_workspace(_workspace_by_number, (void *) name);
}

static bool _workspace_by_name(struct sway_workspace *ws, void *data) {
	return strcasecmp(ws->name, data) == 0;
}

struct sway_workspace *workspace_by_name(const char *name) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *current = seat_get_focused_workspace(seat);
	struct sway_workspace *from = current;
	if (from && from->special && config->workspace_special_next_prev ==
			WORKSPACE_SPECIAL_NEXT_PREV_REGULAR) {
		from = workspace_get_base(from);
	}

	if (from && strcmp(name, "prev") == 0) {
		return workspace_prev(from);
	} else if (from && strcmp(name, "prev_on_output") == 0) {
		return workspace_output_prev(from);
	} else if (from && strcmp(name, "next") == 0) {
		return workspace_next(from);
	} else if (from && strcmp(name, "next_on_output") == 0) {
		return workspace_output_next(from);
	} else if (strcmp(name, "current") == 0) {
		return current;
	} else if (strcasecmp(name, "back_and_forth") == 0) {
		struct sway_seat *seat = input_manager_current_seat();
		if (!seat->prev_workspace_name) {
			return NULL;
		}
		return root_find_workspace(_workspace_by_name,
				(void*)seat->prev_workspace_name);
	} else {
		return root_find_workspace(_workspace_by_name, (void*)name);
	}
}

static int workspace_get_number(struct sway_workspace *workspace) {
	char *endptr = NULL;
	errno = 0;
	long long n = strtoll(workspace->name, &endptr, 10);
	if (errno != 0 || n > INT32_MAX || n < 0 || endptr == workspace->name) {
		n = -1;
	}
	return n;
}

static int workspace_name_cmp(const void *a, const void *b) {
	const struct sway_workspace *first = *(void **)a;
	const struct sway_workspace *second = *(void **)b;
	return strcasecmp(first->name, second->name);
}

static void add_special_workspace(struct sway_workspace *ws, void *data) {
	if (ws->special && !ws->node.destroying) {
		list_add(data, ws);
	}
}

// The special workspace before or after this one, sorted by name. Special
// workspaces have their own sequence, which wraps around.
static struct sway_workspace *workspace_special_sibling(
		struct sway_workspace *workspace, int dir) {
	list_t *specials = create_list();
	root_for_each_workspace(add_special_workspace, specials);
	list_stable_sort(specials, workspace_name_cmp);
	const int index = list_find(specials, workspace);
	struct sway_workspace *sibling = index < 0 ? workspace :
		specials->items[wrap(index + dir, specials->length)];
	list_free(specials);
	return sibling;
}

struct sway_workspace *workspace_prev(struct sway_workspace *workspace) {
	if (workspace->special) {
		return workspace_special_sibling(workspace, -1);
	}
	int n = workspace_get_number(workspace);
	struct sway_workspace *prev = NULL, *last = NULL, *other = NULL;
	bool found = false;
	if (n < 0) {
		// Find the prev named workspace
		int othern = -1;
		for (int i = root->outputs->length - 1; i >= 0; i--) {
			struct sway_output *output = root->outputs->items[i];
			for (int j = output->workspaces->length - 1; j >= 0; j--) {
				struct sway_workspace *ws = output->workspaces->items[j];
				if (ws->special) {
					continue;
				}
				int wsn = workspace_get_number(ws);
				if (!last) {
					// The first workspace in reverse order
					last = ws;
				}
				if (!other || (wsn >= 0 && wsn > othern)) {
					// The last (greatest) numbered workspace.
					other = ws;
					othern = workspace_get_number(other);
				}
				if (ws == workspace) {
					found = true;
				} else if (wsn < 0 && found) {
					// Found a non-numbered workspace before current
					return ws;
				}
			}
		}
	} else {
		// Find the prev numbered workspace
		int prevn = -1, lastn = -1;
		for (int i = root->outputs->length - 1; i >= 0; i--) {
			struct sway_output *output = root->outputs->items[i];
			for (int j = output->workspaces->length - 1; j >= 0; j--) {
				struct sway_workspace *ws = output->workspaces->items[j];
				if (ws->special) {
					continue;
				}
				int wsn = workspace_get_number(ws);
				if (!last || (wsn >= 0 && wsn > lastn)) {
					// The greatest numbered (or last) workspace
					last = ws;
					lastn = workspace_get_number(last);
				}
				if (!other && wsn < 0) {
					// The last named workspace
					other = ws;
				}
				if (wsn < 0) {
					// Haven't reached the numbered workspaces
					continue;
				}
				if (wsn < n && (!prev || wsn > prevn)) {
					// The closest workspace before the current
					prev = ws;
					prevn = workspace_get_number(prev);
				}
			}
		}
	}

	if (!prev) {
		prev = other ? other : last;
	}
	return prev;
}

struct sway_workspace *workspace_next(struct sway_workspace *workspace) {
	if (workspace->special) {
		return workspace_special_sibling(workspace, 1);
	}
	int n = workspace_get_number(workspace);
	struct sway_workspace *next = NULL, *first = NULL, *other = NULL;
	bool found = false;
	if (n < 0) {
		// Find the next named workspace
		int othern = -1;
		for (int i = 0; i < root->outputs->length; i++) {
			struct sway_output *output = root->outputs->items[i];
			for (int j = 0; j < output->workspaces->length; j++) {
				struct sway_workspace *ws = output->workspaces->items[j];
				if (ws->special) {
					continue;
				}
				int wsn = workspace_get_number(ws);
				if (!first) {
					// The first named workspace
					first = ws;
				}
				if (!other || (wsn >= 0 && wsn < othern)) {
					// The first (least) numbered workspace
					other = ws;
					othern = workspace_get_number(other);
				}
				if (ws == workspace) {
					found = true;
				} else if (wsn < 0 && found) {
					// The first non-numbered workspace after the current
					return ws;
				}
			}
		}
	} else {
		// Find the next numbered workspace
		int nextn = -1, firstn = -1;
		for (int i = 0; i < root->outputs->length; i++) {
			struct sway_output *output = root->outputs->items[i];
			for (int j = 0; j < output->workspaces->length; j++) {
				struct sway_workspace *ws = output->workspaces->items[j];
				int wsn = workspace_get_number(ws);
				if (ws->special) {
					continue;
				}
				if (!first || (wsn >= 0 && wsn < firstn)) {
					// The first (or least numbered) workspace
					first = ws;
					firstn = workspace_get_number(first);
				}
				if (!other && wsn < 0) {
					// The first non-numbered workspace
					other = ws;
				}
				if (wsn < 0) {
					// Checked all the numbered workspaces
					break;
				}
				if (n < wsn && (!next || wsn < nextn)) {
					// The first workspace numerically after the current
					next = ws;
					nextn = workspace_get_number(next);
				}
			}
		}
	}

	if (!next) {
		// If there is no next workspace from the same category, return the
		// first from this category.
		next = other ? other : first;
	}
	return next;
}

/**
 * Get the previous or next workspace on the specified virtual output. Virtual
 * outputs are treated like real outputs for this command. Wraps around at the
 * end and beginning if workspace_switch_wrapping is enabled.
 */
static struct sway_workspace *workspace_output_prev_next_impl(
		struct sway_workspace *workspace, int dir) {
	if (!workspace) {
		sway_log(SWAY_DEBUG,
				"No focused workspace to base prev/next on output off of");
		return NULL;
	}
	if (workspace->special) {
		return workspace_special_sibling(workspace, dir);
	}
	struct sway_virtual_output *vo = workspace->virtual_output;
	if (!vo) {
		return NULL;
	}
	// Special workspaces are not part of the sequence, they are sorted after
	// the regular ones
	int length = 0;
	while (length < vo->workspaces->length &&
			!((struct sway_workspace *)vo->workspaces->items[length])->special) {
		++length;
	}

	int index = list_find(vo->workspaces, workspace);
	if (index < 0) {
		index = 0;
	}
	if (config->workspace_next_on_output_create_empty) {
		if (index + dir >= length) {
			return virtual_output_create_workspace(vo);
		}
	}

	if (!length) {
		return virtual_output_create_workspace(vo);
	}
	size_t new_index;
	if (config->workspace_switch_wrapping) {
		new_index = wrap(index + dir, length);
	} else {
		new_index = max(0, min(index + dir, length - 1));
	}
	return vo->workspaces->items[new_index];
}

struct sway_workspace *workspace_output_next(struct sway_workspace *current) {
	return workspace_output_prev_next_impl(current, 1);
}

struct sway_workspace *workspace_output_prev(struct sway_workspace *current) {
	return workspace_output_prev_next_impl(current, -1);
}

struct sway_workspace *workspace_auto_back_and_forth(
		struct sway_workspace *workspace) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *active_ws = NULL;
	struct sway_node *focus = seat_get_focus_inactive(seat, &root->node);
	if (focus && focus->type == N_WORKSPACE) {
		active_ws = focus->sway_workspace;
	} else if (focus && focus->type == N_CONTAINER) {
		active_ws = focus->sway_container->pending.workspace;
	}

	active_ws = workspace_get_base(active_ws);

	if (config->auto_back_and_forth && active_ws && active_ws == workspace &&
			seat->prev_workspace_name) {
		struct sway_workspace *new_ws =
			workspace_by_name(seat->prev_workspace_name);
		workspace = new_ws ?
			new_ws :
			workspace_create(NULL, seat->prev_workspace_name);
	}
	return workspace;
}

// Animated workspace switches

bool workspace_is_panning(struct sway_workspace *ws) {
	return ws->animation.off.animating;
}

double workspace_switch_offset(struct sway_workspace *ws) {
	return ws->animation.off.animating ? ws->animation.off.value : 0.0;
}

void workspace_hide(struct sway_workspace *ws) {
	wlr_scene_node_set_enabled(&ws->layers.tiling->node, false);
	wlr_scene_node_set_enabled(&ws->layers.fullscreen->node, false);
	for (int i = 0; i < ws->current.floating->length; ++i) {
		struct sway_container *floater = ws->current.floating->items[i];
		wlr_scene_node_set_enabled(&floater->scene_tree->node, false);
	}
}

bool workspace_container_visible(struct sway_workspace *workspace,
		struct sway_container *container, bool animated) {
	struct sway_output *output = workspace->output;
	if (!output) {
		return false;
	}
	struct wlr_box *area = workspace_get_output_area(workspace);
	const double min_x = area ? area->x : output->lx;
	const double min_y = area ? area->y : output->ly;
	const double max_x = min_x + (area ? area->width : output->width);
	const double max_y = min_y + (area ? area->height : output->height);
	struct wlr_fbox box;
	layout_container_global_box(container, animated, &box);
	return box.x < max_x && box.x + box.width > min_x &&
		box.y < max_y && box.y + box.height > min_y;
}

static void workspace_visible_extent(struct sway_workspace *workspace,
		list_t *children, double *min_y, double *max_y) {
	if (!workspace->output || children->length == 0) {
		return;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *con = children->items[i];
		if (con->pending.filtered) {
			continue;
		}
		if (container_is_sticky_or_child(con)) {
			continue;
		}
		if (!workspace_container_visible(workspace, con, false)) {
			continue;
		}
		if (con->pending.children) {
			workspace_visible_extent(workspace, con->pending.children, min_y, max_y);
		}
		if (con->pending.parent || container_is_floating(con)) {
			const double gap = layout_transform_workspace_scale(workspace, false) *
				workspace->gaps_inner;
			struct wlr_fbox box;
			layout_container_global_box(con, false, &box);
			const double miny = box.y - gap;
			const double maxy = box.y + box.height + gap;
			if (miny < *min_y) {
				*min_y = miny;
			}
			if (maxy > *max_y) {
				*max_y = maxy;
			}
		}
	}
}

// Set ws's offset from origin to destination. If already animating, keep
// current offset and set the new destination.
static void workspace_switch_set_offset(struct sway_workspace *ws, double origin,
		double destination, struct sway_animation_spec *spec,
		struct sway_animation_group *group) {
	if (!ws || ws->node.destroying) {
		return;
	}
	animated_variable_reset(&ws->animation.off, origin);
	const struct sway_animation_options options = {
		.spec = spec,
		.group = group,
		.clock = output_animation_clock(ws->output),
	};
	animated_variable_set(&ws->animation.off, destination, &options);
}

static bool workspace_switch_down(struct sway_output *output,
		struct sway_workspace *from, struct sway_workspace *to) {
	int f_idx = workspace_get_number(from);
	int t_idx = workspace_get_number(to);
	if (f_idx < 0) {
		if (t_idx < 0) {
			if (from->node.destroying || to->node.destroying) {
				f_idx = list_find(output->current.workspaces, from);
				t_idx = list_find(output->current.workspaces, to);
			} else {
				f_idx = list_find(output->workspaces, from);
				t_idx = list_find(output->workspaces, to);
			}
		} else {
			return false;
		}
	} else if (t_idx < 0) {
		return true;
	}
	return f_idx < t_idx;
}

void workspace_switch_animate(struct sway_output *output,
		struct sway_workspace *from, struct sway_workspace *to,
		struct sway_animation_spec *spec, struct sway_animation_group *group) {
	if (!from || !to || to == from || to->node.destroying ||
			to->output != output) {
		return;
	}
	if (from->virtual_output && from->virtual_output != to->virtual_output) {
		return;
	}
	bool down = workspace_switch_down(output, from, to);
	struct wlr_box *area = workspace_get_output_area(to);
	const int output_height = area ? area->height : output->height;

	double min_y_to = to->y, max_y_to = to->y + to->height;
	workspace_visible_extent(to, to->tiling, &min_y_to, &max_y_to);
	workspace_visible_extent(to, to->floating, &min_y_to, &max_y_to);

	const double from_y = from ? from->y : to->y;
	const int from_height = from ? from->height : to->height;
	double min_y_from = from_y, max_y_from = from_y + from_height;
	if (from) {
		workspace_visible_extent(from, from->tiling, &min_y_from, &max_y_from);
		workspace_visible_extent(from, from->floating, &min_y_from, &max_y_from);
	}

	double delta;
	if (down) {
		delta = output_height + max_y_from - (from_y + from_height)
			+ (from_y - min_y_to);
	} else {
		delta = output_height + max_y_to - (from_y + from_height)
			+ (from_y - min_y_from);
		delta = -delta;
	}

	// The incoming workspace slides from delta into its final position, and
	// the outgoing one slides to -delta.
	workspace_switch_set_offset(to, delta, 0.0, spec, group);
	workspace_switch_set_offset(from, 0.0, -delta, spec, group);
}

static void workspace_consider_destroy_iter(struct sway_workspace *workspace,
		void *data) {
	workspace_consider_destroy(workspace);
}

// Switch the base workspace while there is a visible special workspace
static void workspace_switch_below(struct sway_workspace *workspace) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_virtual_output *vo = workspace->virtual_output;
	struct sway_workspace *special = vo->special;
	struct sway_workspace *old = virtual_output_get_base_workspace(vo);
	struct sway_workspace *focused = seat_get_focused_workspace(seat);
	struct sway_node *focus = seat_get_focus_inactive(seat, &root->node);

	seat_set_raw_focus(seat, &workspace->node);
	if (focused == special && focus) {
		seat_set_raw_focus(seat, &special->node);
		seat_set_raw_focus(seat, focus);
		if (old && old != workspace) {
			free(seat->prev_workspace_name);
			seat->prev_workspace_name = strdup(old->name);
			ipc_event_workspace(old, workspace, "focus");
		}
	} else {
		seat_set_focus(seat, seat_get_focus_inactive(seat, &special->node));
	}

	if (old && old != workspace) {
		wlr_ext_workspace_handle_v1_set_active(old->ext_workspace,
			workspace_is_visible_settled(old));
		wlr_ext_workspace_handle_v1_set_active(workspace->ext_workspace,
			workspace_is_visible_settled(workspace));
		if (!layout_overview_workspaces_enabled() && animation_enabled() &&
				animation_type_enabled(ANIMATION_WORKSPACE_SWITCH)) {
			transaction_set_animation(ANIMATION_WORKSPACE_SWITCH);
			workspace->output->workspace_switch_animated = true;
		}
		node_set_dirty(&old->node);
	}
	node_set_dirty(&workspace->output->node);
	arrange_workspace(workspace);
	root_for_each_workspace(workspace_consider_destroy_iter, NULL);
}

bool workspace_switch(struct sway_workspace *workspace) {
	struct sway_seat *seat = input_manager_current_seat();

	sway_log(SWAY_DEBUG, "Switching to workspace %p:%s",
		workspace, workspace->name);

	if (workspace->special) {
		workspace_special_show(workspace);
		return true;
	}
	struct sway_virtual_output *vo = workspace->virtual_output;
	if (vo && vo->special && !config->workspace_special_hide_on_switch) {
		workspace_switch_below(workspace);
		return true;
	}

	struct sway_workspace *old_ws = NULL;;
	if (workspace->output) {
		old_ws = output_get_active_workspace(workspace->output);
	}
	if (!old_ws) {
		old_ws = seat_get_focused_workspace(seat);
	}
	// Store old_vo: old_ws may be detached and lose its virtual output if empty
	struct sway_virtual_output *old_vo = old_ws ? old_ws->virtual_output : NULL;

	struct sway_node *next = seat_get_focus_inactive(seat, &workspace->node);
	if (next == NULL) {
		next = &workspace->node;
	}
	seat_set_focus(seat, next);

	// old_ws may not have an output because it is being destroyed if empty
	if (!layout_overview_workspaces_enabled() && old_ws != workspace && (
		(old_ws->output && old_ws->output == workspace->output) ||
		(old_ws->output && !workspace->output) ||
		(!old_ws->output && workspace->output)) &&
		(!old_vo || old_vo == workspace->virtual_output) &&
		animation_enabled() && animation_type_enabled(ANIMATION_WORKSPACE_SWITCH)) {
		transaction_set_animation(ANIMATION_WORKSPACE_SWITCH);
		if (workspace->output) {
			workspace->output->workspace_switch_animated = true;
			node_set_dirty(&workspace->output->node);
		}
		node_set_dirty(&old_ws->node);
		node_set_dirty(&workspace->node);
	} else {
		arrange_workspace(workspace);
	}

	// Garbage collection of empty workspaces
	root_for_each_workspace(workspace_consider_destroy_iter, NULL);

	return true;
}

static bool workspace_is_active_on_output(struct sway_workspace *ws) {
	if (ws->virtual_output) {
		return virtual_output_is_visible(ws->virtual_output) &&
			workspace_virtual_output_shows(ws);
	}
	return ws->output && output_get_active_workspace(ws->output) == ws;
}

bool workspace_is_visible(struct sway_workspace *ws) {
	if (ws->node.destroying) {
		return false;
	}
	if (layout_overview_workspaces_enabled() || workspace_is_panning(ws)) {
		return true;
	}
	return workspace_is_active_on_output(ws);
}

bool workspace_is_visible_settled(struct sway_workspace *ws) {
	if (ws->node.destroying) {
		return false;
	}
	if (layout_overview_workspaces_enabled()) {
		return true;
	}
	return workspace_is_active_on_output(ws);
}

bool workspace_is_empty(struct sway_workspace *ws) {
	if (ws->tiling->length) {
		return false;
	}
	// Sticky views are not considered to be part of this workspace
	for (int i = 0; i < ws->floating->length; ++i) {
		struct sway_container *floater = ws->floating->items[i];
		if (!container_is_sticky(floater)) {
			return false;
		}
	}
	return true;
}

static int find_output(const void *id1, const void *id2) {
	return strcmp(id1, id2);
}

static int workspace_output_get_priority(struct sway_workspace *ws,
		struct sway_output *output) {
	char identifier[128];
	output_get_identifier(identifier, sizeof(identifier), output);
	int index_id = list_seq_find(ws->output_priority, find_output, identifier);
	int index_name = list_seq_find(ws->output_priority, find_output,
			output->wlr_output->name);
	return index_name < 0 || index_id < index_name ? index_id : index_name;
}

static int workspace_output_get_first_priority(struct sway_workspace *ws,
		struct sway_output *output) {
	char identifier[128];
	output_get_identifier(identifier, sizeof(identifier), output);
	const char *name = output->wlr_output->name;
	const size_t length = strlen(name);
	for (int i = 0; i < ws->output_priority->length; ++i) {
		const char *item = ws->output_priority->items[i];
		if (strcmp(item, identifier) == 0 || (strncmp(item, name, length) == 0 &&
				(item[length] == '\0' || item[length] == ':'))) {
			return i;
		}
	}
	return -1;
}

void workspace_output_raise_priority(struct sway_workspace *ws,
		struct sway_output *old_output, struct sway_output *output) {
	int old_index = workspace_output_get_first_priority(ws, old_output);
	if (old_index < 0) {
		return;
	}

	int new_index = workspace_output_get_priority(ws, output);
	if (new_index < 0) {
		char identifier[128];
		output_get_identifier(identifier, sizeof(identifier), output);
		list_insert(ws->output_priority, old_index, strdup(identifier));
	} else if (new_index > old_index) {
		char *name = ws->output_priority->items[new_index];
		list_del(ws->output_priority, new_index);
		list_insert(ws->output_priority, old_index, name);
	}
}

void workspace_output_add_priority(struct sway_workspace *workspace,
		struct sway_output *output) {
	if (workspace_output_get_priority(workspace, output) < 0) {
		char identifier[128];
		output_get_identifier(identifier, sizeof(identifier), output);
		list_add(workspace->output_priority, strdup(identifier));
	}
}

void workspace_virtual_output_raise_priority(struct sway_workspace *ws) {
	struct sway_virtual_output *vo = ws->virtual_output;
	if (!vo || !vo->parent) {
		return;
	}
	int index = list_seq_find(ws->output_priority, find_output, vo->name);
	char *name = index < 0 ? strdup(vo->name) : ws->output_priority->items[index];
	if (index >= 0) {
		list_del(ws->output_priority, index);
	}
	index = workspace_output_get_first_priority(ws, vo->output);
	list_insert(ws->output_priority,
			index < 0 ? ws->output_priority->length : index, name);
}

struct sway_output *workspace_output_get_highest_available(
		struct sway_workspace *ws, struct sway_virtual_output **vo) {
	return first_available_output(ws->output_priority, vo);
}

static bool find_urgent_iterator(struct sway_container *con, void *data) {
	return con->view && view_is_urgent(con->view);
}

void workspace_detect_urgent(struct sway_workspace *workspace) {
	if (workspace->node.destroying) {
		return;
	}
	bool new_urgent = (bool)workspace_find_container(workspace,
			find_urgent_iterator, NULL);

	if (workspace->urgent != new_urgent) {
		workspace->urgent = new_urgent;
		wlr_ext_workspace_handle_v1_set_urgent(workspace->ext_workspace, workspace->urgent);
		ipc_event_workspace(NULL, workspace, "urgent");
	}
}

void workspace_for_each_container(struct sway_workspace *ws,
		void (*f)(struct sway_container *con, void *data), void *data) {
	// Tiling
	for (int i = 0; i < ws->tiling->length; ++i) {
		struct sway_container *container = ws->tiling->items[i];
		f(container, data);
		container_for_each_child(container, f, data);
	}
	// Floating
	for (int i = 0; i < ws->floating->length; ++i) {
		struct sway_container *container = ws->floating->items[i];
		f(container, data);
		container_for_each_child(container, f, data);
	}
}

struct sway_container *workspace_find_container(struct sway_workspace *ws,
		bool (*test)(struct sway_container *con, void *data), void *data) {
	struct sway_container *result = NULL;
    if (ws == NULL){
        sway_log(SWAY_ERROR, "Cannot find container with no workspace.");
        return NULL;
    }

	// Tiling
	for (int i = 0; i < ws->tiling->length; ++i) {
		struct sway_container *child = ws->tiling->items[i];
		if (test(child, data)) {
			return child;
		}
		if ((result = container_find_child(child, test, data))) {
			return result;
		}
	}
	// Floating
	for (int i = 0; i < ws->floating->length; ++i) {
		struct sway_container *child = ws->floating->items[i];
		if (test(child, data)) {
			return child;
		}
		if ((result = container_find_child(child, test, data))) {
			return result;
		}
	}
	return NULL;
}

static void set_workspace(struct sway_container *container, void *data) {
	container->pending.workspace = container->pending.parent->pending.workspace;
}

void workspace_detach(struct sway_workspace *workspace) {
	virtual_output_detach_workspace(workspace);
	struct sway_output *output = workspace->output;
	int index = list_find(output->workspaces, workspace);
	if (index != -1) {
		list_del(output->workspaces, index);
	}
	workspace->output = NULL;

	// Reparent to avoid destruction when disabling the workspace output
	wlr_scene_node_reparent(&workspace->jump.text_tree->node, root->staging);
	wlr_scene_node_reparent(&workspace->jump.name_tree->node, root->staging);

	node_set_dirty(&workspace->node);
	node_set_dirty(&output->node);

	if (layout_overview_workspaces_enabled()) {
		// Re-do workspaces overview when detaching a workspace
		layout_overview_workspaces_recompute_scale();
	}
}

struct sway_container *workspace_add_tiling(struct sway_workspace *workspace,
		struct sway_container *con) {
	if (con->pending.workspace) {
		struct sway_container *old_parent = con->pending.parent;
		layout_leave(con, workspace);
		container_detach(con);
		if (old_parent) {
			container_reap_empty(old_parent);
		}
	}
	if (config->default_layout != L_NONE) {
		con = container_split(con, config->default_layout);
	} else if (con->view) {
		con = layout_wrap_into_container(con,
			layout_get_type(workspace) == L_HORIZ ? L_VERT : L_HORIZ);
	}
	list_add(workspace->tiling, con);
	con->pending.workspace = workspace;
	container_for_each_child(con, set_workspace, NULL);
	layout_toplevel_set_default_kind(con);
	container_handle_fullscreen_reparent(con);
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
	node_set_dirty(&con->node);
	return con;
}

void workspace_add_floating(struct sway_workspace *workspace,
		struct sway_container *con) {
	if (con->pending.workspace) {
		container_detach(con);
	}
	list_add(workspace->floating, con);
	con->pending.workspace = workspace;
	wlr_scene_node_info_set_workspace(&con->scene_tree->node,
		layout_overview_workspaces_enabled() ? workspace : NULL);
	container_for_each_child(con, set_workspace, NULL);
	container_handle_fullscreen_reparent(con);
	node_set_dirty(&workspace->node);
	node_set_dirty(&con->node);
}

void workspace_insert_tiling_direct(struct sway_workspace *workspace,
		struct sway_container *con, int index) {
	list_insert(workspace->tiling, index, con);
	con->pending.workspace = workspace;
	container_for_each_child(con, set_workspace, NULL);
	container_handle_fullscreen_reparent(con);
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
	node_set_dirty(&con->node);
}

struct sway_container *workspace_insert_tiling(struct sway_workspace *workspace,
		struct sway_container *con, int index) {
	if (con->pending.workspace) {
		container_detach(con);
	}
	if (config->default_layout != L_NONE) {
		con = container_split(con, config->default_layout);
	}
	workspace_insert_tiling_direct(workspace, con, index);
	return con;
}

bool workspace_has_single_visible_container(struct sway_workspace *ws) {
	struct sway_seat *seat = input_manager_get_default_seat();
	struct sway_container *focus =
		seat_get_focus_inactive_tiling(seat, ws);
	if (focus && !focus->view) {
		focus = seat_get_focus_inactive_view(seat, &focus->node);
	}
	return (focus && focus->view && view_ancestor_is_only_visible(focus->view));
}

void workspace_add_gaps(struct sway_workspace *ws) {
	if (config->smart_gaps == SMART_GAPS_ON
			&& workspace_has_single_visible_container(ws)) {
		ws->current_gaps.top = 0;
		ws->current_gaps.right = 0;
		ws->current_gaps.bottom = 0;
		ws->current_gaps.left = 0;
		return;
	}

	if (config->smart_gaps == SMART_GAPS_INVERSE_OUTER
			&& !workspace_has_single_visible_container(ws)) {
		ws->current_gaps.top = 0;
		ws->current_gaps.right = 0;
		ws->current_gaps.bottom = 0;
		ws->current_gaps.left = 0;
	} else {
		ws->current_gaps = ws->gaps_outer;
	}

	// Add inner gaps and make sure we don't turn out negative
	// For scroll, we don't add the inner gaps, they are added in the offset
	ws->current_gaps.top = fmax(0, ws->current_gaps.top);
	ws->current_gaps.right = fmax(0, ws->current_gaps.right);
	ws->current_gaps.bottom = fmax(0, ws->current_gaps.bottom);
	ws->current_gaps.left = fmax(0, ws->current_gaps.left);

	// Now that we have the total gaps calculated we may need to clamp them in
	// case they've made the available area too small
	if (ws->width - ws->current_gaps.left - ws->current_gaps.right < MIN_SANE_W
			&& ws->current_gaps.left + ws->current_gaps.right > 0) {
		int total_gap = fmax(0, ws->width - MIN_SANE_W);
		double left_gap_frac = ((double)ws->current_gaps.left /
			((double)ws->current_gaps.left + (double)ws->current_gaps.right));
		ws->current_gaps.left = left_gap_frac * total_gap;
		ws->current_gaps.right = total_gap - ws->current_gaps.left;
	}
	if (ws->height - ws->current_gaps.top - ws->current_gaps.bottom < MIN_SANE_H
			&& ws->current_gaps.top + ws->current_gaps.bottom > 0) {
		int total_gap = fmax(0, ws->height - MIN_SANE_H);
		double top_gap_frac = ((double) ws->current_gaps.top /
			((double)ws->current_gaps.top + (double)ws->current_gaps.bottom));
		ws->current_gaps.top = top_gap_frac * total_gap;
		ws->current_gaps.bottom = total_gap - ws->current_gaps.top;
	}

	ws->x += ws->current_gaps.left;
	ws->y += ws->current_gaps.top;
	ws->width -= ws->current_gaps.left + ws->current_gaps.right;
	ws->height -= ws->current_gaps.top + ws->current_gaps.bottom;
}

void workspace_update_representation(struct sway_workspace *ws) {
	size_t len = container_build_representation(layout_get_type(ws), ws->tiling, NULL);
	free(ws->representation);
	ws->representation = calloc(len + 1, sizeof(char));
	if (!sway_assert(ws->representation, "Unable to allocate title string")) {
		return;
	}
	container_build_representation(layout_get_type(ws), ws->tiling, ws->representation);
}

void workspace_get_box(struct sway_workspace *workspace, struct wlr_box *box) {
	box->x = workspace->x;
	box->y = workspace->y;
	box->width = workspace->width;
	box->height = workspace->height;
}

static void count_tiling_views(struct sway_container *con, void *data) {
	if (con->view && !container_is_floating_or_child(con)) {
		size_t *count = data;
		*count += 1;
	}
}

size_t workspace_num_tiling_views(struct sway_workspace *ws) {
	size_t count = 0;
	workspace_for_each_container(ws, count_tiling_views, &count);
	return count;
}

static void count_sticky_containers(struct sway_container *con, void *data) {
	if (container_is_sticky(con)) {
		size_t *count = data;
		*count += 1;
	}
}

size_t workspace_num_sticky_containers(struct sway_workspace *ws) {
	size_t count = 0;
	workspace_for_each_container(ws, count_sticky_containers, &count);
	return count;
}

struct wlr_box *workspace_get_output_area(struct sway_workspace *workspace) {
	if (workspace->virtual_output) {
		return &workspace->virtual_output->output_area;
	}
	if (workspace->output && workspace->output->root_virtual_output) {
		return &workspace->output->root_virtual_output->output_area;
	}
	return NULL;
}

struct wlr_box *workspace_get_output_usable_area(struct sway_workspace *workspace) {
	if (workspace->virtual_output) {
		return &workspace->virtual_output->usable_area;
	}
	return workspace->output ? &workspace->output->usable_area : NULL;
}

bool workspace_is_split_output(struct sway_workspace *workspace) {
	struct wlr_box *box = workspace_get_output_area(workspace);
	struct sway_output *output = workspace->output;
	if (!box || !output) {
		return false;
	}
	return box->x != output->lx || box->y != output->ly ||
		box->width != output->width || box->height != output->height;
}

static void workspace_swap_update_order(struct sway_workspace *first,
		struct sway_workspace *second) {
	virtual_output_sort_workspaces(first->virtual_output);
	if (second->virtual_output != first->virtual_output) {
		virtual_output_sort_workspaces(second->virtual_output);
	}
	layout_overview_workspaces_recompute_scale();
}

void workspace_swap(struct sway_workspace *first, struct sway_workspace *second,
		bool name_only) {
	char *name = first->name;
	first->name = second->name;
	second->name = name;
	if (name_only) {
		output_sort_workspaces(first->output);
		if (second->output != first->output) {
			output_sort_workspaces(second->output);
		}
		workspace_swap_update_order(first, second);
		ipc_event_workspace(NULL, first, "rename");
		ipc_event_workspace(NULL, second, "rename");
		return;
	}
	struct sway_virtual_output *first_vo = first->virtual_output;
	struct sway_virtual_output *second_vo = second->virtual_output;
	if (first->output != second->output) {
		struct sway_output *first_output = first->output;
		struct sway_output *second_output = second->output;
		workspace_detach(first);
		workspace_detach(second);
		output_add_workspace(first_output, second);
		output_add_workspace(second_output, first);
		output_sort_workspaces(first_output);
	}
	output_sort_workspaces(second->output);

	// Swap the virtual outputs so both workspaces keep their place on screen.
	if (first_vo && second_vo) {
		virtual_output_set_workspace(first, second_vo);
		virtual_output_set_workspace(second, first_vo);
	}
	workspace_swap_update_order(first, second);

	arrange_workspace(first);
	arrange_workspace(second);
	node_set_dirty(&first->node);
	node_set_dirty(&second->node);
	workspace_switch(second);
	if (first->output) {
		output_damage_whole(first->output);
	}
	if (second->output && second->output != first->output) {
		output_damage_whole(second->output);
	}
	ipc_event_workspace(NULL, first, "move");
	ipc_event_workspace(NULL, second, "move");
}

// Moves a workspace to a virtual output of another physical output
static void move_to_output(struct sway_workspace *workspace,
		struct sway_virtual_output *virtual_output) {
	struct sway_output *output = virtual_output->output;
	struct sway_output *old_output = workspace->output;
	struct sway_virtual_output *old_vo = workspace->virtual_output;
	struct sway_workspace *new_output_old_ws =
		virtual_output_get_active_workspace(virtual_output);
	if (!sway_assert(new_output_old_ws, "Expected output to have a workspace")) {
		return;
	}

	workspace_detach(workspace);
	virtual_output_attach_workspace(virtual_output, workspace);
	output_add_workspace(output, workspace);

	// If moving the last workspace from the old output, create a new workspace
	// on the old output
	struct sway_seat *seat = config->handler_context.seat;
	if (!workspace_list_has_regular(old_output->workspaces)) {
		char *ws_name = workspace_next_name(old_output->wlr_output->name);
		struct sway_workspace *ws = workspace_create(old_output, ws_name);
		free(ws_name);
		seat_set_raw_focus(seat, &ws->node);
	}
	// A virtual output always keeps at least one workspace
	if (old_vo && !workspace_list_has_regular(old_vo->workspaces)) {
		virtual_output_create_workspace(old_vo);
	}

	workspace_consider_destroy(new_output_old_ws);

	output_sort_workspaces(output);
	struct sway_node *focus = seat_get_focus_inactive(seat, &workspace->node);
	seat_set_focus(seat, focus);
	workspace_output_raise_priority(workspace, old_output, output);
	ipc_event_workspace(NULL, workspace, "move");
}

void workspace_move_to_virtual_output(struct sway_workspace *workspace,
		struct sway_virtual_output *virtual_output) {
	if (!workspace || !virtual_output ||
			workspace->virtual_output == virtual_output) {
		return;
	}
	if (workspace->output != virtual_output->output) {
		move_to_output(workspace, virtual_output);
		return;
	}
	struct sway_virtual_output *old_vo = workspace->virtual_output;
	virtual_output_set_workspace(workspace, virtual_output);

	// A virtual output always keeps at least one workspace
	if (old_vo && !workspace_list_has_regular(old_vo->workspaces)) {
		virtual_output_create_workspace(old_vo);
	}
	if (workspace->output) {
		output_sort_workspaces(workspace->output);
		node_set_dirty(&workspace->output->node);
	}
	node_set_dirty(&workspace->node);
	ipc_event_workspace(NULL, workspace, "move");
}

void workspace_move_to_output(struct sway_workspace *workspace,
		struct sway_output *output) {
	if (workspace->output != output) {
		// A workspace moved to an output goes to its active virtual output
		workspace_move_to_virtual_output(workspace,
				output_virtual_outputs_get_active(output));
	}
}

bool workspace_is_fullscreen(struct sway_workspace *workspace) {
	if (root->fullscreen_global) {
		return true;
	}
	if (workspace->fullscreen) {
		return true;
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		if (con->pending.fullscreen_layout != FULLSCREEN_DISABLED) {
			return true;
		}
	}
	return false;
}

// Special workspaces

bool workspace_name_is_special(const char *name) {
	const size_t length = strlen(WORKSPACE_SPECIAL_PREFIX);
	return name && strncasecmp(name, WORKSPACE_SPECIAL_PREFIX, length) == 0 &&
		name[length] != '\0';
}

bool workspace_list_has_regular(list_t *workspaces) {
	for (int i = 0; i < workspaces->length; ++i) {
		struct sway_workspace *ws = workspaces->items[i];
		if (!ws->special) {
			return true;
		}
	}
	return false;
}

struct sway_workspace *workspace_get_base(struct sway_workspace *ws) {
	if (!ws || !ws->special) {
		return ws;
	}
	return virtual_output_get_base_workspace(ws->virtual_output);
}

bool workspace_virtual_output_shows(struct sway_workspace *ws) {
	struct sway_virtual_output *vo = ws->virtual_output;
	return vo && (vo->special == ws || virtual_output_get_base_workspace(vo) == ws);
}

bool workspace_is_under_special(struct sway_workspace *ws) {
	return !ws->special && ws->virtual_output && ws->virtual_output->special &&
		!layout_overview_workspaces_enabled();
}

void workspace_special_show(struct sway_workspace *ws) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *focused = seat_get_focused_workspace(seat);
	struct sway_virtual_output *vo = focused ? focused->virtual_output : NULL;
	if (vo && ws->virtual_output != vo) {
		workspace_move_to_virtual_output(ws, vo);
	}
	transaction_set_animation(ANIMATION_WORKSPACE_SPECIAL);
	seat_set_focus(seat, seat_get_focus_inactive(seat, &ws->node));
	virtual_output_set_special(ws->virtual_output, ws);
}

void workspace_special_hide(struct sway_workspace *ws) {
	struct sway_virtual_output *vo = ws->virtual_output;
	if (!vo || vo->special != ws) {
		return;
	}
	transaction_set_animation(ANIMATION_WORKSPACE_SPECIAL);
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *base = virtual_output_get_base_workspace(vo);
	if (base && seat_get_focused_workspace(seat) == ws) {
		seat_set_focus(seat, seat_get_focus_inactive(seat, &base->node));
		return;
	}
	virtual_output_set_special(vo, NULL);
	for (int i = 0; base && i < ws->floating->length; ++i) {
		struct sway_container *floater = ws->floating->items[i];
		if (container_is_sticky(floater)) {
			container_detach(floater);
			workspace_add_floating(base, floater);
			--i;
		}
	}
	workspace_consider_destroy(ws);
}

struct sway_workspace *workspace_special_get_current(void) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *focused = seat_get_focused_workspace(seat);
	if (focused && focused->virtual_output && focused->virtual_output->special) {
		return focused->virtual_output->special;
	}
	// The focus stack has every workspace, the last one that had focus first
	struct sway_seat_node *current;
	wl_list_for_each(current, &seat->focus_stack, link) {
		struct sway_node *node = current->node;
		if (node->type == N_WORKSPACE && node->sway_workspace->special &&
				!node->destroying) {
			return node->sway_workspace;
		}
	}
	return NULL;
}

void workspace_special_close_empty(void) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *ws = output->workspaces->items[j];
			if (!ws->special_lost_container) {
				continue;
			}
			ws->special_lost_container = false;
			if (config->workspace_special_close_on_empty &&	workspace_is_empty(ws)) {
				workspace_special_hide(ws);
				// Reset the counter, hiding the workspace may destroy it
				j = -1;
			}
		}
	}
}

static double workspace_special_hidden_offset(struct sway_workspace *ws) {
	struct wlr_box *area = workspace_get_output_area(ws);
	const double height = area ? area->height : 0.0;
	return config->workspace_special_slide == WORKSPACE_SPECIAL_SLIDE_TOP ?
		-height : height;
}

void workspace_special_slide(struct sway_workspace *ws, bool in,
		struct sway_animation_spec *spec, struct sway_animation_group *group) {
	const double hidden = workspace_special_hidden_offset(ws);
	workspace_switch_set_offset(ws, in ? hidden : 0.0, in ? 0.0 : hidden, spec, group);
}

double workspace_special_slide_fraction(struct sway_workspace *ws) {
	const double hidden = fabs(workspace_special_hidden_offset(ws));
	if (!workspace_is_panning(ws) || hidden <= 0.0) {
		return 1.0;
	}
	return fmax(0.0, fmin(1.0, 1.0 - fabs(workspace_switch_offset(ws)) / hidden));
}
