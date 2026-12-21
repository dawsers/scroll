#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_shell.h>
#include "sway/log.h"
#include "sway/scene_descriptor.h"
#include "sway/desktop/transaction.h"
#include "sway/input/cursor.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/layers.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/layout.h"
#include "sway/tree/node.h"
#include "sway/tree/workspace.h"
#include "sway/desktop/animate.h"

struct wlr_layer_surface_v1 *toplevel_layer_surface_from_surface(
		struct wlr_surface *surface) {
	struct wlr_layer_surface_v1 *layer;
	do {
		if (!surface) {
			return NULL;
		}
		// Topmost layer surface
		if ((layer = wlr_layer_surface_v1_try_from_wlr_surface(surface))) {
			return layer;
		}
		// Layer subsurface
		if (wlr_subsurface_try_from_wlr_surface(surface)) {
			surface = wlr_surface_get_root_surface(surface);
			continue;
		}

		// Layer surface popup
		struct wlr_xdg_surface *xdg_surface = NULL;
		if ((xdg_surface = wlr_xdg_surface_try_from_wlr_surface(surface)) &&
				xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP && xdg_surface->popup != NULL) {
			if (!xdg_surface->popup->parent) {
				return NULL;
			}
			surface = wlr_surface_get_root_surface(xdg_surface->popup->parent);
			continue;
		}

		// Return early if the surface is not a layer/xdg_popup/sub surface
		return NULL;
	} while (true);
}

static void arrange_surface(struct sway_output *output, const struct wlr_box *full_area,
		struct wlr_box *usable_area, struct wlr_scene_tree *tree, bool exclusive) {
	struct wlr_scene_node *node;
	wl_list_for_each(node, &tree->children, link) {
		struct sway_layer_surface *surface = scene_descriptor_try_get(node,
			SWAY_SCENE_DESC_LAYER_SHELL);
		// surface could be null during destruction
		if (!surface) {
			continue;
		}

		if (!surface->scene->layer_surface->initialized) {
			continue;
		}

		if ((surface->scene->layer_surface->current.exclusive_zone > 0) != exclusive) {
			continue;
		}

		wlr_scene_layer_surface_v1_configure(surface->scene, full_area, usable_area);
	}
}

void arrange_layers(struct sway_output *output) {
	struct wlr_box usable_area = { 0 };
	wlr_output_effective_resolution(output->wlr_output,
			&usable_area.width, &usable_area.height);
	const struct wlr_box full_area = usable_area;

	struct wlr_scene_tree *trees[OUTPUT_LAYER_SHELL_TREES];
	output_layer_shell_trees(output, trees);
	for (int exclusive = 1; exclusive >= 0; --exclusive) {
		for (int i = 0; i < OUTPUT_LAYER_SHELL_TREES; ++i) {
			arrange_surface(output, &full_area, &usable_area, trees[i], exclusive);
		}
	}

	if (!wlr_box_equal(&usable_area, &output->usable_area)) {
		sway_log(SWAY_DEBUG, "Usable area changed, rearranging output");
		output->usable_area = usable_area;
		arrange_output(output);
		// Recompute workspaces overview if it was enabled
		layout_overview_workspaces_recompute_scale();
	} else {
		arrange_popups(root->layers.popup);
	}

	// Find topmost keyboard interactive layer, if such a layer exists
	struct wlr_scene_tree *layers_above_shell[] = {
		output->layers.shell_overlay,
		output->layers.shell_top,
	};
	size_t nlayers = sizeof(layers_above_shell) / sizeof(layers_above_shell[0]);
	struct wlr_scene_node *node;
	struct sway_layer_surface *topmost = NULL;
	for (size_t i = 0; i < nlayers; ++i) {
		wl_list_for_each_reverse(node,
				&layers_above_shell[i]->children, link) {
			struct sway_layer_surface *surface = scene_descriptor_try_get(node,
				SWAY_SCENE_DESC_LAYER_SHELL);
			if (surface && surface->layer_surface->current.keyboard_interactive
					== ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE &&
					surface->layer_surface->surface->mapped) {
				topmost = surface;
				break;
			}
		}
		if (topmost != NULL) {
			break;
		}
	}

	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		seat->has_exclusive_layer = false;
		if (topmost != NULL) {
			seat_set_focus_layer(seat, topmost->layer_surface);
		} else if (seat->focused_layer &&
				seat->focused_layer->current.keyboard_interactive
					== ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE) {
			seat_set_focus_layer(seat, NULL);
		}
	}
}

