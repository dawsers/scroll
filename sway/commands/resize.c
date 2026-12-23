#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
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
#include "sway/log.h"
#include "util.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"

static uint32_t parse_resize_axis(const char *axis) {
	if (strcasecmp(axis, "width") == 0 || strcasecmp(axis, "horizontal") == 0) {
		return AXIS_HORIZONTAL;
	}
	if (strcasecmp(axis, "height") == 0 || strcasecmp(axis, "vertical") == 0) {
		return AXIS_VERTICAL;
	}
	if (strcasecmp(axis, "up") == 0) {
		return WLR_EDGE_TOP;
	}
	if (strcasecmp(axis, "down") == 0) {
		return WLR_EDGE_BOTTOM;
	}
	if (strcasecmp(axis, "left") == 0) {
		return WLR_EDGE_LEFT;
	}
	if (strcasecmp(axis, "right") == 0) {
		return WLR_EDGE_RIGHT;
	}
	return WLR_EDGE_NONE;
}

/**
 * Implement `resize <grow|shrink>` for a floating container.
 */
static struct cmd_results *resize_adjust_floating(uint32_t axis,
		struct movement_amount *amount) {
	struct sway_container *con = container_get_active_container(config->handler_context.container);
	if (con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a floating container in full screen");
	}
	int grow_width = 0, grow_height = 0;

	if (axis & AXIS_HORIZONTAL) {
		grow_width = amount->amount;
	} else {
		grow_height = amount->amount;
	}

	// Make sure we're not adjusting beyond floating min/max size
	int fmin_width, fmax_width, fmin_height, fmax_height;
	floating_calculate_constraints(&fmin_width, &fmax_width,
			&fmin_height, &fmax_height);
	double min_width, max_width, min_height, max_height;
	view_get_constraints(con->view, &min_width, &max_width,	&min_height, &max_height);
	min_width = view_surface_to_layout(con->view, min_width);
	max_width = view_surface_to_layout(con->view, max_width);
	min_height = view_surface_to_layout(con->view, min_height);
	max_height = view_surface_to_layout(con->view, max_height);
	const double content_width = view_surface_to_layout(con->view, con->pending.content_width);
	const double content_height = view_surface_to_layout(con->view, con->pending.content_height);
	if (min_width < fmin_width) {
		min_width = fmin_width;
	}
	if (max_width > fmax_width) {
		max_width = fmax_width;
	}
	if (min_height < fmin_height) {
		min_height = fmin_height;
	}
	if (max_height > fmax_height) {
		max_height = fmax_height;
	}

	if (content_width + grow_width < min_width) {
		grow_width = min_width - content_width;
	} else if (content_width + grow_width > max_width) {
		grow_width = max_width - content_width;
	}
	if (content_height + grow_height < min_height) {
		grow_height = min_height - content_height;
	} else if (content_height + grow_height > max_height) {
		grow_height = max_height - content_height;
	}
	int grow_x = 0, grow_y = 0;

	if (axis == AXIS_HORIZONTAL) {
		grow_x = -grow_width / 2;
	} else if (axis == AXIS_VERTICAL) {
		grow_y = -grow_height / 2;
	} else if (axis == WLR_EDGE_TOP) {
		grow_y = -grow_height;
	} else if (axis == WLR_EDGE_LEFT) {
		grow_x = -grow_width;
	}
	if (grow_width == 0 && grow_height == 0) {
		return cmd_results_new(CMD_INVALID, "Cannot resize any further");
	}
	con->pending.x += grow_x;
	con->pending.y += grow_y;
	con->pending.width += grow_width;
	con->pending.height += grow_height;

	con->pending.content_x += grow_x;
	con->pending.content_y += grow_y;
	con->pending.content_width += view_layout_to_surface(con->view, grow_width);
	con->pending.content_height += view_layout_to_surface(con->view, grow_height);

	arrange_container(con);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * Implement `resize <grow|shrink>` for a tiled container.
 */
static struct cmd_results *resize_adjust_tiled(struct sway_container *current,
		uint32_t axis, struct movement_amount *amount) {
	if (container_is_scratchpad_hidden_or_child(current)) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a hidden scratchpad container");
	}
	struct sway_workspace *workspace = current->pending.workspace;
	if (!workspace) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a container with no workspace");
	}
	const bool horizontal = axis & AXIS_HORIZONTAL;
	const enum sway_layout_axis cell_axis = horizontal ? AXIS_HORIZONTAL : AXIS_VERTICAL;
	const double gaps = 2.0 * workspace->gaps_inner;
	double total = 0.0;
	const double fraction = layout_resize_get_fraction(current, cell_axis, &total);
	if (fraction < 0.0) {
		return cmd_results_new(CMD_INVALID, "Cannot resize the container in that direction");
	}
	if (total <= 0.0) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize in an empty workspace");
	}
	// The size limits of the window, if there is one
	double min_size = 0.0, max_size = DBL_MAX;
	if (current->view) {
		double min_width, max_width, min_height, max_height;
		view_get_constraints(current->view, &min_width, &max_width, &min_height, &max_height);
		const double borders = 2.0 *
			container_snap_length(current, current->pending.border_thickness);
		min_size = (horizontal ? min_width : min_height) + borders;
		max_size = (horizontal ? max_width : max_height) + borders;
	}

	if (amount->unit == MOVEMENT_UNIT_DEFAULT) {
		amount->unit = MOVEMENT_UNIT_PPT;
	}
	const double size = fraction * total - gaps;
	double new_size;
	bool same;
	if (amount->unit == MOVEMENT_UNIT_PPT) {
		const double new_fraction = fmin(fmax(fraction + amount->amount / 100.0, 0.05), 1.0);
		new_size = new_fraction * total - gaps;
		same = new_fraction == fraction;
	} else {
		const double min_sane = horizontal ? MIN_SANE_W : MIN_SANE_H;
		new_size = fmin(fmax(size + amount->amount, min_sane + gaps), total - gaps);
		same = round(new_size) == round(size);
	}
	bool fail;
	if (new_size < min_size) {
		fail = amount->amount <= 0;
	} else if (new_size > max_size) {
		fail = amount->amount >= 0;
	} else {
		fail = same;
	}
	if (fail || !layout_resize_set_fraction(current, cell_axis,
			(new_size + gaps) / total)) {
		return cmd_results_new(CMD_INVALID, "Cannot resize any further");
	}

	// Use the dummy anim_disabled curve to prevent a user keeping the bound key
	// pressed from spamming the animation system tens of times per second.
	transaction_set_animation(ANIMATION_DISABLED);
	arrange_workspace(workspace);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * Implement `resize set` for a tiled container.
 */
