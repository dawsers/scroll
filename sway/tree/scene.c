#include "wlr/types/wlr_scene.h"
#include "sway/tree/root.h"
#include "sway/tree/scene.h"
#include "sway/tree/layout.h"
#include "sway/output.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/workspace.h"
#include "sway/scene_descriptor.h"
#include "sway/desktop/animate.h"
#include "sway/layers.h"

static bool scene_fullscreen_global_enabled() {
	return root->fullscreen_global;	
}

static bool scene_overview_workspaces_enabled() {
	return layout_overview_workspaces_enabled();
}

// We optimize scene graph traversal using data gathered from the nodes above
// the current one. This is used to skip whole trees and avoid having to recurse
// upwards to gather data for the current node
static bool scene_node_at_tree(struct wlr_scene_tree *tree,
		double lx, double ly, struct wlr_scene_node_at_data *data) {
	struct wlr_scene_node *node = &tree->node;
	if (scene_descriptor_try_get(node, SWAY_SCENE_DESC_NON_INTERACTIVE)) {
		return false;
	}
	// A container that is being destroyed can still be in the scene graph so
	// its fade out renders, but it is not part of the graph for input.
	struct sway_container *con =
		scene_descriptor_try_get(node, SWAY_SCENE_DESC_CONTAINER);
	if (con && con->node.destroying) {
		return false;
	}
	struct sway_view *view =
		scene_descriptor_try_get(node, SWAY_SCENE_DESC_VIEW);
	if (!view) {
		struct sway_popup_desc *popup =
			scene_descriptor_try_get(node, SWAY_SCENE_DESC_POPUP);
		view = popup ? popup->view : NULL;
	}
	if (view && view->container && view->container->node.destroying) {
		return false;
	}

	// Propagate the current node's info down
	struct sway_scene_node_at_query *query = data->data;
	const struct sway_scene_node_at_inherited inherited = query->inherited;
	const struct wlr_scene_node_info *info = &node->info;
	if (info->wlr_output) {
		query->inherited.output = info->wlr_output;
	}
	if (info->workspace) {
		query->inherited.workspace = info->workspace;
	}
	if (info->output_box.width > 0 && info->output_box.height > 0) {
		query->inherited.output_box = &info->output_box;
	}
	if (wlr_scene_node_at_children(tree, lx, ly, data)) {
		return true;
	}
	query->inherited = inherited;
	return false;
}

