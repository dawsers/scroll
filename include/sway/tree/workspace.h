#ifndef _SWAY_WORKSPACE_H
#define _SWAY_WORKSPACE_H

#include <stdbool.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_ext_workspace_v1.h>
#include "sway/config.h"
#include "sway/tree/layout.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "sway/tree/virtual_output.h"

struct sway_view;
struct sway_virtual_output;

struct sway_workspace_state {
	struct sway_container *fullscreen;
	double x, y;
	int width, height;
	double scale;
	list_t *floating;
	list_t *tiling;

	struct sway_container *focused_inactive_child;
	bool focused;

	// Virtual output showing the special workspace, or NULL if it is hidden
	struct sway_virtual_output *special_vo;
};

// Axis chosen to pan the scrolling gesture
enum sway_scroll_axis {
	SCROLL_AXIS_NONE, // not chosen yet
	SCROLL_AXIS_HORIZONTAL,
	SCROLL_AXIS_VERTICAL,
};

struct sway_workspace {
	struct sway_node node;

	struct {
		struct wlr_scene_tree *tiling;
		struct wlr_scene_tree *fullscreen;
		struct wlr_scene_rect *dim; // dimming rectangle for special workspaces
	} layers;

	struct sway_container *fullscreen;

	char *name;
	char *representation;

	double x, y;
	int width, height;
	double scale;
	struct sway_scroller layout;

	struct side_gaps current_gaps;
	int gaps_inner;
	struct side_gaps gaps_outer;

	struct sway_output *output; // NULL if no outputs are connected
	struct sway_virtual_output *virtual_output; // NULL if not attached
	list_t *floating;           // struct sway_container
	list_t *tiling;             // struct sway_container
	list_t *output_priority;
	bool urgent;

	bool special;
	bool special_lost_container; // for workspace_special_close_empty

	struct {
		double x, y;
		double width, height;
		double scale;
		struct wlr_scene_tree *text_tree;
		struct sway_text_node *text;
		struct wlr_scene_tree *name_tree;
		struct sway_text_node *name;
	} jump;

	struct {
		double x, y; // in layout coordinates
		double dx, dy; // displacement of the scrolling gesture
		double start_x, start_y; // pan when the scrolling gesture began
		double raw_x, raw_y; // movement before choosing an axis in scrolling gestures
		enum sway_scroll_axis axis; // axis chosen to pan a scrolling gesture
		int edge_panning; // seats panning with the pointer in the outer gaps
		// Disable focusing until clicking when a scrolling gesture pans the
		// unlocked viewport
		bool hold_focus;
	} pan;

	struct {
		struct sway_animated_variable s; // scale for overview/zoom
		struct sway_animated_variable off; // offset during a workspace switch
		struct sway_animated_variable pan_x, pan_y; // pan on screen
	} animation;

	struct sway_workspace_state current;
	struct wlr_ext_workspace_handle_v1 *ext_workspace; // Always set.
};

struct workspace_config *workspace_find_config(const char *ws_name);

struct sway_output *workspace_get_assigned_output(const char *ws_name,
		struct sway_virtual_output **vo);

struct sway_output *workspace_get_initial_output(const char *name);

struct sway_workspace *workspace_create(struct sway_output *output,
		const char *name);

struct sway_workspace *workspace_create_in_virtual_output(
		struct sway_virtual_output *vo, const char *name);

void workspace_destroy(struct sway_workspace *workspace);

void workspace_begin_destroy(struct sway_workspace *workspace);

void workspace_consider_destroy(struct sway_workspace *ws);

char *workspace_next_name(const char *output_name);

char *workspace_next_name_in_virtual_output(struct sway_virtual_output *vo);

struct sway_workspace *workspace_auto_back_and_forth(
		struct sway_workspace *workspace);

bool workspace_switch(struct sway_workspace *workspace);

struct sway_workspace *workspace_by_number(const char* name);

struct sway_workspace *workspace_by_name(const char*);

struct sway_workspace *workspace_output_next(struct sway_workspace *current);

struct sway_workspace *workspace_next(struct sway_workspace *current);

struct sway_workspace *workspace_output_prev(struct sway_workspace *current);

struct sway_workspace *workspace_prev(struct sway_workspace *current);

bool workspace_is_visible(struct sway_workspace *ws);

/**
 * Special workspaces
 */
#define WORKSPACE_SPECIAL_PREFIX "special:"

bool workspace_name_is_special(const char *name);

struct sway_workspace *workspace_get_base(struct sway_workspace *ws);

bool workspace_is_under_special(struct sway_workspace *ws);

/**
 * Returns whether `ws` is either a currently displayed special workspace
 * or the base workspace for its virtual output. The virtual output
 * doesn't need to be visible.
 */
bool workspace_virtual_output_shows(struct sway_workspace *ws);

