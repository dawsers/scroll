#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/output.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/workspace.h"
#include "sway/log.h"
#include "list.h"
#include "stringop.h"

static const char expected[] =
	"Expected 'virtual_output [<name>] split [left|right|up|down|reset] "
	"[<fraction>] [<gap>]', 'virtual_output [<name>] toggle' or "
	"'virtual_output <name> [layout_type horizontal|vertical] "
	"[layout_default_mode <mode modifiers>]'";

static const char expected_config[] =
	"In the config file, virtual_output needs a name, and it cannot reset or "
	"toggle";

void free_virtual_output_config(struct virtual_output_config *voc) {
	free(voc->name);
	free(voc);
}

static struct virtual_output_config *virtual_output_config_find_or_create(
		const char *name) {
	struct virtual_output_config *voc = virtual_output_find_config(name);
	if (!voc && (voc = calloc(1, sizeof(*voc)))) {
		voc->name = strdup(name);
		list_add(config->virtual_output_configs, voc);
	}
	return voc;
}

// Forget the split the config declares for a virtual output, and for the
// virtual outputs inside it. Otherwise, they would be split again after a reset
static void virtual_output_config_forget_split(const char *name) {
	const size_t length = strlen(name);
	for (int i = 0; i < config->virtual_output_configs->length; ++i) {
		struct virtual_output_config *voc =
			config->virtual_output_configs->items[i];
		if (strncasecmp(voc->name, name, length) == 0 &&
				(voc->name[length] == '\0' || voc->name[length] == ':')) {
			voc->direction = 0;
		}
	}
}

// Without a name, commands apply to the virtual output of the focused workspace
static struct sway_virtual_output *get_virtual_output(const char *name) {
	if (name) {
		return virtual_output_by_name(name);
	}
	struct sway_seat *seat = config->handler_context.seat;
	if (!seat) {
		seat = input_manager_current_seat();
	}
	struct sway_workspace *workspace = config->handler_context.workspace;
	if (!workspace) {
		workspace = seat_get_focused_workspace(seat);
	}
	return workspace ? workspace->virtual_output : NULL;
}

static struct cmd_results *no_virtual_output(const char *name) {
	if (name) {
		return cmd_results_new(CMD_FAILURE,
				"There is no virtual output '%s'", name);
	}
	return cmd_results_new(CMD_FAILURE,
			"This command only works when called from a workspace");
}

static struct cmd_results *cmd_toggle(const char *name, int argc, char **argv) {
	if (argc > 2) {
		return cmd_results_new(CMD_INVALID, "%s", expected);
	}
	if (config->reading) {
		return cmd_results_new(CMD_INVALID, "%s", expected_config);
	}
	// An output that is split has no virtual output with its name
	struct sway_virtual_output *vo = get_virtual_output(name);
	struct sway_output *output = vo ? vo->output :
		name ? output_by_name_or_id(name) : NULL;
	if (!output) {
		return no_virtual_output(name);
	}