static bool scene_node_at(struct wlr_scene_node *node, double lx, double ly,
		struct wlr_scene_node_at_data *data) {
	if (node->type == WLR_SCENE_NODE_SHADOW) {
		return false;
	}
	struct sway_workspace *special = scene_descriptor_try_get(node, SWAY_SCENE_DESC_SPECIAL_DIM);
	if (special && !special->current.special_vo) {
		return false;
	}
	const struct sway_scene_node_at_query *query = data->data;
	if (query->inherited.output && query->wlr_output &&
			query->inherited.output != query->wlr_output) {
		return false;
	}
	if (query->workspace) {
		void *workspace = wlr_scene_node_info_get_workspace(node);
		if (!workspace) {
			workspace = query->inherited.workspace;
		}
		if (workspace && workspace != query->workspace) {
			return false;
		}
	}
	const struct wlr_box *box = query->inherited.output_box;
	if (box) {
		if (data->lx < box->x || data->lx >= box->x + box->width ||
			data->ly < box->y || data->ly >= box->y + box->height) {
			return false;
		}
	}

	double rx = data->lx - lx;
	double ry = data->ly - ly;

	if (node->type == WLR_SCENE_NODE_BUFFER) {
		struct wlr_scene_buffer *scene_buffer = wlr_scene_buffer_from_node(node);

		double total_scale = 1.0;
		struct wlr_scene_surface *scene_surface =
			wlr_scene_surface_try_from_buffer(scene_buffer);

		if (scene_surface) {
			struct sway_view *view = view_from_wlr_surface(scene_surface->surface);
			if (view) {
				total_scale = view_get_total_scale(view);
			} else {
				total_scale = view_get_surface_content_scale(scene_surface->surface);
			}
			if (total_scale <= 0.0) {
				total_scale = 1.0;
			}
		}

		// Correct the coordinates to buffer local from desktop logical
		rx /= total_scale;
		ry /= total_scale;
		if (scene_buffer->point_accepts_input &&
				!scene_buffer->point_accepts_input(scene_buffer, &rx, &ry)) {
			return false;
		}
	} else if (node->type == WLR_SCENE_NODE_DECORATION) {
		struct wlr_scene_decoration *scene_decoration = wlr_scene_decoration_from_node(node);
		struct sway_view *view = scene_decoration->view;
		struct sway_container *con = view->container;
		if (con) {
			double scale = view_get_total_scale(view);
			if (scale <= 0.0) {
				scale = 1.0;
			}
			const double cx = rx / scale +
				view_layout_to_surface(view, con->pending.x - con->pending.content_x);
			const double cy = ry / scale +
				view_layout_to_surface(view, con->pending.y - con->pending.content_y);
			// Check if the cursor is inside the decoration frame, and if it is,
			// let the cursor pass through to select the view's buffer.
			// We use MARGIN to reduce the pass-through area, or the cursor
			// could be let through and also miss the buffer, as they are the
			// same size, ending up in another view below the current one.
			// This manifests as a change of focus when hovering over the title
			// bar of a floating container that has another one below.
			// But a confined pointer needs the full surface.
			const double MARGIN = view->surface == query->constraint_surface ? 0.0 : 1.0;
			if (cx >= MARGIN && cx < con->pending.content_width - MARGIN &&
				cy >= MARGIN && cy < con->pending.content_height - MARGIN) {
				return false;
			}
		}
	}

	data->rx = rx;
	data->ry = ry;
	data->node = node;
	return true;
}

static void *scene_node_get_workspace(struct wlr_scene_node *node) {
	struct wlr_scene_tree *tree;
	if (node->type == WLR_SCENE_NODE_TREE) {
		tree = wlr_scene_tree_from_node(node);
	} else {
		void *workspace =wlr_scene_node_info_get_workspace(node);
		if (workspace != NULL) {
			return workspace;
		}
		tree = node->parent;
	}

	while (tree != NULL) {
		void *workspace =wlr_scene_node_info_get_workspace(&tree->node);
		if (workspace != NULL) {
			return workspace;
		}
		tree = tree->node.parent;
	}
	return NULL;
}

static bool scene_workspace_data(struct wlr_scene_node *node, struct wlr_scene_workspace_data *data) {
	struct sway_workspace *workspace = scene_node_get_workspace(node);
	if (workspace) {
		data->x = workspace->jump.x;
		data->y = workspace->jump.y;
		data->width = workspace->jump.width;
		data->height = workspace->jump.height;
		data->scale = workspace->jump.scale;
		struct wlr_box *area = workspace_get_output_area(workspace);
		data->wx = area ? area->x - workspace->output->lx : 0;
		data->wy = area ? area->y - workspace->output->ly : 0;
		if (!virtual_output_is_visible(workspace->virtual_output)) {
			data->width = data->height = 0;
		}
		return true;
	}
	return false;
}

static bool scene_view_data(struct wlr_surface *surface, struct wlr_scene_view_data *data) {
	struct sway_view *view = view_from_wlr_surface(surface);
	data->radius_top = data->radius_bottom = 0.0f;
	if (view) {
		data->total_scale = view_get_total_scale(view);
		if (data->total_scale < 0.0) {
			data->total_scale = 1.0;
		}
		view_get_animation_scales(view, &data->wscale, &data->hscale);
		if (view->container && !container_is_fullscreen_or_child(view->container) &&
			view->container->pending.fullscreen_layout == FULLSCREEN_DISABLED &&
			!view->using_csd) {
			if (!view->container->decoration.full->title_bar) {
				data->radius_top = view->container->decoration.full->border_radius;
			}
			data->radius_bottom = view->container->decoration.full->border_radius;
		}
		return true;
	} else {
		data->total_scale = view_get_surface_content_scale(surface);
		data->wscale = data->hscale = 1.0;
	}
	return false;
}