static struct wlr_scene_tree *sway_layer_get_scene(struct sway_output *output,
		enum zwlr_layer_shell_v1_layer type, bool exclusive) {
	switch (type) {
	case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND:
		return output->layers.shell_background;
	case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:
		return exclusive ? output->layers.shell_bottom_exclusive : output->layers.shell_bottom;
	case ZWLR_LAYER_SHELL_V1_LAYER_TOP:
		return output->layers.shell_top;
	case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
		return output->layers.shell_overlay;
	}

	sway_assert(false, "unreachable");
	return NULL;
}

static void layer_surface_init_animation_variables(struct sway_layer_surface *surface) {
	animated_variable_init(&surface->animation.x, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&surface->animation.y, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&surface->animation.w, server.animation_manager, 0.0, ANIMATED_VARIABLE_SIZE);
	animated_variable_init(&surface->animation.h, server.animation_manager, 0.0, ANIMATED_VARIABLE_SIZE);
	animated_variable_init(&surface->animation.a, server.animation_manager, 1.0, ANIMATED_VARIABLE_FADE);
}

static void layer_surface_release_animation_variables(struct sway_layer_surface *surface) {
	animated_variable_release(&surface->animation.a);
	animated_variable_release(&surface->animation.x);
	animated_variable_release(&surface->animation.y);
	animated_variable_release(&surface->animation.w);
	animated_variable_release(&surface->animation.h);
}

static void layer_popup_init_animation_variables(struct sway_layer_popup *popup) {
	animated_variable_init(&popup->animation.x, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&popup->animation.y, server.animation_manager, 0.0, ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&popup->animation.w, server.animation_manager, 0.0, ANIMATED_VARIABLE_SIZE);
	animated_variable_init(&popup->animation.h, server.animation_manager, 0.0, ANIMATED_VARIABLE_SIZE);
}

static void layer_popup_release_animation_variables(struct sway_layer_popup *popup) {
	animated_variable_release(&popup->animation.x);
	animated_variable_release(&popup->animation.y);
	animated_variable_release(&popup->animation.w);
	animated_variable_release(&popup->animation.h);
}

static void set_opacity_iterator(struct wlr_scene_buffer *buffer,
		int sx, int sy, void *data) {
	wlr_scene_buffer_set_opacity(buffer, *(float *)data);
}

static float fade_opacity(const struct sway_animated_variable *a) {
	return fminf(fmaxf((float)a->value, 0.0f), 1.0f);
}

// Apply the opacity of the fade in to the scene, until it ends
void layer_surface_animate_opacity(struct sway_layer_surface *surface) {
	if (!surface->animation.a.animating && !surface->opacity_dirty) {
		return;
	}
	surface->opacity_dirty = surface->animation.a.animating;
	float opacity = fade_opacity(&surface->animation.a);
	wlr_scene_node_for_each_buffer(&surface->scene->tree->node,
		set_opacity_iterator, &opacity);
}

static void layer_surface_begin_fade_in(struct sway_layer_surface *surface) {
	struct sway_animation_spec *spec = animation_get_spec(ANIMATION_FADE_IN);
	if (!spec || !animation_type_enabled(ANIMATION_LAYER_SHELL) || !surface->output) {
		return;
	}
	animated_variable_reset(&surface->animation.a, 0.0);
	const struct sway_animation_options options = {
		.spec = spec,
		.clock = output_animation_clock(surface->output),
	};
	animated_variable_set(&surface->animation.a, 1.0, &options);
	// Do not show a frame at full opacity before the first animation frame
	surface->opacity_dirty = true;
	layer_surface_animate_opacity(surface);
}

// A copy of the last frame of a layer surface, so it can fade out after the
// client has unmapped it.
struct sway_layer_ghost {
	struct wlr_scene_tree *tree; // NULL if the scene destroyed it first
	struct sway_animated_variable a;
	struct wl_listener tree_destroy;
};

