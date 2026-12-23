#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wlr/util/edges.h>
#include "sway/commands.h"
#include "sway/tree/arrange.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/tree/layout.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"


/**
 * Implement `set_size <fraction>` for a floating container.
 */
static struct cmd_results *set_size_floating(enum sway_layout_axis axis, double fraction) {
	struct sway_container *current = config->handler_context.container;

	if (container_is_scratchpad_hidden_or_child(current)) {
		return cmd_results_new(CMD_FAILURE, "Cannot set_size a hidden scratchpad container");
	}
	if (current->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return cmd_results_new(CMD_FAILURE, "Cannot set_size a floating container in full screen");
	}

	int min_width, max_width, min_height, max_height;
	floating_calculate_constraints(&min_width, &max_width,
			&min_height, &max_height);

	struct sway_workspace *workspace = config->handler_context.workspace;
	bool horizontal = axis & AXIS_HORIZONTAL;

	if (horizontal) {
		const double width = fmax(min_width, fmin(fraction * workspace->width, max_width));
		const double grow_width = width - current->pending.width;
		current->pending.x -= 0.5 * grow_width;
		current->pending.width = width;
		current->pending.content_x -= 0.5 * grow_width;
		if (current->view) {
			current->pending.content_width +=
				view_layout_to_surface(current->view, grow_width);
		}
	} else {
		const double height = fmax(min_height, fmin(fraction * workspace->height, max_height));
		const double grow_height = height - current->pending.height;
		current->pending.y -= 0.5 * grow_height;
		current->pending.height = height;
		current->pending.content_y -= 0.5 * grow_height;
		if (current->view) {
			current->pending.content_height +=
				view_layout_to_surface(current->view, grow_height);
		}
	}

	transaction_set_animation(ANIMATION_WINDOW_SIZE);
	arrange_container(current);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * Implement `set_size <fraction>` for a tiled container.
 */
static struct cmd_results *set_size_tiled(enum sway_layout_axis axis, double fraction) {
	struct sway_container *current = config->handler_context.container;

	if (container_is_scratchpad_hidden_or_child(current)) {
		return cmd_results_new(CMD_FAILURE, "Cannot set_size a hidden scratchpad container");
	}

	// Inside splits, the fraction is relative to the parent
	double total;
	if (layout_resize_get_fraction(current, axis, &total) < 0.0) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize the container in that direction");
	}
	layout_resize_set_fraction(current, axis, fraction);

	transaction_set_animation(ANIMATION_WINDOW_SIZE);
	arrange_workspace(current->pending.workspace);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_set_size(int argc, char **argv) {
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *current = config->handler_context.container;
	if (!current) {
		return cmd_results_new(CMD_INVALID, "Cannot set_size nothing");
	}
	bool floating = container_is_floating(current);

	struct cmd_results *error;
	if ((error = checkarg(argc, "set_size", EXPECTED_AT_LEAST, 2))) {
		return error;
	}
	double fraction = strtod(argv[1], NULL);

	if (strcasecmp(argv[0], "h") == 0) {
		return floating ? set_size_floating(AXIS_HORIZONTAL, fraction) :
			set_size_tiled(AXIS_HORIZONTAL, fraction);
	} else if (strcasecmp(argv[0], "v") == 0) {
		return floating ? set_size_floating(AXIS_VERTICAL, fraction) :
			set_size_tiled(AXIS_VERTICAL, fraction);
	}

	const char usage[] = "Expected 'set_size <h|v> <fraction>'";

	return cmd_results_new(CMD_INVALID, "%s", usage);
}
