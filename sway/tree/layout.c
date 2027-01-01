#include "sway/tree/layout.h"
#include "sway/tree/tiler.h"
#include "sway/output.h"
#include "sway/tree/workspace.h"
#include "sway/tree/filter.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/arrange.h"
#include "sway/sway_text_node.h"
#include "sway/input/seat.h"
#include "sway/server.h"
#include "util.h"
#include <wayland-util.h>
#include "sway/input/keyboard.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "wlr/types/wlr_cursor.h"
#include "sway/ipc-server.h"
#include <libevdev/libevdev.h>
#include "sway/desktop/animate.h"
#include "sway/criteria.h"

struct sway_trails {
	list_t *trails;
	int active;
};

struct sway_trail {
	list_t *marks;
	int active;
};

static struct sway_trails *trails = NULL;

enum wlr_direction layout_to_wlr_direction(enum sway_layout_direction dir) {
	switch (dir) {
	case DIR_LEFT:
		return WLR_DIRECTION_LEFT;
	case DIR_RIGHT:
		return WLR_DIRECTION_RIGHT;
	case DIR_UP:
		return WLR_DIRECTION_UP;
	case DIR_DOWN:
		return WLR_DIRECTION_DOWN;
	case DIR_BEGIN:
		return WLR_DIRECTION_LEFT;
	case DIR_END:
		return WLR_DIRECTION_RIGHT;
	default:
		// In case of a user mistake
		return WLR_DIRECTION_RIGHT;
	}
}

double layout_get_default_width(struct sway_workspace *workspace) {
	struct sway_output *output = workspace->output;
	if (output && output->scroller_options.default_width >= 0) {
		return output->scroller_options.default_width;
	}
	return config->layout_default_width;
}

double layout_get_default_height(struct sway_workspace *workspace) {
	struct sway_output *output = workspace->output;
	if (output && output->scroller_options.default_height >= 0) {
		return output->scroller_options.default_height;
	}
	return config->layout_default_height;
}

list_t *layout_get_widths(struct sway_output *output) {
	if (output->scroller_options.widths) {
		return output->scroller_options.widths;
	}
	return config->layout_widths;
}

list_t *layout_get_heights(struct sway_output *output) {
	if (output->scroller_options.heights) {
		return output->scroller_options.heights;
	}
	return config->layout_heights;
}

static void toggle_size_init(struct sway_workspace *workspace);
static void fit_arrange_fractions(struct sway_container *container,
				enum sway_layout_axis axis);
static void fit_arrange_fractions_with_parent(struct sway_container *container);

void layout_init(struct sway_workspace *workspace) {
	layout_modifiers_init(workspace);
	workspace->layout.overview.mode = OVERVIEW_DISABLED;
	workspace->layout.overview.mem_scale = -1.0f;  // disabled
	workspace->layout.overview.mem_pan_x = 0.0;
	workspace->layout.overview.mem_pan_y = 0.0;
	workspace->layout.overview.content = (struct wlr_fbox){0};
	workspace->layout.overview.tiling_scale = 0.0;
	workspace->layout.locked = true;
	workspace->layout.align = ALIGN_NONE;
	workspace->layout.align_axes = ALIGN_AXIS_NONE;
	workspace->layout.align_container = NULL;
	toggle_size_init(workspace);
}

void layout_set_type(struct sway_workspace *workspace, enum sway_container_layout type) {
	workspace->layout.type = type;
}

enum sway_container_layout layout_get_type(struct sway_workspace *workspace) {
	return workspace->layout.type;
}

bool layout_container_is_toplevel(struct sway_container *container) {
	return !container->view && !container->pending.parent &&
		container->pending.workspace;
}

bool layout_container_is_split(struct sway_container *container) {
	return container && !container->view && !layout_container_is_toplevel(container);
}

struct sway_container *layout_container_get_toplevel_child(struct sway_container *container) {
	while (container->pending.parent && container->pending.parent->pending.parent) {
		container = container->pending.parent;
	}
	return container->pending.parent ? container : NULL;
}

void layout_container_transpose(struct sway_container *container) {
	container->pending.layout = container->pending.layout == L_HORIZ ? L_VERT : L_HORIZ;
	container_update_representation(container);
	node_set_dirty(&container->node);
}

static void set_view_dirty(struct sway_container *container, void *data) {
	if (container->view) {
		node_set_dirty(&container->node);
	}
}

static void workspace_set_views_dirty(struct sway_workspace *workspace) {
	workspace_for_each_container(workspace, set_view_dirty, NULL);
}

static void overview_jump_update_bounding_box(const struct sway_container *container, double *minx,
		double *maxx, double *miny, double *maxy, double gaps) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			if (con->pending.filtered) {
				continue;
			}
			overview_jump_update_bounding_box(con, minx, maxx, miny, maxy, gaps);
		}
	} else {
		if (container->pending.x - gaps < *minx) {
			*minx = container->pending.x - gaps;
		}
		if (container->pending.x + container->pending.width + gaps > *maxx) {
			*maxx = container->pending.x + container->pending.width + gaps;
		}
		if (container->pending.y - gaps < *miny) {
			*miny = container->pending.y - gaps;
		}
		if (container->pending.y + container->pending.height + gaps > *maxy) {
			*maxy = container->pending.y + container->pending.height + gaps;
		}
	}
}

static void overview_jump_recompute_scale(struct sway_workspace *workspace) {
	double minx = DBL_MAX, maxx = -DBL_MAX, miny = DBL_MAX, maxy = -DBL_MAX;
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		if (con->pending.filtered) {
			continue;
		}
		overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy, 0.0);
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		if (con->pending.filtered) {
			continue;
		}
		overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy, workspace->gaps_inner);
	}
	const double maxw = maxx - minx;
	const double maxh = maxy - miny;
	double scale = fmin(fmin(workspace->width / maxw, workspace->height / maxh), 1.0);
	if (layout_scale_get(workspace) != scale) {
		workspace->scale = scale;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
	}
}

static void organize_jump_windows(struct sway_workspace *workspace);

// The bounding box of every window of the workspace that is on the canvas,
// tiled ones with their gaps. Returns false if there are none
static bool overview_content_box(struct sway_workspace *workspace,
		struct wlr_fbox *box) {
	double minx = DBL_MAX, maxx = -DBL_MAX, miny = DBL_MAX, maxy = -DBL_MAX;
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		// Sticky and scratchpad containers are not on the canvas
		if (con->pending.filtered || !layout_container_pans(con)) {
			continue;
		}
		overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy, 0.0);
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		if (con->pending.filtered) {
			continue;
		}
		overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy,
			workspace->gaps_inner);
	}
	if (maxx <= minx || maxy <= miny) {
		return false;
	}
	*box = (struct wlr_fbox){
		.x = minx, .y = miny, .width = maxx - minx, .height = maxy - miny,
	};
	return true;
}

static void transform_anchor(struct sway_workspace *workspace, double *ax, double *ay);

static bool fbox_equal(const struct wlr_fbox *a, const struct wlr_fbox *b) {
	const double epsilon = 0.01;
	return fabs(a->x - b->x) < epsilon && fabs(a->y - b->y) < epsilon &&
		fabs(a->width - b->width) < epsilon &&
		fabs(a->height - b->height) < epsilon;
}

// Is `inner` inside of `outer`, with tolerance `margin`?
static bool fbox_contains(const struct wlr_fbox *outer,
		const struct wlr_fbox *inner, double margin) {
	return inner->x >= outer->x - margin && inner->y >= outer->y - margin &&
		inner->x + inner->width <= outer->x + outer->width + margin &&
		inner->y + inner->height <= outer->y + outer->height + margin;
}

static void workspace_view_area(struct sway_workspace *workspace,
		struct wlr_fbox *area) {
	const struct wlr_box *usable = workspace_get_output_usable_area(workspace);
	*area = (struct wlr_fbox){
		.x = workspace->output->lx + usable->x,
		.y = workspace->output->ly + usable->y,
		.width = usable->width,
		.height = usable->height,
	};
}

// Computes the scale and pan that show every window of the workspace, tiled
// or floating, wherever they are on the canvas.
//
// Tiling windows are arranged with no pan, using `tiling_scale`, which is the
// scale that fits them in the viewport. That scale causes an arrangement for
// every tiled window, and now we compute the camera's pan and scale from it.
//
// - If everything was already in view before the overview, nothing moves.
// - If everything is in view using the tiling scale, we use that scale and
//   zero pan.
// - Otherwise compute the bounding box of every window, and center it in the
//   viewport, scaled down to fit.
//
// The camera is only computed when content changes, so the viewport can be
// panned in overview. An exception is dragging; the content would change
// under the pointer but we only recompute when dragging ends
void layout_overview_recompute_camera(struct sway_workspace *workspace) {
	struct sway_scroller *layout = &workspace->layout;
	const double tiling_scale = layout->overview.tiling_scale;
	if (layout_overview_mode(workspace) != OVERVIEW_ALL || tiling_scale <= 0.0 ||
			layout_dragging()) {
		return;
	}
	struct wlr_fbox content = {0};
	const bool empty = !overview_content_box(workspace, &content);
	const double ww = workspace->width, wh = workspace->height;
	if (ww <= 0.0 || wh <= 0.0) {
		return;
	}
	// Tolerance for the sizes computed from layout fractions
	const double margin = 1.0;
	double ax, ay;
	transform_anchor(workspace, &ax, &ay);
	struct wlr_fbox area;
	workspace_view_area(workspace, &area);
	// Box of the tiling overview
	const struct wlr_fbox home = {
		.x = ax + (area.x - ax) / tiling_scale,
		.y = ay + (area.y - ay) / tiling_scale,
		.width = area.width / tiling_scale,
		.height = area.height / tiling_scale,
	};
	// Box of the viewport before overview, if it was not scaled
	const struct wlr_fbox seen = {
		.x = area.x - layout->overview.mem_pan_x,
		.y = area.y - layout->overview.mem_pan_y,
		.width = area.width,
		.height = area.height,
	};
	double scale, pan_x, pan_y;
	if (tiling_scale >= 1.0 && (empty || fbox_contains(&seen, &content, margin))) {
		// Everything was already in view
		scale = 1.0;
		pan_x = layout->overview.mem_pan_x;
		pan_y = layout->overview.mem_pan_y;
	} else if (empty || fbox_contains(&home, &content, margin)) {
		// The tling overview covers everything
		scale = tiling_scale;
		pan_x = pan_y = 0.0;
	} else {
		scale = fmin(fmin(ww / content.width, wh / content.height), 1.0);
		// Center of the content at the center of the workspace box:
		// Wc = A + scale * (Bc + pan - A)
		pan_x = (workspace->x + 0.5 * ww - ax) / scale -
			(content.x + 0.5 * content.width) + ax;
		pan_y = (workspace->y + 0.5 * wh - ay) / scale -
			(content.y + 0.5 * content.height) + ay;
	}
	if (fbox_equal(&content, &layout->overview.content) &&
			layout->overview.width == workspace->width &&
			layout->overview.height == workspace->height &&
			layout_scale_get(workspace) == scale) {
		return;
	}
	layout->overview.content = content;
	layout->overview.width = workspace->width;
	layout->overview.height = workspace->height;

	if (layout_scale_get(workspace) != scale) {
		workspace->scale = scale;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
	}
	if (workspace->pan.x != pan_x || workspace->pan.y != pan_y) {
		workspace->pan.x = pan_x;
		workspace->pan.y = pan_y;
		node_set_dirty(&workspace->node);
	}
}

static double toplevel_extent(struct sway_container *column, bool horizontal,
		double gaps) {
	double size = 0.0;
	for (int i = 0; i < column->pending.children->length; ++i) {
		struct sway_container *child = column->pending.children->items[i];
		size += (horizontal ? child->pending.height : child->pending.width) + 2 * gaps;
	}
	return size;
}

void layout_overview_recompute_scale(struct sway_workspace *workspace) {
	if (workspace->tiling->length == 0 && workspace->floating->length == 0) {
		return;
	}
	if (layout_overview_mode(workspace) == OVERVIEW_JUMP) {
		organize_jump_windows(workspace);
		overview_jump_recompute_scale(workspace);
		return;
	}
	if (layout_dragging()) {
		// The overview does not follow the content while dragging
		return;
	}
	const int gaps = workspace->gaps_inner;
	const bool horizontal = layout_get_type(workspace) == L_HORIZ;
	double maxw = 0.0, maxh = 0.0;
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		const double along = (horizontal ? con->pending.width : con->pending.height) + 2 * gaps;
		const double across = toplevel_extent(con, horizontal, gaps);
		if (horizontal) {
			maxw += along;
			maxh = fmax(maxh, across);
		} else {
			maxh += along;
			maxw = fmax(maxw, across);
		}
	}
	const double scale =
		fmin(fmin(workspace->width / maxw, workspace->height / maxh), 1.0);
	workspace->layout.overview.tiling_scale = scale;
	if (!layout_scale_enabled(workspace)) {
		// An overview is arranged as a scaled workspace
		workspace->scale = scale;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
	}
}

static void overview_push_container_position(struct sway_container *container, void *data) {
	container->overview.x = container->pending.x;
	container->overview.y = container->pending.y;
}

static void overview_pop_container_position(struct sway_container *container, void *data) {
	container->pending.x = container->overview.x;
	container->pending.y = container->overview.y;
	node_set_dirty(&container->node);
}

static void overview_push_positions(struct sway_workspace *workspace) {
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *container = workspace->tiling->items[i];
		overview_push_container_position(container, NULL);
		container_for_each_child(container, overview_push_container_position, NULL);
	}
}

static void overview_pop_positions(struct sway_workspace *workspace) {
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *container = workspace->tiling->items[i];
		overview_pop_container_position(container, NULL);
		container_for_each_child(container, overview_pop_container_position, NULL);
	}
}

void layout_overview_set(struct sway_workspace *workspace, enum sway_layout_overview mode) {
	enum sway_layout_overview cur = layout_overview_mode(workspace);
	if (cur == mode) {
		return;
	}
	if (cur != OVERVIEW_DISABLED) {
		overview_pop_positions(workspace);
		// Disable and restore old scale value, and where the viewport was
		workspace->layout.overview.mode = OVERVIEW_DISABLED;
		workspace->scale = workspace->layout.overview.mem_scale;
		// A locked workspace has zero pan
		const bool locked = layout_locked(workspace);
		workspace->pan.x = locked ? 0.0 : workspace->layout.overview.mem_pan_x;
		workspace->pan.y = locked ? 0.0 : workspace->layout.overview.mem_pan_y;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
		struct sway_seat *seat = input_manager_current_seat();
		struct sway_container * focus = seat_get_focused_container(seat);
		bool ws_focused = focus && focus->pending.workspace == workspace;
		if (ws_focused && focus->pending.fullscreen_layout == FULLSCREEN_ENABLED) {
			output_layer_shell_enable(workspace->output, LAYER_SHELL_OVERLAY);
		}
		bool fs_focused = ws_focused && focus->fullscreen;
		bool fs = workspace->layout.overview.fullscreen || fs_focused;
		if (ws_focused && fs) {
			if (fs_focused) {
				container_set_fullscreen(focus, FULLSCREEN_WORKSPACE);
				arrange_root();
			} else if (workspace->layout.overview.fullscreen) {
				if (config->fullscreen_movefocus == FULLSCREEN_MOVEFOCUS_FOLLOW) {
					container_set_fullscreen(focus, FULLSCREEN_WORKSPACE);
				} else {
					container_set_fullscreen(workspace->layout.overview.fullscreen, FULLSCREEN_NONE);
				}
				arrange_root();
			}
		} else if (workspace->layout.overview.fullscreen) {
			container_set_fullscreen(workspace->layout.overview.fullscreen, FULLSCREEN_WORKSPACE);
			arrange_root();
		}
	} else {
		overview_push_positions(workspace);
		output_layer_shell_enable(workspace->output, LAYER_SHELL_ALL);
		workspace->layout.overview.mem_scale = layout_scale_get(workspace);
		workspace->layout.overview.mem_pan_x = workspace->pan.x;
		workspace->layout.overview.mem_pan_y = workspace->pan.y;
		// The camera needs to be computed
		workspace->layout.overview.content = (struct wlr_fbox){0};
		workspace->layout.overview.tiling_scale = 0.0;
		if (mode == OVERVIEW_JUMP) {
			// Jump places every window around the center of the workspace
			// box, as seen with no pan
			workspace->pan.x = workspace->pan.y = 0.0;
		}
		workspace->layout.overview.mode = mode;
		workspace->layout.overview.fullscreen = workspace->fullscreen;
		node_set_dirty(&workspace->node);
		if (workspace->fullscreen) {
			container_fullscreen_disable(workspace->fullscreen);
			arrange_root();
		}
	}
	arrange_workspace(workspace);
	if (cur == OVERVIEW_ALL) {
		layout_show_focus(workspace);
	}
	if (!root->jumping) {
		transaction_set_animation(ANIMATION_OVERVIEW);
		ipc_event_scroller("overview", workspace);
	}
}

enum sway_layout_overview layout_overview_mode(struct sway_workspace *workspace) {
	return workspace->layout.overview.mode;
}

bool layout_overview_workspaces_enabled() {
	return root ? root->overview : false;
}

static void workspace_name_decoration(struct sway_workspace *ws, bool enable) {
	if (!enable) {
		if (ws->jump.name) {
			wlr_scene_node_destroy(ws->jump.name->node);
			ws->jump.name = NULL;
		}
		return;
	} else if (!ws->jump.name) {
		ws->jump.name = sway_text_node_create(ws->jump.name_tree,
			ws->name, config->workspace_labels_color, false);
	} else {
		sway_text_node_set_text(ws->jump.name, ws->name);
	}
	sway_text_node_set_background(ws->jump.name, config->workspace_labels_background);
	double scale = fmin((double) ws->width / ws->jump.name->width,
		(double) config->workspace_labels_height / ws->jump.name->height);
	sway_text_node_scale(ws->jump.name, scale);
	int x = ws->jump.x + 0.5 * (ws->jump.width - ws->jump.name->width * scale);
	int y = ws->jump.y - config->workspace_labels_height;
	wlr_scene_node_set_position(&ws->jump.name_tree->node, x, y);
	wlr_scene_node_set_enabled(&ws->jump.name_tree->node, true);
}

static void overview_virtual_output_recompute_scale(struct sway_virtual_output *vo) {
	struct sway_output *output = vo->output;
	const struct wlr_box *usable_area = &vo->usable_area;
	const double left = usable_area->x;
	const double top = usable_area->y;
	const double width = vo->output_area.width;
	const double height = vo->output_area.height;
	const int length = vo->workspaces->length;
	if (length == 0 || width <= 0 || height <= 0) {
		return;
	}
	const int rows = ceil(sqrt(length));
	const double scale = fmax(0.0, fmin(
		(usable_area->width - config->workspace_labels_height * (rows + 1)) / (rows * width),
		(usable_area->height - config->workspace_labels_height * (rows + 1)) / (rows * height)));
	const int per_row = length / rows;
	int remain = length % rows;
	int j = 0;
	for (int r = 0; r < rows; ++r) {
		int cols = per_row;
		if (remain > 0) {
			++cols;
			remain--;
		}
		const double gapx = (usable_area->width - cols * scale * width) / (cols + 1);
		const double gapy = (usable_area->height - rows * scale * height) / (rows + 1);
		for (int c = 0; c < cols; ++c) {
			struct sway_workspace *child = vo->workspaces->items[j++];
			wlr_scene_node_reparent(&child->jump.text_tree->node, output->layers.shell_overlay);
			wlr_scene_node_reparent(&child->jump.name_tree->node, output->layers.shell_overlay);
			// Only save fullscreen state when entering overview, not on a
			// recompute (it has already been disabled)
			if (wlr_scene_node_info_get_workspace(&child->layers.tiling->node) != child) {
				child->layout.overview.fullscreen = child->fullscreen;
			}
			child->jump.x = round(left + gapx + c * (scale * width + gapx));
			child->jump.y = round(top + gapy + r * (scale * height + gapy));
			child->jump.width = ceil(scale * width);
			child->jump.height = ceil(scale * height);
			child->jump.scale = scale;
			wlr_scene_node_info_set_workspace(&child->layers.tiling->node, child);
			node_set_dirty(&child->node);
			if (child->fullscreen) {
				container_set_fullscreen(child->fullscreen, FULLSCREEN_NONE);
				arrange_root();
			}
			workspace_name_decoration(child, true);
			for (int f = 0; f < child->floating->length; ++f) {
				struct sway_container *con = child->floating->items[f];
				wlr_scene_node_info_set_workspace(&con->scene_tree->node, child);
			}
		}
	}
}

static void overview_workspaces_recompute_scale(struct sway_output *output) {
	output_virtual_outputs_update_geometry(output);
	for (int i = 0; i < output->virtual_outputs->length; ++i) {
		struct sway_virtual_output *vo = output->virtual_outputs->items[i];
		if (vo->children[0]) {
			continue;
		}
		overview_virtual_output_recompute_scale(vo);
		if (!virtual_output_is_visible(vo)) {
			for (int j = 0; j < vo->workspaces->length; ++j) {
				struct sway_workspace *ws = vo->workspaces->items[j];
				wlr_scene_node_set_enabled(&ws->jump.text_tree->node, false);
				workspace_name_decoration(ws, false);
			}
		}
	}
}

void layout_overview_workspaces_recompute_scale() {
	if (!layout_overview_workspaces_enabled()) {
		return;
	}
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *output = root->outputs->items[i];
		overview_workspaces_recompute_scale(output);
	}
	wlr_scene_update_workspaces(root->root_scene);
}

// Make a copy of the output's workspaces for loops that may destroy some of them
static list_t *output_workspaces_copy(struct sway_output *output) {
	list_t *workspaces = create_list();
	list_cat(workspaces, output->workspaces);
	return workspaces;
}

void layout_overview_workspaces(bool on) {
	if ((root->overview && on) || (!root->overview && !on)) {
		return;
	}
	root->overview = !root->overview;
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *output = root->outputs->items[i];
		if (layout_overview_workspaces_enabled()) {
			overview_workspaces_recompute_scale(output);
		} else {
			list_t *workspaces = output_workspaces_copy(output);
			for (int j = 0; j < workspaces->length; ++j) {
				struct sway_workspace *child = workspaces->items[j];
				if (child->node.destroying) {
					continue;
				}
				workspace_name_decoration(child, false);
				wlr_scene_node_reparent(&child->jump.text_tree->node, root->staging);
				wlr_scene_node_reparent(&child->jump.name_tree->node, root->staging);
				wlr_scene_node_info_set_workspace(&child->layers.tiling->node, NULL);
				node_set_dirty(&child->node);
				if (child->layout.overview.fullscreen) {
					container_set_fullscreen(child->layout.overview.fullscreen, FULLSCREEN_WORKSPACE);
					arrange_root();
				}
				for (int f = 0; f < child->floating->length; ++f) {
					struct sway_container *con = child->floating->items[f];
					wlr_scene_node_info_set_workspace(&con->scene_tree->node, NULL);
				}
				// Clean-up empty, non-active workspaces when we exit workspaces overview mode
				workspace_consider_destroy(child);
			}
			list_free(workspaces);
		}
	}
	wlr_scene_update_workspaces(root->root_scene);
	ipc_event_workspace(NULL, NULL, "reload");
}

// Screen to global and finds and returns the workspace for the point
bool layout_overview_workspaces_map_coordinates(struct sway_workspace **workspace, double *lx, double *ly) {
	if (!layout_overview_workspaces_enabled()) {
		return true;
	}
	for (int i = 0; i < root->outputs->length; i++) {
		struct sway_output *output = root->outputs->items[i];
		const double x = *lx - output->lx;
		const double y = *ly - output->ly;
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *child = output->workspaces->items[j];
			if (!virtual_output_is_visible(child->virtual_output)) {
				continue;
			}
			if (x >= child->jump.x && x < child->jump.x + child->jump.width &&
				y >= child->jump.y && y < child->jump.y + child->jump.height) {
				layout_overview_workspaces_screen_to_global(child, lx, ly);
				*workspace = child;
				return true;
			}
		}
	}
	return false;
}

void layout_overview_workspaces_global_to_screen(struct sway_workspace *workspace, double *x, double *y) {
	if (!layout_overview_workspaces_enabled() || !workspace || !workspace->output) {
		return;
	}
	struct sway_output *output = workspace->output;
	struct wlr_box *area = workspace_get_output_area(workspace);
	if (!area || area->width <= 0 || area->height <= 0) {
		return;
	}
	const double lx = *x - area->x;
	const double ly = *y - area->y;
	const double rx = workspace->jump.x + lx / area->width * workspace->jump.width;
	const double ry = workspace->jump.y + ly / area->height * workspace->jump.height;
	*x = rx + output->lx;
	*y = ry + output->ly;
}

void layout_overview_workspaces_screen_to_global(struct sway_workspace *workspace, double *x, double *y) {
	if (!layout_overview_workspaces_enabled() || !workspace || !workspace->output) {
		return;
	}
	struct sway_output *output = workspace->output;
	struct wlr_box *area = workspace_get_output_area(workspace);
	if (!area || workspace->jump.width <= 0 || workspace->jump.height <= 0) {
		return;
	}
	const double lx = *x - output->lx;
	const double ly = *y - output->ly;
	const double rx = (lx - workspace->jump.x) / workspace->jump.width * area->width;
	const double ry = (ly - workspace->jump.y) / workspace->jump.height * area->height;
	*x = rx + area->x;
	*y = ry + area->y;
}

double layout_overview_workspaces_scale(struct sway_workspace *workspace) {
	return layout_overview_workspaces_enabled() && workspace &&
		workspace->jump.scale > 0.0 ? workspace->jump.scale : 1.0;
}