void layer_ghost_animate(struct sway_layer_ghost *ghost) {
	float opacity = fade_opacity(&ghost->a);
	wlr_scene_node_for_each_buffer(&ghost->tree->node, set_opacity_iterator, &opacity);
}

static bool ghost_point_accepts_input(struct wlr_scene_buffer *buffer,
		double *x, double *y) {
	return false;
}

static void ghost_copy_iterator(struct wlr_scene_buffer *buffer,
		int sx, int sy, void *data) {
	struct wlr_scene_tree *tree = data;
	if (!buffer->buffer) {
		return;
	}
	struct wlr_scene_buffer *copy = wlr_scene_buffer_create(tree, NULL);
	if (!copy) {
		return;
	}
	wlr_scene_buffer_set_dest_size(copy, buffer->dst_width, buffer->dst_height);
	wlr_scene_buffer_set_radius(copy, buffer->radius_top, buffer->radius_bottom);
	wlr_scene_buffer_set_opaque_region(copy, &buffer->opaque_region);
	wlr_scene_buffer_set_opacity(copy, buffer->opacity);
	wlr_scene_buffer_set_filter_mode(copy, buffer->filter_mode);
	wlr_scene_buffer_set_transfer_function(copy, buffer->transfer_function);
	wlr_scene_buffer_set_primaries(copy, buffer->primaries);
	wlr_scene_buffer_set_source_box(copy, &buffer->src_box);
	wlr_scene_buffer_set_transform(copy, buffer->transform);
	wlr_scene_node_set_position(&copy->node, sx, sy);
	copy->point_accepts_input = ghost_point_accepts_input;
	wlr_scene_buffer_set_buffer(copy, buffer->buffer);
}

static void ghost_handle_tree_destroy(struct wl_listener *listener, void *data) {
	struct sway_layer_ghost *ghost = wl_container_of(listener, ghost, tree_destroy);
	wl_list_remove(&ghost->tree_destroy.link);
	ghost->tree = NULL;
}

static void ghost_done(void *data) {
	struct sway_layer_ghost *ghost = data;
	if (ghost->tree) {
		wl_list_remove(&ghost->tree_destroy.link);
		wlr_scene_node_destroy(&ghost->tree->node);
	}
	animated_variable_release(&ghost->a);
	free(ghost);
}

static void layer_surface_begin_fade_out(struct sway_layer_surface *surface) {
	struct sway_animation_spec *spec = animation_get_spec(ANIMATION_FADE_OUT);
	struct wlr_scene_tree *parent = surface->scene->tree->node.parent;
	if (!spec || !animation_type_enabled(ANIMATION_LAYER_SHELL) ||
			!surface->output || !surface->mapped || !parent) {
		return;
	}
	struct sway_layer_ghost *ghost = calloc(1, sizeof(*ghost));
	if (!ghost) {
		return;
	}
	ghost->tree = wlr_scene_tree_create(parent);
	if (!ghost->tree || !scene_descriptor_assign(&ghost->tree->node,
			SWAY_SCENE_DESC_LAYER_GHOST, ghost)) {
		if (ghost->tree) {
			wlr_scene_node_destroy(&ghost->tree->node);
		}
		free(ghost);
		return;
	}
	ghost->tree_destroy.notify = ghost_handle_tree_destroy;
	wl_signal_add(&ghost->tree->node.events.destroy, &ghost->tree_destroy);
	wlr_scene_node_for_each_buffer(&surface->scene->tree->node,
		ghost_copy_iterator, ghost->tree);

	animated_variable_init(&ghost->a, server.animation_manager,
		surface->animation.a.value, ANIMATED_VARIABLE_FADE);
	struct sway_animation_group *group = animation_group_create(
		server.animation_manager, ghost_done, ghost);
	const struct sway_animation_options options = {
		.spec = spec,
		.group = group,
		.clock = output_animation_clock(surface->output),
	};
	animated_variable_set(&ghost->a, 0.0, &options);
	// The ghost may be freed by now if there was nothing to animate
	animation_group_commit(group);
	animation_group_unref(group);
}

