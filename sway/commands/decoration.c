#include <math.h>
#include <stdlib.h>
#include <wlr/render/pass.h>
#include <wlr/render/wlr_renderer.h>
#include "log.h"
#include "util.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/server.h"
#include "sway/layers.h"
#include "sway/tree/container.h"

#define BLUR_SIZE_MAX 100

static int parse_blur_passes(const char *arg) {
	int passes = atoi(arg);
	if (passes < 0) {
		return 0;
	}
	return passes > WLR_RENDER_BLUR_MAX_PASSES ? WLR_RENDER_BLUR_MAX_PASSES : passes;
}

static double parse_blur_size(const char *arg) {
	double size = strtod(arg, NULL);
	// Not a number is 0 too
	return size > 0.0 ? fmin(size, BLUR_SIZE_MAX) : 0.0;
}

static void blur_check_renderer(void) {
	static bool warned = false;
	if (!warned && server.renderer != NULL && !server.renderer->features.blur) {
		sway_log(SWAY_INFO, "Blur is enabled, but this renderer doesn't support blur. "
			"It needs the vulkan renderer (WLR_RENDERER=vulkan).");
		warned = true;
	}
}

struct cmd_results *cmd_decoration(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "decoration", EXPECTED_AT_LEAST, 2))) {
		return error;
	}
	struct sway_container *container = config->handler_context.container;
	if (!container || !container->view) {
		return cmd_results_new(CMD_INVALID, "Only views can have decorations");
	}
	int i = 0;
	while (i < argc) {
		if (strcmp(argv[i], "border_radius") == 0 && i + 1 < argc) {
			container->pending.decoration.border_radius = fmax(atoi(argv[++i]), 0); ++i;
		} else if (strcmp(argv[i], "shadow") == 0 && i + 1 < argc) {
			container->pending.decoration.shadow = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "shadow_dynamic") == 0 && i + 1 < argc) {
			container->pending.decoration.shadow_dynamic = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "shadow_size") == 0 && i + 1 < argc) {
			container->pending.decoration.shadow_size = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_blur") == 0 && i + 1 < argc) {
			container->pending.decoration.shadow_blur = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_offset") == 0 && i + 2 < argc) {
			container->pending.decoration.shadow_offset_x = atoi(argv[++i]);
			container->pending.decoration.shadow_offset_y = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_color") == 0 && (i + 1 < argc && argv[i+ 1][0] == '#')) {
			uint32_t color;
			parse_color(argv[++i], &color);
			float fcolor[4];
			color_to_rgba(fcolor, color);
			container->pending.decoration.shadow_color_r = fcolor[0];
			container->pending.decoration.shadow_color_g = fcolor[1];
			container->pending.decoration.shadow_color_b = fcolor[2];
			container->pending.decoration.shadow_color_a = fcolor[3];
			++i;
		} else if (strcmp(argv[i], "dim") == 0 && i + 1 < argc) {
			container->pending.decoration.dim = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "dim_color") == 0 && (i + 1 < argc && argv[i+ 1][0] == '#')) {
			uint32_t color;
			parse_color(argv[++i], &color);
			float fcolor[4];
			color_to_rgba(fcolor, color);
			container->pending.decoration.dim_color_r = fcolor[0];
			container->pending.decoration.dim_color_g = fcolor[1];
			container->pending.decoration.dim_color_b = fcolor[2];
			container->pending.decoration.dim_color_a = fcolor[3];
			++i;
		} else if (strcmp(argv[i], "blur") == 0 && i + 1 < argc) {
			container->pending.decoration.blur = parse_boolean(argv[++i],
				container->pending.decoration.blur); ++i;
			if (container->pending.decoration.blur) {
				blur_check_renderer();
			}
		} else if (strcmp(argv[i], "blur_passes") == 0 && i + 1 < argc) {
			container->pending.decoration.blur_passes = parse_blur_passes(argv[++i]); ++i;
		} else if (strcmp(argv[i], "blur_size") == 0 && i + 1 < argc) {
			container->pending.decoration.blur_size = parse_blur_size(argv[++i]); ++i;
		} else {
			return cmd_results_new(CMD_INVALID,
				"Expected 'decoration [border_radius <n>] [shadow true|false] "
				"[shadow_dynamic true|false] [shadow_size <n>] [shadow_blur <n>] [shadow_offset x y] "
				"[shadow_color #RRGGBBAA] [dim true|false] [dim_color #RRGGBBAA] "
				"[blur true|false] [blur_passes <n>] [blur_size <n>]'");
		}
	}
	container_update(container);
	node_set_dirty(&container->node);

	return cmd_results_new(CMD_SUCCESS, NULL);
}