void layout_scale_set(struct sway_workspace *workspace, double scale) {
	if (!workspace) {
		return;
	}
	if (workspace->scale != scale) {
		workspace->scale = scale;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
		arrange_workspace(workspace);
		// When in Infinite mode, the focused window may have been left out of view
		layout_show_focus(workspace);
		ipc_event_scroller("scale", workspace);
	}
}

void layout_scale_reset(struct sway_workspace *workspace) {
	if (!workspace) {
		return;
	}
	if (workspace->scale != -1.0) {
		workspace->scale = -1.0;
		node_set_dirty(&workspace->node);
		workspace_set_views_dirty(workspace);
		arrange_workspace(workspace);
		layout_show_focus(workspace);
		ipc_event_scroller("scale", workspace);
	}
}

double layout_scale_get(struct sway_workspace *workspace) {
	return workspace->scale;
}

bool layout_scale_enabled(struct sway_workspace *workspace) {
	if (!workspace) {
		return false;
	}
	return layout_scale_get(workspace) > 0.0;
}

void layout_default_modifiers_init(struct sway_scroller_modifiers *modifiers) {
	if (modifiers) {
		memset(modifiers, 0, sizeof(struct sway_scroller_modifiers));
	}
}

void layout_default_modifiers_set_default(struct sway_scroller_modifiers *modifiers) {
	if (modifiers) {
		modifiers->set = false;
		modifiers->reorder_set = true;
		modifiers->reorder = REORDER_AUTO;
		modifiers->mode_set = false;
		modifiers->mode = L_NONE;
		modifiers->insert_set = true;
		modifiers->insert = INSERT_AFTER;
		modifiers->fit_set = true;
		modifiers->fit = FIT_NONE;
		modifiers->focus_set = true;
		modifiers->focus = true;
		modifiers->center_horizontal_set = true;
		modifiers->center_horizontal = false;
		modifiers->center_vertical_set = true;
		modifiers->center_vertical = false;
		modifiers->floating_set = true;
		modifiers->floating = false;
		modifiers->infinite_set = true;
		modifiers->infinite = false;
		modifiers->layout = LAYOUT_NONE;
	}
}

static void modifiers_merge(struct sway_scroller_modifiers *dst, struct sway_scroller_modifiers *src) {
	if (!src->set) {
		return;
	}
	if (src->reorder_set) {
		dst->reorder = src->reorder;
		dst->reorder_set = true;
		dst->set = true;
	}
	if (src->mode_set) {
		dst->mode = src->mode;
		dst->mode_set = true;
		dst->set = true;
	}
	if (src->insert_set) {
		dst->insert = src->insert;
		dst->insert_set = true;
		dst->set = true;
	}
	if (src->fit_set) {
		dst->fit = src->fit;
		dst->fit_set = true;
		dst->set = true;
	}
	if (src->focus_set) {
		dst->focus = src->focus;
		dst->focus_set = true;
		dst->set = true;
	}
	if (src->center_horizontal_set) {
		dst->center_horizontal = src->center_horizontal;
		dst->center_horizontal_set = true;
		dst->set = true;
	}
	if (src->center_vertical_set) {
		dst->center_vertical = src->center_vertical;
		dst->center_vertical_set = true;
		dst->set = true;
	}
	if (src->floating_set) {
		dst->floating = src->floating;
		dst->floating_set = true;
		dst->set = true;
	}
	if (src->infinite_set) {
		dst->infinite = src->infinite;
		dst->infinite_set = true;
		dst->set = true;
	}
	if (src->layout != LAYOUT_UNSET) {
		dst->layout = src->layout;
		dst->set = true;
	}
}

static void virtual_output_config_merge(struct sway_virtual_output *vo,
		struct sway_scroller_modifiers *modifiers,
		enum sway_container_layout *type) {
	if (!vo) {
		return;
	}
	virtual_output_config_merge(vo->parent, modifiers, type);
	struct virtual_output_config *voc = virtual_output_find_config(vo->name);
	if (voc) {
		modifiers_merge(modifiers, &voc->layout_default_modifiers);
		if (voc->layout_type != L_NONE) {
			*type = voc->layout_type;
		}
	}
}

void layout_modifiers_init(struct sway_workspace *workspace) {
	struct sway_scroller *layout = &workspace->layout;
	struct sway_scroller_modifiers modifiers = config->layout_default_modifiers;
	if (workspace && workspace->output) {
		modifiers_merge(&modifiers, &workspace->output->scroller_options.default_modifiers);
		layout->type = output_get_default_layout(workspace->output);
		virtual_output_config_merge(workspace->virtual_output, &modifiers,
				&layout->type);
	} else {
		if (config->default_layout != L_NONE) {
			layout->type = config->default_layout;
		} else {
			layout->type = L_HORIZ;
		}
	}
	struct workspace_config *wsc = workspace_find_config(workspace->name);
	if (wsc) {
		modifiers_merge(&modifiers, &wsc->layout_default_modifiers);
	}
	layout->modifiers.reorder = modifiers.reorder;
	layout->modifiers.mode = modifiers.mode_set ? modifiers.mode : layout->type;
	layout->modifiers.insert = modifiers.insert;
	layout->modifiers.fit = modifiers.fit;
	layout->modifiers.focus = modifiers.focus;
	layout->modifiers.center_horizontal = modifiers.center_horizontal;
	layout->modifiers.center_vertical = modifiers.center_vertical;
	layout->modifiers.floating = modifiers.floating;
	layout->modifiers.infinite = modifiers.infinite;
	layout->modifiers.layout = modifiers.layout;
}

void layout_modifiers_set_reorder(struct sway_workspace *workspace, enum sway_layout_reorder reorder) {
	workspace->layout.modifiers.reorder = reorder;
	ipc_event_scroller("reorder", workspace);
}

enum sway_layout_reorder layout_modifiers_get_reorder(struct sway_workspace *workspace) {
	if (layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		workspace->layout.modifiers.reorder = REORDER_AUTO;
	}
	return workspace->layout.modifiers.reorder;
}

void layout_modifiers_set_mode(struct sway_workspace *workspace, enum sway_container_layout mode) {
	workspace->layout.modifiers.mode = mode;
	ipc_event_scroller("mode", workspace);
}

enum sway_container_layout layout_modifiers_get_mode(struct sway_workspace *workspace) {
	return workspace->layout.modifiers.mode;
}

void layout_modifiers_set_insert(struct sway_workspace *workspace, enum sway_layout_insert ins) {
	workspace->layout.modifiers.insert = ins;
	ipc_event_scroller("insert", workspace);
}

enum sway_layout_insert layout_modifiers_get_insert(struct sway_workspace *workspace) {
	return workspace->layout.modifiers.insert;
}

void layout_modifiers_set_fit(struct sway_workspace *workspace, enum sway_layout_fit fit) {
	if (workspace && workspace->layout.modifiers.fit != fit) {
		workspace->layout.modifiers.fit = fit;
		if (fit != FIT_NONE) {
			arrange_workspace(workspace);
		}
		ipc_event_scroller("fit", workspace);
	}
}

enum sway_layout_fit layout_modifiers_get_fit(struct sway_workspace *workspace) {
	return workspace ? workspace->layout.modifiers.fit : FIT_NONE;
}

void layout_modifiers_set_focus(struct sway_workspace *workspace, bool focus) {
	workspace->layout.modifiers.focus = focus;
	ipc_event_scroller("focus", workspace);
}

bool layout_modifiers_get_focus(struct sway_workspace *workspace) {
	return workspace->layout.modifiers.focus;
}

void layout_modifiers_set_center_horizontal(struct sway_workspace *workspace, bool center) {
	workspace->layout.modifiers.center_horizontal = center;
	ipc_event_scroller("center_horizontal", workspace);
}

bool layout_modifiers_get_center_horizontal(struct sway_workspace *workspace) {
	if (layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		return false;
	}
	return workspace->layout.modifiers.center_horizontal;
}

void layout_modifiers_set_center_vertical(struct sway_workspace *workspace, bool center) {
	workspace->layout.modifiers.center_vertical = center;
	ipc_event_scroller("center_vertical", workspace);
}

bool layout_modifiers_get_center_vertical(struct sway_workspace *workspace) {
	if (layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		return false;
	}
	return workspace->layout.modifiers.center_vertical;
}

static void locked_changed(struct sway_workspace *workspace, bool was_locked);

void layout_modifiers_set_floating(struct sway_workspace *workspace, bool floating) {
	if (!workspace || workspace->layout.modifiers.floating == floating) {
		return;
	}
	// floating mode overrides the viewport lock
	const bool was_locked = layout_locked(workspace);
	workspace->layout.modifiers.floating = floating;
	locked_changed(workspace, was_locked);
	ipc_event_scroller("floating", workspace);
}

bool layout_modifiers_get_floating(struct sway_workspace *workspace) {
	return workspace ? workspace->layout.modifiers.floating : false;
}

void layout_modifiers_set_infinite(struct sway_workspace *workspace, bool infinite) {
	if (!workspace || workspace->layout.modifiers.infinite == infinite) {
		return;
	}
	const bool was_locked = layout_locked(workspace);
	workspace->layout.modifiers.infinite = infinite;
	locked_changed(workspace, was_locked);
	ipc_event_scroller("infinite", workspace);
}

bool layout_modifiers_get_infinite(struct sway_workspace *workspace) {
	return workspace ? workspace->layout.modifiers.infinite : false;
}

void layout_modifiers_set_layout(struct sway_workspace *workspace, enum sway_layout_kind kind) {
	workspace->layout.modifiers.layout = kind;
	ipc_event_scroller("layout", workspace);
}

enum sway_layout_kind layout_modifiers_get_layout(struct sway_workspace *workspace) {
	return workspace->layout.modifiers.layout;
}

void layout_workspace_set_align(struct sway_workspace *workspace, enum sway_layout_align align) {
	if (align == workspace->layout.align) {
		return;
	}
	workspace->layout.align = align;
	if (align == ALIGN_NONE) {
		workspace->layout.align_container = NULL;
		workspace->layout.align_axes = ALIGN_AXIS_NONE;
	}
	node_set_dirty(&workspace->node);
}

enum sway_layout_align layout_workspace_get_align(struct sway_workspace *workspace) {
	return workspace->layout.align;
}

uint32_t layout_workspace_get_align_axes(struct sway_workspace *workspace) {
	return workspace->layout.align_axes;
}

void layout_workspace_set_align_container(struct sway_workspace *workspace,
		struct sway_container *container, uint32_t axes) {
	if (workspace->layout.align_container != container) {
		workspace->layout.align_container = container;
		workspace->layout.align_axes = axes;
		return;
	}
	workspace->layout.align_axes |= axes;
}

struct sway_container *layout_workspace_get_align_container(struct sway_workspace *workspace) {
	return workspace->layout.align_container;
}

bool layout_alignment_keep(struct sway_workspace *workspace, struct sway_container *container) {
	if (layout_workspace_get_align(workspace) == ALIGN_ALWAYS) {
		return true;
	}
	struct sway_container *child = layout_container_get_toplevel_child(container);
	if (child) {
		container = child;
	}
	uint32_t axes = layout_workspace_get_align_axes(workspace);
	if (axes == ALIGN_AXIS_NONE) {
		return false;
	}
	uint32_t workspace_axis = layout_get_type(workspace) == L_HORIZ ? ALIGN_AXIS_H : ALIGN_AXIS_V;
	if ((axes & workspace_axis) && !container_axes_in_viewport(container, workspace_axis)) {
		return false;
	}
	uint32_t parent_axis = workspace_axis == ALIGN_AXIS_H ? ALIGN_AXIS_V : ALIGN_AXIS_H;
	if (axes & parent_axis) {
		struct sway_container *aligned_container = layout_workspace_get_align_container(workspace);
		if (aligned_container &&
				container->pending.parent == aligned_container->pending.parent &&
				!container_axes_in_viewport(container, parent_axis)) {
			return false;
		}
	}
	return true;
}

static int layout_insert_compute_index(list_t *list, void *active, enum sway_layout_insert pos) {
	switch (pos) {
	case INSERT_BEFORE:
	case INSERT_AFTER:
	default: {
		int index = list_find(list, active);
		if (index < 0) {
			return list->length;
		}
		return pos == INSERT_AFTER ? index + 1 : index;
	}
	case INSERT_BEGINNING:
		return 0;
	case INSERT_END:
		return list->length;
	}
}

static void position_new_container(struct sway_workspace *workspace,
		list_t *children, struct sway_container *active,
		struct sway_container *container, int container_idx) {

	int active_idx = list_find(children, active);
	if (active_idx >= 0) {
		double distance = 0;
		if (layout_modifiers_get_mode(workspace) == L_HORIZ) {
			if (container_idx < active_idx) {
				for (int i = active_idx - 1; i >= container_idx; i--) {
					struct sway_container *con = children->items[i];
					distance -= con->width_fraction * workspace->width;
				}
			} else {
				for (int i = active_idx; i < container_idx; ++i) {
					struct sway_container *con = children->items[i];
					distance += con->width_fraction * workspace->width;
				}
			}
			container->pending.x = active->pending.x + distance;
		} else {
			if (container_idx < active_idx) {
				for (int i = active_idx - 1; i >= container_idx; i--) {
					struct sway_container *con = children->items[i];
					distance -= con->height_fraction * workspace->height;
				}
			} else {
				for (int i = active_idx; i < container_idx; ++i) {
					struct sway_container *con = children->items[i];
					distance += con->height_fraction * workspace->height;
				}
			}
			container->pending.y = active->pending.y + distance;
		}
	}
}

static void set_initial_width_fraction(struct sway_workspace *workspace,
		struct sway_container *view, struct sway_container *ref,
		list_t *containers,	double default_width) {
	enum sway_layout_fit fit = layout_modifiers_get_fit(workspace);
	if (fit != FIT_NONE) {
		if (fit == FIT_SPLIT) {
			if (ref) {
				ref->width_fraction *= 0.5;
				view->width_fraction = ref->width_fraction;
			} else {
				view->width_fraction = 1.0;
			}
		} else {
			if (containers->length == 0) {
				view->width_fraction = 1.0;
			} else {
				// x / (total + x) = 1.0 / ncons ->
				// x * ncons = total + x -> x * (ncons - 1) = total ->
				// x = total / (ncons - 1)
				double total = 0.0;
				for (int i = 0; i < containers->length; ++i) {
					struct sway_container *con = containers->items[i];
					total += con->width_fraction;
				}
				view->width_fraction = total / containers->length;
			}
		}
	} else {
		view->width_fraction = default_width;
	}
}

static void set_initial_height_fraction(struct sway_workspace *workspace,
		struct sway_container *view, struct sway_container *ref,
		list_t *containers,	double default_height) {
	enum sway_layout_fit fit = layout_modifiers_get_fit(workspace);
	if (fit != FIT_NONE) {
		if (fit == FIT_SPLIT) {
			if (ref) {
				ref->height_fraction *= 0.5;
				view->height_fraction = ref->height_fraction;
			} else {
				view->height_fraction = 1.0;
			}
		} else {
			if (containers->length == 0) {
				view->height_fraction = 1.0;
			} else {
				double total = 0.0;
				for (int i = 0; i < containers->length; ++i) {
					struct sway_container *con = containers->items[i];
					total += con->height_fraction;
				}
				view->height_fraction = total / containers->length;
			}
		}
	} else {
		view->height_fraction = default_height;
	}
}

static double natural_width_fraction(struct sway_workspace *workspace,
		struct sway_container *con) {
	if (!con->view) {
		return 0.5;
	}
	struct sway_output *output = workspace->output;
	double width = output_snap_length(output,
		view_surface_to_layout(con->view, con->view->natural_width));
	if (con->pending.border == B_PIXEL || con->pending.border == B_NORMAL) {
		width += 2 * output_snap_length(output, con->pending.border_thickness);
	}
	return fmin((width + 2 * workspace->gaps_inner) / workspace->width, 1.0);
}

static double natural_height_fraction(struct sway_workspace *workspace,
		struct sway_container *con) {
	if (!con->view) {
		return 0.5;
	}
	struct sway_output *output = workspace->output;
	double height = output_snap_length(output,
		view_surface_to_layout(con->view, con->view->natural_height));
	if (con->pending.border == B_PIXEL || con->pending.border == B_NORMAL) {
		height += 2 * output_snap_length(output, con->pending.border_thickness);
	}
	if (con->pending.border == B_NORMAL) {
		height += output_snap_length(output, container_titlebar_height());
	}
	return fmin((height + 2 * workspace->gaps_inner) / workspace->height, 1.0);
}

// Size of a new top level. `width` and `height` are 0.0 for the default one
static double new_width_fraction(struct sway_workspace *workspace,
		struct sway_container *con, double width) {
	width = width > 0.0 ? width : layout_get_default_width(workspace);
	return width > 0.0 ? width : natural_width_fraction(workspace, con);
}

static double new_height_fraction(struct sway_workspace *workspace,
		struct sway_container *con, double height) {
	height = height > 0.0 ? height : layout_get_default_height(workspace);
	return height > 0.0 ? height : natural_height_fraction(workspace, con);
}

static bool container_alone_in(struct sway_container *container,
		struct sway_container *ancestor);

static bool container_in_layout_or_split(struct sway_container *container) {
	if (!container->pending.parent || !container->pending.workspace ||
			container_is_floating_or_child(container)) {
		return false;
	}
	return tiler_kind(container) != LAYOUT_NONE ||
		(layout_container_is_split(container->pending.parent) &&
		!container_alone_in(container, container_toplevel_ancestor(container)));
}

void layout_leave(struct sway_container *container, struct sway_workspace *workspace) {
	if (!container_in_layout_or_split(container)) {
		return;
	}
	container->width_fraction = new_width_fraction(workspace, container, 0.0);
	container->height_fraction = new_height_fraction(workspace, container, 0.0);
	container->toggle_size.state = TOGGLE_STATE_NONE;
	// The container won't be placed in the layout, so save its preselect
	// value for the next opening window
	struct sway_tiler *tiler = &container_toplevel_ancestor(container)->tiler;
	if (tiler->preselect == WLR_EDGE_NONE) {
		tiler->preselect = container->tiler.used_preselect;
	}
	container->tiler.used_preselect = WLR_EDGE_NONE;
}

// Detach a container from its parent to move it, and returns its parent so it
// can be reaped later on.
static struct sway_container *move_detach(struct sway_container *container,
		struct sway_workspace *workspace) {
	struct sway_container *parent = container->pending.parent;
	layout_leave(container, workspace);
	if (layout_container_is_split(parent)) {
		container->toggle_size.state = TOGGLE_STATE_NONE;
	}
	container_detach(container);
	return parent;
}

static void split_adopt(struct sway_container *container) {
	struct sway_container *parent = container->pending.parent;
	if (layout_container_is_split(parent)) {
		*(parent->pending.layout == L_HORIZ ? &container->width_fraction :
			&container->height_fraction) = 0.0;
		container->toggle_size.state = TOGGLE_STATE_NONE;
	}
}

// Insert `view` next to `active` in its parent, or into `active` if it has no
// parent (a toplevel)
static void layout_container_add_view(struct sway_container *active,
		struct sway_container *view, enum sway_layout_insert pos) {
	struct sway_container *parent = active->pending.parent ? active->pending.parent : active;
	struct sway_container *ref =
		parent == active ? container_get_focused_inactive_child(parent) : active;
	struct sway_workspace *workspace = parent->pending.workspace;
	container_insert_update_parent_fullscreen_layout(parent, view);
	int index = layout_insert_compute_index(parent->pending.children, ref, pos);
	// In a split, with no fraction, it gets an equal share
	const bool column = layout_container_is_toplevel(parent);
	if (parent->pending.layout == L_HORIZ) {
		set_initial_width_fraction(workspace, view, ref, parent->pending.children,
			column ? parent->width_fraction : 0.0);
		view->height_fraction = parent->height_fraction;
	} else {
		set_initial_height_fraction(workspace, view, ref, parent->pending.children,
			column ? parent->height_fraction : 0.0);
		view->width_fraction = parent->width_fraction;
	}
	container_insert_child(parent, view, index);
	if (!column) {
		view->toggle_size.state = TOGGLE_STATE_NONE;
		return;
	}
	view->toggle_size = parent->toggle_size;
	if (ref) {
		position_new_container(parent->pending.workspace, parent->pending.children,
			ref, view, index);
	}
}

// Wraps a view container into a container with layout, and returns it.
struct sway_container *layout_wrap_into_container(struct sway_container *child,
		enum sway_container_layout layout) {
	struct sway_container *cont = container_create(NULL);
	cont->current.width = child->current.width;
	cont->current.height = child->current.height;
	cont->pending.width = child->pending.width;
	cont->pending.height = child->pending.height;
	cont->width_fraction = child->width_fraction;
	cont->height_fraction = child->height_fraction;
	cont->toggle_size = child->toggle_size;
	cont->current.x = child->current.x;
	cont->current.y = child->current.y;
	cont->pending.x = child->pending.x;
	cont->pending.y = child->pending.y;
	cont->pending.layout = layout;
	cont->current.focused_inactive_child = child;
	cont->pending.focused_inactive_child = child;
	cont->current.fullscreen_layout = child->current.fullscreen_layout;
	cont->pending.fullscreen_layout = child->pending.fullscreen_layout;

	list_add(cont->pending.children, child);
	child->pending.parent = cont;
	cont->pending.workspace = child->pending.workspace;
	container_update_representation(cont);
	node_set_dirty(&child->node);
	node_set_dirty(&cont->node);
	return cont;
}

// Get the active top level container for workspace
static struct sway_container *workspace_get_active(struct sway_workspace *workspace) {
	struct sway_container *active = workspace->current.focused_inactive_child;
	if (active && !active->node.destroying &&
			list_find(workspace->tiling, active) >= 0) {
		return active;
	}
	struct sway_seat *seat = input_manager_current_seat();
	active = seat_get_focus_inactive_tiling(seat, workspace);
	while (active && active->pending.parent) {
		active = active->pending.parent;
	}
	return active;
}

void layout_toplevel_set_kind(struct sway_container *column, enum sway_layout_kind kind) {
	struct sway_workspace *workspace = column->pending.workspace;
	const struct sway_layout_options *options = &config->layout_options[kind];
	list_t *children = column->pending.children;
	column->width_fraction = new_width_fraction(workspace, children->items[0], options->width);
	column->height_fraction = new_height_fraction(workspace, children->items[0], options->height);
	column->toggle_size.state = TOGGLE_STATE_NONE;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		child->width_fraction = column->width_fraction;
		child->height_fraction = column->height_fraction;
		child->toggle_size.state = TOGGLE_STATE_NONE;
	}
	tiler_init(column, kind);
}

void layout_toplevel_set_default_kind(struct sway_container *column) {
	const enum sway_layout_kind kind = layout_modifiers_get_layout(column->pending.workspace);
	if (kind != LAYOUT_NONE) {
		layout_toplevel_set_kind(column, kind);
	}
}

static void layout_workspace_add_view(struct sway_workspace *workspace, struct sway_container *active, struct sway_container *view,
			enum sway_layout_insert pos) {
	int idx;
	if (!active) {
		idx = 0;
	} else {
		// active may be inside of a toplevel, insert at the level of the toplevels
		active = container_toplevel_ancestor(active);
		idx = layout_insert_compute_index(workspace->tiling, active, pos);
	}
	// Create a container and add view
	enum sway_container_layout layout = layout_get_type(workspace);
	enum sway_container_layout mode = layout == L_HORIZ ? L_VERT : L_HORIZ;
	struct sway_container *parent = layout_wrap_into_container(view, mode);
	struct wlr_fbox viewport;
	layout_workspace_box(workspace, &viewport);
	const enum sway_layout_kind kind = layout_modifiers_get_layout(workspace);
	if (kind != LAYOUT_NONE) {
		// Use the size of the layout, instead of the window's
		view->width_fraction = view->height_fraction = 0.0;
		view->toggle_size.state = parent->toggle_size.state = TOGGLE_STATE_NONE;
	}
	// Set the container and view width/height
	if (view->width_fraction <= 0.0) {
		double default_width = new_width_fraction(workspace, view,
			config->layout_options[kind].width);
		if (layout == L_HORIZ) {
			set_initial_width_fraction(workspace, view, active, workspace->tiling, default_width);
		} else {
			view->width_fraction = default_width;
		}
		// Start the animation from the center of the workspace
		view->current.x = viewport.x + 0.5 * viewport.width;
		view->pending.x = viewport.x + workspace->gaps_inner;
		parent->current.x = view->current.x;
		parent->pending.x = view->pending.x;
	}
	parent->width_fraction = view->width_fraction;
	if (view->height_fraction <= 0.0) {
		double default_height = new_height_fraction(workspace, view,
			config->layout_options[kind].height);
		if (layout == L_VERT) {
			set_initial_height_fraction(workspace, view, active, workspace->tiling, default_height);
		} else {
			view->height_fraction = default_height;
		}
		view->current.y = viewport.y + 0.5 * viewport.height;
		view->pending.y = viewport.y + workspace->gaps_inner;
		parent->current.y = view->current.y;
		parent->pending.y = view->pending.y;
	}
	parent->height_fraction = view->height_fraction;
	// Insert the container
	workspace_insert_tiling_direct(workspace, parent, idx);

	if (active) {
		position_new_container(workspace, workspace->tiling, active, parent, idx);
		view->pending.x = parent->pending.x;
		view->pending.y = parent->pending.y;
	}
	tiler_init(parent, kind);
}

// Add `view` next to `active`, or into its layout
static void layout_enter(struct sway_container *active, struct sway_container *view,
		enum sway_layout_insert pos) {
	if (tiler_is_auto(active)) {
		tiler_add(active, view);
		return;
	}
	if (tiler_kind(active) != LAYOUT_NONE && !layout_container_is_split(active->pending.parent)) {
		active = container_get_active_container(active);
	}
	layout_container_add_view(active, view, pos);
}

