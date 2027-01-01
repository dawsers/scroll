#include <limits.h>
#include <math.h>
#include <linux/input-event-codes.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/util/edges.h>
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/output.h"
#include "sway/tree/arrange.h"
#include "sway/tree/node.h"
#include "sway/tree/tiler.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/tree/layout.h"
#include "sway/desktop/animate.h"
#include "util.h"

// Thickness of the dropzone when dragging to the edge of a layout container
#define DROP_LAYOUT_BORDER 30

// Wheel travel that changes the level
#define LEVEL_SCROLL_STEP 15.0

// Active area of the container to create a split when dropping
#define DROP_SPLIT_FRACTION 0.3

struct seatop_move_tiling_event {
	struct sway_container *con;
	int level; // 0 is con, n is its n-th ancestor
	double d_wheel;
	int buttons;
	struct sway_node *target_node;
	enum wlr_edges target_edge;
	bool split_target;
	double ref_lx, ref_ly; // cursor's x/y at start of op
	bool threshold_reached;
	bool insert_after_target;
	struct wlr_scene_rect *indicator_rect;
	struct wlr_scene_rect *source_rect;
	struct wl_listener target_node_destroy; // Clears target_node if destroyed mid-drag
};

static void handle_end(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	wl_list_remove(&e->target_node_destroy.link);
	wlr_scene_node_destroy(&e->indicator_rect->node);
	e->indicator_rect = NULL;
	wlr_scene_node_destroy(&e->source_rect->node);
	e->source_rect = NULL;
	layout_drag_set(seat, &seat->dragging, false);
}

// Update target_node and its destruction listener
static void set_target_node(struct seatop_move_tiling_event *e, struct sway_node *node) {
	if (e->target_node == node) {
		return;
	}
	wl_list_remove(&e->target_node_destroy.link);
	e->target_node = node;
	if (node) {
		wl_signal_add(&node->events.destroy, &e->target_node_destroy);
	} else {
		wl_list_init(&e->target_node_destroy.link);
	}
	wlr_scene_node_set_enabled(&e->indicator_rect->node, node != NULL);
}

static void handle_target_node_destroy(struct wl_listener *listener, void *data) {
	struct seatop_move_tiling_event *e =
		wl_container_of(listener, e, target_node_destroy);
	set_target_node(e, NULL);
}

static struct sway_container *dragged_container(struct seatop_move_tiling_event *e) {
	struct sway_container *con = e->con;
	for (int i = 0; i < e->level && con->pending.parent; ++i) {
		con = con->pending.parent;
	}
	return con;
}

static void box_to_screen(struct sway_workspace *workspace, struct wlr_box *box) {
	if (layout_overview_workspaces_enabled()) {
		double x = box->x;
		double y = box->y;
		layout_overview_workspaces_global_to_screen(workspace, &x, &y);
		box->x = round(x);
		box->y = round(y);
		box->height *= workspace->jump.scale;
		box->width *= workspace->jump.scale;
	}
}

static void update_source(struct seatop_move_tiling_event *e) {
	struct sway_container *first = dragged_container(e), *last = first;
	while (!first->view) {
		first = first->pending.children->items[0];
	}
	while (!last->view) {
		last = last->pending.children->items[last->pending.children->length - 1];
	}
	struct wlr_box box, end;
	layout_container_global_wlr_box(first, true, &box);
	layout_container_global_wlr_box(last, true, &end);
	box.width = end.x + end.width - box.x;
	box.height = end.y + end.height - box.y;
	box_to_screen(first->pending.workspace, &box);
	wlr_scene_node_set_position(&e->source_rect->node, box.x, box.y);
	wlr_scene_rect_set_size(e->source_rect, box.width, box.height);
}

