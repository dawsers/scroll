#include <wlr/util/edges.h>
#include "sway/commands.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/workspace.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"

/**
 * Implement `layout_transpose` for a tiled workspace.
 */

struct cmd_results *cmd_layout_transpose(int argc, char **argv) {
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_workspace *workspace = config->handler_context.workspace;

	if (!workspace) {
		return cmd_results_new(CMD_INVALID, "layout_transpose needs a workspace to transpose its layout");
	}

	enum sway_container_layout mode = layout_get_type(workspace);
	if (mode != L_HORIZ && mode != L_VERT) {
		return cmd_results_new(CMD_INVALID, "The current workspace has an unknown layout type");
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		layout_container_transpose(workspace->tiling->items[i]);
	}
	layout_set_type(workspace, mode == L_HORIZ ? L_VERT : L_HORIZ);
	arrange_workspace(workspace);
	workspace_update_representation(workspace);
	transaction_set_animation(ANIMATION_WINDOW_MOVE);

	return cmd_results_new(CMD_SUCCESS, NULL);
}
