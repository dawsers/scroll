#ifndef _SWAY_TILER_H
#define _SWAY_TILER_H
#include <stdbool.h>
#include <wlr/util/edges.h>
#include "sway/tree/layout.h"

// Scroll supports different automatic or semi-automatic tiling layouts that
// apply to top level containers in the default scrolling layout.

// Kind is the type of layout applied to a top level container

const char *tiler_kind_name(enum sway_layout_kind kind);
bool tiler_kind_parse(const char *name, enum sway_layout_kind *kind);
bool tiler_parse_edge(const char *name, enum wlr_edges *edge);

enum sway_layout_kind tiler_kind(struct sway_container *con);
bool tiler_is_auto(struct sway_container *con);

// Sets the kind of a top when created
void tiler_init(struct sway_container *top, enum sway_layout_kind kind);
// Change the kind of a top level and re-arrange its containers
void tiler_convert(struct sway_container *top, enum sway_layout_kind kind);
// Call before arranging a workspace. Makes sure the tree of a top level adopts
// its layout
void tiler_arrange(struct sway_container *top);

// These two functions mark a block of code where layouts shouldn't change shape
// because there are operations on their containers going on. Arrange the
// workspaces after the block.
void tiler_hold(void);
void tiler_release(void);

// Add `con`, which has no parent, to the automatic layout of `active`
void tiler_add(struct sway_container *active, struct sway_container *con);
// The same, on an edge of the window `target`
void tiler_drop(struct sway_container *target, struct sway_container *con,
	enum wlr_edges edge);
// Call after `con` is placed in its top level layout to update its structure
// and re-arrange its new top level
void tiler_placed(struct sway_container *con);
// Call after moving `group` from another top level, so its windows are added
// to the new layout
void tiler_settle(struct sway_container *group);
// Exchange `con` and `target` (neighbors). Returns false if their layout doesn't
// support it
bool tiler_move(struct sway_container *con, struct sway_container *target);
// Set the master property of a container and its children
void tiler_set_master(struct sway_container *con, bool master);
// Call when swapping/exchanging containers to also swap their layout state
void tiler_swap_state(struct sway_container *con1, struct sway_container *con2);
// Exchange the places of two containers of the same workspace
void tiler_exchange(struct sway_container *con1, struct sway_container *con2);
// Make sure a container `con` that is going to exchange places in a splitv|h
// layout gets wrapped into a new root container if needed
void tiler_keep_root(struct sway_container *con);

// Returns the first or last view for DIR_BEGIN|DIR_END in `con`s master layout
struct sway_container *tiler_area_end(struct sway_container *con, bool first);
// Move `con` to DIR_BEGIN|DIR_END. Return false if not possible
bool tiler_move_to_end(struct sway_container *con, bool first);

// Call after resizing `con`
void tiler_resized(struct sway_container *con);

// Returns the of `window` where the next insertion will happen
enum wlr_edges tiler_next_edge(struct sway_container *window);

// layout <kind> <command>. Returns an error, or NULL
struct cmd_results *tiler_command(struct sway_container *window, int argc, char **argv);

#endif