static void handle_motion_prethreshold(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	double cx = seat->cursor->cursor->x;
	double cy = seat->cursor->cursor->y;
	double sx = e->ref_lx;
	double sy = e->ref_ly;

	// Get the scaled threshold for the output. Even if the operation goes
	// across multiple outputs of varying scales, just use the scale for the
	// output that the cursor is currently on for simplicity.
	struct wlr_output *wlr_output = wlr_output_layout_output_at(
			root->output_layout, cx, cy);
	double output_scale = wlr_output ? wlr_output->scale : 1;
	double threshold = config->tiling_drag_threshold * output_scale;
	threshold *= threshold;

	// If the threshold has been exceeded, start the actual drag
	if ((cx - sx) * (cx - sx) + (cy - sy) * (cy - sy) > threshold) {
		e->threshold_reached = true;
		cursor_set_image(seat->cursor, "grab", NULL);
		// Dragging a window unlocks the viewport of every workspace
		layout_drag_set(seat, &seat->dragging, true);
	}
}

static void update_indicator(struct seatop_move_tiling_event *e, struct wlr_box *box) {
	wlr_scene_node_set_position(&e->indicator_rect->node, box->x, box->y);
	wlr_scene_rect_set_size(e->indicator_rect, box->width, box->height);
}

static void handle_motion_postthreshold(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	struct wlr_surface *surface = NULL;
	double sx, sy;
	struct sway_cursor *cursor = seat->cursor;
	struct sway_node *node = node_at_coords(seat,
			cursor->cursor->x, cursor->cursor->y, &surface, &sx, &sy);

	if (!node) {
		// Eg. hovered over a layer surface such as swaybar
		set_target_node(e, NULL);
		e->target_edge = WLR_EDGE_NONE;
		e->split_target = false;
		return;
	}
	if (node->type == N_WORKSPACE) {
		// Empty workspace
		set_target_node(e, node);
		e->target_edge = WLR_EDGE_NONE;
		e->split_target = false;

		struct wlr_box drop_box;
		if (layout_overview_workspaces_enabled()) {
			struct sway_output *output = node->sway_workspace->output;
			drop_box.x = output->lx + node->sway_workspace->jump.x;
			drop_box.y = output->ly + node->sway_workspace->jump.y;
			drop_box.width = node->sway_workspace->jump.width;
			drop_box.height = node->sway_workspace->jump.height;
		} else {
			workspace_get_box(node->sway_workspace, &drop_box);
		}
		update_indicator(e, &drop_box);
		return;
	}
	struct sway_container *con = node->sway_container;
	// If tiling container, exit
	if (container_is_floating(con)) {
		set_target_node(e, NULL);
		e->target_edge = WLR_EDGE_NONE;
		e->split_target = false;
		return;
	}
	// Deny moving within own workspace if this is the only child
	if (workspace_num_tiling_views(e->con->pending.workspace) == 1 &&
			con->pending.workspace == e->con->pending.workspace) {
		set_target_node(e, NULL);
		e->target_edge = WLR_EDGE_NONE;
		e->split_target = false;
		return;
	}
	struct sway_container *dragged = dragged_container(e);
	bool move_parent = !dragged->pending.parent;
	struct sway_workspace *workspace = con->pending.workspace;
	enum sway_container_layout layout = layout_get_type(workspace);
	struct wlr_box node_box;
	layout_container_global_wlr_box(con, true, &node_box);
	struct sway_container *column = container_toplevel_ancestor(con);
	if (move_parent && con->view && column != con->pending.parent) {
		// The window is inside of a split, use the extent of its top level
		struct wlr_box column_box;
		layout_container_global_wlr_box(column, true, &column_box);
		if (layout == L_HORIZ) {
			node_box.x = column_box.x;
			node_box.width = column_box.width;
		} else {
			node_box.y = column_box.y;
			node_box.height = column_box.height;
		}
	}
	node_box.x -= workspace->x;
	node_box.y -= workspace->y;
	int drop_layout_border = DROP_LAYOUT_BORDER *
		layout_transform_workspace_scale(workspace, true);
	struct wlr_box box = node_box;
	int gap_x = 0, gap_y = 0;
	if (move_parent) {
		// Need a top level container
		if (con->view) {
			con = column;
			if (layout == L_HORIZ) {
				gap_y = workspace->gaps_inner;
				gap_x = workspace->x;
				box.y = workspace->y;
				node_box.y += workspace->y;
				box.height = workspace->height - 2 * workspace->gaps_inner;
			} else {
				gap_x = workspace->gaps_inner;
				gap_y = workspace->y;
				box.x = workspace->x;
				node_box.x += workspace->x;
				box.width = workspace->width - 2 * workspace->gaps_inner;
			}
		}
	} else {
		gap_x = workspace->x;
		gap_y = workspace->y;
	}
	node_box.x += gap_x;
	node_box.y += gap_y;
	box.x += gap_x;
	box.y += gap_y;
	enum wlr_edges edge = WLR_EDGE_NONE;
	int thresh_top = node_box.y + drop_layout_border;
	int thresh_bottom = node_box.y + node_box.height - drop_layout_border;
	int thresh_left = node_box.x + drop_layout_border;
	int thresh_right = node_box.x + node_box.width - drop_layout_border;
	// Map transformed cursor to real workspace
	double cx, cy;
	cursor_get_global_position(cursor, workspace, &cx, &cy);
	if (cy < thresh_top) {
		edge = WLR_EDGE_TOP;
		if (thresh_top < box.y) thresh_top = box.y;
		box.height = drop_layout_border;
	} else if (cy > thresh_bottom) {
		edge = WLR_EDGE_BOTTOM;
		if (thresh_bottom > box.y + box.height) thresh_bottom = box.y + box.height;
		box.y = box.y + box.height - drop_layout_border;
		box.height = drop_layout_border;
	} else if (cx < thresh_left) {
		edge = WLR_EDGE_LEFT;
		if (thresh_left < box.x) thresh_left = box.x;
		box.width = drop_layout_border;
	} else if (cx > thresh_right) {
		edge = WLR_EDGE_RIGHT;
		if (thresh_right > box.x + box.width) thresh_right = box.x + box.width;
		box.x = box.x + box.width - drop_layout_border;
		box.width = drop_layout_border;
	} else {
		// Swap
		edge = WLR_EDGE_NONE;
		box.width = box.width - 2 * drop_layout_border;
		box.height = box.height - 2 * drop_layout_border;
		box.x += drop_layout_border;
		box.y += drop_layout_border;
	}
	bool split = false;
	if (!move_parent && edge == WLR_EDGE_NONE) {
		// Inner dropzone at the closest edge if close enough
		const double thickness = DROP_SPLIT_FRACTION *
			fmin(node_box.width, node_box.height);
		const double distances[] = {
			cy - node_box.y, node_box.y + node_box.height - cy,
			cx - node_box.x, node_box.x + node_box.width - cx,
		};
		const enum wlr_edges edges[] = {
			WLR_EDGE_TOP, WLR_EDGE_BOTTOM, WLR_EDGE_LEFT, WLR_EDGE_RIGHT,
		};
		double closest = distances[0];
		enum wlr_edges closest_edge = edges[0];
		for (int i = 1; i < 4; ++i) {
			if (distances[i] < closest) {
				closest = distances[i];
				closest_edge = edges[i];
			}
		}
		if (closest <= thickness) {
			edge = closest_edge;
			split = true;
		} else {
			// The middle swaps
			const int inset = fmax(thickness, drop_layout_border);
			box.x = node_box.x + inset;
			box.y = node_box.y + inset;
			box.width = node_box.width - 2 * inset;
			box.height = node_box.height - 2 * inset;
		}
	}
	if (!move_parent && edge != WLR_EDGE_NONE && tiler_is_auto(con)) {
		split = true;
	}
	if (split) {
		// The window splits, so mark the half taken by the container
		box = node_box;
		if (edge == WLR_EDGE_LEFT || edge == WLR_EDGE_RIGHT) {
			box.width = node_box.width / 2;
			if (edge == WLR_EDGE_RIGHT) {
				box.x += node_box.width - box.width;
			}
		} else {
			box.height = node_box.height / 2;
			if (edge == WLR_EDGE_BOTTOM) {
				box.y += node_box.height - box.height;
			}
		}
	} else if (!move_parent && edge != WLR_EDGE_NONE) {
		// It will be next to the closest container laid out along the edge, so
		// show that edge
		struct sway_container *sibling = layout_drop_sibling(con, edge);
		layout_container_global_wlr_box(sibling, true, &box);
		if (layout_container_is_toplevel(sibling)) {
			if (layout == L_HORIZ) {
				box.y = workspace->y + workspace->gaps_inner;
				box.height = workspace->height - 2 * workspace->gaps_inner;
			} else {
				box.x = workspace->x + workspace->gaps_inner;
				box.width = workspace->width - 2 * workspace->gaps_inner;
			}
		}
		if (edge == WLR_EDGE_BOTTOM) {
			box.y += box.height - drop_layout_border;
		} else if (edge == WLR_EDGE_RIGHT) {
			box.x += box.width - drop_layout_border;
		}
		if (edge == WLR_EDGE_TOP || edge == WLR_EDGE_BOTTOM) {
			box.height = drop_layout_border;
		} else {
			box.width = drop_layout_border;
		}
	}
	set_target_node(e, con == dragged || container_has_ancestor(con, dragged) ?
		NULL : &con->node);
	e->target_edge = edge;
	e->split_target = split;
	box_to_screen(workspace, &box);
	update_indicator(e, &box);
	// Set focus on container so we can scroll the view
	seat_set_focus(seat, node);
	arrange_workspace(workspace);
	return;
}