// Layout API
void layout_add_view(struct sway_workspace *workspace, struct sway_container *active, struct sway_container *view) {
	enum sway_layout_insert pos = layout_modifiers_get_insert(workspace);
	enum sway_container_layout mode = layout_modifiers_get_mode(workspace);
	const bool captured = active && active->pending.parent &&
		(layout_container_is_split(active->pending.parent) || tiler_kind(active) != LAYOUT_NONE);
	if (!captured && (layout_get_type(workspace) == mode || workspace->tiling->length == 0)) {
		layout_workspace_add_view(workspace, active, view, pos);
	} else {
		if (!active && workspace->tiling->length > 0) {
			active = workspace->tiling->items[workspace->tiling->length - 1];
		}
		layout_enter(active, view, pos);
	}
}

static void layout_workspace_add_container(struct sway_workspace *workspace, struct sway_container *active, struct sway_container *container,
			enum sway_layout_insert pos) {
	int idx = 0;
	if (active) {
		// active may be in a container, insert at the top level
		idx = layout_insert_compute_index(workspace->tiling,
			container_toplevel_ancestor(active), pos);
	}
	// Insert the container
	workspace_insert_tiling_direct(workspace, container, idx);
}

// Transpose a container moving between workspaces of different layout types
static void transpose_for_workspace(struct sway_container *container,
		struct sway_workspace *from, struct sway_workspace *to) {
	if (from && to && layout_get_type(from) != layout_get_type(to)) {
		layout_container_transpose(container);
	}
}

static bool opens_in_layout(struct sway_workspace *workspace, struct sway_container *active) {
	return layout_modifiers_get_layout(workspace) != LAYOUT_NONE ||
		(active && tiler_kind(active) != LAYOUT_NONE);
}

static bool mode_chooses_column(struct sway_container *container) {
	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *column = container_toplevel_ancestor(container);
	return workspace && tiler_kind(column) == LAYOUT_NONE &&
		layout_get_type(workspace) == layout_modifiers_get_mode(workspace) &&
		(container_alone_in(container, column) || (container->view && container->pending.parent == column));
}

void layout_move_container_to_workspace(struct sway_container *container, struct sway_workspace *workspace) {
	struct sway_workspace *old_ws = container->pending.workspace;
	tiler_hold();
	// Remove container from old_ws, updating the active if any
	// If we are in layout mode equal to the layout type, we move its whole top level,
	// otherwise, we extract the container and add it to the other workspace,
	// inserting it next to the active container (if any), or creating a new top level
	struct sway_container *column = container_toplevel_ancestor(container);
	struct sway_container *active = seat_get_focus_inactive_tiling(input_manager_current_seat(), workspace);
	const bool alone = container_alone_in(container, column);
	bool whole = column == container || mode_chooses_column(container) ||
		(alone && tiler_kind(column) != LAYOUT_NONE);
	const bool opening = container->view && !container->current.workspace;
	if (opening) {
		// A rule is moving an opening window,
		whole = whole && alone && tiler_kind(column) == LAYOUT_NONE && !opens_in_layout(workspace, active);
	}
	if (whole) {
		// Move the whole column
		container_detach(column);
		transpose_for_workspace(column, old_ws, workspace);
		// Find insertion point
		enum sway_layout_insert pos = layout_modifiers_get_insert(workspace);
		layout_workspace_add_container(workspace, workspace_get_active(workspace),
			column, pos);
		node_set_dirty(&column->node);
	} else {
		// Move only the container, next to the active one of the workspace
		container_reap_empty(move_detach(container, workspace));
		layout_add_view(workspace, active, container);
		if (!opening) {
			tiler_placed(container);
		}
		node_set_dirty(&container->node);
	}
	tiler_release();
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
}

enum sway_operation {
	OPERATION_FOCUS,
	OPERATION_UNFOCUS,
	OPERATION_RESIZE,
	OPERATION_TOGGLE
};

static void apply_container_sizes(struct sway_container *container,
		double new_width, double new_height, enum sway_operation op);
static void toggle_targets_apply(struct sway_container *container, double width,
		double height, enum sway_operation op);
static void toggle_targets_override(struct sway_container *container,
		double width, double height);
static void toggle_size_disable(struct sway_container *container);

// Dragging

// Move a column to workspace
static void drag_parent_container_to_workspace(struct sway_container *container, struct sway_workspace *workspace) {
	if (container->view) {
		return;
	}
	struct sway_workspace *old_workspace = container->pending.workspace;
	if (old_workspace) {
		container_detach(container);
	}
	if (old_workspace && old_workspace != workspace) {
		transpose_for_workspace(container, old_workspace, workspace);
		if (!old_workspace->node.destroying) {
			arrange_workspace(old_workspace);
		}
		struct sway_seat *seat = input_manager_current_seat();
		seat_set_focus_workspace(seat, workspace);
	}
	// Find insertion point
	enum sway_layout_insert pos = layout_modifiers_get_insert(workspace);
	struct sway_container *active = workspace_get_active(workspace);
	layout_workspace_add_container(workspace, active, container, pos);
}

// This function inserts `container` into `workspace` according to the current
// insertion mode. Columns move as they are. Other containers leave their
// parent -unless they are the only child of the column- for a new column.
void layout_drag_container_to_workspace(struct sway_container *container, struct sway_workspace *workspace) {
	const struct sway_layout_move move = layout_move_begin(container);
	struct sway_container *column = container_toplevel_ancestor(container);
	struct sway_workspace *old_workspace = container->pending.workspace;
	if (column == container) {
		drag_parent_container_to_workspace(container, workspace);
	} else if (container_alone_in(container, column)) {
		drag_parent_container_to_workspace(column, workspace);
	} else {
		container_reap_empty(move_detach(container, workspace));
		if (!column->node.destroying) {
			apply_container_sizes(column, layout_toggle_size_width_fraction(workspace),
				layout_toggle_size_height_fraction(workspace), OPERATION_UNFOCUS);
		}
		// Create a new column for the extracted container
		struct sway_container *new_column = layout_wrap_into_container(container,
			layout_get_type(workspace) == L_HORIZ ? L_VERT : L_HORIZ);
		drag_parent_container_to_workspace(new_column, workspace);
		layout_toplevel_set_default_kind(new_column);
		if (old_workspace != workspace && !old_workspace->node.destroying) {
			arrange_workspace(old_workspace);
		}
	}
	apply_container_sizes(container, layout_toggle_size_width_fraction(workspace),
		layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
	layout_maximize_if_single(workspace);
	layout_move_end(&move);
}

// Move a top level next to the top level `target`
static void move_toplevel_relative(struct sway_container *container,
		struct sway_container *target, bool after) {
	struct sway_workspace *old_workspace = container->pending.workspace;
	struct sway_workspace *workspace = target->pending.workspace;
	container_detach(container);
	transpose_for_workspace(container, old_workspace, workspace);
	container_add_sibling(target, container, after);
	node_set_dirty(&workspace->node);
}

static void insert_container(struct sway_container *container,
		struct sway_container *parent, struct sway_workspace *workspace, int index) {
	if (parent) {
		container_insert_child(parent, container, index);
	} else {
		workspace_insert_tiling_direct(workspace, container, index);
	}
}

// Swap containers in possibly different parents of possibly different
// workspaces. Columns transpose if the workspace layouts differ.
static void swap_containers(struct sway_container *container, struct sway_container *target) {
	struct sway_container *cparent = container->pending.parent;
	struct sway_container *tparent = target->pending.parent;
	struct sway_workspace *cworkspace = container->pending.workspace;
	struct sway_workspace *tworkspace = target->pending.workspace;
	tiler_swap_state(container, target);
	list_t *csiblings = container_get_siblings(container);
	list_t *tsiblings = container_get_siblings(target);
	int cidx = list_find(csiblings, container);
	int tidx = list_find(tsiblings, target);
	if (csiblings == tsiblings) {
		list_swap(csiblings, cidx, tidx);
		if (cparent) {
			container_update_representation(cparent);
		} else {
			workspace_update_representation(cworkspace);
			node_set_dirty(&cworkspace->node);
		}
		return;
	}
	move_detach(container, tworkspace);
	move_detach(target, cworkspace);
	if (!cparent) {
		transpose_for_workspace(container, cworkspace, tworkspace);
		transpose_for_workspace(target, tworkspace, cworkspace);
	}
	insert_container(target, cparent, cworkspace, cidx);
	insert_container(container, tparent, tworkspace, tidx);
	split_adopt(target);
	split_adopt(container);
}

static void exchange_places(struct sway_container *container, struct sway_container *target) {
	tiler_keep_root(container);
	if (container_toplevel_ancestor(container) != container_toplevel_ancestor(target) ||
			tiler_kind(container) == LAYOUT_NONE) {
		toggle_size_disable(container);
		toggle_size_disable(target);
	}
	if (container->pending.workspace == target->pending.workspace) {
		tiler_exchange(container, target);
		return;
	}
	const double width = container->width_fraction, height = container->height_fraction;
	const double target_width = target->width_fraction;
	const double target_height = target->height_fraction;
	swap_containers(container, target);
	container->width_fraction = target_width;
	container->height_fraction = target_height;
	target->width_fraction = width;
	target->height_fraction = height;
}

// Move the children of a top level into the top level target, before or after its
// active child, and destroy it
static void insert_children_relative(struct sway_container *container, struct sway_container *target, int offset) {
	container_detach(container);
	int idx = list_find(target->pending.children, target->current.focused_inactive_child);
	if (idx >= 0) {
		offset = offset == 0 ? idx : idx + 1;
	}
	list_t *children = container->pending.children;
	while (children->length > 0) {
		struct sway_container *con = children->items[children->length - 1];
		list_del(children, children->length - 1);
		con->pending.parent = NULL;
		container_insert_child(target, con, offset);
	}
	container_reap_empty(container);
	container_update_representation(target);
	node_set_dirty(&target->node);
}

// Extract a container from its parent and insert it next to `target`,
// destroying the parents left empty. Within the same parent, it keeps its share
// of it
static void insert_container_relative(struct sway_container *container,
		struct sway_container *target, bool after) {
	if (container->pending.parent == target->pending.parent) {
		container_detach(container);
		container_add_sibling(target, container, after);
		return;
	}
	struct sway_container *parent = move_detach(container, target->pending.workspace);
	container_add_sibling(target, container, after);
	split_adopt(container);
	container_reap_empty(parent);
}

// Split `target` along `layout` for `container`, which goes before or `after`
// it, each one with half of the space of target.
static void split_relative(struct sway_container *container,
		struct sway_container *target, enum sway_container_layout layout,
		bool after) {
	struct sway_container *parent = move_detach(container, target->pending.workspace);
	container_split(target, layout);
	container_add_sibling(target, container, after);
	split_adopt(container);
	container_reap_empty(parent);
}

// Extract a container from its parent for a new top level next to `column`
static void move_to_new_column(struct sway_container *container,
		struct sway_container *column, bool after) {
	struct sway_container *old_parent = move_detach(container, column->pending.workspace);
	container = layout_wrap_into_container(container, column->pending.layout);
	container_add_sibling(column, container, after);
	layout_toplevel_set_default_kind(container);
	node_set_dirty(&container->node);
	container_reap_empty(old_parent);
}

struct sway_container *layout_drop_sibling(struct sway_container *target,
		enum wlr_edges edge) {
	const enum sway_container_layout layout =
		edge == WLR_EDGE_LEFT || edge == WLR_EDGE_RIGHT ? L_HORIZ : L_VERT;
	while (target->pending.parent && target->pending.parent->pending.layout != layout) {
		target = target->pending.parent;
	}
	return target;
}

// Move a container into/near target according to edge and split
void layout_drag_container_to_container(struct sway_container *container, struct sway_container *target,
		struct sway_workspace *workspace, enum wlr_edges edge, bool split) {
	struct sway_workspace *old_workspace = container->pending.workspace;
	const bool horizontal = layout_get_type(workspace) == L_HORIZ;
	const bool along = horizontal ?
		edge == WLR_EDGE_TOP || edge == WLR_EDGE_BOTTOM :
		edge == WLR_EDGE_LEFT || edge == WLR_EDGE_RIGHT;
	const bool after = edge == WLR_EDGE_BOTTOM || edge == WLR_EDGE_RIGHT;
	struct sway_layout_move move = layout_move_begin(container);
	if (!container->pending.parent) {
		target = container_toplevel_ancestor(target);
		if (container == target) {
			return;
		}
		if (edge == WLR_EDGE_NONE) {
			swap_containers(container, target);
		} else if (along && tiler_is_auto(target)) {
			move_detach(container, workspace);
			tiler_drop(container_get_active_container(target), container, edge);
		} else if (along && (tiler_kind(container) != LAYOUT_NONE ||
				tiler_kind(target) != LAYOUT_NONE)) {
			move_detach(container, workspace);
			layout_enter(target, container, after ? INSERT_AFTER : INSERT_BEFORE);
		} else if (along) {
			insert_children_relative(container, target,
				after ? target->pending.children->length : 0);
		} else {
			move_toplevel_relative(container, target, after);
		}
	} else {
		if (container == target || !target->view ||
				container_has_ancestor(target, container)) {
			return;
		}
		struct sway_container *sibling = layout_drop_sibling(target, edge);
		struct sway_container *column = container_toplevel_ancestor(container);
		if (tiler_kind(target) != LAYOUT_NONE && !sibling->view && sibling->pending.parent &&
				layout_container_is_toplevel(sibling->pending.parent)) {
			list_t *children = sibling->pending.children;
			sibling = children->items[after ? children->length - 1 : 0];
		}
		if (edge == WLR_EDGE_NONE && (container_in_layout_or_split(container) || container_in_layout_or_split(target))) {
			exchange_places(container, target);
			move.column_child = NULL; // the space is already shared
		} else if (edge == WLR_EDGE_NONE) {
			swap_containers(container, target);
		} else if (tiler_is_auto(target)) {
			container_reap_empty(move_detach(container, workspace));
			tiler_drop(target, container, edge);
		} else if (split) {
			split_relative(container, target, edge == WLR_EDGE_LEFT ||
				edge == WLR_EDGE_RIGHT ? L_HORIZ : L_VERT, after);
		} else if (layout_container_is_toplevel(sibling) && sibling != column &&
				tiler_kind(column) != LAYOUT_NONE && container_alone_in(container, column)) {
			move_toplevel_relative(column, sibling, after);
		} else if (layout_container_is_toplevel(sibling)) {
			move_to_new_column(container, sibling, after);
		} else if (sibling != container) {
			insert_container_relative(container, sibling, after);
		}
	}
	layout_move_end(&move);
	arrange_workspace(workspace);
	workspace_update_representation(workspace);
	node_set_dirty(&workspace->node);
	if (old_workspace && old_workspace != workspace && !old_workspace->node.destroying) {
		arrange_workspace(old_workspace);
		workspace_update_representation(old_workspace);
		node_set_dirty(&old_workspace->node);
	}
}

static int layout_direction_compute_index(list_t *list, void *item,
		enum sway_layout_direction dir, bool detach) {
	int index;
	switch (dir) {
	case DIR_LEFT:
	case DIR_UP:
	case DIR_RIGHT:
	case DIR_DOWN:
	default: {
		index = list_find(list, item);
		return dir == DIR_RIGHT || dir == DIR_DOWN ? index + 1 : detach ? index : index - 1;
	}
	case DIR_BEGIN:
		return 0;
	case DIR_END:
		return list->length - 1;
	}
}

static bool need_to_detach(enum sway_container_layout parent_layout, enum sway_layout_direction dir) {
	if (dir == DIR_LEFT || dir == DIR_RIGHT) {
		if (parent_layout == L_HORIZ) {
			return false;
		}
	} else if (dir == DIR_UP || dir == DIR_DOWN) {
		if (parent_layout == L_VERT) {
			return false;
		}
	} else if (dir == DIR_BEGIN || dir == DIR_END) {
		return false;
	}
	return true;
}

// Detaches a container from its parent container and wraps it into a container
static struct sway_container *layer_container_detach(struct sway_container *child) {
	struct sway_container *parent = child->pending.parent;
	list_t *siblings = parent->pending.children;
	list_del(siblings, list_find(siblings, child));
	child->pending.parent = NULL;
	container_detach_update_parent_fullscreen_layout(parent, child);
	struct sway_container *new_parent = layout_wrap_into_container(child, parent->pending.layout);
	container_update_representation(parent);
	node_set_dirty(&parent->node);
	return new_parent;
}

// Inserts a top level orphan container into a container
static void layout_insert_into_container(struct sway_container *parent, struct sway_container *child, int idx) {
	container_insert_child(parent, child, idx);
	parent->current.focused_inactive_child = child;
	parent->pending.focused_inactive_child = child;
	node_set_dirty(&child->node);
	node_set_dirty(&parent->node);
}

static struct sway_container *next_column(struct sway_container *column, enum sway_layout_direction dir) {
	struct sway_workspace *workspace = column->pending.workspace;
	if (!workspace || container_is_floating(column) || dir == DIR_BEGIN || dir == DIR_END) {
		return NULL;
	}
	const int index = list_find(workspace->tiling, column) +
		(dir == DIR_RIGHT || dir == DIR_DOWN ? 1 : -1);
	return index >= 0 && index < workspace->tiling->length ?
		workspace->tiling->items[index] : NULL;
}

static bool nomode_crosses_layouts(struct sway_container *container, enum sway_layout_direction dir) {
	struct sway_container *column = container_toplevel_ancestor(container);
	struct sway_container *next = next_column(column, dir);
	return tiler_kind(container) != LAYOUT_NONE ||
		(next && tiler_kind(next) != LAYOUT_NONE && container_alone_in(container, column));
}

bool layout_nomode_moves_all(struct sway_container *container, enum sway_layout_direction dir) {
	return (container->pending.parent && !container_is_floating_or_child(container)) ||
		nomode_crosses_layouts(container, dir);
}

static double container_get_axis_fraction(struct sway_container *container,
		enum sway_layout_axis axis);
static void container_set_axis_fraction(struct sway_container *container,
		enum sway_layout_axis axis, double fraction);
static enum sway_layout_axis container_axis(struct sway_container *container);

struct sway_layout_move layout_move_begin(struct sway_container *container) {
	struct sway_container *column = container_toplevel_ancestor(container);
	// The user can split a splitv or splith layout, but not its root
	const bool manual = tiler_kind(container) == LAYOUT_NONE ||
		(!tiler_is_auto(container) && !container_alone_in(container, column));
	struct sway_container *child = layout_container_get_toplevel_child(container);
	const enum sway_layout_axis axis = container_axis(column);
	return (struct sway_layout_move){
		.column = column,
		.container = container,
		.container_size = container_get_axis_fraction(container, axis),
		.manual = manual,
		.column_child = child,
		.column_child_size = child ? container_get_axis_fraction(child, axis) : 0.0,
	};
}

static void share_space(const struct sway_layout_move *move) {
	// `move->container` is still in the same column
	struct sway_container *container = move->container, *child = move->column_child;
	const enum sway_layout_axis axis = container_axis(move->column);
	struct sway_container *new_child = layout_container_get_toplevel_child(container);
	if (child != container && new_child == container) {
		const double taken = child->node.destroying ? move->column_child_size :
			move->container_size > 0.0 && move->container_size < 0.999 * move->column_child_size ? move->container_size :
			0.5 * move->column_child_size;
		if (!child->node.destroying) {
			container_set_axis_fraction(child, axis, move->column_child_size - taken);
		}
		container->width_fraction = move->column->width_fraction;
		container->height_fraction = move->column->height_fraction;
		container_set_axis_fraction(container, axis, taken);
	} else if (child == container && new_child && new_child != container) {
		const double new_size = container_get_axis_fraction(new_child, axis);
		if (new_size < 1.0) {
			container_set_axis_fraction(new_child, axis, fmin(1.0, new_size + move->column_child_size));
		}
	}
}

void layout_move_end(const struct sway_layout_move *move) {
	struct sway_container *group = move->container;
	struct sway_container *column = container_toplevel_ancestor(group);
	const enum sway_layout_kind kind = tiler_kind(column);
	if (column == move->column) {
		if (move->column_child && !column->node.destroying && kind == LAYOUT_NONE) {
			share_space(move);
		}
		return;
	} else if (group->view || !column->pending.workspace || container_is_floating(column) ||
			(kind == LAYOUT_NONE && move->manual)) {
		return;
	}
	struct sway_seat *seat = input_manager_current_seat();
	const bool focused = seat_get_focused_container(seat) == group;
	const bool alone = container_alone_in(group, column);
	struct sway_container *window = seat_get_focus_inactive_view(seat, &group->node);
	tiler_settle(group);
	if (focused) {
		seat_set_focus_container(seat, window);
		if (alone) {
			seat_set_focus_container(seat, column);
		}
	}
}

static bool layout_move_container_mode(struct sway_container *container, enum sway_layout_direction dir);

static bool move_between_layouts(struct sway_container *container, enum sway_layout_direction dir) {
	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *column = container_toplevel_ancestor(container);
	const bool to_end = dir == DIR_BEGIN || dir == DIR_END;
	if (!container_alone_in(container, column)) {
		if (to_end || need_to_detach(layout_get_type(workspace), dir)) {
			// There are no columns in that direction
			return layout_move_container_mode(container, dir);
		}
		move_to_new_column(container, column, dir == DIR_RIGHT || dir == DIR_DOWN);
		apply_container_sizes(column, layout_toggle_size_width_fraction(workspace),
			layout_toggle_size_height_fraction(workspace), OPERATION_UNFOCUS);
		apply_container_sizes(container_toplevel_ancestor(container),
			layout_toggle_size_width_fraction(workspace),
			layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
		layout_maximize_if_single(workspace);
		return true;
	}
	list_t *columns = workspace->tiling;
	struct sway_container *next = to_end ?
		columns->items[dir == DIR_BEGIN ? 0 : columns->length - 1] : next_column(column, dir);
	if (!next || next == column) {
		return false;
	} else if (to_end) {
		swap_containers(column, next);
		return true;
	}
	struct sway_container *parent = move_detach(container, workspace);
	layout_enter(next, container, layout_modifiers_get_insert(workspace));
	tiler_placed(container);
	if (parent) {
		container_reap_empty(parent);
	}
	apply_container_sizes(next, layout_toggle_size_width_fraction(workspace),
		layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
	layout_maximize_if_single(workspace);
	return true;
}

static bool layout_move_container_nomode(struct sway_container *container, enum sway_layout_direction dir) {
	// Don't allow containers to move out of their fullscreen or floating parent
	if (container->pending.fullscreen_mode || container_is_floating(container)) {
		return false;
	}

	if (nomode_crosses_layouts(container, dir)) {
		return move_between_layouts(container, dir);
	}

	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *column = container_toplevel_ancestor(container);
	if (column == container) {
		return false;
	}

	// Inside splits: move along the closest one laid out in `dir`, escaping the
	// others, and those where it is already at the edge
	struct sway_container *child = container;
	struct sway_container *parent = container->pending.parent;
	for (; parent != column; child = parent, parent = parent->pending.parent) {
		if (need_to_detach(parent->pending.layout, dir)) {
			continue;
		}
		if (child != container) {
			break;
		}
		list_t *siblings = parent->pending.children;
		int index = layout_direction_compute_index(siblings, container, dir, false);
		if (index >= 0 && index < siblings->length && siblings->items[index] != container) {
			list_move_to(siblings, index, container);
			node_set_dirty(&parent->node);
			return true;
		}
	}
	if (child != container) {
		// Out of its splits, next to the one it leaves
		const bool after = dir == DIR_RIGHT || dir == DIR_DOWN || dir == DIR_END;
		struct sway_container *old_parent = move_detach(container, workspace);
		container_insert_child(parent, container,
			list_find(parent->pending.children, child) + after);
		split_adopt(container);
		container_reap_empty(old_parent);
		if (parent != column || !need_to_detach(column->pending.layout, dir)) {
			if (parent == column) {
				apply_container_sizes(container, layout_toggle_size_width_fraction(workspace),
					layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
			}
			node_set_dirty(&parent->node);
			return true;
		}
		// Across the column: it continues as a child of the column
	}

	parent = column;
	enum sway_container_layout parent_layout = parent->pending.layout;

	if (parent->pending.children->length > 1) {
		// If container has siblings, detach and insert at the top level using dir.
		list_t *children;
		int new_index;
		if (need_to_detach(parent_layout, dir)) {
			// Here, moving to the left should return parent's index (parent will be afer)
			// Moving to the right should return parent's index + 1
			new_index = max(layout_direction_compute_index(workspace->tiling, parent, dir, true), 0);
			container = layer_container_detach(container);
			children = workspace->tiling;
			list_insert(children, new_index, container);
			layout_toplevel_set_default_kind(container);
			node_set_dirty(&workspace->node);
			apply_container_sizes(parent, layout_toggle_size_width_fraction(workspace),
				layout_toggle_size_height_fraction(workspace), OPERATION_UNFOCUS);
			apply_container_sizes(container, layout_toggle_size_width_fraction(workspace),
				layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
			layout_maximize_if_single(workspace);
		} else {
			children = parent->pending.children;
			new_index = layout_direction_compute_index(children, container, dir, false);
			if (new_index < 0 || new_index >= children->length) {
				return false;
			}
			list_move_to(children, new_index, container);
			node_set_dirty(&parent->node);
		}
	} else {
		// If beginning or end, move parent container to location
		// Compute neighbor
		int neighbor_index = layout_direction_compute_index(workspace->tiling, parent, dir, false);
		if (neighbor_index < 0 || neighbor_index >= workspace->tiling->length) {
			return false;
		}
		struct sway_container *new_parent = workspace->tiling->items[neighbor_index];
		if (new_parent == parent) {
			return false;
		}
		if (dir == DIR_BEGIN || dir == DIR_END) {
			list_swap(workspace->tiling, neighbor_index, list_find(workspace->tiling, parent));
		} else {
			container_detach(container);
			// Insert container into neighbor
			enum sway_layout_insert pos = layout_modifiers_get_insert(workspace);
			struct sway_container *active = new_parent->current.focused_inactive_child;
			int new_index = layout_insert_compute_index(new_parent->pending.children, active, pos);
			layout_insert_into_container(new_parent, container, new_index);
			// Delete old parent container
			container_reap_empty(parent);
		}
		apply_container_sizes(new_parent, layout_toggle_size_width_fraction(workspace),
			layout_toggle_size_height_fraction(workspace), OPERATION_FOCUS);
		layout_maximize_if_single(workspace);
		node_set_dirty(&workspace->node);
	}
	return true;
}

// Moves to the beginning or end of the parent laid out like the mode
static bool move_container_to_end(struct sway_container *container, enum sway_layout_direction dir) {
	const enum sway_layout_kind kind = tiler_kind(container);
	if (kind == LAYOUT_MASTER && container->pending.parent &&
			!container_alone_in(container, container_toplevel_ancestor(container))) {
		return tiler_move_to_end(container, dir == DIR_BEGIN);
	}
	// Look for a suitable ancestor of the container to move within
	struct sway_container *current = container;

	while (current) {
		// Don't allow containers to move out of their fullscreen or floating parent
		if (current->pending.fullscreen_mode || container_is_floating(current)) {
			return false;
		}

		int idx = container_sibling_index(current);
		enum sway_container_layout parent_layout = current->pending.parent ?
			container_parent_layout(current) : layout_get_type(current->pending.workspace);
		list_t *siblings = container_get_siblings(current);

		// We move the container within this container if the layout mode is the
		// same as the container's, or in its split if it is in a layout
		struct sway_workspace *workspace = config->handler_context.workspace;
		enum sway_container_layout mode = layout_modifiers_get_mode(workspace);
		if ((mode == parent_layout || kind != LAYOUT_NONE) && siblings->length > 1) {
			int desired = dir == DIR_BEGIN ? 0 : siblings->length - 1;
			list_del(siblings, idx);
			list_insert(siblings, desired, current);
			if (current->pending.parent) {
				node_set_dirty(&current->pending.parent->node);
				node_set_dirty(&current->node);
			} else {
				node_set_dirty(&current->pending.workspace->node);
			}
			return true;
		}

		current = current->pending.parent;
	}

	return false;
}

static bool container_alone_in(struct sway_container *container,
		struct sway_container *ancestor) {
	for (struct sway_container *con = container; con != ancestor;
			con = con->pending.parent) {
		if (con->pending.parent->pending.children->length > 1) {
			return false;
		}
	}
	return true;
}

// Move `container` to `index` of `parent`, reaping the parents it leaves
// empty. It keeps its size, but in a split it gets an equal share of it, and
// in a top level, the size of the top level across it
static void move_to(struct sway_container *container, struct sway_container *parent,
		int index) {
	struct sway_container *old_parent = move_detach(container, parent->pending.workspace);
	container_insert_child(parent, container, index);
	split_adopt(container);
	if (layout_container_is_toplevel(parent)) {
		if (parent->pending.layout == L_VERT) {
			container->width_fraction = parent->width_fraction;
		} else {
			container->height_fraction = parent->height_fraction;
		}
	}
	container_reap_empty(old_parent);
}

// Move `container` into its neighbor `destination` in the direction `dir`, like
// sway. It swaps places with a sibling window, joins any other window as its
// sibling (on the side it comes from), and goes into a container at its near
// end if it is laid out along `dir`, or next to its active child otherwise
static void move_into(struct sway_container *container,
		struct sway_container *destination, enum sway_layout_direction dir) {
	const bool forward = dir == DIR_RIGHT || dir == DIR_DOWN;
	if (destination->view) {
		if (destination->pending.parent == container->pending.parent) {
			swap_containers(container, destination);
		} else {
			move_to(container, destination->pending.parent,
				container_sibling_index(destination) + (forward ? 0 : 1));
		}
		return;
	}
	if (!need_to_detach(destination->pending.layout, dir)) {
		move_to(container, destination,
			forward ? 0 : destination->pending.children->length);
		return;
	}
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *active = seat_get_active_tiling_child(seat, &destination->node);
	if (!active || active->type != N_CONTAINER || active == &destination->node) {
		move_to(container, destination, destination->pending.children->length);
		return;
	}
	move_into(container, active->sway_container, dir);
}

// A container moves like in sway; into its neighbor in that direction (see
// move_into()), or the neighbor of the first ancestor that has one, or next to
// that ancestor. The top level is the limit. When a child container leaves its
// parent top level, it becomes a new top level, or if it is already one, moves
// in `dir`, swapping places with the one at that location
static bool move_in_direction(struct sway_container *container,
		enum sway_layout_direction dir) {
	struct sway_workspace *workspace = container->pending.workspace;
	const bool forward = dir == DIR_RIGHT || dir == DIR_DOWN;
	for (struct sway_container *current = container; ; current = current->pending.parent) {
		if (current->pending.fullscreen_mode || container_is_floating(current)) {
			return false;
		}
		struct sway_container *parent = current->pending.parent;
		list_t *siblings = container_get_siblings(current);
		const int index = list_find(siblings, current);
		const int desired = index + (forward ? 1 : -1);
		const bool along = !need_to_detach(parent ? parent->pending.layout :
			layout_get_type(workspace), dir);
		struct sway_container *target = along && desired >= 0 &&
			desired < siblings->length ? siblings->items[desired] : NULL;
		if (!parent) {
			// `current` is the top level
			if ((container->view && container->pending.parent == current) ||
					container_alone_in(container, current)) {
				if (!target) {
					return false;
				}
				swap_containers(current, target);
			} else if (!along || tiler_kind(current) != LAYOUT_NONE) {
				// Only `nomode` takes a container out of a layout
				return false;
			} else {
				move_to_new_column(container, current, forward);
			}
		} else if (!along || (current == container && !target)) {
			continue;
		} else if (!target && (tiler_is_auto(current) ||
				(tiler_kind(current) != LAYOUT_NONE && !parent->pending.parent))) {
			continue; // the edge of the layout
		} else if (tiler_is_auto(current)) {
			return tiler_move(container, target);
		} else if (target) {
			move_into(container, target, dir);
		} else {
			// Out of the ancestor at the edge of its parent, next to it
			move_to(container, parent, index + forward);
		}
		return true;
	}
}

static bool layout_move_container_mode(struct sway_container *container, enum sway_layout_direction dir) {
	if (dir == DIR_BEGIN || dir == DIR_END) {
		return move_container_to_end(container, dir);
	}
	struct sway_workspace *workspace = container->pending.workspace;
	const bool moved = move_in_direction(container, dir);
	if (moved) {
		struct sway_seat *seat = input_manager_current_seat();
		struct sway_container *focus = seat_get_focused_container(seat);
		if (focus && focus->pending.workspace == workspace) {
			container_raise_focus_chain(seat, focus, NULL);
		}
		layout_maximize_if_single(workspace);
	}
	return moved;
}

bool layout_move_container(struct sway_container *container, enum sway_layout_direction dir, bool nomode) {
	tiler_hold();
	const bool moved = nomode ? layout_move_container_nomode(container, dir) :
		layout_move_container_mode(container, dir);
	tiler_release();
	return moved;
}

static void switch_workspace(struct sway_workspace *workspace) {
	// Focus workspace
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *next = seat_get_focus_inactive(seat, &workspace->node);
	if (next == NULL) {
		next = &workspace->node;
	}
	seat_set_focus(seat, next);
	seat_consider_warp_to_focus(seat);
}

static void filter_configure(struct sway_root_filters *filters,
		enum sway_layout_filter filter, enum sway_layout_filter_apply apply) {
	filters->filter = filter;
	filters->apply = apply;
	node_set_dirty(&root->node);
}

void layout_filter_reset() {
	root_filters_reset(root);
	node_set_dirty(&root->node);
	filter_apply();
}

void layout_filter(enum sway_layout_filter filter, enum sway_layout_filter_apply apply) {
	root_filters_reset(root);
	struct sway_root_filters *filters = root_filters_create(root);
	filters->reset = true;
	filter_configure(filters, filter, apply);
	filter_apply();
}

void layout_container_jump_decoration_apply_scale(struct sway_container *con) {
	if (!con->jump.text) {
		// Container was created while in jump mode.
		return;
	}
	struct sway_workspace *workspace = con->pending.workspace;
	const double wscale = layout_scale_enabled(workspace) ? layout_scale_get(workspace) : 1.0;
	const double width = fmax(con->pending.width, 1.0);
	const double height = fmax(con->pending.height, 1.0);
	sway_text_node_set_background(con->jump.text, config->jump_labels_background);
	double jscale = config->jump_labels_scale;
	double scale = fmin(width / con->jump.text->width, height / con->jump.text->height);
	sway_text_node_scale(con->jump.text, jscale * scale * wscale);
	int x = 0.5 * wscale * (width - con->jump.text->width * jscale * scale);
	int y = 0.5 * wscale * (height - con->jump.text->height * jscale * scale);
	wlr_scene_node_set_position(&con->jump.tree->node, x, y);
	wlr_scene_node_set_enabled(&con->jump.tree->node, true);
	node_set_dirty(&con->node);
}

static void container_create_jump_decoration(struct sway_container *con) {
	if (!con->jump.text) {
		con->jump.text = sway_text_node_create(con->jump.tree,
			//text, config->jump_labels_color, false);
			con->jump.label, config->jump_labels_color, true);
	} else {
		sway_text_node_set_text(con->jump.text, con->jump.label);
	}
	layout_container_jump_decoration_apply_scale(con);
}

static void container_update_jump_decoration(struct sway_container *con, int i) {
	if (!con->jump.text) {
		return;
	}
	char text[64];
	if (i > 0) {
		char before[16], after[16];
		strcpy(before, con->jump.label);
		before[i] = 0x0;
		strcpy(after, con->jump.label + i);
		sprintf(text, "<span alpha=\"1\">%s</span>%s", before, after);
	} else {
		sprintf(text, "<span alpha=\"1\">%s</span>", con->jump.label);
	}
	con->jump.text->pango_markup = true;
	sway_text_node_set_text(con->jump.text, text);
	layout_container_jump_decoration_apply_scale(con);
}

static void container_remove_jump_decoration(struct sway_container *con) {
	if (con->jump.text) {
		wlr_scene_node_destroy(con->jump.text->node);
		con->jump.text = NULL;
		free(con->jump.label);
		con->jump.label = NULL;
	}
	return;
}

static void override_input(bool override, sway_keyboard_cb_fn callback, void *data,
		sway_seat_button_cb_fn button_callback, void *button_data) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_seat_device *seat_device, *next;
	wl_list_for_each_safe(seat_device, next, &seat->devices, link) {
		struct sway_keyboard *keyboard = seat_device->keyboard;
		if (keyboard == NULL) {
			continue;
		}
		if (override) {
			sway_keyboard_set_keypress_cb(keyboard, callback, data);
		} else {
			sway_keyboard_set_keypress_cb(keyboard, NULL, NULL);
		}
	}
	struct sway_keyboard_group *keyboard_group, *next_kg;
	wl_list_for_each_safe(keyboard_group, next_kg, &seat->keyboard_groups, link) {
		if (override) {
			sway_keyboard_set_keypress_cb(keyboard_group->seat_device->keyboard, callback, data);
		} else {
			sway_keyboard_set_keypress_cb(keyboard_group->seat_device->keyboard, NULL, NULL);
		}
	}
	if (override) {
		sway_seat_set_button_cb(seat, button_callback, button_data);
	} else {
		sway_seat_set_button_cb(seat, NULL, NULL);
	}
}

static char *generate_label(uint32_t i, list_t *keys, uint32_t nkeys) {
	int ksize = keys->length;
	char label[1024] = {0};
	int *indices = malloc(sizeof(int) * nkeys);
	for (uint32_t n = 0, div = i; n < nkeys; ++n) {
		uint32_t rem = div % ksize;
		indices[nkeys - 1 - n] = rem;
		div = div / ksize;
	}
	for (uint32_t i = 0; i < nkeys; ++i) {
		strcat(label, (char *)keys->items[indices[i]]);
	}
	free(indices);
	return strdup(label);
}

static bool containers_overlap(struct sway_container *con1, struct sway_container *con2) {
	if (con1->pending.x >= con2->pending.x + con2->pending.width ||
		con1->pending.x + con1->pending.width <= con2->pending.x ||
		con1->pending.y >= con2->pending.y + con2->pending.height ||
		con1->pending.y + con1->pending.height <= con2->pending.y) {
		return false;
	}
	return true;
}

static void organize_disable_fullscreen_windows(struct sway_workspace *workspace,
		struct sway_container *container) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			organize_disable_fullscreen_windows(workspace, con);
		}
	} else {
		if (container == workspace->fullscreen) {
			container_fullscreen_disable(container);
			arrange_root();
		}
	}
}

static void organize_save_positions(struct sway_container *container) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			organize_save_positions(con);
		}
	}
	container->jump.x = container->pending.x;
	container->jump.y = container->pending.y;
}