static struct cmd_results *resize_set_tiled(struct sway_container *container,
		struct movement_amount *width, struct movement_amount *height) {

	if (container_is_scratchpad_hidden_or_child(container)) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a hidden scratchpad container");
	}
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace || workspace->width <= 0.0 || workspace->height <= 0.0) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a container with no workspace");
	}

	struct {
		struct movement_amount *amount;
		enum sway_layout_axis axis;
		double min_sane;
	} sizes[] = {
		{ width, AXIS_HORIZONTAL, MIN_SANE_W },
		{ height, AXIS_VERTICAL, MIN_SANE_H },
	};
	const double gaps = 2.0 * workspace->gaps_inner;
	bool fail = true, blocked = false;
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
		struct movement_amount *amount = sizes[i].amount;
		if (!amount->amount) {
			continue;
		}
		// Inside of groups and splits, ppt are relative to the parent
		double total = 0.0;
		if (layout_resize_get_fraction(container, sizes[i].axis, &total) < 0.0 ||
				total <= 0.0) {
			blocked = true;
			continue;
		}
		double fraction = 0.0;
		if (amount->unit == MOVEMENT_UNIT_PPT ||
				amount->unit == MOVEMENT_UNIT_DEFAULT) {
			if (amount->amount <= 100 && amount->amount >= 5) {
				fraction = amount->amount / 100.0;
			}
		} else if (amount->amount <= total - gaps &&
				amount->amount >= sizes[i].min_sane + gaps) {
			fraction = (amount->amount + gaps) / total;
		}
		if (fraction > 0.0) {
			fail = false;
			layout_resize_set_fraction(container, sizes[i].axis, fraction);
		}
	}
	if (fail) {
		return cmd_results_new(CMD_INVALID, blocked ?
			"Cannot resize the container in that direction" : "Invalid size");
	}

	transaction_set_animation(ANIMATION_WINDOW_SIZE);
	arrange_workspace(workspace);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * Implement `resize set` for a floating container.
 */
