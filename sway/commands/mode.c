#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/tree/tiler.h"
#include "list.h"
#include "sway/log.h"
#include "stringop.h"

// Must be in order for the bsearch
static const struct cmd_handler mode_handlers[] = {
	{ "bindcode", cmd_bindcode },
	{ "bindgesture", cmd_bindgesture },
	{ "bindswitch", cmd_bindswitch },
	{ "bindsym", cmd_bindsym },
	{ "import", cmd_import },
	{ "set", cmd_set },
	{ "unbindcode", cmd_unbindcode },
	{ "unbindgesture", cmd_unbindgesture },
	{ "unbindswitch", cmd_unbindswitch },
	{ "unbindsym", cmd_unbindsym },
};

struct sway_mode *mode_find(const char *name) {
	for (int i = 0; i < config->modes->length; ++i) {
		struct sway_mode *mode = config->modes->items[i];
		if (strcmp(mode->name, name) == 0) {
			return mode;
		}
	}
	return NULL;
}

// Add `mode` and its imports to `sources`, each of them once
static void add_sources(list_t *sources, struct sway_mode *mode) {
	if (!mode || list_find(sources, mode) != -1) {
		return;
	}
	list_add(sources, mode);
	for (int i = 0; i < mode->imports->length; ++i) {
		add_sources(sources, mode_find(mode->imports->items[i]));
	}
}

// Called when creating a mode or when it imports another one, because other
// modes may already import it
static void update_sources(void) {
	for (int i = 0; i < config->modes->length; ++i) {
		struct sway_mode *mode = config->modes->items[i];
		list_reset(mode->sources);
		add_sources(mode->sources, mode);
	}
}

struct sway_mode *mode_create(const char *name, bool pango) {
	struct sway_mode *mode = calloc(1, sizeof(struct sway_mode));
	if (!mode) {
		return NULL;
	}
	mode->name = strdup(name);
	mode->keysym_bindings = create_list();
	mode->keycode_bindings = create_list();
	mode->mouse_bindings = create_list();
	mode->switch_bindings = create_list();
	mode->gesture_bindings = create_list();
	mode->imports = create_list();
	mode->sources = create_list();
	mode->pango = pango;
	list_add(config->modes, mode);
	update_sources();
	return mode;
}

// import <mode>
// Makes the bindings of <mode> active in the current mode, after its own
struct cmd_results *cmd_import(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "import", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}

	char *name = argv[0];
	strip_quotes(name);
	// The mode can be defined later on in the config
	if (!config->reading && !mode_find(name)) {
		return cmd_results_new(CMD_INVALID, "Unknown mode `%s'", name);
	}
	list_t *imports = config->current_mode->imports;
	if (list_seq_find(imports,
				(int (*)(const void *, const void *))strcmp, name) == -1) {
		list_add(imports, strdup(name));
		update_sources();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

// The default mode, or the one that replaces it for the layout in focus
static struct sway_mode *default_mode(void) {
	struct sway_container *focus = seat_get_focused_container(input_manager_current_seat());
	const char *name = config->layout_options[focus ? tiler_kind(focus) : LAYOUT_NONE].mode;
	struct sway_mode *mode = name ? mode_find(name) : NULL;
	return mode ? mode : mode_find("default");
}

static void set_current_mode(struct sway_mode *mode) {
	config->current_mode = mode;
	sway_log(SWAY_DEBUG, "Switching to mode `%s' (pango=%d)", mode->name, mode->pango);
	// trigger IPC mode event
	ipc_event_mode(mode->name, mode->pango);
}

void mode_update_default(void) {
	if (config->mode_override || config->reading) {
		return;
	}
	struct sway_mode *mode = default_mode();
	if (mode != config->current_mode) {
		set_current_mode(mode);
	}
}

struct cmd_results *cmd_mode(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "mode", EXPECTED_AT_LEAST, 1))) {
		return error;
	}

	bool pango = strcmp(*argv, "--pango_markup") == 0;
	if (pango) {
		argc--; argv++;
		if (argc == 0) {
			return cmd_results_new(CMD_FAILURE, "Mode name is missing");
		}
	}

	if (config->reading && argc == 1) {
		return cmd_results_new(CMD_DEFER, NULL);
	}

	char *mode_name = *argv;
	strip_quotes(mode_name);
	struct sway_mode *mode = mode_find(mode_name);
	// Create mode if it doesn't exist
	if (!mode && argc > 1) {
		mode = mode_create(mode_name, pango);
		if (!mode) {
			return cmd_results_new(CMD_FAILURE, "Unable to allocate mode");
		}
	}
	if (!mode) {
		error = cmd_results_new(CMD_INVALID, "Unknown mode `%s'", mode_name);
		return error;
	}
	if (argc == 1) {
		config->mode_override = strcmp(mode->name, "default") != 0;
		set_current_mode(config->mode_override ? mode : default_mode());
		return cmd_results_new(CMD_SUCCESS, NULL);
	}

	// Create binding
	struct sway_mode *stored_mode = config->current_mode;
	config->current_mode = mode;
	struct cmd_results *result = config_subcommand(argv + 1, argc - 1,
			mode_handlers, sizeof(mode_handlers));
	config->current_mode = stored_mode;

	return result;
}
