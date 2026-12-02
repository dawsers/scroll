#include <stdlib.h>
#include <strings.h>
#include "sway/commands.h"
#include "sway/input/seat.h"

struct cmd_results *cmd_tiling_drag_level(int argc, char **argv) {
	struct cmd_results *error;
	if ((error = checkarg(argc, "tiling_drag_level", EXPECTED_EQUAL_TO, 1))) {
		return error;
	}
	enum sway_tiling_drag_level op = TILING_DRAG_LEVEL_SET;
	int level = 0;
	if (strcasecmp(argv[0], "parent") == 0) {
		op = TILING_DRAG_LEVEL_PARENT;
	} else if (strcasecmp(argv[0], "child") == 0) {
		op = TILING_DRAG_LEVEL_CHILD;
	} else if (strcasecmp(argv[0], "cycle") == 0) {
		op = TILING_DRAG_LEVEL_CYCLE;
	} else {
		char *end;
		level = strtol(argv[0], &end, 10);
		if (end == argv[0] || *end || level < 0) {
			return cmd_results_new(CMD_INVALID,
				"Expected 'tiling_drag_level parent|child|cycle|<level>'");
		}
	}
	seatop_move_tiling_level(config->handler_context.seat, op, level);
	return cmd_results_new(CMD_SUCCESS, NULL);
}