static void organize_restore_positions(struct sway_container *container) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			organize_restore_positions(con);
		}
	}
	container->pending.x = container->jump.x;
	container->pending.y = container->jump.y;
}

static void organize_container_compute_overlapping_bounds(struct sway_container *container,
		struct sway_container *overlap, double *minx, double *maxx,
		double *miny, double *maxy) {
	if (overlap->pending.children) {
		for (int i = 0; i < overlap->pending.children->length; ++i) {
			struct sway_container *con = overlap->pending.children->items[i];
			if (con->pending.filtered) {
				continue;
			}
			organize_container_compute_overlapping_bounds(container, con,
				minx, maxx, miny, maxy);
		}
	} else {
		if (container != overlap && containers_overlap(overlap, container)) {
			if (overlap->pending.x < *minx) {
				*minx = overlap->pending.x;
			}
			if (overlap->pending.x + overlap->pending.width > *maxx) {
				*maxx = overlap->pending.x + overlap->pending.width;
			}
			if (overlap->pending.y < *miny) {
				*miny = overlap->pending.y;
			}
			if (overlap->pending.y + overlap->pending.height > *maxy) {
				*maxy = overlap->pending.y + overlap->pending.height;
			}
		}
	}
}

static void organize_compute_overlapping_bounds(struct sway_workspace *workspace,
		struct sway_container *container, double *minx, double *maxx,
		double *miny, double *maxy) {
	*minx = DBL_MAX; *maxx = -DBL_MAX; *miny = DBL_MAX; *maxy = -DBL_MAX;
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		if (con->pending.filtered) {
			continue;
		}
		organize_container_compute_overlapping_bounds(container, con,
			minx, maxx, miny, maxy);
	}
	for (int j = 0; j < workspace->tiling->length; ++j) {
		struct sway_container *con = workspace->tiling->items[j];
		if (con->pending.filtered) {
			continue;
		}
		organize_container_compute_overlapping_bounds(container, con,
			minx, maxx, miny, maxy);
	}
}

static int overlapping_containers(struct sway_container *container,
		struct sway_container *tiled) {
	int over = 0;
	if (tiled->pending.children) {
		for (int i = 0; i < tiled->pending.children->length; ++i) {
			struct sway_container *con = tiled->pending.children->items[i];
			if (con->pending.filtered) {
				continue;
			}
			over += overlapping_containers(con, container);
		}
	} else {
		if (containers_overlap(tiled, container)) {
			++over;
		}
	}
	return over;
}

static int compare_id(const void *data1, const void *data2) {
	const struct sway_container *con1 = *(void **)data1;
	const struct sway_container *con2 = *(void **)data2;
	return con2->node.id - con1->node.id;
}

static struct sway_container *organize_maximum_overlap(struct sway_workspace *workspace) {
	struct sway_container *max_con = NULL;
	// When computing the maximum overlap with a tiling container, I need
	// to use the children for the bounding box, but don't need to verify
	// the children, because they don't overlap.
	// To get deterministic positions in the overview, the order of testing
	// matters in case two windows overlap with the same number of containers.
	// And, because floating windows change their position in
	// workspace->floating as they gain focus, I do the testing in
	// container->id order.
	list_t *ordered = create_list();
	list_cat(ordered, workspace->floating);
	list_qsort(ordered, compare_id);
	int max_over = 0;
	for (int i = 0; i < ordered->length; ++i) {
		struct sway_container *con1 = ordered->items[i];
		if (con1->pending.filtered) {
			continue;
		}
		int over = 0;
		for (int j = 0; j < workspace->floating->length; ++j) {
			struct sway_container *con2 = workspace->floating->items[j];
			if (con2->pending.filtered) {
				continue;
			}
			if (con1 != con2 && containers_overlap(con1, con2)) {
				++over;
			}
		}
		for (int j = 0; j < workspace->tiling->length; ++j) {
			struct sway_container *con2 = workspace->tiling->items[j];
			if (con2->pending.filtered) {
				continue;
			}
			over += overlapping_containers(con1, con2);
		}
		if (over > max_over) {
			max_over = over;
			max_con = con1;
		}
	}
	list_free(ordered);
	return max_con;
}

static void organize_deoverlap(struct sway_workspace *workspace) {
	while (true) {
		struct sway_container *container = organize_maximum_overlap(workspace);
		if (!container) {
			break;
		}
		double minx, maxx, miny, maxy;
		organize_compute_overlapping_bounds(workspace, container,
			&minx, &maxx, &miny, &maxy);
		const double dx = maxx - container->pending.x;
		const double dy = maxy - container->pending.y;
		if (fabs(dx) < fabs(dy)) {
			container->pending.x += dx;
		} else {
			container->pending.y += dy;
		}
	}
}

static void translate_container_and_children(struct sway_container *container,
		double dx, double dy) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			translate_container_and_children(con, dx, dy);
		}
	}
	container->pending.x -= dx;
	container->pending.y -= dy;
}

static void organize_arrange_tiled_containers(struct sway_workspace *workspace,
		enum sway_container_layout layout, list_t *children, int gaps) {
	if (!children || children->length == 0) {
		return;
	}
	struct sway_container *parent =
		((struct sway_container *)children->items[0])->pending.parent;
	double offset = !layout_container_is_split(parent) ? 0.0 :
		layout == L_VERT ? parent->pending.y : parent->pending.x;
	if (layout == L_VERT) {
		double off = offset;
		for (int i = 0; i < children->length; ++i) {
			struct sway_container *child = children->items[i];
			if (child->pending.filtered) {
				continue;
			}
			struct sway_container *parent = child->pending.parent;
			child->pending.y = off;
			if (parent) {
				child->pending.x = parent->pending.x;
			} else {
				child->pending.x = workspace->x + gaps;
			}
			organize_arrange_tiled_containers(workspace, child->pending.layout,
				child->pending.children, gaps);
			off += child->pending.height + 2 * gaps;
		}
	} else if (layout == L_HORIZ) {
		double off = offset;
		for (int i = 0; i < children->length; ++i) {
			struct sway_container *child = children->items[i];
			if (child->pending.filtered) {
				continue;
			}
			struct sway_container *parent = child->pending.parent;
			child->pending.x = off;
			if (parent) {
				child->pending.y = parent->pending.y;
			} else {
				child->pending.y = workspace->y + gaps;
			}
			organize_arrange_tiled_containers(workspace, child->pending.layout,
				child->pending.children, gaps);
			off += child->pending.width + 2 * gaps;
		}
	}
}

static void organize_jump_begin(struct sway_workspace *workspace) {
	// Disable any full screen window
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		organize_disable_fullscreen_windows(workspace, con);
	}
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		organize_disable_fullscreen_windows(workspace, con);
	}
	// Save positions
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		organize_save_positions(con);
	}
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		organize_save_positions(con);
	}

}

static void organize_jump_windows(struct sway_workspace *workspace) {
	bool tiling_enabled = filter_workspace_tiling_enabled(workspace);
	bool floating_enabled = filter_workspace_floating_enabled(workspace);
	// Restore positions
	if (tiling_enabled) {
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *con = workspace->tiling->items[i];
			organize_restore_positions(con);
		}
		organize_arrange_tiled_containers(workspace, workspace->layout.type,
			workspace->tiling, workspace->gaps_inner);
	}
	double minx = DBL_MAX, maxx = -DBL_MAX, miny = DBL_MAX, maxy = -DBL_MAX;
	if (floating_enabled) {
		for (int i = 0; i < workspace->floating->length; ++i) {
			struct sway_container *con = workspace->floating->items[i];
			organize_restore_positions(con);
		}
		organize_deoverlap(workspace);
		for (int i = 0; i < workspace->floating->length; ++i) {
			struct sway_container *con = workspace->floating->items[i];
			if (con->pending.filtered) {
				continue;
			}
			overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy, 0.0);
		}
	}

	// Re-center on workspace
	if (tiling_enabled) {
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *con = workspace->tiling->items[i];
			if (con->pending.filtered) {
				continue;
			}
			overview_jump_update_bounding_box(con, &minx, &maxx, &miny, &maxy, workspace->gaps_inner);
		}
	}

	const double wx = workspace->x;
	const double wy = workspace->y;
	const double ww = workspace->width;
	const double wh = workspace->height;
	const double dx = (minx + 0.5 * (maxx - minx)) - (wx + 0.5 * ww);
	const double dy = (miny + 0.5 * (maxy - miny)) - (wy + 0.5 * wh);

	if (tiling_enabled) {
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *con = workspace->tiling->items[i];
			if (con->pending.filtered) {
				continue;
			}
			translate_container_and_children(con, dx, dy);
		}
	}
	if (floating_enabled) {
		for (int i = 0; i < workspace->floating->length; ++i) {
			struct sway_container *con = workspace->floating->items[i];
			if (con->pending.filtered) {
				continue;
			}
			translate_container_and_children(con, dx, dy);
			arrange_container(con);
		}
	}
}

struct jump_workspace_data {
	struct sway_workspace *workspace;
	enum sway_layout_overview overview;
	struct criteria *criteria;
};

struct jump_data {
	uint32_t nwindows;
	uint32_t nkeys;
	uint32_t n;
	uint32_t keys_pressed;
	uint32_t window_number;
	bool old_focus;
	size_t old_focus_id;
	bool new_focus;
	ssize_t new_focus_id;
	bool focus;
	struct criteria *criteria;
	struct sway_root_filters *root_filters;
	void (*keyboard_key_end)(void *data);
	void (*jump_overview_prepare)(struct jump_data *data);
	void (*jump_overview_restore)(struct jump_data *data);
	void (*jump_root_prepare)(struct jump_data *data);
	void (*jump_root_restore)(struct jump_data *data);
	void (*jump_workspace_prepare)(struct jump_workspace_data *workspace_data);
	void (*jump_workspace_restore)(struct jump_workspace_data *workspace_data);
	// Previous state data
	bool overview_workspaces;
	list_t *workspace_data; // struct jump_workspace_data
};

static void jump_add_windows(struct sway_container *view, void *data) {
	struct jump_data *jump_data = data;
	jump_data->nwindows++;
}

static void jump_generate_labels(struct sway_container *view, void *data) {
	struct jump_data *jump_data = data;
	view->jump.id = jump_data->n;
	view->jump.label = generate_label(jump_data->n++, config->jump_labels_keys_text, jump_data->nkeys);
	container_create_jump_decoration(view);
}

static void jump_for_each_container(struct sway_workspace *workspace,
		struct sway_container *container, void (*f)(struct sway_container *view, void *data), void *data) {
	if (container->pending.filtered) {
		return;
	}
	if (container->pending.children) {
		for (int l = 0; l < container->pending.children->length; ++l) {
			struct sway_container *child = container->pending.children->items[l];
			jump_for_each_container(workspace, child, f, data);
		}
	} else {
		f(container, data);
	}
}

static void jump_for_each_view(void (*f)(struct sway_container *view, void *data), void *data) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output->enabled) {
			continue;
		}
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *workspace = output->workspaces->items[j];

			if (!workspace || workspace->node.destroying) {
				continue;
			}
			bool activated = filter_workspace_enabled(workspace);
			if (!activated) {
				continue;
			}
			if (workspace_is_under_special(workspace)) {
				continue;
			}
			for (int k = 0; k < workspace->floating->length; k++) {
				struct sway_container *container = workspace->floating->items[k];
				jump_for_each_container(workspace, container, f, data);
			}
			for (int k = 0; k < workspace->tiling->length; k++) {
				struct sway_container *container = workspace->tiling->items[k];
				jump_for_each_container(workspace, container, f, data);
			}
		}
	}
}

static void jump_update_text(struct sway_container *view, void *data) {
	struct jump_data *jump_data = data;
	int missing_keys = jump_data->nkeys - jump_data->keys_pressed;
	int min_idx = jump_data->window_number * pow(config->jump_labels_keys->length, missing_keys);
	int max_idx = min_idx + pow(config->jump_labels_keys->length, missing_keys);
	if (view->jump.id < min_idx || view->jump.id >= max_idx) {
		container_update_jump_decoration(view, 0);
	} else {
		container_update_jump_decoration(view, jump_data->keys_pressed);
	}
}

static void jump_end(struct sway_container *view, void *data) {
	struct jump_data *jump_data = data;
	container_remove_jump_decoration(view);
	if (jump_data->focus && jump_data->new_focus == false) {
		if (view->jump.id == (int32_t)jump_data->window_number) {
			jump_data->new_focus = true;
			jump_data->new_focus_id = view->node.id;
		}
	}
	view->jump.id = -1;
}

static void jump_overview_prepare_cb(struct jump_data *jump_data) {
	jump_data->workspace_data = create_list();
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output->enabled) {
			continue;
		}
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *workspace = output->workspaces->items[j];
			if (!workspace || workspace->node.destroying) {
				continue;
			}
			bool activated = filter_workspace_enabled(workspace);
			if (!activated) {
				continue;
			}
			if (workspace_is_under_special(workspace)) {
				continue;
			}
			enum sway_layout_overview mode = layout_overview_mode(workspace);
			struct jump_workspace_data *workspace_data = calloc(1, sizeof(struct jump_workspace_data));
			workspace_data->workspace = workspace;
			workspace_data->overview = mode;
			workspace_data->criteria = jump_data->criteria;
			if (jump_data->jump_workspace_prepare) {
				jump_data->jump_workspace_prepare(workspace_data);
			}
			organize_jump_begin(workspace);
			list_add(jump_data->workspace_data, workspace_data);
			if (mode != OVERVIEW_JUMP) {
				layout_overview_set(workspace, OVERVIEW_DISABLED);
				layout_overview_set(workspace, OVERVIEW_JUMP);
			}
		}
	}
}