static struct cmd_results *resize_set_floating(struct sway_container *con,
		struct movement_amount *width, struct movement_amount *height) {
	if (con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		return cmd_results_new(CMD_FAILURE, "Cannot resize a floating container in full screen");
	}
	int min_width, max_width, min_height, max_height, grow_width = 0, grow_height = 0;
	floating_calculate_constraints(&min_width, &max_width,
			&min_height, &max_height);

	if (width->amount) {
		switch (width->unit) {
		case MOVEMENT_UNIT_PPT:
			if (container_is_scratchpad_hidden(con)) {
				return cmd_results_new(CMD_FAILURE,
						"Cannot resize a hidden scratchpad container by ppt");
			}
			// Convert to px
			width->amount = con->pending.workspace->width * width->amount / 100;
			width->unit = MOVEMENT_UNIT_PX;
			// Falls through
		case MOVEMENT_UNIT_PX:
		case MOVEMENT_UNIT_DEFAULT:
			width->amount = fmax(min_width, fmin(width->amount, max_width));
			grow_width = width->amount - con->pending.width;
			con->pending.x -= grow_width / 2;
			con->pending.width = width->amount;
			break;
		case MOVEMENT_UNIT_INVALID:
			sway_assert(false, "invalid width unit");
			break;
		}
	}

	if (height->amount) {
		switch (height->unit) {
		case MOVEMENT_UNIT_PPT:
			if (container_is_scratchpad_hidden(con)) {
				return cmd_results_new(CMD_FAILURE,
						"Cannot resize a hidden scratchpad container by ppt");
			}
			// Convert to px
			height->amount = con->pending.workspace->height * height->amount / 100;
			height->unit = MOVEMENT_UNIT_PX;
			// Falls through
		case MOVEMENT_UNIT_PX:
		case MOVEMENT_UNIT_DEFAULT:
			height->amount = fmax(min_height, fmin(height->amount, max_height));
			grow_height = height->amount - con->pending.height;
			con->pending.y -= grow_height / 2;
			con->pending.height = height->amount;
			break;
		case MOVEMENT_UNIT_INVALID:
			sway_assert(false, "invalid height unit");
			break;
		}
	}

	con->pending.content_x -= grow_width / 2;
	con->pending.content_y -= grow_height / 2;
	if (con->view) {
		con->pending.content_width += view_layout_to_surface(con->view, grow_width);
		con->pending.content_height += view_layout_to_surface(con->view, grow_height);
	}

	arrange_container(con);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

/**
 * resize set <args>
 *
 * args: [width] <width> [px|ppt]
 *     : height <height> [px|ppt]
 *     : [width] <width> [px|ppt] [height] <height> [px|ppt]
 */
static struct cmd_results *cmd_resize_set(int argc, char **argv) {
	struct cmd_results *error;
	if ((error = checkarg(argc, "resize", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	const char usage[] = "Expected 'resize set [width] <width> [px|ppt]' or "
		"'resize set height <height> [px|ppt]' or "
		"'resize set [width] <width> [px|ppt] [height] <height> [px|ppt]'";

	// Width
	struct movement_amount width = {0};
	if (argc >= 2 && !strcmp(argv[0], "width") && strcmp(argv[1], "height")) {
		argc--; argv++;
	}
	if (strcmp(argv[0], "height")) {
		int num_consumed_args = parse_movement_amount(argc, argv, &width);
		argc -= num_consumed_args;
		argv += num_consumed_args;
		if (width.unit == MOVEMENT_UNIT_INVALID) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
	}

	// Height
	struct movement_amount height = {0};
	if (argc) {
		if (argc >= 2 && !strcmp(argv[0], "height")) {
			argc--; argv++;
		}
		int num_consumed_args = parse_movement_amount(argc, argv, &height);
		if (argc > num_consumed_args) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
		if (height.unit == MOVEMENT_UNIT_INVALID) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
	}

	if (width.amount < 0 || height.amount < 0) {
		return cmd_results_new(CMD_FAILURE, "Dimensions cannot be negative");
	}

	struct sway_container *con = config->handler_context.container;
	if (container_is_floating(con)) {
		// If 0, don't resize that dimension
		if (width.amount == 0) {
			width.amount = con->pending.width;
		}
		if (height.amount == 0) {
			height.amount = con->pending.height;
		}
		return resize_set_floating(con, &width, &height);
	}
	return resize_set_tiled(con, &width, &height);
}

/**
 * resize <grow|shrink> <args>
 *
 * args: <direction>
 * args: <direction> <amount> <unit>
 * args: <direction> <amount> <unit> or <amount> <other_unit>
 */
static struct cmd_results *cmd_resize_adjust(int argc, char **argv,
		int multiplier) {
	const char usage[] = "Expected 'resize grow|shrink <direction> "
		"[<amount> px|ppt [or <amount> px|ppt]]'";
	uint32_t axis = parse_resize_axis(*argv);
	if (axis == WLR_EDGE_NONE) {
		return cmd_results_new(CMD_INVALID, "%s", usage);
	}
	--argc; ++argv;

	// First amount
	struct movement_amount first_amount;
	if (argc) {
		int num_consumed_args = parse_movement_amount(argc, argv, &first_amount);
		argc -= num_consumed_args;
		argv += num_consumed_args;
		if (first_amount.unit == MOVEMENT_UNIT_INVALID) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
	} else {
		first_amount.amount = 10;
		first_amount.unit = MOVEMENT_UNIT_DEFAULT;
	}

	// "or"
	if (argc) {
		if (strcmp(*argv, "or") != 0) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
		--argc; ++argv;
	}

	// Second amount
	struct movement_amount second_amount;
	if (argc) {
		int num_consumed_args = parse_movement_amount(argc, argv, &second_amount);
		if (argc > num_consumed_args) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
		if (second_amount.unit == MOVEMENT_UNIT_INVALID) {
			return cmd_results_new(CMD_INVALID, "%s", usage);
		}
	} else {
		second_amount.amount = 0;
		second_amount.unit = MOVEMENT_UNIT_INVALID;
	}

	first_amount.amount *= multiplier;
	second_amount.amount *= multiplier;

	struct sway_container *con = container_get_active_container(config->handler_context.container);
	if (!con) {
		return cmd_results_new(CMD_INVALID,
				"Can't find a container to resize");
	}
	if (container_is_floating(con)) {
		// Floating containers can only resize in px. Choose an amount which
		// uses px, with fallback to an amount that specified no unit.
		if (first_amount.unit == MOVEMENT_UNIT_PX) {
			return resize_adjust_floating(axis, &first_amount);
		} else if (second_amount.unit == MOVEMENT_UNIT_PX) {
			return resize_adjust_floating(axis, &second_amount);
		} else if (first_amount.unit == MOVEMENT_UNIT_DEFAULT) {
			return resize_adjust_floating(axis, &first_amount);
		} else if (second_amount.unit == MOVEMENT_UNIT_DEFAULT) {
			return resize_adjust_floating(axis, &second_amount);
		} else {
			return cmd_results_new(CMD_INVALID,
					"Floating containers cannot use ppt measurements");
		}
	}

	// For tiling, prefer ppt -> default -> px
	con = config->handler_context.container;
	if (first_amount.unit == MOVEMENT_UNIT_PPT) {
		return resize_adjust_tiled(con, axis, &first_amount);
	} else if (second_amount.unit == MOVEMENT_UNIT_PPT) {
		return resize_adjust_tiled(con, axis, &second_amount);
	} else if (first_amount.unit == MOVEMENT_UNIT_DEFAULT) {
		return resize_adjust_tiled(con, axis, &first_amount);
	} else if (second_amount.unit == MOVEMENT_UNIT_DEFAULT) {
		return resize_adjust_tiled(con, axis, &second_amount);
	} else {
		return resize_adjust_tiled(con, axis, &first_amount);
	}
}

struct cmd_results *cmd_resize(int argc, char **argv) {
	if (!root->outputs->length) {
		return cmd_results_new(CMD_INVALID,
				"Can't run this command while there's no outputs connected.");
	}
	struct sway_container *current = config->handler_context.container;
	if (!current) {
		return cmd_results_new(CMD_INVALID, "Cannot resize nothing");
	}

	struct cmd_results *error;
	if ((error = checkarg(argc, "resize", EXPECTED_AT_LEAST, 2))) {
		return error;
	}

	if (strcasecmp(argv[0], "set") == 0) {
		return cmd_resize_set(argc - 1, &argv[1]);
	}
	if (strcasecmp(argv[0], "grow") == 0) {
		return cmd_resize_adjust(argc - 1, &argv[1], 1);
	}
	if (strcasecmp(argv[0], "shrink") == 0) {
		return cmd_resize_adjust(argc - 1, &argv[1], -1);
	}

	const char usage[] = "Expected 'resize <set|shrink|grow> "
		"<width|height|up|down|left|right> [<amount>] [px|ppt]'";

	return cmd_results_new(CMD_INVALID, "%s", usage);
}