bool workspace_list_has_regular(list_t *workspaces);

void workspace_special_show(struct sway_workspace *ws);

void workspace_special_hide(struct sway_workspace *ws);

struct sway_workspace *workspace_special_get_current(void);

void workspace_special_close_empty(void);

/**
 * Start a special workspace animation. Called at transaction time.
 */
void workspace_special_slide(struct sway_workspace *ws, bool in,
		struct sway_animation_spec *spec, struct sway_animation_group *group);

/**
 * How much of the special workspace is on screen while it slides (0 to 1)
 */
double workspace_special_slide_fraction(struct sway_workspace *ws);

// Like workspace_is_visible(), but ignoring workspace switch animations.
// Used to report workspace visible state to clients (IPC, ext-workspace).
bool workspace_is_visible_settled(struct sway_workspace *ws);

/**
 * Is this workspace taking part in a switch animation right now?
 */
bool workspace_is_panning(struct sway_workspace *ws);

/**
 * Start the animation of a workspace switch. Called at transaction time, so any
 * number of switches in the same transaction are condensed into one animation.
 * `spec` is the animation to use, NULL for none, and `group` the animation
 * group of the transaction.
 */
void workspace_switch_animate(struct sway_output *output,
		struct sway_workspace *from, struct sway_workspace *to,
		struct sway_animation_spec *spec, struct sway_animation_group *group);

/**
 * Returns the animated offset for the workspace during a workspace switch
 */
double workspace_switch_offset(struct sway_workspace *ws);

/**
 * Take a workspace out of the scene graph.
 */
void workspace_hide(struct sway_workspace *ws);

/**
 * True if the container is inside the viewport of its workspace.
 */
bool workspace_container_visible(struct sway_workspace *workspace,
		struct sway_container *container, bool animated);

bool workspace_is_empty(struct sway_workspace *ws);

bool workspace_is_fullscreen(struct sway_workspace *ws);

void workspace_output_raise_priority(struct sway_workspace *workspace,
		struct sway_output *old_output, struct sway_output *new_output);

void workspace_output_add_priority(struct sway_workspace *workspace,
		struct sway_output *output);

void workspace_virtual_output_raise_priority(struct sway_workspace *ws);

struct sway_output *workspace_output_get_highest_available(
		struct sway_workspace *ws, struct sway_virtual_output **vo);

void workspace_detect_urgent(struct sway_workspace *workspace);

void workspace_for_each_container(struct sway_workspace *ws,
		void (*f)(struct sway_container *con, void *data), void *data);

struct sway_container *workspace_find_container(struct sway_workspace *ws,
		bool (*test)(struct sway_container *con, void *data), void *data);

void workspace_detach(struct sway_workspace *workspace);

struct sway_container *workspace_add_tiling(struct sway_workspace *workspace,
		struct sway_container *con);

void workspace_add_floating(struct sway_workspace *workspace,
		struct sway_container *con);

/**
 * Adds a tiling container to the workspace without considering
 * the workspace_layout, so the con will not be split.
 */
void workspace_insert_tiling_direct(struct sway_workspace *workspace,
		struct sway_container *con, int index);

struct sway_container *workspace_insert_tiling(struct sway_workspace *workspace,
		struct sway_container *con, int index);

void workspace_remove_gaps(struct sway_workspace *ws);

void workspace_add_gaps(struct sway_workspace *ws);

void workspace_update_representation(struct sway_workspace *ws);

void workspace_get_box(struct sway_workspace *workspace, struct wlr_box *box);

size_t workspace_num_tiling_views(struct sway_workspace *ws);

size_t workspace_num_sticky_containers(struct sway_workspace *ws);

/**
 * Swaps two workspaces. If name_only is true, only their names are swapped.
 */
void workspace_swap(struct sway_workspace *first, struct sway_workspace *second,
		bool name_only);

void workspace_move_to_output(struct sway_workspace *workspace,
		struct sway_output *output);

bool sway_ext_workspace_init(void);
void sway_ext_workspace_output_enable(struct sway_output *output);
void sway_ext_workspace_output_disable(struct sway_output *output);

/**
 * Geometry of the virtual output the workspace belongs to. The usable area is
 * relative to the physical output, the output area is in layout coordinates.
 */
struct wlr_box *workspace_get_output_area(struct sway_workspace *workspace);

struct wlr_box *workspace_get_output_usable_area(struct sway_workspace *workspace);

/**
 * True when the virtual output of this workspace does not cover the whole
 * physical output (ie. the physical output is split).
 */
bool workspace_is_split_output(struct sway_workspace *workspace);

/** Move a workspace to another virtual output. */
void workspace_move_to_virtual_output(struct sway_workspace *workspace,
		struct sway_virtual_output *virtual_output);

#endif