static void jump_overview_restore_cb(struct jump_data *jump_data) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (!output->enabled || !output->wlr_output->enabled) {
			continue;
		}
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *workspace = output->workspaces->items[j];
			if (!workspace || workspace->node.destroying) {
				continue;
			}
			bool activated = filter_workspace_enabled(workspace);
			if (!activated) {
				continue;
			}
			// Search the list, just in case some workspace got deleted or disappeared
			for (int k = 0; k < jump_data->workspace_data->length; ++k) {
				struct jump_workspace_data *workspace_data = jump_data->workspace_data->items[k];
				if (workspace_data->workspace == workspace) {
					// Undo overview if needed
					enum sway_layout_overview mode = workspace_data->overview;
					if (mode != layout_overview_mode(workspace)) {
						layout_overview_set(workspace, OVERVIEW_DISABLED);
					}
					// Restore container from view->jump.{x, y}
					for (int i = 0; i < workspace->floating->length; ++i) {
						struct sway_container *view = workspace->floating->items[i];
						view->pending.x = view->jump.x;
						view->pending.y = view->jump.y;
						arrange_container(view);
					}
					// Restore workspace structure
					if (jump_data->jump_workspace_restore) {
						jump_data->jump_workspace_restore(workspace_data);
					}
					if (mode != OVERVIEW_DISABLED) {
						layout_overview_set(workspace, mode);
					}
					break;
				}
			}
		}
	}
	if (jump_data->jump_root_restore) {
		jump_data->jump_root_restore(jump_data);
	}
}

static void jump_handle_keyboard_key_end(void *data) {
	struct jump_data *jump_data = data;
	// Finished, remove decorations and prepare focus
	jump_for_each_view(jump_end, jump_data);

	if (jump_data->jump_overview_restore) {
		jump_data->jump_overview_restore(jump_data);
	}

	struct sway_container *focused;
	if (jump_data->new_focus) {
		focused = container_get_by_id(jump_data->new_focus_id);
	} else if (jump_data->old_focus) {
		focused = container_get_by_id(jump_data->old_focus_id);
	} else {
		focused = NULL;
	}
	struct sway_seat *seat = input_manager_current_seat();
	if (focused) {
		seat_set_focus_container(seat, focused);
		// If focus did not change, nothing panned the viewport, and infinite
		// mode needs the focused window fully in view when jump ends.
		layout_show_container(focused);
		seat_consider_warp_to_focus(seat);
	} else {
		focused = seat_get_focused_container(seat);
	}

	layout_overview_workspaces(jump_data->overview_workspaces);
	list_free_items_and_destroy(jump_data->workspace_data);
	root_filters_destroy(root, jump_data->root_filters);
	node_set_dirty(&root->node);
	root->jumping = false;

	if (jump_data->criteria) {
		criteria_destroy(jump_data->criteria);
	}
	free(jump_data);
	lua_execute_jump_end_cbs(focused);
	transaction_set_animation(ANIMATION_JUMP);
	transaction_commit_dirty();
	override_input(false, NULL, NULL, NULL, NULL);
}

static void jump_handle_keyboard_key(struct sway_keyboard *keyboard,
		struct wlr_keyboard_key_event *event, void *data) {
	struct jump_data *jump_data = data;

	uint32_t keycode = event->keycode + 8; // Because to xkbcommon it's +8 from libinput
	const xkb_keysym_t keysym = xkb_state_key_get_one_sym(keyboard->wlr->xkb_state, keycode);

	if (event->state != WL_KEYBOARD_KEY_STATE_PRESSED) {
		return;
	}
	// Check if key is valid, otherwise exit
	bool valid = false;
	for (int i = 0; i < config->jump_labels_keys->length; ++i) {
		char *keyname = config->jump_labels_keys->items[i];
		xkb_keysym_t key = xkb_keysym_from_name(keyname, XKB_KEYSYM_NO_FLAGS);
		if (key && key == keysym) {
			jump_data->window_number = jump_data->window_number * config->jump_labels_keys->length + i;
			valid = true;
			break;
		}
	}
	bool focus = false;
	if (valid) {
		jump_data->keys_pressed++;
		if (jump_data->keys_pressed == jump_data->nkeys) {
			if (jump_data->window_number < jump_data->nwindows) {
				focus = true;
			}
		} else {
			if (config->jump_labels_swallow) {
				jump_for_each_view(jump_update_text, jump_data);
			}
			return;
		}
	}
	jump_data->focus = focus;
	jump_data->keyboard_key_end(jump_data);
}

static bool jump_handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state, struct sway_node *node, void *data) {
	struct jump_data *jump_data = data;
	if (state == WL_POINTER_BUTTON_STATE_PRESSED && button == BTN_LEFT) {
		struct sway_container *focused = seat_get_focused_container(seat);
		if (focused) {
			wlr_scene_node_raise_to_top(&focused->scene_tree->node);
			jump_data->focus = true;
			jump_data->new_focus= true;
			jump_data->new_focus_id = focused->node.id;
		}
		jump_data->keyboard_key_end(data);
		return true;
	}
	return false;
}

static void jump(bool overview_workspaces, enum sway_layout_filter filter,
		struct criteria *criteria,
		void (*jump_overview_prepare)(struct jump_data *data),
		void (*jump_overview_restore)(struct jump_data *data),
		void (*jump_root_prepare)(struct jump_data *data),
		void (*jump_root_restore)(struct jump_data *data),
		void (*jump_workspace_prepare)(struct jump_workspace_data *workspace_data),
		void (*jump_workspace_restore)(struct jump_workspace_data *workspace_data)) {
	if (root->jumping) {
		return;
	}
	struct jump_data *jump_data = calloc(1, sizeof(struct jump_data));
	if (jump_data == NULL) {
		return;
	}
	jump_data->keyboard_key_end = jump_handle_keyboard_key_end;
	jump_data->criteria = criteria;
	jump_data->jump_overview_prepare = jump_overview_prepare;
	jump_data->jump_overview_restore = jump_overview_restore;
	jump_data->jump_root_prepare = jump_root_prepare;
	jump_data->jump_root_restore = jump_root_restore;
	jump_data->jump_workspace_prepare = jump_workspace_prepare;
	jump_data->jump_workspace_restore = jump_workspace_restore;
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *old_focus = seat_get_focused_container(seat);
	if (old_focus) {
		jump_data->old_focus = true;
		jump_data->old_focus_id = old_focus->node.id;
	} else {
		jump_data->old_focus = false;
	}
	jump_data->overview_workspaces = layout_overview_workspaces_enabled();
	layout_overview_workspaces(overview_workspaces);

	if (jump_data->jump_root_prepare) {
		jump_data->jump_root_prepare(jump_data);
	}
	jump_data->root_filters = root_filters_create(root);
	if (criteria) {
		jump_data->root_filters->criteria = criteria;
	} else {
		filter_configure(jump_data->root_filters, filter, overview_workspaces ? LAYOUT_FILTER_APPLY_ALL : LAYOUT_FILTER_APPLY_ACTIVE);
	}
	filter_apply();
	jump_for_each_view(jump_add_windows, jump_data);

	if (jump_data->nwindows == 0) {
		layout_overview_workspaces(jump_data->overview_workspaces);
		if (jump_data->jump_root_restore) {
			jump_data->jump_root_restore(jump_data);
		}
		if (jump_data->criteria) {
			criteria_destroy(jump_data->criteria);
		}
		root_filters_destroy(root, jump_data->root_filters);
		node_set_dirty(&root->node);
		free(jump_data);
		return;
	}

	root->jumping = true;

	if (jump_data->jump_overview_prepare) {
		jump_data->jump_overview_prepare(jump_data);
		// Preparing the overview may change the filtered views
		filter_apply();
	}

	transaction_set_animation(ANIMATION_JUMP);
	jump_data->nkeys = jump_data->nwindows == 1 ? 1 : ceil(log10(jump_data->nwindows) / log10(config->jump_labels_keys->length));

	jump_for_each_view(jump_generate_labels, jump_data);

	override_input(true, jump_handle_keyboard_key, jump_data, jump_handle_button, jump_data);
}