	if (argc == 2) {
		const char *value = argv[1];
		bool enable = strcasecmp(value, "on") == 0 ||
			strcasecmp(value, "yes") == 0 ||
			strcasecmp(value, "true") == 0;
		bool disable = strcasecmp(value, "off") == 0 ||
			strcasecmp(value, "no") == 0 ||
			strcasecmp(value, "false") == 0;
		if (!enable && !disable) {
			return cmd_results_new(CMD_INVALID, "%s", expected);
		}
		if (output->maximize_virtual_output != enable) {
			virtual_output_toggle_maximize(output);
		}
	} else {
		virtual_output_toggle_maximize(output);
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

static bool is_layout_option(const char *arg) {
	return strcasecmp(arg, "layout_type") == 0 ||
		strcasecmp(arg, "layout_default_mode") == 0;
}

static struct cmd_results *virtual_output_layout(const char *name, int argc, char **argv) {
	if (!name || !is_layout_option(argv[0])) {
		return cmd_results_new(CMD_INVALID, "%s", expected);
	}
	struct virtual_output_config *voc =
		virtual_output_config_find_or_create(name);
	if (!voc) {
		return cmd_results_new(CMD_FAILURE,
				"Unable to allocate virtual output config");
	}
	while (argc) {
		int count = 1;
		while (count < argc && !is_layout_option(argv[count])) {
			++count;
		}
		bool valid = false;
		if (strcasecmp(argv[0], "layout_default_mode") == 0) {
			valid = count > 1 && parse_into_modifiers(count - 1, argv + 1,
					&voc->layout_default_modifiers) == count - 1;
		} else if (count == 2 && strcasecmp(argv[1], "horizontal") == 0) {
			voc->layout_type = L_HORIZ;
			valid = true;
		} else if (count == 2 && strcasecmp(argv[1], "vertical") == 0) {
			voc->layout_type = L_VERT;
			valid = true;
		}
		if (!valid) {
			return cmd_results_new(CMD_INVALID, "%s", expected);
		}
		argc -= count;
		argv += count;
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_virtual_output(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "virtual_output", EXPECTED_AT_LEAST, 1))) {
		return error;
	}

	const char *name = NULL;
	if (argc > 1 && strcasecmp(argv[0], "split") != 0 &&
			strcasecmp(argv[0], "toggle") != 0 && !is_layout_option(argv[0])) {
		name = argv[0];
		--argc;
		++argv;
	}

	if (strcasecmp(argv[0], "toggle") == 0) {
		return cmd_toggle(name, argc, argv);
	}

	if (strcasecmp(argv[0], "split") != 0) {
		return virtual_output_layout(name, argc, argv);
	}

	if (argc > 4) {
		return cmd_results_new(CMD_INVALID, "%s", expected);
	}

	enum wlr_direction direction = WLR_DIRECTION_RIGHT;
	bool reset = false;
	double fraction = 0.5;
	int gap = 0;
	if (argc > 1) {
		if (strcasecmp(argv[1], "left") == 0) {
			direction = WLR_DIRECTION_LEFT;
		} else if (strcasecmp(argv[1], "right") == 0 ||
				strcasecmp(argv[1], "v") == 0) {
			direction = WLR_DIRECTION_RIGHT;
		} else if (strcasecmp(argv[1], "up") == 0) {
			direction = WLR_DIRECTION_UP;
		} else if (strcasecmp(argv[1], "down") == 0 ||
				strcasecmp(argv[1], "h") == 0) {
			direction = WLR_DIRECTION_DOWN;
		} else if (strcasecmp(argv[1], "reset") == 0) {
			reset = true;
		} else {
			return cmd_results_new(CMD_INVALID, "%s", expected);
		}
		if (argc > 2) {
			char *end;
			fraction = strtod(argv[2], &end);
			if (*end) {
				return cmd_results_new(CMD_INVALID, "%s", expected);
			}
			fraction = fmin(fmax(0.1, fraction), 0.9);
			if (argc > 3) {
				gap = strtol(argv[3], &end, 10);
				if (*end) {
					return cmd_results_new(CMD_INVALID, "%s", expected);
				}
				if (gap < 0) {
					gap = 0;
				}
			}
		}
	}

	if (config->reading && (!name || reset)) {
		return cmd_results_new(CMD_INVALID, "%s", expected_config);
	}

	if (reset) {
		struct sway_virtual_output *vo = get_virtual_output(name);
		if (!vo) {
			return no_virtual_output(name);
		}
		if (vo->parent) {
			virtual_output_config_forget_split(vo->parent->name);
		}
		virtual_output_split_reset(vo);
		return cmd_results_new(CMD_SUCCESS, NULL);
	}

	if (name) {
		// The split of a virtual output with a name is stored in the config,
		// and applied when a virtual output with that name is available
		struct virtual_output_config *voc =
			virtual_output_config_find_or_create(name);
		if (!voc) {
			return cmd_results_new(CMD_FAILURE,
					"Unable to allocate virtual output config");
		}
		voc->direction = direction;
		voc->fraction = fraction;
		voc->gap = gap;
	} else {
		struct sway_virtual_output *vo = get_virtual_output(NULL);
		if (!vo) {
			return no_virtual_output(NULL);
		}
		virtual_output_split(vo, direction, fraction, gap);
	}
	// The config may declare splits for new virtual outputs too. The output
	// will create those splits when enabled
	if (!config->reading) {
		virtual_outputs_apply_config();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}