static void handle_pointer_motion(struct sway_seat *seat, uint32_t time_msec) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e->threshold_reached) {
		update_source(e);
		handle_motion_postthreshold(seat);
	} else {
		handle_motion_prethreshold(seat);
	}
	transaction_set_animation(ANIMATION_DISABLED);
	transaction_commit_dirty();
	layout_edge_pan_update(seat);
}

static void finalize_move(struct sway_seat *seat) {
	struct seatop_move_tiling_event *e = seat->seatop_data;

	if (!e->target_node) {
		seatop_begin_default(seat);
		return;
	}

	struct sway_container *con = dragged_container(e);
	struct sway_node *target_node = e->target_node;
	struct sway_workspace *workspace = target_node->type == N_WORKSPACE ?
		target_node->sway_workspace : target_node->sway_container->pending.workspace;
	enum wlr_edges edge = e->target_edge;

	if (target_node->type == N_WORKSPACE) {
		// Moving container into workspace
		layout_drag_container_to_workspace(con, workspace);
	} else {
		layout_drag_container_to_container(con, target_node->sway_container, workspace,
			edge, e->split_target);
	}
	ipc_event_window(e->con, "move");
	seat_set_focus(seat, &e->con->node);
	arrange_workspace(workspace);
	transaction_set_animation(ANIMATION_WINDOW_MOVE);
	transaction_commit_dirty();
	seatop_begin_default(seat);
}