void layout_jump() {
	bool all = layout_overview_workspaces_enabled();
	jump(all, LAYOUT_FILTER_VISIBLE, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
}

// Different `jump` implementations
void layout_jump_tiling(bool all) {
	jump(all, LAYOUT_FILTER_TILING, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

void layout_jump_floating(bool all) {
	jump(all, LAYOUT_FILTER_FLOATING, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

void layout_jump_container(struct sway_container *container) {
	jump(false, LAYOUT_FILTER_CONTAINER, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

void layout_jump_trailmark(bool all) {
	jump(all, LAYOUT_FILTER_TRAILMARK, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

void layout_jump_criteria(struct criteria *criteria) {
	jump(true, LAYOUT_FILTER_ALL, criteria, jump_overview_prepare_cb,
		 jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

void layout_jump_all(bool all) {
	jump(all, LAYOUT_FILTER_ALL, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, NULL, NULL, NULL, NULL);
}

static void jump_root_prepare_scratchpad_cb(struct jump_data *jump_data) {
	for (int i = 0; i < root->scratchpad->length; ++i) {
		struct sway_container *con = root->scratchpad->items[i];
		root_scratchpad_show(con);
	}
}

static void jump_root_restore_scratchpad_cb(struct jump_data *jump_data) {
	// Hide the scratchpad containers the jump showed, wherever they are now:
	// the workspace it began in may be gone. Hiding one moves it to the end
	// of root->scratchpad, so walk a copy
	list_t *scratchpad = create_list();
	list_cat(scratchpad, root->scratchpad);
	for (int i = 0; i < scratchpad->length; ++i) {
		root_scratchpad_hide(scratchpad->items[i]);
	}
	list_free(scratchpad);
	if (jump_data->focus) {
		struct sway_container *new_focus = container_get_by_id(jump_data->new_focus_id);
		if (new_focus && container_is_scratchpad_hidden_or_child(new_focus)) {
			root_scratchpad_show(new_focus);
		}
	} else if (jump_data->old_focus) {
		struct sway_container *old_focus = container_get_by_id(jump_data->old_focus_id);
		if (old_focus && old_focus->scratchpad) {
			root_scratchpad_show(old_focus);
		}
	}
}

void layout_jump_scratchpad(void) {
	jump(false, LAYOUT_FILTER_SCRATCHPAD, NULL, jump_overview_prepare_cb,
		jump_overview_restore_cb, jump_root_prepare_scratchpad_cb,
		jump_root_restore_scratchpad_cb, NULL, NULL);
}

static void workspace_toggle_jump_decoration(struct sway_workspace *ws, char *text) {
	if (!text) {
		if (ws->jump.text) {
			wlr_scene_node_destroy(ws->jump.text->node);
			ws->jump.text = NULL;
		}
		return;
	} else if (!ws->jump.text) {
		ws->jump.text = sway_text_node_create(ws->jump.text_tree,
			text, config->jump_labels_color, false);
	} else {
		sway_text_node_set_text(ws->jump.text, text);
	}
	sway_text_node_set_background(ws->jump.text, config->jump_labels_background);
	double jscale = config->jump_labels_scale;
	double scale = fmin((double) ws->width / ws->jump.text->width,
		(double) ws->height / ws->jump.text->height);
	const double wscale = ws->jump.scale;
	sway_text_node_scale(ws->jump.text, jscale * scale * wscale);
	int x = ws->jump.x + 0.5 * (ws->jump.width - ws->jump.text->width * jscale * scale * wscale);
	int y = ws->jump.y + 0.5 * (ws->jump.height - ws->jump.text->height * jscale * scale * wscale);
	wlr_scene_node_set_position(&ws->jump.text_tree->node, x, y);
	wlr_scene_node_set_enabled(&ws->jump.text_tree->node, true);
}

static void jump_workspaces_handle_keyboard_key_end(void *data) {
	struct jump_data *jump_data = data;

	struct sway_workspace *target = NULL;
	uint32_t n = 0;
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *child = output->workspaces->items[j];
			if (jump_data->focus && n == jump_data->window_number) {
				target = child;
			}
			++n;
			workspace_toggle_jump_decoration(child, NULL);
		}
	}
	if (target) {
		switch_workspace(target);
	}
	if (!jump_data->focus && jump_data->old_focus) {
		struct sway_container *old_focus = container_get_by_id(jump_data->old_focus_id);
		if (old_focus) {
			struct sway_seat *seat = input_manager_current_seat();
			seat_set_focus_container(seat, old_focus);
		}
	}
	layout_overview_workspaces(jump_data->overview_workspaces);

	root->jumping = false;
	free(jump_data);
	transaction_commit_dirty();
	override_input(false, NULL, NULL, NULL, NULL);
}

static bool jump_workspaces_handle_button(struct sway_seat *seat, uint32_t time_msec,
		struct wlr_input_device *device, uint32_t button,
		enum wl_pointer_button_state state, struct sway_node *node, void *data) {
	if (state == WL_POINTER_BUTTON_STATE_PRESSED && button == BTN_LEFT) {
		struct jump_data *jump_data = data;
		bool focus = false;
		uint32_t n = 0;
		for (int i = 0; i < root->outputs->length; ++i) {
			struct sway_output *output = root->outputs->items[i];
			const double oscale = output->wlr_output->scale;
			const double x = oscale * (seat->cursor->cursor->x - output->lx);
			const double y = oscale * (seat->cursor->cursor->y - output->ly);
			for (int j = 0; j < output->workspaces->length; ++j) {
				struct sway_workspace *child = output->workspaces->items[j];
				// If this workspace is the one under the cursor, set focused
				// and jump_data->window_number to n
				if (x >= child->jump.x &&
					x <= child->jump.x + child->jump.width &&
					y >= child->jump.y &&
					y <= child->jump.y + child->jump.height) {
					focus = true;
					jump_data->window_number = n;
				}
				++n;
			}
		}
		jump_data->focus = focus;
		jump_data->keyboard_key_end(data);
		return true;
	}
	return false;
}

void layout_jump_workspaces() {
	if (root->jumping) {
		return;
	}
	bool overview_workspaces = layout_overview_workspaces_enabled();
	layout_overview_workspaces(true);

	struct jump_data *jump_data = calloc(1, sizeof(struct jump_data));

	uint32_t nworkspaces = 0;
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		nworkspaces += output->workspaces->length;
	}
	if (nworkspaces == 0) {
		free(jump_data);
		layout_overview_workspaces(overview_workspaces);
		transaction_commit_dirty();
		return;
	}

	root->jumping = true;
	uint32_t nkeys = nworkspaces == 1 ? 1 : ceil(log10(nworkspaces) / log10(config->jump_labels_keys->length));
	jump_data->nwindows = nworkspaces;
	jump_data->nkeys = nkeys;
	jump_data->keyboard_key_end = jump_workspaces_handle_keyboard_key_end;
	jump_data->overview_workspaces = overview_workspaces;

	for (int i = 0, n = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *child = output->workspaces->items[j];
			char *label = generate_label(n++, config->jump_labels_keys_text, nkeys);
			workspace_toggle_jump_decoration(child, label);
			free(label);
		}
	}
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *old_focus = seat_get_focused_container(seat);
	if (old_focus) {
		jump_data->old_focus = true;
		jump_data->old_focus_id = old_focus->node.id;
	} else {
		jump_data->old_focus = false;

	}

	transaction_commit_dirty();

	override_input(true, jump_handle_keyboard_key, jump_data, jump_workspaces_handle_button, jump_data);
}

// Scroll gesture
//
// The gesture pans the workspace's viewport, and every container, tiled or
// floating, is rendered displaced by the pan. The layout is the same as before
// the gesture until it ends. A cancelled gesture goes back to the pan it
// started with.
//
// If the workspace is locked, the gesture scrolls the tiling along one axis.
// When it ends, it selects the window to focus, and when applying the
// transaction, the pan resets, passing its value to the tiling containers.
// Floating containers keep their layout coordinates, so they go back to
// where they were.
//
// Pinned and columns move rigidly with the pan, but they recover their
// correct positions when the transaction rearranges the layout.
//
// If the workspace is not locked (infinite canvas), the gesture pans freely
// along both axes, the viewport stays where the gesture leaves it, and
// nothing else changes. Focus does not follow the mouse until clicking a
// window. The workspace doesn't need to be focused either.

// The top level container under the pointer, the active one if there is none
static struct sway_container *scroll_pointer_container(struct sway_seat *seat,
		struct sway_workspace *workspace) {
	double x, y;
	cursor_get_global_position(seat->cursor, workspace, &x, &y);
	struct sway_layout_transform transform;
	layout_transform_workspace_get(workspace, false, &transform);
	layout_transform_point_inv(&transform, &x, &y);
	const bool horizontal = layout_get_type(workspace) == L_HORIZ;
	const double gaps = workspace->gaps_inner;
	const double p = horizontal ? x - workspace->pan.x : y - workspace->pan.y;
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		const double beg = (horizontal ? con->pending.x : con->pending.y) - gaps;
		const double size = horizontal ? con->pending.width : con->pending.height;
		if (p >= beg && p < beg + size + 2.0 * gaps) {
			return con;
		}
	}
	return workspace->current.focused_inactive_child;
}

// Fraction of the workspace size the container needs to enter to be picked
#define SCROLL_PICK_FRACTION 0.01

// The farthest sibling after the active one (before it, if the content moved
// toward the end) that the gesture left with its nearest edge in view
static struct sway_container *scroll_pick(struct sway_workspace *workspace,
		list_t *children, struct sway_container *active, bool horizontal) {
	const double pan = horizontal ? workspace->pan.x : workspace->pan.y;
	// The pan may come from a gesture before this one
	const double moved = horizontal ? workspace->pan.dx : workspace->pan.dy;
	struct wlr_fbox vp;
	layout_workspace_box(workspace, &vp);
	const int active_idx = max(list_find(children, active), 0);
	if (moved < 0.0) {
		for (int i = children->length - 1; i > active_idx; i--) {
			struct sway_container *con = children->items[i];
			if (horizontal) {
				if (pan + con->pending.x < vp.x + (1.0 - SCROLL_PICK_FRACTION) * vp.width) {
					return con;
				}
			} else {
				if (pan + con->pending.y < vp.y + (1.0 - SCROLL_PICK_FRACTION) * vp.height) {
					return con;
				}
			}
		}
	} else if (moved > 0.0) {
		for (int i = 0; i < active_idx; ++i) {
			struct sway_container *con = children->items[i];
			if (horizontal) {
				if (pan + con->pending.x + con->pending.width > vp.x + SCROLL_PICK_FRACTION * vp.width) {
					return con;
				}
			} else {
				if (pan + con->pending.y + con->pending.height > vp.y + SCROLL_PICK_FRACTION * vp.height) {
					return con;
				}
			}
		}
	}
	return NULL;
}

// Select a window, NULL if none
static struct sway_container *scroll_selection(struct sway_seat *seat,
		struct sway_workspace *workspace) {
	if (workspace->tiling->length == 0 || workspace->pan.axis == SCROLL_AXIS_NONE) {
		return NULL;
	}
	// The gesture selects along the axis it moved most
	const bool horizontal = workspace->pan.axis == SCROLL_AXIS_HORIZONTAL;
	struct sway_container *pick;
	if (horizontal == (layout_get_type(workspace) == L_HORIZ)) {
		pick = scroll_pick(workspace, workspace->tiling,
			workspace->current.focused_inactive_child, horizontal);
	} else {
		// Inside the column (or row) under the pointer
		struct sway_container *container = scroll_pointer_container(seat, workspace);
		if (!container || !container->pending.children) {
			return NULL;
		}
		pick = scroll_pick(workspace, container->pending.children,
			container->current.focused_inactive_child, horizontal);
	}
	if (pick && !pick->view) {
		struct sway_container *view = seat_get_focus_inactive_view(seat, &pick->node);
		pick = view ? view : pick->current.focused_inactive_child;
	}
	// The current state may still have a window that is closing
	return pick && !pick->node.destroying ? pick : NULL;
}

// The animated pan follows the gesture. This also keeps its velocity for the
// animation that starts when the gesture ends
static void scroll_track(struct sway_workspace *workspace) {
	struct sway_animation_clock *clock = output_animation_clock(workspace->output);
	animated_variable_track(&workspace->animation.pan_x, workspace->pan.x,
		clock, workspace);
	animated_variable_track(&workspace->animation.pan_y, workspace->pan.y,
		clock, workspace);
}

static void scroll_untrack(struct sway_workspace *workspace) {
	animation_manager_untrack(server.animation_manager, workspace);
}

void layout_scroll_cancel(struct sway_seat *seat) {
	struct sway_workspace *workspace = seat->scroll_workspace;
	if (!workspace) {
		return;
	}
	seat->scroll_workspace = NULL;
	workspace->pan.x = workspace->pan.start_x;
	workspace->pan.y = workspace->pan.start_y;
	scroll_untrack(workspace);
	// The layout did not change, so there is nothing to arrange or commit;
	// only the viewport goes back to where it was
	const struct sway_animation_options options = {
		.spec = animation_get_spec(ANIMATION_GESTURE),
		.clock = output_animation_clock(workspace->output),
	};
	animated_variable_set(&workspace->animation.pan_x, workspace->pan.x, &options);
	animated_variable_set(&workspace->animation.pan_y, workspace->pan.y, &options);
	animation_manager_damage(server.animation_manager, options.clock);
}

// The scrolling workspace, NULL if none
static struct sway_workspace *seat_scroll_workspace(struct sway_seat *seat) {
	struct sway_workspace *workspace = seat->scroll_workspace;
	// Panning a viewport that is not locked does not need focus, only a
	// workspace that is on screen
	if (workspace && workspace != seat->workspace &&
			(layout_locked(workspace) || !workspace_is_visible(workspace))) {
		// The seat left the workspace in the middle of the gesture
		layout_scroll_cancel(seat);
	}
	return seat->scroll_workspace;
}

bool layout_scroll_begin(struct sway_seat *seat, struct sway_workspace *workspace) {
	// A gesture that did not end is replaced by this one
	layout_scroll_cancel(seat);
	if (!workspace) {
		return false;
	}
	if (workspace->pan.edge_panning > 0) {
		// A pointer is already panning the viewport
		return false;
	}
	// Check if we can scroll. An infinite canvas always can
	if (layout_locked(workspace)) {
		double scale = layout_scale_enabled(workspace) ? layout_scale_get(workspace) : 1.0;
		const bool horizontal = layout_get_type(workspace) == L_HORIZ;
		double along = 0.0, across = 0.0;
		const int gap = workspace->gaps_inner;
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *con = workspace->tiling->items[i];
			along += scale * ((horizontal ? con->pending.width : con->pending.height) + 2.0 * gap);
			across = fmax(across, scale * toplevel_extent(con, horizontal, gap));
		}
		if (along <= (horizontal ? workspace->width : workspace->height) &&
				across <= (horizontal ? workspace->height : workspace->width)) {
			return false;
		}
	}
	seat->scroll_workspace = workspace;
	// Reset position if the gesture is cancelled, and also the reference to know
	// the gesture pan amount
	workspace->pan.start_x = workspace->pan.x;
	workspace->pan.start_y = workspace->pan.y;
	// Continue from what is on screen
	workspace->pan.x = workspace->animation.pan_x.value;
	workspace->pan.y = workspace->animation.pan_y.value;
	workspace->pan.dx = workspace->pan.dy = 0.0;
	workspace->pan.raw_x = workspace->pan.raw_y = 0.0;
	workspace->pan.axis = SCROLL_AXIS_NONE;
	scroll_track(workspace);
	return true;
}

// Minimum distance in layout units for a gesture to decide the scrolling axis
#define SCROLL_AXIS_THRESHOLD 16.0

void layout_scroll_update(struct sway_seat *seat, double dx, double dy, float sensitivity) {
	struct sway_workspace *workspace = seat_scroll_workspace(seat);
	if (!workspace) {
		return;
	}
	if (!layout_locked(workspace)) {
		// Free panning when unlocked
		workspace->pan.x += sensitivity * dx;
		workspace->pan.dx += sensitivity * dx;
		workspace->pan.y += sensitivity * dy;
		workspace->pan.dy += sensitivity * dy;
		scroll_track(workspace);
		return;
	}
	if (workspace->tiling->length == 0) {
		return;
	}
	if (workspace->pan.axis == SCROLL_AXIS_NONE) {
		workspace->pan.raw_x += dx;
		workspace->pan.raw_y += dy;
		dx = workspace->pan.raw_x;
		dy = workspace->pan.raw_y;
		if (sqrt(dx * dx + dy * dy) < SCROLL_AXIS_THRESHOLD) {
			return;
		}
		// Then it catches up with what it moved along that axis
		workspace->pan.axis = fabs(dx) > fabs(dy) ?
			SCROLL_AXIS_HORIZONTAL : SCROLL_AXIS_VERTICAL;
	}
	// The gesture only pans along its axis until it ends
	if (workspace->pan.axis == SCROLL_AXIS_HORIZONTAL) {
		workspace->pan.x += sensitivity * dx;
		workspace->pan.dx += sensitivity * dx;
	} else {
		workspace->pan.y += sensitivity * dy;
		workspace->pan.dy += sensitivity * dy;
	}
	scroll_track(workspace);
}

// Project where friction would stop the movement given the panning velocity
static void scroll_project(struct sway_workspace *workspace) {
	const double friction = config->gesture_scroll_friction;
	if (friction <= 0.0) {
		return;
	}
	const double dx = animated_variable_get_velocity(&workspace->animation.pan_x) / friction;
	const double dy = animated_variable_get_velocity(&workspace->animation.pan_y) / friction;
	if (fabs(dx) >= 1.0) {
		workspace->pan.x += dx;
		workspace->pan.dx += dx;
	}
	if (fabs(dy) >= 1.0) {
		workspace->pan.y += dy;
		workspace->pan.dy += dy;
	}
}

// Transfer what the gesture panned to the tiling containers before committing
// the transaction
static void scroll_translate(struct sway_container *container, double dx, double dy) {
	container->pending.x += dx;
	container->pending.y += dy;
	node_set_dirty(&container->node);
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			scroll_translate(container->pending.children->items[i], dx, dy);
		}
	}
}

static void scroll_update_containers(struct sway_workspace *workspace,
		struct sway_container *column) {
	const bool horizontal = layout_get_type(workspace) == L_HORIZ;
	const double pan_x = workspace->pan.x - workspace->pan.start_x;
	const double pan_y = workspace->pan.y - workspace->pan.start_y;
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		if (layout_container_pans(con)) {
			scroll_translate(con, horizontal ? pan_x : 0.0, horizontal ? 0.0 : pan_y);
		}
	}
	if (column && !column->view && layout_container_pans(column)) {
		for (int i = 0; i < column->pending.children->length; ++i) {
			scroll_translate(column->pending.children->items[i],
				horizontal ? 0.0 : pan_x, horizontal ? pan_y : 0.0);
		}
	}
	node_set_dirty(&workspace->node);
}

// Gesture ended. Refocus and arrange
static void scroll_end(struct sway_seat *seat, struct sway_workspace *workspace) {
	scroll_project(workspace);
	scroll_untrack(workspace);

	if (layout_locked(workspace)) {
		struct sway_container *focus = scroll_selection(seat, workspace);
		struct sway_container *column = focus ? focus :
			seat_get_focus_inactive_tiling(seat, workspace);
		if (column) {
			column = container_toplevel_ancestor(column);
		}
		scroll_update_containers(workspace, column);
		// The viewport goes back where it was after adding the pan to the
		// tiling containers' positions
		workspace->pan.x = workspace->pan.start_x;
		workspace->pan.y = workspace->pan.start_y;

		transaction_set_animation(ANIMATION_GESTURE);
		if (focus) {
			seat_set_focus_container(seat, focus);
		}
	} else if (workspace->pan.dx != 0.0 || workspace->pan.dy != 0.0) {
		// In infinite mode, the viewport stays where the gesture left it,
		// and the focus it had
		workspace->pan.hold_focus = true;
	}
	arrange_workspace(workspace);
	transaction_set_animation(ANIMATION_GESTURE);
	transaction_commit_dirty();
}

bool layout_scroll_end(struct sway_seat *seat) {
	struct sway_workspace *workspace = seat_scroll_workspace(seat);
	if (!workspace) {
		return false;
	}
	seat->scroll_workspace = NULL;
	scroll_end(seat, workspace);
	return true;
}

bool layout_scroll_holds_focus(struct sway_workspace *workspace) {
	return workspace && workspace->pan.hold_focus;
}

void layout_scroll_release_focus(struct sway_workspace *workspace) {
	if (workspace) {
		workspace->pan.hold_focus = false;
	}
}

bool layout_pin_enabled(struct sway_workspace *workspace) {
	if (!workspace->layout.pin.container) {
		return false;
	}
	// Check the pinned container still exists in the workspace
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		if (workspace->layout.pin.container == con) {
			return true;
		}
	}
	workspace->layout.pin.container = NULL;
	return false;
}

void layout_pin_set(struct sway_workspace *workspace, struct sway_container *container,
		enum sway_layout_pin pos) {
	// We pin top level containers
	container = container_toplevel_ancestor(container);

	// Toggling logic
	if (workspace->layout.pin.container == container) {
		if (workspace->layout.pin.pos == pos) {
			// Toggling to unpin
			workspace->layout.pin.container = NULL;
		} else {
			// Moving to new position
			workspace->layout.pin.pos = pos;
		}
	} else {
		workspace->layout.pin.container = container;
		workspace->layout.pin.pos = pos;
	}
	arrange_workspace(workspace);
}

struct sway_container *layout_pin_get_container(struct sway_workspace *workspace) {
	return workspace->layout.pin.container;
}

enum sway_layout_pin layout_pin_get_position(struct sway_workspace *workspace) {
	return workspace->layout.pin.pos;
}

// Selection

static bool selection_whole(struct sway_container *container);

static void selection_set_window(struct sway_container *container, void *selected) {
	if (container->view) {
		layout_selection_set(container, *(bool *)selected);
	}
}

// Toggle a selection: depending on the mode, a container or the whole column
void layout_selection_toggle(struct sway_container *container) {
	if (mode_chooses_column(container)) {
		container = container_toplevel_ancestor(container);
	} else if (container_in_layout_or_split(container)) {
		// If it is selected because of a parent, end the selection
		for (struct sway_container *con = container; con; con = con->pending.parent) {
			if (con->selected) {
				container = con;
			}
		}
	}
	if (container->pending.parent && !container->view && tiler_is_auto(container)) {
		// Its layout can change this split, so select the windows
		bool selected = !selection_whole(container);
		container_for_each_child(container, selection_set_window, &selected);
		return;
	}
	container->selected = !container->selected;
	node_set_dirty(&container->node);
}

// Select every container in the workspace
void layout_selection_workspace(struct sway_workspace *workspace) {
	for (int i = 0; i < workspace->floating->length; ++i) {
		struct sway_container *con = workspace->floating->items[i];
		con->selected = true;
	}
	for (int i = 0; i < workspace->tiling->length; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		con->selected = true;
	}
	node_set_dirty(&workspace->node);
}

static void selection_clear(struct sway_container *container, void *data) {
	if (container->selected) {
		container->selected = false;
		node_set_dirty(&container->node);
		*(bool *)data = true;
	}
}

// Resets the selection
void layout_selection_reset() {
	for (int o = 0; o < root->outputs->length; ++o) {
		struct sway_output *output = root->outputs->items[o];
		for (int w = 0; w < output->workspaces->length; ++w) {
			bool selected = false;
			struct sway_workspace *workspace = output->workspaces->items[w];
			workspace_for_each_container(workspace, selection_clear, &selected);
			if (selected) {
				node_set_dirty(&workspace->node);
			}
		}
	}
}

static bool selection_whole(struct sway_container *container) {
	if (container->selected) {
		return true;
	}
	list_t *children = container->pending.children;
	if (!children || children->length == 0) {
		return false;
	}
	for (int i = 0; i < children->length; ++i) {
		if (!selection_whole(children->items[i])) {
			return false;
		}
	}
	return true;
}

// Adds container to the selection list if it has to be moved.
// A container with every child selected is selected as a whole.
// The children of a selected container move with it.
static void selection_add(struct sway_container *container, void *data) {
	list_t *selection = data;
	if (selection_whole(container)) {
		layout_selection_set(container, true);
	}
	struct sway_container *parent = container->pending.parent;
	if (container->selected && !(parent && parent->selected)) {
		list_add(selection, container);
	}
}

static void selection_release(struct sway_container *container, void *data) {
	struct sway_workspace *workspace = data;
	layout_selection_set(container, false);
	if (container->pending.fullscreen_mode != FULLSCREEN_NONE &&
			container->pending.workspace != workspace) {
		container_fullscreen_disable(container);
	}
}

static void selection_moved(struct sway_container *container, void *data) {
	if (container->view) {
		ipc_event_window(container, "move");
	}
}

static void selection_move_floating(struct sway_container *container,
		struct sway_workspace *workspace) {
	if (container_is_scratchpad_hidden(container)) {
		root_scratchpad_show(container);
	}
	struct sway_workspace *old_workspace = container->pending.workspace;
	if (!old_workspace || old_workspace == workspace) {
		return;
	}
	struct wlr_fbox old_vp, vp;
	layout_viewport_box(container, &old_vp);
	workspace_add_floating(workspace, container);
	layout_viewport_box(container, &vp);
	floating_fix_coordinates(container, &old_vp, &vp);
	if (container->scratchpad && workspace->output) {
		output_get_box(workspace->output, &container->transform);
	}
}

// Move the selection to workspace, with a location given by the current mode modifier
bool layout_selection_move(struct sway_workspace *new_workspace) {
	list_t *selection = create_list();
	root_for_each_container(selection_add, selection);
	if (selection->length == 0) {
		list_free(selection);
		return false;
	}
	for (int i = 0; i < selection->length; ++i) {
		struct sway_container *con = selection->items[i];
		selection_release(con, new_workspace);
		container_for_each_child(con, selection_release, new_workspace);
	}

	// Switch to the new workspace before moving anything
	struct sway_seat *seat = input_manager_current_seat();
	if (seat_get_focused_workspace(seat) != new_workspace) {
		switch_workspace(new_workspace);
	}

	enum sway_container_layout layout =
		layout_get_type(new_workspace) == L_HORIZ ? L_VERT : L_HORIZ;
	int index = layout_insert_compute_index(new_workspace->tiling,
		workspace_get_active(new_workspace),
		layout_modifiers_get_insert(new_workspace));
	struct sway_container *focus = NULL;
	struct sway_container *old_parent = NULL, *new_parent = NULL;
	list_t *old_workspaces = create_list();
	struct sway_layout_move *moves = calloc(selection->length, sizeof(*moves));
	for (int i = 0; i < selection->length; ++i) {
		moves[i] = layout_move_begin(selection->items[i]);
	}

	tiler_hold();
	for (int i = 0; i < selection->length; ++i) {
		struct sway_container *con = selection->items[i];
		struct sway_workspace *workspace = con->pending.workspace;
		if (container_is_floating(con)) {
			selection_move_floating(con, new_workspace);
		} else if (!con->pending.parent) {
			// Detaching a container of the workspace located before the
			// insertion point moves the insertion point.
			int old_index = list_find(new_workspace->tiling, con);
			if (old_index >= 0 && old_index < index) {
				--index;
			}
			container_detach(con);
			transpose_for_workspace(con, workspace, new_workspace);
			workspace_insert_tiling_direct(new_workspace, con, index++);
		} else if (con->pending.parent != old_parent) {
			old_parent = move_detach(con, new_workspace);
			new_parent = layout_wrap_into_container(con, layout);
			workspace_insert_tiling_direct(new_workspace, new_parent, index++);
			layout_toplevel_set_default_kind(new_parent);
		} else {
			move_detach(con, new_workspace);
			container_add_child(new_parent, con);
			tiler_set_master(con, false);
		}
		if (!focus && !container_is_floating(con)) {
			focus = container_get_active_container(con);
		}
		selection_moved(con, NULL);
		container_for_each_child(con, selection_moved, NULL);

		if (workspace && workspace != new_workspace) {
			// The old workspace may be empty
			workspace_consider_destroy(workspace);
			if (!workspace->node.destroying) {
				layout_maximize_if_single(workspace);
				arrange_workspace(workspace);
				workspace_detect_urgent(workspace);
			}
			list_add(old_workspaces, workspace);
		}
	}
	for (int i = 0; i < selection->length; ++i) {
		layout_move_end(&moves[i]);
	}
	free(moves);
	tiler_release();
	for (int i = 0; i < old_workspaces->length; ++i) {
		struct sway_workspace *workspace = old_workspaces->items[i];
		if (!workspace->node.destroying) {
			arrange_workspace(workspace);
		}
	}
	list_free(old_workspaces);
	if (!focus) {
		focus = selection->items[0];
	}
	list_free(selection);

	layout_maximize_if_single(new_workspace);
	arrange_workspace(new_workspace);
	workspace_detect_urgent(new_workspace);

	// Set focus
	if (layout_modifiers_get_focus(new_workspace)) {
		struct sway_view *view = container_get_active_view(focus);
		seat_set_focus_container(seat, view ? view->container : focus);
		seat_consider_warp_to_focus(seat);
	} else {
		// Needed if the workspace was empty
		switch_workspace(new_workspace);
	}
	return true;
}

bool layout_selection_enabled(struct sway_container *container) {
	for (; container; container = container->pending.parent) {
		if (container->selected) {
			return true;
		}
	}
	return false;
}

void layout_selection_set(struct sway_container *container, bool selected) {
	if (container->selected == selected) {
		return;
	}
	container->selected = selected;
	node_set_dirty(&container->node);
}

static void selection_trailmark(struct sway_container *container, void *data) {
	if (container->view && layout_selection_enabled(container)) {
		layout_trailmark_toggle(container->view);
	}
}

void layout_selection_to_trail() {
	layout_trail_new();
	for (int o = 0; o < root->outputs->length; ++o) {
		struct sway_output *output = root->outputs->items[o];
		for (int w = 0; w < output->workspaces->length; ++w) {
			struct sway_workspace *workspace = output->workspaces->items[w];
			bool selected = false;
			workspace_for_each_container(workspace, selection_trailmark, NULL);
			workspace_for_each_container(workspace, selection_clear, &selected);
		}
	}
	if (layout_trails_active_length() == 0) {
		layout_trail_delete();
	}
}

static struct sway_trail *trail_create() {
	struct sway_trail *trail = calloc(1, sizeof(struct sway_trail));
	trail->marks = create_list();
	trail->active = 0;
	return trail;
}

static void trail_destroy(struct sway_trail *trail) {
	list_free(trail->marks);
	free(trail);
}

static void trail_clear(struct sway_trail *trail) {
	list_free(trail->marks);
	trail->marks = create_list();
	trail->active = 0;
}

static void trail_to_selection(struct sway_trail *trail) {
	for (int i = 0; i < trail->marks->length; ++i) {
		struct sway_view *view = trail->marks->items[i];
		layout_selection_set(view->container, true);
	}
}

void layout_trail_new() {
	if (trails == NULL) {
		trails = (struct sway_trails *) calloc(1, sizeof(struct sway_trails));
		trails->trails = create_list();
	}
	trails->active = trails->trails->length;
	struct sway_trail *trail = trail_create();
	list_add(trails->trails, trail);
	ipc_event_trails();
}

void layout_trail_next() {
	if (trails == NULL || trails->trails->length <= 1) {
		return;
	}
	trails->active = trails->active == trails->trails->length - 1 ? 0 : trails->active + 1;
	ipc_event_trails();
}

void layout_trail_prev() {
	if (trails == NULL || trails->trails->length <= 1) {
		return;
	}
	trails->active = trails->active == 0 ? trails->trails->length - 1 : trails->active - 1;
	ipc_event_trails();
}

void layout_trail_number(int n) {
	if (trails == NULL || n < 0 || n >= trails->trails->length) {
		return;
	}
	trails->active = n;
	ipc_event_trails();
}

void layout_trail_delete() {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	trail_destroy(trails->trails->items[trails->active]);
	list_del(trails->trails, trails->active);
	if (trails->trails->length == 0) {
		trails->active = 0;
	} else if (trails->active > 0) {
		trails->active--;
	}
	ipc_event_trails();
}

void layout_trail_clear() {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	trail_clear(trails->trails->items[trails->active]);
	ipc_event_trails();
}

void layout_trail_to_selection() {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	trail_to_selection(trails->trails->items[trails->active]);
}

void layout_trailmark_toggle(struct sway_view *view) {
	if (trails == NULL || trails->trails->length == 0) {
		layout_trail_new();
	}
	struct sway_trail *trail = trails->trails->items[trails->active];
	int idx = list_find(trail->marks, view);
	if (idx < 0) {
		list_add(trail->marks, view);
		trail->active = trail->marks->length - 1;
	} else {
		list_del(trail->marks, idx);
		if (trail->marks->length == 0) {
			trail->active = 0;
		} else if (trail->active > 0) {
			trail->active--;
		}
	}
	node_set_dirty(&view->container->node);
	ipc_event_trails();
	ipc_event_window(view->container, "trailmark");
}

static void trails_focus_view() {
	struct sway_trail *trail = trails->trails->items[trails->active];
	if (trail->marks->length == 0) {
		return;
	}
	struct sway_view *view = trail->marks->items[trail->active];
	struct sway_seat *seat = input_manager_current_seat();
	seat_set_focus_container(seat, view->container);
	seat_consider_warp_to_focus(seat);
}

void layout_trailmark_next() {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	struct sway_trail *trail = trails->trails->items[trails->active];
	if (trail->marks->length == 0) {
		return;
	}
	trail->active = trail->active == trail->marks->length - 1 ? 0 : trail->active + 1;
	trails_focus_view();
}

void layout_trailmark_prev() {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	struct sway_trail *trail = trails->trails->items[trails->active];
	if (trail->marks->length == 0) {
		return;
	}
	trail->active = trail->active == 0 ? trail->marks->length - 1 : trail->active - 1;
	trails_focus_view();
}

void layout_trail_remove_view(struct sway_view *view) {
	if (trails == NULL || trails->trails->length == 0) {
		return;
	}
	bool update = false;
	for (int i = 0; i < trails->trails->length; ++i) {
		struct sway_trail *trail = trails->trails->items[i];
		for (int j = 0; j < trail->marks->length; ++j) {
			struct sway_view *v = trail->marks->items[j];
			if (v == view) {
				list_del(trail->marks, j);
				if (trail->active == j) {
					if (trail->marks->length == 0) {
						trail->active = 0;
					} else if (trail->active > 0) {
						trail->active--;
					}
				}
				update = true;
				break;
			}
		}
	}
	if (update) {
		ipc_event_trails();
	}
}

// For IPC events
int layout_trails_length() {
	if (trails == NULL) {
		return 0;
	}
	return trails->trails->length;
}

int layout_trails_active() {
	if (trails == NULL) {
		return 0;
	}
	return trails->active;
}

int layout_trails_active_length() {
	if (trails == NULL || trails->trails->length == 0) {
		return 0;
	}
	struct sway_trail *trail = trails->trails->items[trails->active];
	return trail->marks->length;
}

bool layout_trails_trailmarked(struct sway_view *view) {
	if (trails == NULL || trails->trails->length == 0 || view == NULL) {
		return false;
	}
	struct sway_trail *trail = trails->trails->items[trails->active];
	for (int i = 0; i < trail->marks->length; ++i) {
		struct sway_view *v = trail->marks->items[i];
		if (v == view) {
			return true;
		}
	}
	return false;
}

static void toggle_size_init(struct sway_workspace *workspace) {
	workspace->layout.toggle_size.mode = TOGGLE_SIZE_NONE;
	workspace->layout.toggle_size.container = NULL;
	workspace->layout.toggle_size.width = 0.0;
	workspace->layout.toggle_size.height = 0.0;
}

enum sway_toggle_size layout_toggle_size_mode(struct sway_workspace *workspace) {
	return workspace->layout.toggle_size.mode;
}

static struct sway_container *layout_toggle_size_get_container(struct sway_workspace *workspace) {
	return workspace->layout.toggle_size.container;
}

double layout_toggle_size_width_fraction(struct sway_workspace *workspace) {
	return workspace->layout.toggle_size.width;
}

double layout_toggle_size_height_fraction(struct sway_workspace *workspace) {
	return workspace->layout.toggle_size.height;
}

static void push_sizes(struct sway_container *container) {
	if (container_is_floating(container)) {
		container->toggle_size.x = container->pending.x;
		container->toggle_size.y = container->pending.y;
		container->toggle_size.width = container->pending.width;
		container->toggle_size.height = container->pending.height;
	}
	container->toggle_size.saved_width_fraction = container->width_fraction;
	container->toggle_size.saved_height_fraction = container->height_fraction;
}

static void pop_sizes(struct sway_container *container) {
	if (container_is_floating(container)) {
		container->pending.x = container->toggle_size.x;
		container->pending.y = container->toggle_size.y;
		container->pending.width = container->toggle_size.width;
		container->pending.height = container->toggle_size.height;
	}
	if (layout_container_is_split(container->pending.parent)) {
		return;
	}
	container->width_fraction = container->toggle_size.saved_width_fraction;
	container->height_fraction = container->toggle_size.saved_height_fraction;
	fit_arrange_fractions(container, AXIS_HORIZONTAL);
	fit_arrange_fractions(container, AXIS_VERTICAL);
}

static void toggle_size_disable(struct sway_container *container) {
	if (container->toggle_size.state == TOGGLE_STATE_TOGGLED ||
			container->toggle_size.state == TOGGLE_STATE_TOGGLED_FORCED) {
		pop_sizes(container);
	}
	container->toggle_size.state = TOGGLE_STATE_NONE;
}

static void set_sizes(struct sway_container *container, double width_fraction,
		double height_fraction) {
	if (container_is_floating(container)) {
		struct sway_workspace *workspace = container->pending.workspace;
		if (workspace) {
			container->pending.width = workspace->width * width_fraction;
			container->pending.height = workspace->height * height_fraction;
			container->pending.x = workspace->x + 0.5 * (workspace->width - container->pending.width);
			container->pending.y = workspace->y + 0.5 * (workspace->height - container->pending.height);
		}
	}
	if (layout_container_is_split(container->pending.parent)) {
		container->toggle_size.toggled_width_fraction = width_fraction;
		container->toggle_size.toggled_height_fraction = height_fraction;
		return;
	}
	container->width_fraction = width_fraction;
	container->height_fraction = height_fraction;
}

static void apply_container_sizes(struct sway_container *container,
		double new_width, double new_height, enum sway_operation op) {
	if (container == NULL) {
		return;
	}

	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace) {
		return;
	}
	const enum sway_toggle_size mode = layout_toggle_size_mode(workspace);
	bool single = !layout_container_is_split(container->pending.parent) &&
		container_toplevel_ancestor(container)->toggle_size.single;

	enum sway_toggle_size_state state = container->toggle_size.state;

	if (op == OPERATION_RESIZE && mode == TOGGLE_SIZE_NONE && !single) {
		set_sizes(container, new_width, new_height);
		if (state == TOGGLE_STATE_TOGGLED || state == TOGGLE_STATE_TOGGLED_FORCED) {
			// Toggled with "toggle_size this", the resize overrides the size
			// saved when toggling, and disables toggle_size this mode
			container->toggle_size.state = TOGGLE_STATE_NONE;
		}
		return;
	}

	enum sway_toggle_size_state ns;
	switch (mode) {
	case TOGGLE_SIZE_NONE:
		switch (state) {
		case TOGGLE_STATE_NONE:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns =  single ? TOGGLE_STATE_TOGGLED : TOGGLE_STATE_NONE;
				if (ns == TOGGLE_STATE_TOGGLED) {
					push_sizes(container);
					set_sizes(container, 1.0, 1.0);
				}
				break;
			case OPERATION_RESIZE:
				ns =  TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = single ? TOGGLE_STATE_TOGGLED : TOGGLE_STATE_NONE;
				if (ns == TOGGLE_STATE_NONE) {
					pop_sizes(container);
				}
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns =  TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_NONE_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_NONE_FORCED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns =  TOGGLE_STATE_TOGGLED_FORCED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		default:
			return;
		}
		break;
	case TOGGLE_SIZE_ACTIVE:
		switch (state) {
		case TOGGLE_STATE_NONE:
			switch (op) {
			case OPERATION_FOCUS:
				ns = TOGGLE_STATE_TOGGLED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_NONE;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED:
			switch (op) {
			case OPERATION_FOCUS:
				ns = TOGGLE_STATE_TOGGLED;
				break;
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_NONE_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_NONE_FORCED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				break;
			case OPERATION_RESIZE:
				set_sizes(container, new_width, new_height);
				ns = TOGGLE_STATE_NONE_FORCED;
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		default:
			return;
		}
		break;
	case TOGGLE_SIZE_ALL:
		switch (state) {
		case TOGGLE_STATE_NONE:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_TOGGLED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_TOGGLED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_NONE_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_NONE_FORCED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_TOGGLED;
				push_sizes(container);
				set_sizes(container, new_width, new_height);
				break;
			default:
				return;
			}
			break;
		case TOGGLE_STATE_TOGGLED_FORCED:
			switch (op) {
			case OPERATION_FOCUS:
			case OPERATION_UNFOCUS:
				ns = TOGGLE_STATE_TOGGLED_FORCED;
				break;
			case OPERATION_RESIZE:
				ns = TOGGLE_STATE_NONE_FORCED;
				set_sizes(container, new_width, new_height);
				break;
			case OPERATION_TOGGLE:
				ns = TOGGLE_STATE_NONE;
				pop_sizes(container);
				break;
			default:
				return;
			}
			break;
		default:
			return;
		}
		break;
	default:
		return;
	}
	container->toggle_size.state = ns;
}

// The top level of `container`, and its child that holds the container
static void apply_column_and_child_sizes(struct sway_container *container,
		double width_fraction, double height_fraction, enum sway_operation op) {
	apply_container_sizes(container_toplevel_ancestor(container),
		width_fraction, height_fraction, op);
	struct sway_container *child = layout_container_get_toplevel_child(container);
	if (child) {
		apply_container_sizes(child, width_fraction, height_fraction, op);
	}
}

static void apply_container_and_parent_sizes(struct sway_container *container,
		double width_fraction, double height_fraction, enum sway_operation op) {
	if (container == NULL || !container->pending.workspace) {
		return;
	}
	if (op == OPERATION_TOGGLE || layout_toggle_size_mode(
			container->pending.workspace) != TOGGLE_SIZE_NONE) {
		toggle_targets_apply(container, width_fraction, height_fraction, op);
	} else {
		apply_column_and_child_sizes(container, width_fraction, height_fraction, op);
	}
}

static void toggle_size_clear_resized(struct sway_container *container,
		void *data) {
	if (container->toggle_size.state == TOGGLE_STATE_NONE_FORCED) {
		container->toggle_size.state = TOGGLE_STATE_NONE;
	}
}

// A container resized while a toggle_size mode is on keeps its size as long
// as the mode lasts. Call when turning a mode on or off: the sizes stay, but
// the containers are affected by the next mode like any other.
static void toggle_size_clear_resized_workspace(struct sway_workspace *workspace) {
	workspace_for_each_container(workspace, toggle_size_clear_resized, NULL);
}

// Turning a mode on applies its fractions to containers toggled manually
// (toggle_size this) too. They keep the sizes they saved then.
static void toggle_size_mode_override(struct sway_container *container,
		double width_fraction, double height_fraction) {
	if (container && container->toggle_size.state == TOGGLE_STATE_TOGGLED_FORCED) {
		set_sizes(container, width_fraction, height_fraction);
		container->toggle_size.state = TOGGLE_STATE_TOGGLED;
	}
}

// The `toggle_size all` toggles the size of every window
static void toggle_mode_apply(struct sway_container *container, void *data) {
	struct sway_workspace *workspace = container->pending.workspace;
	const double width = layout_toggle_size_width_fraction(workspace);
	const double height = layout_toggle_size_height_fraction(workspace);
	if (layout_toggle_size_mode(workspace) == TOGGLE_SIZE_NONE) {
		apply_container_sizes(container, width, height, OPERATION_FOCUS);
	} else if (container->view) {
		toggle_targets_override(container, width, height);
		toggle_targets_apply(container, width, height, OPERATION_FOCUS);
	}
}

void layout_toggle_size(struct sway_workspace *workspace,
		struct sway_container *container, enum sway_toggle_size mode,
		double width_fraction, double height_fraction) {
	enum sway_toggle_size old_mode = workspace->layout.toggle_size.mode;
	if (old_mode == mode && mode == TOGGLE_SIZE_NONE) {
		return;
	}
	workspace->layout.toggle_size.mode = mode;
	workspace->layout.toggle_size.container = container;
	workspace->layout.toggle_size.width = width_fraction;
	workspace->layout.toggle_size.height = height_fraction;

	if (mode != TOGGLE_SIZE_NONE) {
		toggle_size_clear_resized_workspace(workspace);
	}
	if (mode == TOGGLE_SIZE_ACTIVE) {
		if (container && container->pending.workspace) {
			toggle_targets_override(container, width_fraction, height_fraction);
		}
		apply_container_and_parent_sizes(container, width_fraction, height_fraction, OPERATION_FOCUS);
	} else {
		for (int i = 0; i < workspace->tiling->length; ++i) {
			toggle_mode_apply(workspace->tiling->items[i], NULL);
			container_for_each_child(workspace->tiling->items[i], toggle_mode_apply, NULL);
		}
	}
	if (mode == TOGGLE_SIZE_NONE) {
		toggle_size_clear_resized_workspace(workspace);
	}
	arrange_workspace(workspace);
	node_set_dirty(&workspace->node);
}

void layout_tiling_resize_callback(struct sway_container *container) {
	tiler_resized(container);
	apply_container_sizes(container, container->width_fraction,
		container->height_fraction, OPERATION_RESIZE);

	struct sway_container *parent = container->pending.parent;
	if (!parent) {
		// If it is a top level container, propagate
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *child = container->pending.children->items[i];
			apply_container_sizes(child, child->width_fraction,
				child->height_fraction, OPERATION_RESIZE);
		}
	} else if (!parent->toggle_size.single) {
		apply_container_sizes(parent, parent->width_fraction,
			parent->height_fraction, OPERATION_RESIZE);
	}

	// TODO: add a Lua callback
}

