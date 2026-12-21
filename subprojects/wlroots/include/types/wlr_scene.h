#ifndef TYPES_WLR_SCENE_H
#define TYPES_WLR_SCENE_H

#include <wlr/types/wlr_scene.h>

struct wlr_scene *scene_node_get_root(struct wlr_scene_node *node);

bool scene_node_get_extents(struct wlr_scene_node *node, struct wlr_box *box);

void scene_node_get_size(struct wlr_scene_node *node, double *width, double *height);

struct scene_node_inherited {
	struct wlr_output *output; // may be NULL
	const struct wlr_box *output_box; // may be NULL
	const struct wlr_scene_workspace_data *workspace;
};

typedef bool (*scene_node_box_iterator_func_t)(struct wlr_scene_node *node,
	double sx, double sy, const struct scene_node_inherited *inherited,
	void *data);

bool scene_nodes_in_box(struct wlr_scene_node *node, struct wlr_box *box,
	scene_node_box_iterator_func_t iterator, void *user_data);

void scene_surface_set_clip(struct wlr_scene_surface *surface, struct wlr_box *clip);

void scene_region_scale_inner(pixman_region32_t *region, double scale_x, double scale_y);

#endif
