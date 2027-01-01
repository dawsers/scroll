#include <strings.h>
#include "sway/commands.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/layout.h"
#include "sway/tree/root.h"
#include "sway/tree/tiler.h"
#include "sway/tree/workspace.h"

static struct cmd_results *check_container(struct sway_container *con) {
	if (!con || !con->pending.workspace) {
		return cmd_results_new(CMD_FAILURE, "There is no container to split");
	}
	if (container_is_floating_or_child(con)) {
		return cmd_results_new(CMD_FAILURE, "Cannot split a floating container");
	}
	if (tiler_is_auto(con)) {
		return cmd_results_new(CMD_FAILURE, "Cannot split manually in a '%s' layout",
			tiler_kind_name(tiler_kind(con)));
	}
	if (con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return cmd_results_new(CMD_FAILURE, "Cannot split a full screen container");
	}
	return NULL;
}

static struct cmd_results *arrange(struct sway_workspace *workspace) {
	if (root->fullscreen_global) {
		arrange_root();
	} else {
		arrange_workspace(workspace);
	}
	transaction_set_animation(ANIMATION_WINDOW_SIZE);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static struct cmd_results *do_split(enum sway_container_layout layout) {
	struct sway_container *con = config->handler_context.container;
	struct cmd_results *error = check_container(con);
	if (error) {
		return error;
	}
	struct sway_workspace *workspace = con->pending.workspace;
	if (layout == L_NONE) {
		layout = (con->pending.parent ? con->pending.parent->pending.layout :
			layout_get_type(workspace)) == L_VERT ? L_HORIZ : L_VERT;
	}
	if (!con->pending.parent && layout == layout_get_type(workspace)) {
		container_split(con, layout == L_HORIZ ? L_VERT : L_HORIZ);
	}
	container_split(con, layout);
	return arrange(workspace);
}

static struct cmd_results *do_unsplit(void) {
	struct sway_container *con = config->handler_context.container;
	struct cmd_results *error = check_container(con);
	if (error) {
		return error;
	}
	struct sway_container *parent = con->pending.parent;
	if (!parent || parent->pending.children->length != 1) {
		return cmd_results_new(CMD_FAILURE,
			"Can only flatten a child container with no siblings");
	}
	struct sway_workspace *workspace = con->pending.workspace;
	if (!parent->pending.parent &&
			(con->view || con->pending.layout == layout_get_type(workspace))) {
		return cmd_results_new(CMD_FAILURE, "Cannot replace the top level container");
	}
	container_flatten(parent);
	return arrange(workspace);
}

struct cmd_results *cmd_split(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "split", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	if (strcasecmp(argv[0], "v") == 0 || strcasecmp(argv[0], "vertical") == 0) {
		return do_split(L_VERT);
	} else if (strcasecmp(argv[0], "h") == 0 ||
			strcasecmp(argv[0], "horizontal") == 0) {
		return do_split(L_HORIZ);
	} else if (strcasecmp(argv[0], "t") == 0 ||
			strcasecmp(argv[0], "toggle") == 0) {
		return do_split(L_NONE);
	} else if (strcasecmp(argv[0], "n") == 0 ||
			strcasecmp(argv[0], "none") == 0) {
		return do_unsplit();
	}
	return cmd_results_new(CMD_INVALID,
		"Expected 'split <h|horizontal|v|vertical|t|toggle|n|none>'");
}