struct cmd_results *cmd_default_decoration(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "default_decoration", EXPECTED_AT_LEAST, 2))) {
		return error;
	}
	int i = 0;
	while (i < argc) {
		if (strcmp(argv[i], "border_radius") == 0 && i + 1 < argc) {
			config->decoration.border_radius = fmax(atoi(argv[++i]), 0); ++i;
		} else if (strcmp(argv[i], "shadow") == 0 && i + 1 < argc) {
			config->decoration.shadow = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "shadow_dynamic") == 0 && i + 1 < argc) {
			config->decoration.shadow_dynamic = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "shadow_size") == 0 && i + 1 < argc) {
			config->decoration.shadow_size = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_blur") == 0 && i + 1 < argc) {
			config->decoration.shadow_blur = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_offset") == 0 && i + 2 < argc) {
			config->decoration.shadow_offset[0] = atoi(argv[++i]);
			config->decoration.shadow_offset[1] = atoi(argv[++i]); ++i;
		} else if (strcmp(argv[i], "shadow_color") == 0 && (i + 1 < argc && argv[i+ 1][0] == '#')) {
			uint32_t color;
			parse_color(argv[++i], &color);
			color_to_rgba(config->decoration.shadow_color, color);
			++i;
		} else if (strcmp(argv[i], "dim") == 0 && i + 1 < argc) {
			config->decoration.dim = parse_boolean(argv[++i], true); ++i;
		} else if (strcmp(argv[i], "dim_color") == 0 && (i + 1 < argc && argv[i+ 1][0] == '#')) {
			uint32_t color;
			parse_color(argv[++i], &color);
			color_to_rgba(config->decoration.dim_color, color);
			++i;
		} else if (strcmp(argv[i], "blur") == 0 && i + 1 < argc) {
			config->decoration.blur = parse_boolean(argv[++i], config->decoration.blur); ++i;
			if (config->decoration.blur) {
				blur_check_renderer();
			}
		} else if (strcmp(argv[i], "blur_passes") == 0 && i + 1 < argc) {
			config->decoration.blur_passes = parse_blur_passes(argv[++i]); ++i;
		} else if (strcmp(argv[i], "blur_size") == 0 && i + 1 < argc) {
			config->decoration.blur_size = parse_blur_size(argv[++i]); ++i;
		} else {
			return cmd_results_new(CMD_INVALID,
				"Expected 'default_decoration [border_radius <n>] [shadow true|false] "
				"[shadow_dynamic true|false] [shadow_size <n>] [shadow_blur <n>] [shadow_offset x y] "
				"[shadow_color #RRGGBBAA] [dim true|false] [dim_color #RRGGBBAA] "
				"[blur true|false] [blur_passes <n>] [blur_size <n>]'");
		}
	}
	if (!config->reading) {
		// Layer surfaces may be using the default blur passes and size
		layer_surfaces_update_blur();
	}
	return cmd_results_new(CMD_SUCCESS, NULL);
}

// layer_blur <namespace> true|false [passes <n>] [size <n>]
struct cmd_results *cmd_layer_blur(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "layer_blur", EXPECTED_AT_LEAST, 2))) {
		return error;
	}

	const char *namespace = argv[0];
	struct layer_blur_config *layer_blur = layer_blur_config_find(namespace);
	if (!layer_blur) {
		layer_blur = calloc(1, sizeof(*layer_blur));
		if (!layer_blur || !(layer_blur->namespace = strdup(namespace))) {
			free(layer_blur);
			return cmd_results_new(CMD_FAILURE, "Unable to allocate layer blur config");
		}
		layer_blur->passes = -1;
		layer_blur->size = -1.0;
		list_add(config->layer_blurs, layer_blur);
	}

	layer_blur->enabled = parse_boolean(argv[1], layer_blur->enabled);
	if (layer_blur->enabled) {
		blur_check_renderer();
	}
	for (int i = 2; i < argc; i += 2) {
		if (i + 1 >= argc) {
			return cmd_results_new(CMD_INVALID,
				"Expected 'layer_blur <namespace> true|false [passes <n>] [size <n>]'");
		}
		if (strcmp(argv[i], "passes") == 0) {
			layer_blur->passes = parse_blur_passes(argv[i + 1]);
		} else if (strcmp(argv[i], "size") == 0) {
			layer_blur->size = parse_blur_size(argv[i + 1]);
		} else {
			return cmd_results_new(CMD_INVALID,
				"Expected 'layer_blur <namespace> true|false [passes <n>] [size <n>]'");
		}
	}

	if (!config->reading) {
		layer_surfaces_update_blur();
	}

	return cmd_results_new(CMD_SUCCESS, NULL);
}