static struct sway_layer_surface *sway_layer_surface_create(
		struct wlr_scene_layer_surface_v1 *scene) {
	struct sway_layer_surface *surface = calloc(1, sizeof(*surface));
	if (!surface) {
		sway_log(SWAY_ERROR, "Could not allocate a scene_layer surface");
		return NULL;
	}
	node_init(&surface->node, N_LAYER_SURFACE, surface);
	layer_surface_init_animation_variables(surface);

	struct wlr_scene_tree *popups = wlr_scene_tree_create(root->layers.popup);
	if (!popups) {
		sway_log(SWAY_ERROR, "Could not allocate a scene_layer popup node");
		node_map_remove(&surface->node);
		free(surface);
		return NULL;
	}

	surface->desc.relative = &scene->tree->node;

	if (!scene_descriptor_assign(&popups->node,
			SWAY_SCENE_DESC_POPUP, &surface->desc)) {
		sway_log(SWAY_ERROR, "Failed to allocate a popup scene descriptor");
		wlr_scene_node_destroy(&popups->node);
		node_map_remove(&surface->node);
		free(surface);
		return NULL;
	}

	surface->tree = scene->tree;
	surface->scene = scene;
	surface->layer_surface = scene->layer_surface;
	surface->popups = popups;
	surface->layer_surface->data = surface;
	surface->layer_popups = create_list();
	surface->current = (struct sway_layer_surface_state) {0};
	surface->pending = (struct sway_layer_surface_state) {0};

	return surface;
}

static struct sway_layer_surface *find_mapped_layer_by_client(
		struct wl_client *client, struct sway_output *ignore_output) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		if (output == ignore_output) {
			continue;
		}
		// For now we'll only check the overlay layer
		struct wlr_scene_node *node;
		wl_list_for_each (node, &output->layers.shell_overlay->children, link) {
			struct sway_layer_surface *surface = scene_descriptor_try_get(node,
				SWAY_SCENE_DESC_LAYER_SHELL);
			if (!surface) {
				continue;
			}

			struct wlr_layer_surface_v1 *layer_surface = surface->layer_surface;
			struct wl_resource *resource = layer_surface->resource;
			if (wl_resource_get_client(resource) == client
					&& layer_surface->surface->mapped) {
				return surface;
			}
		}
	}
	return NULL;
}

// Now that Layer shell nodes are included in transactions so they can be
// animated, we need to make sure their node is not freed until their transaction
// is destroyed.or they are no longer referenced.
static bool layer_node_dereference(struct sway_node *node) {
	// It may still be waiting to be included in the next transaction.
	if (node->dirty) {
		int idx = list_find(server.dirty_nodes, node);
		if (idx >= 0) {
			list_del(server.dirty_nodes, idx);
		}
		node->dirty = false;
	}
	node->destroying = true;
	return node->refs == 0;
}

void layer_surface_destroy(struct sway_layer_surface *surface) {
	if (!sway_assert(surface->node.destroying,
				"Tried to free layer surface which wasn't marked as destroying")) {
		return;
	}
	if (!sway_assert(surface->node.refs == 0, "Tried to free layer surface "
				"which is still referenced")) {
		return;
	}
	free(surface);
}

static void handle_node_destroy(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *layer =
		wl_container_of(listener, layer, node_destroy);

	// destroy the scene descriptor straight away if it exists, otherwise
	// we will try to reflow still considering the destroyed node.
	scene_descriptor_destroy(&layer->tree->node, SWAY_SCENE_DESC_LAYER_SHELL);

	// Determine if this layer is being used by an exclusive client. If it is,
	// try and find another layer owned by this client to pass focus to.
	struct sway_seat *seat = input_manager_get_default_seat();
	struct wl_client *client =
		wl_resource_get_client(layer->layer_surface->resource);
	if (!server.session_lock.lock) {
		struct sway_layer_surface *consider_layer =
			find_mapped_layer_by_client(client, layer->output);
		if (consider_layer) {
			seat_set_focus_layer(seat, consider_layer->layer_surface);
		}
	}

	if (layer->output) {
		arrange_layers(layer->output);
		transaction_commit_dirty();
	}

	wlr_scene_node_destroy(&layer->popups->node);
	list_free(layer->layer_popups);

	wl_list_remove(&layer->map.link);
	wl_list_remove(&layer->unmap.link);
	wl_list_remove(&layer->surface_commit.link);
	wl_list_remove(&layer->node_destroy.link);
	wl_list_remove(&layer->new_popup.link);

	layer->layer_surface->data = NULL;

	wl_list_remove(&layer->link);
	layer_surface_release_animation_variables(layer);
	node_map_remove(&layer->node);
	if (layer_node_dereference(&layer->node)) {
		free(layer);
	}
}