/**
 * Find a parent of the current node that is a popup or view. If it finds one,
 * fill scale (content scale and workspace scale)
 * Returns: true if the current node is a popup or view (parent view), else false
 * (children surfaces or popups)
 */
static bool scene_node_get_parent_total_scale(struct wlr_scene_node *node, double *scale) {
	struct wlr_scene_tree *tree;
	if (node->type == WLR_SCENE_NODE_TREE) {
		tree = wlr_scene_tree_from_node(node);
	} else {
		tree = node->parent;
	}

	while (tree) {
		// Check scene descriptor
		struct sway_view *view = scene_descriptor_try_get(&tree->node, SWAY_SCENE_DESC_VIEW);
		if (view && view->container) {
			*scale = view_get_total_scale(view);
			return &tree->node == node;
		}
		struct sway_popup_desc *desc = scene_descriptor_try_get(&tree->node, SWAY_SCENE_DESC_POPUP);
		if (desc && desc->view) {
			*scale = view_get_total_scale(desc->view);
			return &tree->node == node;
		}
		tree = tree->node.parent;
	}
	if (node->type == WLR_SCENE_NODE_BUFFER) {
		struct wlr_scene_buffer *scene_buffer = wlr_scene_buffer_from_node(node);
		double total_scale = -1.0;
		struct wlr_scene_surface *scene_surface =
			wlr_scene_surface_try_from_buffer(scene_buffer);

		if (scene_surface) {
			struct sway_view *view = view_from_wlr_surface(scene_surface->surface);
			if (view) {
				total_scale = view_get_total_scale(view);
			}
		}
		*scale = total_scale;
		return true;
	}
	*scale = -1.0;
	return false;
}

static double scene_view_content_scale(struct wlr_surface *surface) {
	return view_get_surface_content_scale(surface);
}

static bool scene_layer_surface_data(struct wlr_layer_surface_v1 *layer_surface,
		struct wlr_scene_layer_surface_data *data) {
	struct sway_layer_surface *surface = layer_surface->data;
	if (!surface) {
		data->x = data->y = 0.0;
		data->width = layer_surface->current.desired_width;
		data->height = layer_surface->current.desired_height;
		return false;
	}
	if (surface->animation.w.animating || surface->animation.h.animating) {
		data->x = surface->animation.x.value;
		data->y = surface->animation.y.value;
		data->width = surface->animation.w.value;
		data->height = surface->animation.h.value;
		return true;
	}
	data->x = surface->pending.x;
	data->y = surface->pending.y;
	data->width = surface->pending.width;
	data->height = surface->pending.height;
	return false;
}

static void animate(struct wlr_output *output) {
	animation_animate(output);
}

static bool output_needs_frame(struct wlr_output *output) {
	return animation_animating_output(output);
}

const struct wlr_scene_callbacks scroll_scene_cbs = {
	.fullscreen_global_enabled = scene_fullscreen_global_enabled,
	.overview_workspaces_enabled = scene_overview_workspaces_enabled,
	.node_at_tree = scene_node_at_tree,
	.node_at = scene_node_at,
	.workspace_data = scene_workspace_data,
	.view_data = scene_view_data,
	.node_get_parent_total_scale = scene_node_get_parent_total_scale,
	.view_content_scale = scene_view_content_scale,
	.layer_surface_data = scene_layer_surface_data,
	.animate = animate,
	.output_needs_frame = output_needs_frame,
};
