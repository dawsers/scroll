#ifndef _SWAY_LAYERS_H
#define _SWAY_LAYERS_H
#include <stdbool.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include "sway/desktop/animation.h"
#include "sway/tree/view.h"

struct sway_layer_surface_state {
	double x, y;
	double width, height;
};

struct sway_layer_surface {
	struct sway_node node;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener surface_commit;
	struct wl_listener node_destroy;
	struct wl_listener new_popup;

	bool mapped;

	struct wlr_scene_tree *popups;
	struct sway_popup_desc desc;

	struct sway_output *output;
	struct wl_list link; // sway_output.layer_surfaces

	struct wlr_scene_layer_surface_v1 *scene;
	struct wlr_scene_tree *tree;
	struct wlr_layer_surface_v1 *layer_surface;

	list_t *layer_popups;
	struct sway_layer_surface_state current;
	struct sway_layer_surface_state pending;

	struct {
		struct sway_animated_variable x, y, w, h;
		struct sway_animated_variable a; // opacity
	} animation;
	bool opacity_dirty; // the opacity has to be applied to the scene
};

struct sway_layer_popup {
	struct sway_node node;
	struct wlr_xdg_popup *wlr_popup;
	struct wlr_scene_tree *scene;
	struct sway_layer_surface *toplevel;

	struct wl_listener destroy;
	struct wl_listener new_popup;
	struct wl_listener commit;
	struct wl_listener reposition;

	struct sway_layer_surface_state current;
	struct sway_layer_surface_state pending;

	struct {
		struct sway_animated_variable x, y, w, h;
	} animation;
};

struct sway_output;

struct wlr_layer_surface_v1 *toplevel_layer_surface_from_surface(
		struct wlr_surface *surface);

void arrange_layers(struct sway_output *output);

void destroy_layers(struct sway_output *output);

// The last frame of a layer surface that is fading out
struct sway_layer_ghost;
void layer_ghost_animate(struct sway_layer_ghost *ghost);
void layer_surface_animate_opacity(struct sway_layer_surface *surface);

void layer_surface_get_box(struct sway_layer_surface *surface, struct wlr_box *box);

void layer_popup_get_box(struct sway_layer_popup *popup, struct wlr_box *box);

/**
 * Destroy a layer surface or popup that was left alive by its destroy handler
 * because a transaction still referenced its node. Only called from
 * transaction_destroy() when nothing references it any more.
 */
void layer_surface_destroy(struct sway_layer_surface *surface);

void layer_popup_destroy(struct sway_layer_popup *popup);

#endif