static void handle_surface_commit(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface =
		wl_container_of(listener, surface, surface_commit);

	struct wlr_layer_surface_v1 *layer_surface = surface->layer_surface;
	uint32_t committed = layer_surface->current.committed;
	if (layer_surface->initialized && committed &
			(WLR_LAYER_SURFACE_V1_STATE_LAYER | WLR_LAYER_SURFACE_V1_STATE_EXCLUSIVE_ZONE)) {
		enum zwlr_layer_shell_v1_layer layer_type = layer_surface->current.layer;
		struct wlr_scene_tree *output_layer = sway_layer_get_scene(surface->output,
			layer_type, layer_surface->current.exclusive_zone > 0);
		wlr_scene_node_reparent(&surface->scene->tree->node, output_layer);
	}

	if (layer_surface->initial_commit || committed || layer_surface->surface->mapped != surface->mapped) {
		surface->mapped = layer_surface->surface->mapped;
		if (committed & WLR_LAYER_SURFACE_V1_STATE_DESIRED_SIZE) {
			surface->pending.width = layer_surface->current.desired_width;
			surface->pending.height = layer_surface->current.desired_height;
			node_set_dirty(&surface->node);
			transaction_set_animation(ANIMATION_LAYER_SHELL);
		}
		arrange_layers(surface->output);
		if (committed != (committed & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY) ||
			server.dirty_nodes->length > 0) {
			transaction_commit_dirty();
		}
		cursor_rebase_all();
	}
}

static void handle_map(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface = wl_container_of(listener,
			surface, map);

	struct wlr_layer_surface_v1 *layer_surface =
				surface->scene->layer_surface;

	surface->pending.width = layer_surface->current.desired_width;
	surface->pending.height = layer_surface->current.desired_height;

	// focus on new surface
	if (layer_surface->current.keyboard_interactive &&
			(layer_surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
			layer_surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_TOP)) {
		struct sway_seat *seat;
		wl_list_for_each(seat, &server.input->seats, link) {
			// but only if the currently focused layer has a lower precedence
			if (!seat->focused_layer ||
					seat->focused_layer->current.layer <= layer_surface->current.layer) {
				seat_set_focus_layer(seat, layer_surface);
			}
		}
		arrange_layers(surface->output);
	}
	layer_surface_begin_fade_in(surface);
}

static void handle_unmap(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *surface = wl_container_of(
			listener, surface, unmap);
	// This listener runs before the scene drops the buffers of the surface
	layer_surface_begin_fade_out(surface);
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		if (seat->focused_layer == surface->layer_surface) {
			seat_set_focus_layer(seat, NULL);
		}
	}

	cursor_rebase_all();
}

static void popup_handle_destroy(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup =
		wl_container_of(listener, popup, destroy);
	struct sway_layer_surface *surface = popup->toplevel;
	int idx = list_find(surface->layer_popups, popup);
	if (idx >= 0) {
		list_del(surface->layer_popups, idx);
	}

	wl_list_remove(&popup->destroy.link);
	wl_list_remove(&popup->new_popup.link);
	wl_list_remove(&popup->commit.link);
	wl_list_remove(&popup->reposition.link);
	layer_popup_release_animation_variables(popup);
	node_map_remove(&popup->node);
	if (layer_node_dereference(&popup->node)) {
		free(popup);
	}
}

void layer_popup_destroy(struct sway_layer_popup *popup) {
	if (!sway_assert(popup->node.destroying,
				"Tried to free layer popup which wasn't marked as destroying")) {
		return;
	}
	if (!sway_assert(popup->node.refs == 0, "Tried to free layer popup "
				"which is still referenced")) {
		return;
	}
	free(popup);
}