static void handle_pointer_scroll(struct sway_seat *seat,
		struct wlr_pointer_axis_event *event) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (event->orientation != WL_POINTER_AXIS_VERTICAL_SCROLL) {
		return;
	}
	e->d_wheel += event->delta;
	if (fabs(e->d_wheel) >= LEVEL_SCROLL_STEP) {
		bool up = e->d_wheel < 0;
		e->d_wheel = 0.0;
		seatop_move_tiling_level(seat, up ? TILING_DRAG_LEVEL_PARENT : TILING_DRAG_LEVEL_CHILD, 0);
	}
}

static void handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		// This is another button, not the dragging one
		++e->buttons;
		if (button == BTN_LEFT || button == BTN_RIGHT) {
			seatop_move_tiling_level(seat, TILING_DRAG_LEVEL_CYCLE, 0);
		}
	} else if (--e->buttons <= 0) {
		finalize_move(seat);
	}
}

static void handle_tablet_tool_tip(struct sway_seat *seat,
		struct sway_tablet_tool *tool, uint32_t time_msec,
		enum wlr_tablet_tool_tip_state state) {
	if (state == WLR_TABLET_TOOL_TIP_UP) {
		finalize_move(seat);
	}
}

static void handle_unref(struct sway_seat *seat, struct sway_container *con) {
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e->target_node == &con->node) { // Drop target
		set_target_node(e, NULL);
	}
	if (e->con == con) { // The container being moved
		seatop_begin_default(seat);
	}
}

