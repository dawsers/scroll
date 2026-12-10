#include "sway/commands.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "util.h"

struct cmd_results *cmd_floating_on_top(int argc, char **argv) {
	struct cmd_results *error = NULL;
	if ((error = checkarg(argc, "floating_on_top", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	struct sway_container *container = config->handler_context.container;
	if (!container || !container_is_floating_or_child(container)) {
		return cmd_results_new(CMD_INVALID, "'floating_on_top' needs a floating container");
	}

	container = container_toplevel_ancestor(container);

	container->floating_on_top = parse_boolean(argv[0], container->floating_on_top);
	node_set_dirty(&container->node);

	return cmd_results_new(CMD_SUCCESS, NULL);
}