static void popup_unconstrain(struct sway_layer_popup *popup) {
	struct wlr_xdg_popup *wlr_popup = popup->wlr_popup;
	struct sway_output *output = popup->toplevel->output;

	// if a client tries to create a popup while we are in the process of destroying
	// its output, don't crash.
	if (!output) {
		return;
	}

	double lx, ly;
	wlr_scene_node_coords(&popup->toplevel->scene->tree->node, &lx, &ly);

	// the output box expressed in the coordinate system of the toplevel parent
	// of the popup
	struct wlr_box output_toplevel_sx_box = {
		.x = output->lx - round(lx),
		.y = output->ly - round(ly),
		.width = output->width,
		.height = output->height,
	};

	wlr_xdg_popup_unconstrain_from_box(wlr_popup, &output_toplevel_sx_box);
}

static void popup_handle_commit(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup = wl_container_of(listener, popup, commit);
	if (popup->wlr_popup->base->initial_commit) {
		popup_unconstrain(popup);
	} else {
		if (popup->pending.x != popup->wlr_popup->pending.geometry.x ||
			popup->pending.y != popup->wlr_popup->pending.geometry.y ||
			popup->pending.width != popup->wlr_popup->pending.geometry.width ||
			popup->pending.height != popup->wlr_popup->pending.geometry.height) {
			popup->pending.x = popup->wlr_popup->pending.geometry.x;
			popup->pending.y = popup->wlr_popup->pending.geometry.y;
			popup->pending.width = popup->wlr_popup->pending.geometry.width;
			popup->pending.height = popup->wlr_popup->pending.geometry.height;

			node_set_dirty(&popup->node);
			transaction_set_animation(ANIMATION_LAYER_SHELL);
			transaction_commit_dirty();
		}
	}
}

static void popup_handle_reposition(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *popup = wl_container_of(listener, popup, reposition);
	popup_unconstrain(popup);
}

static void popup_handle_new_popup(struct wl_listener *listener, void *data);

static struct sway_layer_popup *create_popup(struct wlr_xdg_popup *wlr_popup,
		struct sway_layer_surface *toplevel, struct wlr_scene_tree *parent) {
	struct sway_layer_popup *popup = calloc(1, sizeof(*popup));
	if (popup == NULL) {
		return NULL;
	}
	node_init(&popup->node, N_LAYER_POPUP, popup);
	layer_popup_init_animation_variables(popup);

	popup->toplevel = toplevel;
	popup->wlr_popup = wlr_popup;
	popup->scene = wlr_scene_xdg_surface_create(parent,
		wlr_popup->base);

	if (!popup->scene) {
		node_map_remove(&popup->node);
		free(popup);
		return NULL;
	}

	popup->destroy.notify = popup_handle_destroy;
	wl_signal_add(&wlr_popup->events.destroy, &popup->destroy);
	popup->new_popup.notify = popup_handle_new_popup;
	wl_signal_add(&wlr_popup->base->events.new_popup, &popup->new_popup);
	popup->commit.notify = popup_handle_commit;
	wl_signal_add(&wlr_popup->base->surface->events.commit, &popup->commit);
	popup->reposition.notify = popup_handle_reposition;
	wl_signal_add(&wlr_popup->events.reposition, &popup->reposition);

	list_add(toplevel->layer_popups, popup);

	return popup;
}

static void popup_handle_new_popup(struct wl_listener *listener, void *data) {
	struct sway_layer_popup *sway_layer_popup =
		wl_container_of(listener, sway_layer_popup, new_popup);
	struct wlr_xdg_popup *wlr_popup = data;
	create_popup(wlr_popup, sway_layer_popup->toplevel, sway_layer_popup->scene);
}

static void handle_new_popup(struct wl_listener *listener, void *data) {
	struct sway_layer_surface *sway_layer_surface =
		wl_container_of(listener, sway_layer_surface, new_popup);
	struct wlr_xdg_popup *wlr_popup = data;
	create_popup(wlr_popup, sway_layer_surface, sway_layer_surface->popups);
}