void layout_maximize_if_single(struct sway_workspace *workspace) {
	if (workspace && config->maximize_if_single) {
		bool arrange = false;
		const bool single = workspace->tiling->length == 1;
		for (int i = 0; i < workspace->tiling->length; ++i) {
			struct sway_container *con = workspace->tiling->items[i];
			if (con->toggle_size.single || single) {
				arrange = true;
				con->toggle_size.single = single;
				for (int j = 0; j < con->pending.children->length; ++j) {
					struct sway_container *child = con->pending.children->items[j];
					apply_container_sizes(child, 1.0, 1.0, OPERATION_FOCUS);
					node_set_dirty(&child->node);
				}
				apply_container_sizes(con, 1.0, 1.0, OPERATION_FOCUS);
				node_set_dirty(&con->node);
			}
		}
		if (arrange) {
			arrange_workspace(workspace);
			node_set_dirty(&workspace->node);
		}
	}
}

void layout_toggle_size_change_focus(struct sway_node *last_focus,
		struct sway_container *new_container, struct sway_workspace *new_workspace) {
	if (new_workspace == NULL) {
		return;
	}

	struct sway_workspace *last_workspace = NULL;
	struct sway_container *last_container = NULL;
	if (last_focus) {
		if (last_focus->type == N_WORKSPACE) {
			last_workspace = last_focus->sway_workspace;
		} else {
			last_container = last_focus->sway_container;
			last_workspace = last_focus->sway_container->current.workspace;
		}
	}

	if (new_workspace == last_workspace) {
		layout_maximize_if_single(new_workspace);
		// It may be moving to another workspace, with its own mode
		struct sway_workspace *workspace = last_container ? last_container->pending.workspace : NULL;
		if (workspace) {
			apply_container_and_parent_sizes(last_container,
				layout_toggle_size_width_fraction(workspace),
				layout_toggle_size_height_fraction(workspace), OPERATION_UNFOCUS);
		}
		if (new_container) {
			apply_container_and_parent_sizes(new_container,
				layout_toggle_size_width_fraction(new_workspace),
				layout_toggle_size_height_fraction(new_workspace), OPERATION_FOCUS);
			fit_arrange_fractions_with_parent(new_container);
			node_set_dirty(&new_container->node);
		}
		new_workspace->layout.toggle_size.container = new_container;
	} else {
		if (new_container) {
			struct sway_container *old_active = layout_toggle_size_get_container(new_workspace);
			if (old_active && old_active != new_container &&
					old_active->pending.workspace == new_workspace) {
				apply_container_and_parent_sizes(old_active,
					layout_toggle_size_width_fraction(new_workspace),
					layout_toggle_size_height_fraction(new_workspace), OPERATION_UNFOCUS);
				node_set_dirty(&old_active->node);
			}
			layout_maximize_if_single(new_workspace);
			apply_container_and_parent_sizes(new_container,
				layout_toggle_size_width_fraction(new_workspace),
				layout_toggle_size_height_fraction(new_workspace), OPERATION_FOCUS);
			fit_arrange_fractions_with_parent(new_container);
			new_workspace->layout.toggle_size.container = new_container;
			arrange_workspace(new_workspace);
			node_set_dirty(&new_container->node);
			node_set_dirty(&new_workspace->node);
		} else {
			return;
		}
	}
	arrange_workspace(new_workspace);
	node_set_dirty(&new_workspace->node);
}

void layout_toggle_size_container(struct sway_container *container,
		double width_fraction, double height_fraction) {
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace) {
		return;
	}
	apply_container_and_parent_sizes(container, width_fraction, height_fraction, OPERATION_TOGGLE);
	arrange_workspace(workspace);
	node_set_dirty(&container->node);
	node_set_dirty(&workspace->node);
}

static void get_visible_from_active(enum sway_container_layout layout,
		list_t *children, int active_idx, int *from, int *to) {
	struct sway_container *active = children->items[active_idx];
	struct sway_workspace *workspace = active->pending.workspace;
	struct wlr_fbox vp;
	layout_workspace_box(workspace, &vp);
	if (layout == L_HORIZ) {
		double offset = active->pending.x;
		for (int i = active_idx; i < children->length; ++i) {
			struct sway_container *con = children->items[i];
			double x0 = offset;
			double x1 = offset + con->pending.width;
			if ((x0 >= vp.x && x0 < vp.x + vp.width) ||
				(x1 >= vp.x && x1 < vp.x + vp.width) ||
				(x0 < vp.x && x1 >= vp.x + vp.width)) {
				if (from && i < *from) {
					*from = i;
				}
				if (to && i > *to) {
					*to = i;
				}
			}
			offset = x1 + 2.0 * workspace->gaps_inner;
		}
	} else {
		double offset = active->pending.y;
		for (int i = active_idx; i < children->length; ++i) {
			struct sway_container *con = children->items[i];
			double y0 = offset;
			double y1 = offset + con->pending.height;
			if ((y0 >= vp.y && y0 < vp.y + vp.height) ||
				(y1 >= vp.y && y1 < vp.y + vp.height) ||
				(y0 < vp.y && y1 >= vp.y + vp.height)) {
				if (from && i < *from) {
					*from = i;
				}
				if (to && i > *to) {
					*to = i;
				}
			}
			offset = y1 + 2.0 * workspace->gaps_inner;
		}
	}
}

static void get_visible_to_active(enum sway_container_layout layout,
		list_t *children, int active_idx, int *from, int *to) {
	struct sway_container *active = children->items[active_idx];
	struct sway_workspace *workspace = active->pending.workspace;
	struct wlr_fbox vp;
	layout_workspace_box(workspace, &vp);
	if (layout == L_HORIZ) {
		double offset = active->pending.x - 2.0 * workspace->gaps_inner;
		for (int i = active_idx - 1; i >= 0; i--) {
			struct sway_container *con = children->items[i];
			double x1 = offset;
			double x0 = offset - con->pending.width;
			if ((x0 >= vp.x && x0 < vp.x + vp.width) ||
				(x1 >= vp.x && x1 < vp.x + vp.width) ||
				(x0 < vp.x && x1 >= vp.x + vp.width)) {
				if (from && i < *from) {
					*from = i;
				}
				if (to && i > *to) {
					*to = i;
				}
			}
			offset = x0 - 2.0 * workspace->gaps_inner;
		}
	} else {
		double offset = active->pending.y - 2.0 * workspace->gaps_inner;
		for (int i = active_idx - 1; i >= 0; i--) {
			struct sway_container *con = children->items[i];
			double y1 = offset;
			double y0 = offset - con->pending.height;
			if ((y0 >= vp.y && y0 < vp.y + vp.height) ||
				(y1 >= vp.y && y1 < vp.y + vp.height) ||
				(y0 < vp.y && y1 >= vp.y + vp.height)) {
				if (from && i < *from) {
					*from = i;
				}
				if (to && i > *to) {
					*to = i;
				}
			}
			offset = y0 - 2.0 * workspace->gaps_inner;
		}
	}
}

static void get_visible(enum sway_container_layout layout, list_t *children, int active_idx, int *from, int *to) {
	*from = children->length;
	*to = -1;
	get_visible_from_active(layout, children, active_idx, from, to);
	get_visible_to_active(layout, children, active_idx, from, to);
}

// Set from position. It needs to be set by setting active so from
// is at the edge of the part of the layout shown on screen.
void set_from_position(struct sway_workspace *workspace, enum sway_container_layout layout,
		list_t *children, int from, int active_idx, int gap) {
	struct wlr_fbox vp;
	layout_workspace_box(workspace, &vp);
	if (layout == L_HORIZ) {
		double offset = vp.x + gap;
		if (from <= active_idx) {
			for (int i = from; i <= active_idx; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.x = offset;
				offset += con->pending.width + 2.0 * gap;
			}
		} else {
			for (int i = from - 1; i >= active_idx; i--) {
				struct sway_container *con = children->items[i];
				offset -= con->pending.width + 2.0 * gap;
				con->pending.x = offset;
			}
		}
	} else {
		double offset = vp.y + gap;
		if (from <= active_idx) {
			for (int i = from; i <= active_idx; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.y = offset;
				offset += con->pending.height + 2.0 * gap;
			}
		} else {
			for (int i = from - 1; i >= active_idx; i--) {
				struct sway_container *con = children->items[i];
				offset -= con->pending.height + 2.0 * gap;
				con->pending.y = offset;
			}
		}
	}
}

static void fit_size_workspace(struct sway_workspace *workspace, enum sway_layout_fit_group fit, bool equal) {
	if (workspace->tiling->length == 0) {
		return;
	}
	int from, to;
	int active_idx = max(list_find(workspace->tiling, workspace->current.focused_inactive_child), 0);
	enum sway_container_layout layout = layout_get_type(workspace);

	switch (fit) {
	case FIT_ACTIVE:
		from = to = active_idx;
		break;
	case FIT_VISIBLE:
		get_visible(layout, workspace->tiling, active_idx, &from, &to);
		break;
	case FIT_ALL:
		from = 0;
		to = workspace->tiling->length - 1;
		break;
	case FIT_TOEND:
		from = active_idx;
		to = workspace->tiling->length - 1;
		break;
	case FIT_TOBEG:
		from = 0;
		to = active_idx;
		break;
	default:
		return;
	}

	// Now split the width/height among all the containers (from, to), and realign
	// from to the edge. Note: widths/heights are not stored scaled, so operate in
	// unscaled mode.
	int gap = workspace->gaps_inner;
	if (layout == L_HORIZ) {
		double share = workspace->width - (to - from + 1) * 2.0 * workspace->gaps_inner;
		if (!equal) {
			double total = 0.0;
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				total += con->pending.width;
			}
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				con->pending.width *= share / total;
				con->width_fraction = (con->pending.width + 2.0 * gap) / workspace->width;
			}
		} else {
			double width = share / (to - from + 1);
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				con->pending.width = width;
				con->width_fraction = 1.0 / (to - from + 1);
			}
		}
	} else {
		double share = workspace->height - (to - from + 1) * 2.0 * workspace->gaps_inner;
		if (!equal) {
			double total = 0.0;
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				total += con->pending.height;
			}
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				con->pending.height *= share / total;
				con->height_fraction = (con->pending.height + 2.0 * gap) / workspace->height;
			}
		} else {
			double height = share / (to - from + 1);
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = workspace->tiling->items[i];
				con->pending.height = height;
				con->height_fraction = 1.0 / (to - from + 1);
			}
		}
	}
	set_from_position(workspace, layout, workspace->tiling, from, active_idx, workspace->gaps_inner);
	
	arrange_workspace(workspace);

	for (int i = from; i <= to; ++i) {
		struct sway_container *con = workspace->tiling->items[i];
		layout_tiling_resize_callback(con);
	}
}

static void fit_size_container(struct sway_container *container, enum sway_layout_fit_group fit, bool equal) {
	list_t *children = container->pending.children;
	if (children->length == 0) {
		return;
	}
	int from, to;
	int active_idx = max(list_find(children, container->current.focused_inactive_child), 0);
	struct sway_workspace * workspace = container->pending.workspace;
	enum sway_container_layout layout = container->pending.layout;
	
	switch (fit) {
	case FIT_ACTIVE:
		from = to = active_idx;
		break;
	case FIT_VISIBLE:
		get_visible(layout, children, active_idx, &from, &to);
		break;
	case FIT_ALL:
		from = 0;
		to = children->length - 1;
		break;
	case FIT_TOEND:
		from = active_idx;
		to = children->length - 1;
		break;
	case FIT_TOBEG:
		from = 0;
		to = active_idx;
		break;
	default:
		return;
	}

	// Now split the width/height among all the containers (from, to), and realign
	// from to the edge. Note: widths/heights are not stored scaled, so operate in
	// unscaled mode.
	int gap = workspace->gaps_inner;
	if (layout == L_HORIZ) {
		double share = workspace->width - (to - from + 1) * 2.0 * workspace->gaps_inner;
		if (!equal) {
			double total = 0.0;
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				total += con->pending.width;
			}
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.width *= share / total;
				con->width_fraction = (con->pending.width + 2.0 * gap) / workspace->width;
			}
		} else {
			double width = share / (to - from + 1);
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.width = width;
				con->width_fraction = 1.0 / (to - from + 1);
			}
		}
	} else {
		double share = workspace->height - (to - from + 1) * 2.0 * workspace->gaps_inner;
		if (!equal) {
			double total = 0.0;
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				total += con->pending.height;
			}
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.height *= share / total;
				con->height_fraction = (con->pending.height + 2.0 * gap) / workspace->height;
			}
		} else {
			double height = share / (to - from + 1);
			for (int i = from; i <= to; ++i) {
				struct sway_container *con = children->items[i];
				con->pending.height = height;
				con->height_fraction = 1.0 / (to - from + 1);
			}
		}
	}
	set_from_position(workspace, layout, children, from, active_idx, workspace->gaps_inner);
	
	arrange_container(container);

	layout_tiling_resize_callback(container);
}

void layout_fit_size_workspace(struct sway_workspace *workspace,
		enum sway_layout_fit_group fit, bool equal) {
	if (workspace_is_fullscreen(workspace) || layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		// Silently return if full screen or overview mode
		return;
	}
	fit_size_workspace(workspace, fit, equal);
	transaction_set_animation(ANIMATION_WINDOW_SIZE);

	return;
}

void layout_fit_size_container(struct sway_container *container,
		enum sway_layout_fit_group fit, bool equal) {
	if (container->pending.fullscreen_mode != FULLSCREEN_NONE ||
		container->pending.fullscreen_layout != FULLSCREEN_DISABLED) {
		return;
	}
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace || layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		return;
	}
	struct sway_container *column = container_toplevel_ancestor(container);
	if (column->view) {
		return;
	}
	fit_size_container(column, fit, equal);
	transaction_set_animation(ANIMATION_WINDOW_SIZE);

	return;
}

// Minimum width/height fraction for a container in fit mode
static const double EPSILON = 0.001;

static double container_get_axis_fraction(struct sway_container *container,
		enum sway_layout_axis axis) {
	return (axis & AXIS_HORIZONTAL) ? container->width_fraction :
		container->height_fraction;
}

static void container_set_axis_fraction(struct sway_container *container,
		enum sway_layout_axis axis, double fraction) {
	if (axis & AXIS_HORIZONTAL) {
		container->width_fraction = fraction;
	} else {
		container->height_fraction = fraction;
	}
}

static enum sway_layout_axis container_axis(struct sway_container *container) {
	return container->pending.layout == L_HORIZ ? AXIS_HORIZONTAL : AXIS_VERTICAL;
}

// Returns the containers that share the viewport with `container` along `axis`
static list_t *fit_get_siblings(struct sway_container *container,
		enum sway_layout_axis axis) {
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace || container_is_floating(container)) {
		return NULL;
	}
	if (container->pending.fullscreen_mode != FULLSCREEN_NONE ||
			container->pending.fullscreen_layout != FULLSCREEN_DISABLED) {
		return NULL;
	}
	if (workspace_is_fullscreen(workspace) ||
			layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		return NULL;
	}
	list_t *children;
	enum sway_container_layout layout;
	if (container->pending.parent) {
		children = container->pending.parent->pending.children;
		layout = container->pending.parent->pending.layout;
	} else {
		children = workspace->tiling;
		layout = layout_get_type(workspace);
	}
	if (list_find(children, container) < 0) {
		return NULL;
	}
	if ((layout == L_HORIZ && !(axis & AXIS_HORIZONTAL)) ||
			(layout == L_VERT && !(axis & AXIS_VERTICAL)) ||
			layout == L_NONE) {
		return NULL;
	}
	return children;
}

static void fit_arrange_fractions(struct sway_container *container,
		enum sway_layout_axis axis) {
	if (!container) {
		return;
	}
	struct sway_workspace *workspace = container->pending.workspace;
	// No need to run for split containers
	if (layout_modifiers_get_fit(workspace) == FIT_NONE ||
			layout_container_is_split(container->pending.parent)) {
		return;
	}
	list_t *children = fit_get_siblings(container, axis);
	if (!children) {
		return;
	}
	int nsiblings = children->length - 1;
	double fraction = container_get_axis_fraction(container, axis);
	if (nsiblings <= 0) {
		container_set_axis_fraction(container, axis,
			fmax(EPSILON, fmin(fraction, 1.0)));
		return;
	}
	fraction = fmax(EPSILON, fmin(fraction, 1.0));
	container_set_axis_fraction(container, axis, fraction);

	double total = 0.0;
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child != container) {
			total += container_get_axis_fraction(child, axis);
		}
	}
	double scale;
	if (total > 0.0) {
		scale = (1.0 - fraction) / total;
	} else {
		scale = (1.0 - fraction) / nsiblings;
	}
	for (int i = 0; i < children->length; ++i) {
		struct sway_container *child = children->items[i];
		if (child != container) {
			container_set_axis_fraction(child, axis,
				fmaxf(EPSILON, container_get_axis_fraction(child, axis) * scale));
		}
	}
}

void layout_fit_set_fraction(struct sway_container *container,
		enum sway_layout_axis axis, double fraction) {
	if (!container) {
		return;
	}
	container_set_axis_fraction(container, axis, fraction);
	fit_arrange_fractions(container, axis);
}

static void fit_arrange_fractions_with_parent(struct sway_container *container) {
	if (!container) {
		return;
	}
	struct sway_container *column = container_toplevel_ancestor(container);
	struct sway_container *child = layout_container_get_toplevel_child(container);
	fit_arrange_fractions(column, AXIS_HORIZONTAL);
	fit_arrange_fractions(column, AXIS_VERTICAL);
	if (child) {
		fit_arrange_fractions(child, AXIS_HORIZONTAL);
		fit_arrange_fractions(child, AXIS_VERTICAL);
	}
}

// Sizes
//
// The fractions of a container are relative to the workspace size

// Is the fraction given by the parent?
static bool container_owns_size(struct sway_container *container,
		enum sway_layout_axis axis) {
	struct sway_container *parent = container->pending.parent;
	return !parent ||
		(container_axis(parent) == axis && layout_container_is_toplevel(parent));
}

// The fraction of the workspace the children of a split take along `axis`
static double split_fraction(struct sway_container *parent,
		enum sway_layout_axis axis) {
	double total = 0.0;
	for (int i = 0; i < parent->pending.children->length; ++i) {
		total += container_get_axis_fraction(parent->pending.children->items[i], axis);
	}
	return total;
}

// The ancestor container that resizes when `container` is resized along `axis`
static struct sway_container *resize_target(struct sway_container *container,
		enum sway_layout_axis axis) {
	if (layout_container_is_toplevel(container) && container_axis(container) == axis &&
			tiler_kind(container) != LAYOUT_NONE) {
		return container->pending.children->items[0];
	}
	for (struct sway_container *con = container; con; con = con->pending.parent) {
		if (container_owns_size(con, axis)) {
			const bool resizes = con == container ||
				container_alone_in(container, con) ||
				(container->pending.parent == con && layout_container_is_toplevel(con));
			return resizes ? con : NULL;
		}
		struct sway_container *parent = con->pending.parent;
		if (container_axis(parent) == axis && parent->pending.children->length > 1) {
			return con;
		}
	}
	return NULL;
}

double layout_resize_get_fraction(struct sway_container *container,
		enum sway_layout_axis axis, double *size) {
	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *target = workspace ? resize_target(container, axis) : NULL;
	if (!target) {
		return -1.0;
	}
	const double total = container_owns_size(target, axis) ? 1.0 :
		split_fraction(target->pending.parent, axis);
	*size = total * (axis & AXIS_HORIZONTAL ? workspace->width : workspace->height);
	return total > 0.0 ? container_get_axis_fraction(target, axis) / total : 0.0;
}

// Set the share of `container` in its split along `axis`. None of its children
// gets smaller than MIN_SANE_W (or MIN_SANE_H), unless it already was, and the
// siblings of the container shrink or grow proportionally.
// Returns whether anything changed
static bool split_set_share(struct sway_container *container,
		enum sway_layout_axis axis, double share) {
	struct sway_workspace *workspace = container->pending.workspace;
	list_t *children = container->pending.parent->pending.children;
	const double size = axis & AXIS_HORIZONTAL ? workspace->width : workspace->height;
	const double total = split_fraction(container->pending.parent, axis);
	if (size <= 0.0 || total <= 0.0) {
		return false;
	}
	// The smallest fraction of the workspace for a child, and for its siblings
	const double min = ((axis & AXIS_HORIZONTAL ? MIN_SANE_W : MIN_SANE_H) +
		2.0 * workspace->gaps_inner) / size;
	double floors = 0.0;
	for (int i = 0; i < children->length; ++i) {
		if (children->items[i] != container) {
			floors += fmin(container_get_axis_fraction(children->items[i], axis), min);
		}
	}
	// Its limits, unless it is already beyond them
	const double current = container_get_axis_fraction(container, axis);
	double fraction = share * total;
	if (fraction > current) {
		fraction = fmin(fraction, fmax(total - floors, current));
	} else {
		fraction = fmax(fraction, fmin(min, current));
	}
	if (fabs(fraction - current) < 1e-6 * total) {
		return false;
	}
	// The rest for its siblings, in proportion, but not below their floors.
	// Those that would be, stay at them, and the others share what is left
	double scale = (total - fraction) / (total - current);
	for (int pass = 0; pass < children->length; ++pass) {
		double rest = total - fraction, free = 0.0;
		for (int i = 0; i < children->length; ++i) {
			const double f = container_get_axis_fraction(children->items[i], axis);
			if (children->items[i] == container) {
				continue;
			} else if (f * scale < fmin(f, min)) {
				rest -= fmin(f, min);
			} else {
				free += f;
			}
		}
		const double next = free > 0.0 ? rest / free : 0.0;
		if (next >= scale) {
			break;
		}
		scale = next;
	}
	for (int i = 0; i < children->length; ++i) {
		const double f = container_get_axis_fraction(children->items[i], axis);
		container_set_axis_fraction(children->items[i], axis,
			children->items[i] == container ? fraction : fmax(f * scale, fmin(f, min)));
	}
	return true;
}

bool layout_resize_set_fraction(struct sway_container *container,
		enum sway_layout_axis axis, double fraction) {
	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *target = workspace ? resize_target(container, axis) : NULL;
	if (!target) {
		return false;
	}
	bool changed;
	if (container_owns_size(target, axis)) {
		const double old = container_get_axis_fraction(target, axis);
		layout_fit_set_fraction(target, axis, fraction);
		changed = fabs(container_get_axis_fraction(target, axis) - old) > 1e-9;
		if (layout_container_is_toplevel(target) && container_axis(target) != axis) {
			for (int i = 0; i < target->pending.children->length; ++i) {
				container_set_axis_fraction(target->pending.children->items[i], axis,
					container_get_axis_fraction(target, axis));
			}
		}
	} else {
		changed = split_set_share(target, axis, fraction);
	}
	if (changed) {
		// A resize overrides the sizes toggle_size saved
		layout_tiling_resize_callback(target);
	}
	return changed;
}

