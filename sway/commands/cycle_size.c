#include <limits.h>
#include <stdbool.h>
#include <strings.h>
#include <wlr/util/edges.h>
#include "sway/commands.h"
#include "sway/tree/arrange.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/tree/layout.h"
#include "sway/output.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"
#include "util.h"

static const double EPSILON = 0.001;

static double get_closest_fraction(double cur, list_t *sizes, int inc) {
	if (inc > 0) {
		for (int i = 0; i < sizes->length; ++i) {
			double *size = sizes->items[i];
			if (*size > cur + EPSILON) {
				return *size;
			}
		}
		if (config->cycle_size_wrap) {
			double *size = sizes->items[0];
			return *size;
		}
	} else {
		for (int i = sizes->length - 1; i >= 0; i--) {
			double *size = sizes->items[i];
			if (*size < cur - EPSILON) {
				return *size;
			}
		}
		if (config->cycle_size_wrap) {
			double *size = sizes->items[sizes->length - 1];
			return *size;
		}
	}
	return cur;
}

struct cmd_results *cmd_cycle_size_wrap(int argc, char **argv) {
	struct cmd_results *error;
	if ((error = checkarg(argc, "cycle_size_wrap", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	config->cycle_size_wrap = parse_boolean(argv[0], config->cycle_size_wrap);
	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * Implement `cycle_size <incr>` for a floating container.
 */
static struct cmd_results *cycle_size_floating(enum sway_layout_axis axis, int inc) {
	struct sway_container *current = config->handler_context.container;

	if (container_is_scratchpad_hidden_or_child(current)) {
		return cmd_results_new(CMD_FAILURE, "Cannot cycle_size a hidden scratchpad container");
	}
	if (current->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return cmd_results_new(CMD_FAILURE, "Cannot cycle_size a floating container in full screen");
	}

	int min_width, max_width, min_height, max_height;
	floating_calculate_constraints(&min_width, &max_width,
			&min_height, &max_height);

	struct sway_workspace *workspace = config->handler_context.workspace;
	struct sway_output *output = workspace->output;
	bool horizontal = axis & AXIS_HORIZONTAL;

	if (horizontal) {
		const double fraction = current->pending.width / workspace->width;
		const double new_fraction = get_closest_fraction(fraction, layout_get_widths(output), inc);

		const double width = fmax(min_width, fmin(new_fraction * workspace->width, max_width));
		const double grow_width = width - current->pending.width;
		current->pending.x -= 0.5 * grow_width;
		current->pending.width = width;
		current->pending.content_x -= 0.5 * grow_width;
		if (current->view) {
			current->pending.content_width +=
				view_layout_to_surface(current->view, grow_width);
		}
	} else {
		const double fraction = current->pending.height / workspace->height;
		const double new_fraction = get_closest_fraction(fraction, layout_get_heights(output), inc);

		const double height = fmax(min_height, fmin(new_fraction * workspace->height, max_height));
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
 * Implement `cycle_size <incr>` for a tiled container.
 */
static struct cmd_results *cycle_size_tiled(enum sway_layout_axis axis, int inc) {
	struct sway_container *current = config->handler_context.container;
	bool horizontal = axis & AXIS_HORIZONTAL;

	if (container_is_scratchpad_hidden_or_child(current)) {
		return cmd_results_new(CMD_FAILURE, "Cannot cycle_size a hidden scratchpad container");
	}

	// Inside of splits, the fractions are of the parent
	struct sway_output *output = config->handler_context.workspace->output;
	double total;
	const double fraction = layout_resize_get_fraction(current, axis, &total);
	if (fraction < 0.0) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize the container in that direction");
	}
	layout_resize_set_fraction(current, axis, get_closest_fraction(fraction,
		horizontal ? layout_get_widths(output) : layout_get_heights(output), inc));

	transaction_set_animation(ANIMATION_WINDOW_SIZE);
	arrange_workspace(current->pending.workspace);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_cycle_size(int argc, char **argv) {
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *current = config->handler_context.container;
	if (!current) {
		return cmd_results_new(CMD_INVALID, "Cannot cycle_size nothing");
	}
	bool floating = container_is_floating(current);

	struct cmd_results *error;
	if ((error = checkarg(argc, "cycle_size", EXPECTED_AT_LEAST, 2))) {
		return error;
	}

	int inc, fail = 0;
	if (strcasecmp(argv[1], "next") == 0) {
		inc = 1;
	} else if (strcasecmp(argv[1], "prev") == 0) {
		inc = -1;
	} else {
		fail = 1;
	}

	if (!fail) {
		if (strcasecmp(argv[0], "h") == 0) {
			return floating ? cycle_size_floating(AXIS_HORIZONTAL, inc) :
				cycle_size_tiled(AXIS_HORIZONTAL, inc);
		} else if (strcasecmp(argv[0], "v") == 0) {
			return floating ? cycle_size_floating(AXIS_VERTICAL, inc) :
				cycle_size_tiled(AXIS_VERTICAL, inc);
		}
	}

	const char usage[] = "Expected 'cycle_size <h|v> <next}prev>'";

	return cmd_results_new(CMD_INVALID, "%s", usage);
}
