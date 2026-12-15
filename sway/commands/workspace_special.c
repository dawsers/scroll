#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/input/seat.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/root.h"
#include "sway/tree/workspace.h"
#include "stringop.h"
#include "util.h"

// Default name for a special workspace when not specified
#define WORKSPACE_SPECIAL_DEFAULT WORKSPACE_SPECIAL_PREFIX "1"

static const char usage[] =
	"Expected 'workspace_special toggle|show|hide [<name>]'";

static char *special_name(int argc, char **argv) {
	char *name = join_args(argv, argc);
	if (!name || strncasecmp(name, WORKSPACE_SPECIAL_PREFIX,
			strlen(WORKSPACE_SPECIAL_PREFIX)) == 0) {
		return name;
	}
	char *full_name = format_str("%s%s", WORKSPACE_SPECIAL_PREFIX, name);
	free(name);
	return full_name;
}

struct cmd_results *cmd_workspace_special(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	const bool toggle = strcasecmp(argv[0], "toggle") == 0;
	const bool show = strcasecmp(argv[0], "show") == 0;
	const bool hide = strcasecmp(argv[0], "hide") == 0;
	if (!toggle && !show && !hide) {
		return cmd_results_new(CMD_INVALID, "%s", usage);
	}
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
			"Can't run this command while there are no outputs connected.");
	}

	char *name = argc > 1 ? special_name(argc - 1, argv + 1) : NULL;
	if (name && !workspace_name_is_special(name)) {
		free(name);
		return cmd_results_new(CMD_INVALID, "%s", usage);
	}
	struct sway_workspace *ws = name ?
		workspace_by_name(name) : workspace_special_get_current();

	struct sway_seat *seat = config->handler_context.seat;
	struct sway_workspace *focused = seat_get_focused_workspace(seat);
	const bool shown_here = ws && focused && focused->virtual_output &&
		focused->virtual_output->special == ws;

	if (hide || (toggle && shown_here)) {
		if (ws) {
			workspace_special_hide(ws);
		}
	} else {
		if (!ws) {
			ws = workspace_create(NULL, name ? name : WORKSPACE_SPECIAL_DEFAULT);
		}
		if (!ws) {
			free(name);
			return cmd_results_new(CMD_FAILURE, "Unable to create the workspace");
		}
		if (root->fullscreen_global) {
			container_fullscreen_disable(root->fullscreen_global);
			arrange_root();
		}
		workspace_special_show(ws);
		seat_consider_warp_to_focus(seat);
	}
	free(name);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_dim_color(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_dim_color", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	uint32_t color;
	if (!parse_color(argv[0], &color)) {
		return cmd_results_new(CMD_INVALID, "Invalid color %s", argv[0]);
	}
	color_to_rgba(config->workspace_special_dim_color, color);
	if (config->active && !config->reading) {
		arrange_root();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_close_on_empty(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_close_on_empty", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->workspace_special_close_on_empty =
		parse_boolean(argv[0], config->workspace_special_close_on_empty);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_hide_on_switch(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_hide_on_switch", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->workspace_special_hide_on_switch =
		parse_boolean(argv[0], config->workspace_special_hide_on_switch);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_ipc(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_ipc", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	config->workspace_special_ipc =
		parse_boolean(argv[0], config->workspace_special_ipc);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_next_prev(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_next_prev", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "regular") == 0) {
		config->workspace_special_next_prev = WORKSPACE_SPECIAL_NEXT_PREV_REGULAR;
	} else if (strcasecmp(argv[0], "special") == 0) {
		config->workspace_special_next_prev = WORKSPACE_SPECIAL_NEXT_PREV_SPECIAL;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'workspace_special_next_prev regular|special'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_workspace_special_slide(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "workspace_special_slide", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (strcasecmp(argv[0], "top") == 0) {
		config->workspace_special_slide = WORKSPACE_SPECIAL_SLIDE_TOP;
	} else if (strcasecmp(argv[0], "bottom") == 0) {
		config->workspace_special_slide = WORKSPACE_SPECIAL_SLIDE_BOTTOM;
	} else {
		return cmd_results_new(CMD_INVALID,
			"Expected 'workspace_special_slide top|bottom'");
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