static const struct sway_seatop_impl seatop_impl = {
	.button = handle_button,
	.pointer_motion = handle_pointer_motion,
	.pointer_axis = handle_pointer_scroll,
	.tablet_tool_tip = handle_tablet_tool_tip,
	.unref = handle_unref,
	.end = handle_end,
	.allow_edge_pan = true,
};

void seatop_begin_move_tiling_threshold(struct sway_seat *seat,
		struct sway_container *con) {
	seatop_end(seat);

	struct seatop_move_tiling_event *e =
		calloc(1, sizeof(struct seatop_move_tiling_event));
	if (!e) {
		return;
	}

	const float *selected = config->border_colors.selected.border;
	float source[4] = {
		selected[0] * .5,
		selected[1] * .5,
		selected[2] * .5,
		selected[3] * .5
	};
	e->source_rect = wlr_scene_rect_create(seat->scene_tree, 0, 0, source);
	if (!e->source_rect) {
		free(e);
		return;
	}

	const float *indicator = config->border_colors.focused.indicator;
	float color[4] = {
		indicator[0] * .5,
		indicator[1] * .5,
		indicator[2] * .5,
		indicator[3] * .5,
	};
	e->indicator_rect = wlr_scene_rect_create(seat->scene_tree, 0, 0, color);
	if (!e->indicator_rect) {
		wlr_scene_node_destroy(&e->source_rect->node);
		free(e);
		return;
	}
	wlr_scene_node_set_enabled(&e->indicator_rect->node, false);

	e->con = con;
	e->buttons = max(1, seat->cursor->pressed_button_count);
	e->ref_lx = seat->cursor->cursor->x;
	e->ref_ly = seat->cursor->cursor->y;
	wl_list_init(&e->target_node_destroy.link);
	e->target_node_destroy.notify = handle_target_node_destroy;

	seat->seatop_impl = &seatop_impl;
	seat->seatop_data = e;

	container_raise_floating(con);
	transaction_set_animation(ANIMATION_DISABLED);
	transaction_commit_dirty();
	wlr_seat_pointer_notify_clear_focus(seat->wlr_seat);
}

void seatop_begin_move_tiling(struct sway_seat *seat,
		struct sway_container *con) {
	seatop_begin_move_tiling_threshold(seat, con);
	struct seatop_move_tiling_event *e = seat->seatop_data;
	if (e) {
		e->threshold_reached = true;
		cursor_set_image(seat->cursor, "grab", NULL);
		layout_drag_set(seat, &seat->dragging, true);
	}
}

void seatop_move_tiling_level(struct sway_seat *seat,
		enum sway_tiling_drag_level op, int level) {
	if (seat->seatop_impl != &seatop_impl) {
		return;
	}
	struct seatop_move_tiling_event *e = seat->seatop_data;
	int top = 0;
	for (struct sway_container *con = e->con; con->pending.parent; con = con->pending.parent) {
		++top;
	}
	switch (op) {
	case TILING_DRAG_LEVEL_PARENT:
		level = e->level + 1;
		break;
	case TILING_DRAG_LEVEL_CHILD:
		level = e->level - 1;
		break;
	case TILING_DRAG_LEVEL_CYCLE:
		level = e->level < top ? e->level + 1 : 0;
		break;
	case TILING_DRAG_LEVEL_SET:
		break;
	}
	level = max(0, min(level, top));
	if (level != e->level) {
		e->level = level;
		handle_pointer_motion(seat, 0);
	}
}