static bool toggle_size_toggled(struct sway_container *container) {
	return container->toggle_size.state == TOGGLE_STATE_TOGGLED ||
		container->toggle_size.state == TOGGLE_STATE_TOGGLED_FORCED;
}

struct toggle_target {
	struct sway_container *container;
	double width, height;
};

// The containers toggle_size sizes for `container`, with their sizes. A top
// level or a child of a split gets the size itself (the split grows to contain it,
// its siblings keeping their sizes, like with full screen layout).
// Returns how many there are
static int toggle_targets(struct sway_container *container, double width,
		double height, struct toggle_target targets[static 2]) {
	struct sway_container *column = container->pending.parent;
	if (!column || layout_container_is_split(column)) {
		targets[0] = (struct toggle_target){ container, width, height };
		return 1;
	}
	const bool vertical = column->pending.layout == L_VERT;
	targets[0] = (struct toggle_target){ vertical ? column : container, width,
		vertical ? column->height_fraction : container->height_fraction };
	targets[1] = (struct toggle_target){ vertical ? container : column,
		vertical ? container->width_fraction : column->width_fraction, height };
	return 2;
}

// Toggle the size of the container (see toggle_targets()). Toggling back
// restores every size
static void toggle_targets_apply(struct sway_container *container, double width,
		double height, enum sway_operation op) {
	const bool pop = op == OPERATION_TOGGLE && toggle_size_toggled(container);
	struct toggle_target targets[2];
	const int count = toggle_targets(container, width, height, targets);
	for (int i = 0; i < count; ++i) {
		if (!pop || toggle_size_toggled(targets[i].container)) {
			apply_container_sizes(targets[i].container, targets[i].width,
				targets[i].height, op);
		}
	}
	for (int i = 0; i < count; ++i) {
		fit_arrange_fractions(targets[i].container, AXIS_HORIZONTAL);
		fit_arrange_fractions(targets[i].container, AXIS_VERTICAL);
	}
}

// Turning a mode on applies its fractions to the containers that were toggled
// manually too
static void toggle_targets_override(struct sway_container *container,
		double width, double height) {
	struct toggle_target targets[2];
	const int count = toggle_targets(container, width, height, targets);
	for (int i = 0; i < count; ++i) {
		toggle_size_mode_override(targets[i].container, targets[i].width,
			targets[i].height);
	}
}

// Layout Coordinate Transforms

// The camera anchor is the center of the output
static void transform_anchor(struct sway_workspace *workspace, double *ax, double *ay) {
	struct wlr_box *area = workspace_get_output_area(workspace);
	if (area) {
		*ax = area->x + 0.5 * area->width;
		*ay = area->y + 0.5 * area->height;
	} else if (workspace->output) {
		*ax = workspace->output->lx + 0.5 * workspace->output->width;
		*ay = workspace->output->ly + 0.5 * workspace->output->height;
	} else {
		*ax = *ay = 0.0;
	}
}

double layout_transform_workspace_scale(struct sway_workspace *workspace,
		bool animated) {
	const double scale = animated ? workspace->animation.s.value :
		layout_scale_get(workspace);
	return scale > 0.0 ? scale : 1.0;
}

// Full screen containers are placed directly in global coordinates
static bool container_transformed(struct sway_container *container) {
	struct sway_workspace *workspace = container->pending.workspace;
	return workspace && workspace->output &&
		!container_is_fullscreen_or_child(container);
}

double layout_transform_container_scale(struct sway_container *container,
		bool animated) {
	if (!container_transformed(container)) {
		return 1.0;
	}
	return layout_transform_workspace_scale(container->pending.workspace, animated);
}

// The workspace transform scales around the anchor.The viewport pan is not
// part of it Tiling windows are always arranged with no pan, with the pan
// translating the full layer at render time
void layout_transform_workspace_get(struct sway_workspace *workspace,
		bool animated, struct sway_layout_transform *transform) {
	const double scale = layout_transform_workspace_scale(workspace, animated);
	double ax, ay;
	transform_anchor(workspace, &ax, &ay);
	// The camera center C is the layout point shown at the anchor
	const double cx = ax, cy = ay;
	// global = A + scale * (layout - C)
	transform->scale = scale;
	transform->x = ax - scale * cx;
	transform->y = ay - scale * cy;
}

// Sticky and scratchpad containers are stuck to the screen, each one with its own pan
static bool container_stuck_to_screen(struct sway_container *container) {
	return container_is_sticky_or_child(container) ||
		container_toplevel_ancestor(container)->scratchpad;
}

bool layout_container_pans(struct sway_container *container) {
	return container->pending.workspace && container_transformed(container) &&
		!container_stuck_to_screen(container);
}

// The transform the container would have in `workspace`
static void layout_transform_container_in_workspace(struct sway_container *container,
		struct sway_workspace *workspace, bool animated,
		struct sway_layout_transform *transform) {
	layout_transform_workspace_get(workspace, animated, transform);
	if (!container_stuck_to_screen(container)) {
		// Translate by the viewport pan, which is in layout units:
		//     global = A + scale * (layout + pan - C)
		transform->x += transform->scale * (animated ?
			workspace->animation.pan_x.value : workspace->pan.x);
		transform->y += transform->scale * (animated ?
			workspace->animation.pan_y.value : workspace->pan.y);
	}
}

void layout_transform_container_get(struct sway_container *container,
		bool animated, struct sway_layout_transform *transform) {
	if (!container_transformed(container)) {
		*transform = (struct sway_layout_transform){ .scale = 1.0 };
		return;
	}
	layout_transform_container_in_workspace(container,
		container->pending.workspace, animated, transform);
}

void layout_container_layout_to_screen(struct sway_container *container,
		struct sway_workspace *workspace, bool animated, double *x, double *y) {
	struct sway_layout_transform transform;
	layout_transform_container_in_workspace(container, workspace, animated, &transform);
	layout_transform_point(&transform, x, y);
	layout_overview_workspaces_global_to_screen(workspace, x, y);
}

void layout_container_screen_to_layout(struct sway_container *container,
		struct sway_workspace *workspace, bool animated, double *x, double *y) {
	layout_overview_workspaces_screen_to_global(workspace, x, y);
	struct sway_layout_transform transform;
	layout_transform_container_in_workspace(container, workspace, animated, &transform);
	layout_transform_point_inv(&transform, x, y);
}

static void workspace_global_box(struct sway_workspace *workspace,
		struct wlr_fbox *box) {
	*box = (struct wlr_fbox){
		.x = workspace->x,
		.y = workspace->y,
		.width = workspace->width,
		.height = workspace->height,
	};
}

void layout_workspace_box(struct sway_workspace *workspace, struct wlr_fbox *box) {
	struct sway_layout_transform transform;
	layout_transform_workspace_get(workspace, false, &transform);
	const double tiling_scale = workspace->layout.overview.tiling_scale;
	if (layout_overview_mode(workspace) == OVERVIEW_ALL && tiling_scale > 0.0) {
		// When in overview mode, the transform scale has already been computed,
		// and it is tiling_scale, the scale at which tiling containers were arranged
		double ax, ay;
		transform_anchor(workspace, &ax, &ay);
		transform.scale = tiling_scale;
		transform.x = ax - tiling_scale * ax;
		transform.y = ay - tiling_scale * ay;
	}
	workspace_global_box(workspace, box);
	layout_transform_box_inv(&transform, box);
}

void layout_container_pan_get(struct sway_container *container,
		struct sway_workspace *workspace, double *x, double *y) {
	const bool pans = workspace && !container_stuck_to_screen(container);
	*x = pans ? workspace->pan.x : 0.0;
	*y = pans ? workspace->pan.y : 0.0;
}

void layout_floating_box_from_global(struct sway_container *container, struct wlr_fbox *box) {
	double pan_x, pan_y;
	layout_container_pan_get(container, container->pending.workspace, &pan_x, &pan_y);
	box->x -= pan_x;
	box->y -= pan_y;
}

void layout_viewport_box(struct sway_container *container,
		struct wlr_fbox *box) {
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace) {
		*box = (struct wlr_fbox){0};
		return;
	}
	struct sway_layout_transform transform;
	layout_transform_container_in_workspace(container, workspace, false, &transform);
	workspace_global_box(workspace, box);
	layout_transform_box_inv(&transform, box);
}

void layout_container_global_box(struct sway_container *container, bool animated,
		struct wlr_fbox *box) {
	if (!animated) {
		box->x = container->pending.x;
		box->y = container->pending.y;
		box->width = container->pending.width;
		box->height = container->pending.height;
	} else {
		box->x = container->animation.x.animating ?
			container->animation.x.value : container->pending.x;
		box->y = container->animation.y.animating ?
			container->animation.y.value : container->pending.y;
		box->width = container->animation.w.animating ?
			container->animation.w.value : container->pending.width;
		box->height = container->animation.h.animating ?
			container->animation.h.value : container->pending.height;
	}
	struct sway_layout_transform transform;
	layout_transform_container_get(container, animated, &transform);
	layout_transform_box(&transform, box);
}

void layout_container_global_wlr_box(struct sway_container *container,
		bool animated, struct wlr_box *box) {
	struct wlr_fbox global;
	layout_container_global_box(container, animated, &global);
	// Round so adjacent boxes stay adjacent
	box->x = round(global.x);
	box->y = round(global.y);
	box->width = round(global.x + global.width) - box->x;
	box->height = round(global.y + global.height) - box->y;
}

bool layout_container_moving(struct sway_container *container) {
	struct sway_workspace *workspace = container->pending.workspace;
	if (workspace) {
		if (workspace_is_panning(workspace) &&
				!container_is_sticky_or_child(container)) {
			return true;
		}
		if (workspace->animation.s.animating && container_transformed(container)) {
			return true;
		}
		if ((workspace->animation.pan_x.animating ||
				workspace->animation.pan_y.animating) &&
				layout_container_pans(container)) {
			return true;
		}
	}
	for (; container; container = container->pending.parent) {
		if (container->animation.x.animating || container->animation.y.animating ||
				container->animation.w.animating || container->animation.h.animating) {
			return true;
		}
	}
	return false;
}

// Infinite canvas
//
// See layout.h. The viewport of a workspace is its camera over the canvas:
// workspace->pan, which displaces what the workspace draws (see the
// transforms above). Nothing here moves a container or changes the layout:
// the viewport is what changes.

bool layout_dragging(void) {
	if (!server.input) {
		return false;
	}
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		if (seat->dragging || seat->dnd) {
			return true;
		}
	}
	return false;
}

bool layout_locked(struct sway_workspace *workspace) {
	if (!workspace) {
		return true;
	}
	const struct sway_scroller *layout = &workspace->layout;
	return layout->locked && !layout->modifiers.infinite &&
		!layout->modifiers.floating && !layout_dragging();
}

// A locked workspace has its viewport at home: there is no pan, and layout
// coordinates are global coordinates if it is not scaled, as they were before
// the infinite canvas. What the workspace draws depends on the lock either
// way.
static void locked_apply(struct sway_workspace *workspace) {
	node_set_dirty(&workspace->node);
	if (!layout_locked(workspace)) {
		return;
	}
	workspace->pan.hold_focus = false;
	// A scrolling gesture that began while it was not locked
	if (server.input) {
		struct sway_seat *seat;
		wl_list_for_each(seat, &server.input->seats, link) {
			if (seat->scroll_workspace == workspace) {
				layout_scroll_cancel(seat);
			}
		}
	}
	if (layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		// The overview has its own viewport. This is the one it goes back to
		workspace->layout.overview.mem_pan_x = 0.0;
		workspace->layout.overview.mem_pan_y = 0.0;
	} else {
		workspace->pan.x = workspace->pan.y = 0.0;
	}
}

// The lock of the workspace may have changed
static void locked_changed(struct sway_workspace *workspace, bool was_locked) {
	if (layout_locked(workspace) != was_locked) {
		// The layout does not depend on the lock: only the viewport may move
		locked_apply(workspace);
		ipc_event_scroller("locked", workspace);
	}
}

void layout_locked_update(struct sway_workspace *workspace,
		struct sway_container *focus) {
	if (!workspace || !focus) {
		return;
	}
	if (container_stuck_to_screen(focus)) {
		// Sticky and scratchpad containers are floating, but they are not
		// on the canvas: the lock stays as it was
		return;
	}
	const bool locked = !container_is_floating_or_child(focus);
	if (workspace->layout.locked == locked) {
		return;
	}
	// The caller arranges the workspace
	const bool was_locked = layout_locked(workspace);
	workspace->layout.locked = locked;
	locked_changed(workspace, was_locked);
}

void layout_locked_refresh(struct sway_container *container) {
	struct sway_container *focus =
		seat_get_focused_container(input_manager_current_seat());
	if (focus && (focus == container || container_has_ancestor(focus, container))) {
		layout_locked_update(container->pending.workspace, focus);
	}
}

// The viewport is at home when it has no pan: make sure rounding errors do
// not keep it away
#define PAN_HOME_EPSILON 0.001

// Pan the viewport of the workspace by (dx, dy) in layout units. Positive
// values move its content right and down on screen.
static void layout_pan(struct sway_workspace *workspace, double dx, double dy) {
	if (dx == 0.0 && dy == 0.0) {
		return;
	}
	workspace->pan.x += dx;
	workspace->pan.y += dy;
	if (fabs(workspace->pan.x) < PAN_HOME_EPSILON) {
		workspace->pan.x = 0.0;
	}
	if (fabs(workspace->pan.y) < PAN_HOME_EPSILON) {
		workspace->pan.y = 0.0;
	}
	// The transaction animates the viewport to its new position
	node_set_dirty(&workspace->node);
}

// How much to pan so [pos, pos + size] is inside [vp, vp + vp_size]
static double show_axis(double vp, double vp_size, double pos, double size) {
	// Sizes come from layout fractions: one pixel is not worth a pan
	const double margin = 1.0;
	const bool before = pos < vp - margin;
	const bool after = pos + size > vp + vp_size + margin;
	if (before && after) {
		// It covers the viewport: there is no better position
		return 0.0;
	}
	if (size > vp_size) {
		// It does not fit. Show its beginning if it is not in view
		return before || pos > vp + margin ? vp - pos : 0.0;
	}
	if (before) {
		return vp - pos;
	}
	if (after) {
		return vp + vp_size - (pos + size);
	}
	return 0.0;
}

void layout_show_container(struct sway_container *container) {
	struct sway_workspace *workspace = container ? container->pending.workspace : NULL;
	if (!workspace || !workspace->output || layout_locked(workspace)) {
		return;
	}
	if (layout_overview_mode(workspace) != OVERVIEW_DISABLED) {
		// The overview decides what it shows
		return;
	}
	if (workspace->pan.edge_panning > 0) {
		// The pointer is moving the viewport
		return;
	}
	if (!container_is_floating_or_child(container)) {
		// Tiled containers are arranged with no pan, the active one in the
		// viewport: that is the pan that shows it, and the rest of the
		// tiling, the way they were arranged
		layout_pan(workspace, -workspace->pan.x, -workspace->pan.y);
		return;
	}
	if (!layout_container_pans(container) ||
			container_toplevel_ancestor(container)->dragging) {
		// Panning does not move it (full screen, sticky, scratchpad), or it
		// follows the pointer
		return;
	}
	// A floating container is in view anywhere in the usable area of the
	// output: it does not know about gaps, but a bar would be over it in the
	// area it reserves. Pan the minimum to have it there
	struct wlr_fbox vp;
	workspace_view_area(workspace, &vp);
	struct sway_layout_transform transform;
	layout_transform_container_get(container, false, &transform);
	layout_transform_box_inv(&transform, &vp);
	layout_pan(workspace,
		show_axis(vp.x, vp.width, container->pending.x, container->pending.width),
		show_axis(vp.y, vp.height, container->pending.y, container->pending.height));
}

void layout_show_focus(struct sway_workspace *workspace) {
	if (!workspace) {
		return;
	}
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *focus = seat_get_focus_inactive(seat, &workspace->node);
	if (focus && focus->type == N_CONTAINER) {
		layout_show_container(focus->sway_container);
	}
}

// Dragging

static void drag_ended_iterator(struct sway_workspace *workspace, void *data) {
	if (workspace->node.destroying || !workspace->output) {
		return;
	}
	// The overview did not follow the content while dragging
	workspace->layout.overview.content = (struct wlr_fbox){0};
	// The viewport of the workspaces that are locked again goes back home
	locked_apply(workspace);
}

void layout_drag_set(struct sway_seat *seat, bool *flag, bool dragging) {
	if (*flag == dragging) {
		return;
	}
	*flag = dragging;
	if (!layout_dragging()) {
		// Every workspace was unlocked while dragging
		root_for_each_workspace(drag_ended_iterator, NULL);
		transaction_schedule_commit();
	}
	// The pointer may be in the outer gaps of a workspace that was locked
	layout_edge_pan_update(seat);
}

// Edge panning
//
// While the pointer is in the outer gaps of a workspace that is not locked,
// the viewport of that workspace pans toward the pointer. The pan advances
// when its output is about to render a frame, so it moves the same distance
// every frame it shows.
//
// The band where the pointer pans is what is left between the usable area of
// the (virtual) output and the workspace box. It is at least one pixel wide,
// so a workspace with no outer gaps pans with the pointer at its edge. Areas
// reserved by layer shell surfaces are outside of the usable area.

// Speed with the pointer at the outer edge of the band, in screen pixels per
// second. config->infinite_speed_scale multiplies it.
#define EDGE_PAN_SPEED 1200.0
// Fraction of that speed at the inner edge of the band
#define EDGE_PAN_MIN_SPEED 0.25
// The pointer crosses the band to reach other outputs and layer shell
// surfaces: wait before panning, and then get up to speed
#define EDGE_PAN_DELAY_NSEC 150000000LL
#define EDGE_PAN_RAMP_NSEC 250000000LL
// Longest step: frames may stop for a while
#define EDGE_PAN_MAX_STEP_NSEC 100000000LL

// Speed and direction for a pointer at `p` along one axis, in [-1, 1].
// Positive pans the content toward the end: the pointer is at the beginning.
// `min_band` is the width of the band when there are no gaps.
static double edge_pan_axis(double p, double usable, double usable_size,
		double box, double box_size, double min_band) {
	const double usable_end = usable + usable_size;
	const double beg = fmax(box, usable + min_band);
	const double end = fmin(box + box_size, usable_end - min_band);
	double depth;
	if (p < beg) {
		depth = (beg - p + min_band) / (beg - usable);
	} else if (p >= end) {
		depth = (p - end + min_band) / (usable_end - end);
	} else {
		return 0.0;
	}
	const double speed = EDGE_PAN_MIN_SPEED +
		(1.0 - EDGE_PAN_MIN_SPEED) * fmin(fmax(depth, 0.0), 1.0);
	return p < beg ? speed : -speed;
}

// The workspace the pointer of the seat pans, NULL if none. (vx, vy) is the
// speed of the pan in layout units of the workspace, for EDGE_PAN_SPEED 1.
static struct sway_workspace *edge_pan_target(struct sway_seat *seat,
		double *vx, double *vy) {
	*vx = *vy = 0.0;
	if (!seat->cursor || !seat->seatop_impl || !seat->seatop_impl->allow_edge_pan) {
		return NULL;
	}
	if (config->infinite_speed_scale <= 0.0 || root->fullscreen_global ||
			root->jumping) {
		return NULL;
	}
	double x = seat->cursor->cursor->x, y = seat->cursor->cursor->y;
	struct sway_workspace *workspace = NULL;
	// Size of a pixel of the screen in global coordinates
	double pixel = 1.0;
	if (layout_overview_workspaces_enabled()) {
		// The pointer is over the miniature of a workspace: get the point of
		// the workspace that is there
		if (!layout_overview_workspaces_map_coordinates(&workspace, &x, &y) ||
				!workspace || workspace->jump.scale <= 0.0) {
			return NULL;
		}
		pixel = 1.0 / workspace->jump.scale;
	} else {
		struct sway_output *output = output_for_coords(x, y);
		if (!output || !output->enabled) {
			return NULL;
		}
		struct sway_virtual_output *vo = output_virtual_output_at_coords(output, x, y);
		if (vo && !wlr_box_contains_point(&vo->output_area, x, y)) {
			// Between virtual outputs
			return NULL;
		}
		workspace = vo ? virtual_output_get_active_workspace(vo) :
			output_get_active_workspace(output);
	}
	if (!workspace || !workspace->output || workspace->node.destroying ||
			workspace->fullscreen || layout_locked(workspace)) {
		return NULL;
	}
	if (seat->scroll_workspace == workspace) {
		// A gesture is panning it
		return NULL;
	}
	struct wlr_fbox usable;
	workspace_view_area(workspace, &usable);
	if (x < usable.x || x >= usable.x + usable.width ||
			y < usable.y || y >= usable.y + usable.height) {
		// Reserved for layer shell surfaces
		return NULL;
	}
	const double dx = edge_pan_axis(x, usable.x, usable.width,
		workspace->x, workspace->width, pixel);
	const double dy = edge_pan_axis(y, usable.y, usable.height,
		workspace->y, workspace->height, pixel);
	if (dx == 0.0 && dy == 0.0) {
		return NULL;
	}
	// The speed is in pixels of the screen: the same for any scale
	const double units = pixel / layout_transform_workspace_scale(workspace, false);
	*vx = dx * units;
	*vy = dy * units;
	return workspace;
}

static void edge_pan_request_frame(struct sway_workspace *workspace) {
	if (workspace->output) {
		animation_manager_damage(server.animation_manager,
			output_animation_clock(workspace->output));
	}
}

void layout_edge_pan_cancel(struct sway_seat *seat) {
	struct sway_workspace *workspace = seat->edge_pan.workspace;
	if (!workspace) {
		return;
	}
	seat->edge_pan.workspace = NULL;
	if (--workspace->pan.edge_panning > 0) {
		// Another seat is still panning it
		return;
	}
	// The viewport rests where it is
	animation_manager_untrack(server.animation_manager, &workspace->pan);
	// Show its final state: views that need their position get it now
	edge_pan_request_frame(workspace);
}

bool layout_edge_pan_active(struct sway_seat *seat) {
	return seat->edge_pan.workspace != NULL;
}

void layout_edge_pan_update(struct sway_seat *seat) {
	if (seat->edge_pan.stepping) {
		// The pointer did not move, the viewport did
		return;
	}
	double vx, vy;
	struct sway_workspace *workspace = edge_pan_target(seat, &vx, &vy);
	if (workspace == seat->edge_pan.workspace) {
		if (workspace) {
			// Make sure frames keep coming
			edge_pan_request_frame(workspace);
		}
		return;
	}
	layout_edge_pan_cancel(seat);
	if (!workspace) {
		return;
	}
	seat->edge_pan.workspace = workspace;
	seat->edge_pan.moving = false;
	++workspace->pan.edge_panning;
	seat->edge_pan.entered = animation_manager_now(server.animation_manager);
	seat->edge_pan.last = seat->edge_pan.entered;
	// The pan advances with the frames of the output
	edge_pan_request_frame(workspace);
}

static void edge_pan_step(struct sway_seat *seat, struct sway_output *output) {
	struct sway_workspace *workspace = seat->edge_pan.workspace;
	double vx, vy;
	if (edge_pan_target(seat, &vx, &vy) != workspace) {
		// The workspace locked, a seat operation began...
		layout_edge_pan_update(seat);
		return;
	}
	struct sway_animation_clock *clock = output_animation_clock(output);
	// Advance to the time this frame is presented, so every frame shows the
	// same step
	const int64_t now = clock ? animation_clock_next_frame(clock) :
		animation_manager_now(server.animation_manager);
	int64_t step = now - seat->edge_pan.last;
	seat->edge_pan.last = now;
	if (step > EDGE_PAN_MAX_STEP_NSEC) {
		step = EDGE_PAN_MAX_STEP_NSEC;
	}
	const int64_t elapsed = now - seat->edge_pan.entered - EDGE_PAN_DELAY_NSEC;
	if (step <= 0 || elapsed <= 0) {
		// Waiting to start
		edge_pan_request_frame(workspace);
		return;
	}
	if (!seat->edge_pan.moving) {
		// An animation may be moving the viewport (it was showing a window
		// that got focus, for example): continue from what is on screen
		seat->edge_pan.moving = true;
		if (workspace->pan.edge_panning == 1) {
			workspace->pan.x = workspace->animation.pan_x.value;
			workspace->pan.y = workspace->animation.pan_y.value;
		}
	}
	const double ramp = fmin((double)elapsed / EDGE_PAN_RAMP_NSEC, 1.0);
	const double distance = config->infinite_speed_scale * EDGE_PAN_SPEED *
		ramp * (step / 1000000000.0);
	workspace->pan.x += vx * distance;
	workspace->pan.y += vy * distance;
	// The viewport follows with no animation, and asks for the next frame.
	// The pan has its own owner: the scrolling gesture tracks with the
	// workspace.
	animated_variable_track(&workspace->animation.pan_x, workspace->pan.x,
		clock, &workspace->pan);
	animated_variable_track(&workspace->animation.pan_y, workspace->pan.y,
		clock, &workspace->pan);

	// The pointer is now over a different point of the canvas: a dragged
	// window follows it, and what is under the pointer may have changed
	seat->edge_pan.stepping = true;
	cursor_moved(seat->cursor);
	seat->edge_pan.stepping = false;
}

void layout_edge_pan_frame(struct sway_output *output) {
	if (!server.input) {
		return;
	}
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		struct sway_workspace *workspace = seat->edge_pan.workspace;
		if (workspace && workspace->output == output) {
			edge_pan_step(seat, output);
		}
	}
}