void handle_layer_shell_surface(struct wl_listener *listener, void *data) {
	struct wlr_layer_surface_v1 *layer_surface = data;
	sway_log(SWAY_DEBUG, "new layer surface: namespace %s layer %d anchor %" PRIu32
			" size %" PRIu32 "x%" PRIu32 " margin %" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",",
		layer_surface->namespace,
		layer_surface->pending.layer,
		layer_surface->pending.anchor,
		layer_surface->pending.desired_width,
		layer_surface->pending.desired_height,
		layer_surface->pending.margin.top,
		layer_surface->pending.margin.right,
		layer_surface->pending.margin.bottom,
		layer_surface->pending.margin.left);

	if (!layer_surface->output) {
		// Assign last active output
		struct sway_output *output = NULL;
		struct sway_seat *seat = input_manager_get_default_seat();
		if (seat) {
			struct sway_workspace *ws = seat_get_focused_workspace(seat);
			if (ws != NULL) {
				output = ws->output;
			}
		}
		if (!output || output == root->fallback_output) {
			if (!root->outputs->length) {
				sway_log(SWAY_ERROR,
						"no output to auto-assign layer surface '%s' to",
						layer_surface->namespace);
				wlr_layer_surface_v1_destroy(layer_surface);
				return;
			}
			output = root->outputs->items[0];
		}
		layer_surface->output = output->wlr_output;
	}

	struct sway_output *output = layer_surface->output->data;

	enum zwlr_layer_shell_v1_layer layer_type = layer_surface->pending.layer;
	struct wlr_scene_tree *output_layer = sway_layer_get_scene(output,
		layer_type, layer_surface->pending.exclusive_zone > 0);
	struct wlr_scene_layer_surface_v1 *scene_surface =
		wlr_scene_layer_surface_v1_create(output_layer, layer_surface);
	if (!scene_surface) {
		sway_log(SWAY_ERROR, "Could not allocate a layer_surface_v1");
		return;
	}

	struct sway_layer_surface *surface =
		sway_layer_surface_create(scene_surface);
	if (!surface) {
		wlr_layer_surface_v1_destroy(layer_surface);

		sway_log(SWAY_ERROR, "Could not allocate a sway_layer_surface");
		return;
	}

	if (!scene_descriptor_assign(&scene_surface->tree->node,
			SWAY_SCENE_DESC_LAYER_SHELL, surface)) {
		sway_log(SWAY_ERROR, "Failed to allocate a layer surface descriptor");
		// destroying the layer_surface will also destroy its corresponding
		// scene node
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}

	surface->output = output;
	wl_list_insert(&output->layer_surfaces, &surface->link);

	// now that the surface's output is known, we can advertise its scale
	wlr_fractional_scale_v1_notify_scale(surface->layer_surface->surface,
		layer_surface->output->scale);
	wlr_surface_set_preferred_buffer_scale(surface->layer_surface->surface,
		ceil(layer_surface->output->scale));

	surface->surface_commit.notify = handle_surface_commit;
	wl_signal_add(&layer_surface->surface->events.commit,
		&surface->surface_commit);
	surface->map.notify = handle_map;
	wl_signal_add(&layer_surface->surface->events.map, &surface->map);
	surface->unmap.notify = handle_unmap;
	// Insert it first: the fade out needs the buffers the scene removes on unmap
	wl_list_insert(&layer_surface->surface->events.unmap.listener_list, &surface->unmap.link);
	surface->new_popup.notify = handle_new_popup;
	wl_signal_add(&layer_surface->events.new_popup, &surface->new_popup);

	surface->node_destroy.notify = handle_node_destroy;
	wl_signal_add(&scene_surface->tree->node.events.destroy, &surface->node_destroy);
}

void destroy_layers(struct sway_output *output) {
	struct sway_layer_surface *layer, *layer_tmp;
	wl_list_for_each_safe(layer, layer_tmp, &output->layer_surfaces, link) {
		layer->output = NULL;
		wlr_layer_surface_v1_destroy(layer->layer_surface);
	}
}

void layer_surface_get_box(struct sway_layer_surface *surface, struct wlr_box *box) {
	box->x = surface->pending.x;
	box->y = surface->pending.y;
	box->width = surface->pending.width;
	box->height = surface->pending.height;
}

void layer_popup_get_box(struct sway_layer_popup *popup, struct wlr_box *box) {
	box->x = popup->pending.x;
	box->y = popup->pending.y;
	box->width = popup->pending.width;
	box->height = popup->pending.height;
}
