#include <float.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/desktop/animate.h"
#include "sway/desktop/transaction.h"
#include "sway/input/seat.h"
#include "sway/tree/arrange.h"
#include "sway/tree/tiler.h"
#include "sway/tree/root.h"
#include "sway/tree/workspace.h"
#include "stringop.h"
#include "util.h"

static struct cmd_results *layout_command(enum sway_layout_kind kind, int argc, char **argv) {
	struct sway_container *con = config->handler_context.container;
	con = con && tiler_kind(con) == kind ? container_get_active_container(con) : NULL;
	if (!con) {
		return cmd_results_new(CMD_FAILURE, "The focus is not in a '%s' layout",
			tiler_kind_name(kind));
	}
	struct cmd_results *error = tiler_command(con, argc, argv);
	if (error) {
		return error;
	}
	arrange_workspace(con->pending.workspace);
	seat_consider_warp_to_focus(config->handler_context.seat);
	transaction_set_animation(ANIMATION_WINDOW_MOVE);
	return NULL;
}

static struct cmd_results *layout_convert(const char *name) {
	struct sway_container *con = config->handler_context.container;
	enum sway_layout_kind kind;
	if (!tiler_kind_parse(name, &kind)) {
		return cmd_results_new(CMD_INVALID,
			"Expected 'layout convert <none|splitv|splith|master|dwindle>'");
	}
	if (!con || !con->pending.workspace || container_is_floating_or_child(con)) {
		return cmd_results_new(CMD_FAILURE, "There is no column to convert");
	}
	struct sway_workspace *workspace = con->pending.workspace;
	tiler_convert(container_toplevel_ancestor(con), kind);
	layout_maximize_if_single(workspace);
	arrange_workspace(workspace);
	transaction_set_animation(ANIMATION_WINDOW_MOVE);
	return NULL;
}

// layout <none|splitv|splith|master|dwindle>
// layout convert <none|splitv|splith|master|dwindle>
// layout <master|dwindle> <command> [<args>]
struct cmd_results *cmd_layout(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "layout", EXPECTED_AT_LEAST, 1))) {
		return error;
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (!root->outputs->length || !workspace) {
		return cmd_results_new(CMD_INVALID, "layout needs a workspace");
	}
	enum sway_layout_kind kind;
	const bool convert = argc == 2 && strcasecmp(argv[0], "convert") == 0;
	if (!convert && !tiler_kind_parse(argv[0], &kind)) {
		return cmd_results_new(CMD_INVALID, "Expected "
			"'layout <none|splitv|splith|master|dwindle>', 'layout convert <layout>' "
			"or 'layout <master|dwindle> <command>'");
	}
	if (convert) {
		error = layout_convert(argv[1]);
	} else if (argc == 1) {
		layout_modifiers_set_layout(workspace, kind);
	} else {
		error = layout_command(kind, argc - 1, argv + 1);
	}
	if (error) {
		return error;
	}
	struct sway_seat *seat = config->handler_context.seat;
	struct sway_container *focus = seat_get_focused_container(seat);
	if (focus) {
		// The indicator shows where the next window will open
		container_raise_focus_chain(seat, focus, NULL);
		container_update(focus);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static bool parse_number(const char *value, double min, double max, double *number) {
	char *end;
	const double parsed = strtod(value, &end);
	if (end == value || *end != '\0' || !(parsed >= min && parsed <= max)) {
		return false;
	}
	*number = parsed;
	return true;
}

static bool parse_option(enum sway_layout_kind kind, const char *name, char *value) {
	struct sway_layout_options *options = &config->layout_options[kind];
	const bool master = kind == LAYOUT_MASTER, dwindle = kind == LAYOUT_DWINDLE;
	enum wlr_edges side;
	if (strcasecmp(name, "mode") == 0) {
		free(options->mode);
		options->mode = strdup(value);
		strip_quotes(options->mode);
	} else if (kind != LAYOUT_NONE && strcasecmp(name, "width") == 0) {
		return parse_number(value, 0.0, DBL_MAX, &options->width);
	} else if (kind != LAYOUT_NONE && strcasecmp(name, "height") == 0) {
		return parse_number(value, 0.0, DBL_MAX, &options->height);
	} else if ((master || dwindle) && strcasecmp(name, "ratio") == 0) {
		return parse_number(value, 0.05, 0.95, &options->ratio);
	} else if (dwindle && strcasecmp(name, "split_width_multiplier") == 0) {
		return parse_number(value, 0.1, 10.0, &options->split_width_multiplier);
	} else if (master && strcasecmp(name, "new_master") == 0) {
		options->new_master = parse_boolean(value, options->new_master);
	} else if (master && strcasecmp(name, "orientation") == 0 &&
			strcasecmp(value, "center") == 0) {
		options->centered = true;
	} else if (master && strcasecmp(name, "orientation") == 0 &&
			tiler_parse_edge(value, &side) && side != WLR_EDGE_NONE) {
		options->centered = false;
		options->side = side;
	} else {
		return false;
	}
	return true;
}

// layout_options <kind> <option> <value> [<option> <value>...]
struct cmd_results *cmd_layout_options(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "layout_options", EXPECTED_AT_LEAST, 3))) {
		return error;
	}
	enum sway_layout_kind kind;
	if (!tiler_kind_parse(argv[0], &kind) || argc % 2 == 0) {
		return cmd_results_new(CMD_INVALID,
			"Expected 'layout_options <layout> <option> <value> [<option> <value>...]'");
	}
	for (int i = 1; i < argc; i += 2) {
		if (!parse_option(kind, argv[i], argv[i + 1])) {
			return cmd_results_new(CMD_INVALID, "Invalid option '%s %s' for layout '%s'",
				argv[i], argv[i + 1], argv[0]);
		}
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
