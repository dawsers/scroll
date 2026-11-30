#include <stdlib.h>
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "sway/tree/root.h"
#include "sway/tree/workspace.h"
#include "sway/layers.h"
#include "sway/log.h"

#include "khashl.h"

typedef struct sway_node *sway_node_ptr;

static kh_inline khint_t node_hash_fn(sway_node_ptr node) {
	return node->id;
}

static kh_inline int node_eq_fn(sway_node_ptr a, sway_node_ptr b) {
	return a->id == b->id;
}

KHASHL_INIT(KH_LOCAL, node_map_t, node_kh, sway_node_ptr, node_hash_fn, node_eq_fn)

static node_map_t *node_table = NULL;

void node_map_init(void) {
	if (node_table) {
		sway_abort("node_table already initialized");
	}
	node_table = node_kh_init();
	if (!node_table) {
		sway_abort("Failed to allocate node map table");
	}
}

void node_map_fini(void) {
	if (!node_table) {
		sway_abort("node_table not initialized");
	}
	node_kh_destroy(node_table);
	node_table = NULL;
}

static void node_map_add(struct sway_node *node) {
	if (!node_table) {
		sway_abort("node_table not initialized");
	}
	int ret;
	node_kh_put(node_table, node, &ret);
	if (ret == -1) {
		sway_abort("Failed to insert node into hash map (OOM)");
	}
}

struct sway_node *node_by_id(size_t id) {
	if (!node_table) {
		return NULL;
	}
	struct sway_node dummy = {.id = id};
	khint_t k = node_kh_get(node_table, &dummy);
	if (k == kh_end(node_table)) {
		return NULL;
	}
	return kh_bucket(node_table, k);
}

void node_map_remove(struct sway_node *node) {
	if (!node_table) {
		sway_abort("node_table not initialized");
	}
	khint_t k = node_kh_get(node_table, node);
	if (k == kh_end(node_table)) {
		sway_abort("Node not present in table");
	}
	node_kh_del(node_table, k);
}



void node_init(struct sway_node *node, enum sway_node_type type, void *thing) {
	static size_t next_id = 1;
	node->id = next_id++;
	node->type = type;
	node->sway_root = thing;
	node->focus_warp = FOCUS_WARP_NONE;
	wl_signal_init(&node->events.destroy);
	node_map_add(node);
}


const char *node_type_to_str(enum sway_node_type type) {
	switch (type) {
	case N_ROOT:
		return "root";
	case N_OUTPUT:
		return "output";
	case N_WORKSPACE:
		return "workspace";
	case N_CONTAINER:
		return "container";
	case N_LAYER_SURFACE:
		return "layer_surface";
	case N_LAYER_POPUP:
		return "layer_popup";
	}
	return "";
}

void node_set_dirty(struct sway_node *node) {
	if (node->dirty || node->destroying) {
		return;
	}
	node->dirty = true;
	list_add(server.dirty_nodes, node);
}

bool node_is_view(struct sway_node *node) {
	return node->type == N_CONTAINER && node->sway_container->view;
}

char *node_get_name(struct sway_node *node) {
	switch (node->type) {
	case N_ROOT:
		return "root";
	case N_OUTPUT:
		return node->sway_output->wlr_output->name;
	case N_WORKSPACE:
		return node->sway_workspace->name;
	case N_CONTAINER:
		return node->sway_container->title;
	case N_LAYER_SURFACE:
		return node->sway_layer_surface->layer_surface->namespace;
	case N_LAYER_POPUP:
		return node->sway_layer_popup->toplevel->layer_surface->namespace;
	}
	return NULL;
}

void node_get_box(struct sway_node *node, struct wlr_box *box) {
	switch (node->type) {
	case N_ROOT:
		root_get_box(root, box);
		break;
	case N_OUTPUT:
		output_get_box(node->sway_output, box);
		break;
	case N_WORKSPACE:
		workspace_get_box(node->sway_workspace, box);
		break;
	case N_CONTAINER:
		container_get_box(node->sway_container, box);
		break;
	case N_LAYER_SURFACE:
		layer_surface_get_box(node->sway_layer_surface, box);
		break;
	case N_LAYER_POPUP:
		layer_popup_get_box(node->sway_layer_popup, box);
		break;
	}
}

struct sway_output *node_get_output(struct sway_node *node) {
	switch (node->type) {
	case N_CONTAINER: {
		struct sway_workspace *ws = node->sway_container->pending.workspace;
		return ws ? ws->output : NULL;
    }
	case N_WORKSPACE:
		return node->sway_workspace->output;
	case N_OUTPUT:
		return node->sway_output;
	case N_ROOT:
		return NULL;
	case N_LAYER_SURFACE:
		return node->sway_layer_surface->output;
	case N_LAYER_POPUP:
		return node->sway_layer_popup->toplevel->output;
	}
	return NULL;
}

enum sway_container_layout node_get_layout(struct sway_node *node) {
	switch (node->type) {
	case N_CONTAINER:
		return node->sway_container->pending.layout;
	case N_WORKSPACE:
		return layout_modifiers_get_mode(node->sway_workspace);
	case N_OUTPUT:
	case N_ROOT:
	case N_LAYER_SURFACE:
	case N_LAYER_POPUP:
		return L_NONE;
	}
	return L_NONE;
}

struct sway_node *node_get_parent(struct sway_node *node) {
	switch (node->type) {
	case N_CONTAINER: {
			struct sway_container *con = node->sway_container;
			if (con->pending.parent) {
				return &con->pending.parent->node;
			}
			if (con->pending.workspace) {
				return &con->pending.workspace->node;
			}
		}
		return NULL;
	case N_WORKSPACE: {
			struct sway_workspace *ws = node->sway_workspace;
			if (ws->output) {
				return &ws->output->node;
			}
		}
		return NULL;
	case N_OUTPUT:
		return &root->node;
	case N_ROOT:
		return NULL;
	case N_LAYER_SURFACE:
		return NULL;
	case N_LAYER_POPUP:
		return NULL;
	}
	return NULL;
}

list_t *node_get_children(struct sway_node *node) {
	switch (node->type) {
	case N_CONTAINER:
		return node->sway_container->pending.children;
	case N_WORKSPACE:
		return node->sway_workspace->tiling;
	case N_OUTPUT:
	case N_ROOT:
		return NULL;
	case N_LAYER_SURFACE:
	case N_LAYER_POPUP:
		return NULL;
	}
	return NULL;
}

bool node_has_ancestor(struct sway_node *node, struct sway_node *ancestor) {
	if (ancestor->type == N_ROOT && node->type == N_CONTAINER &&
			node->sway_container->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		return true;
	}
	struct sway_node *parent = node_get_parent(node);
	while (parent) {
		if (parent == ancestor) {
			return true;
		}
		if (ancestor->type == N_ROOT && parent->type == N_CONTAINER &&
				parent->sway_container->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
			return true;
		}
		parent = node_get_parent(parent);
	}
	return false;
}

void scene_node_disown_children(struct wlr_scene_tree *tree) {
	// this function can be called as part of destruction code that will be invoked
	// upon an allocation failure. Let's not crash on NULL due to an allocation error.
	if (!tree) {
		return;
	}

	struct wlr_scene_node *child, *tmp_child;
	wl_list_for_each_safe(child, tmp_child, &tree->children, link) {
		wlr_scene_node_reparent(child, root->staging);
	}
}

struct wlr_scene_tree *alloc_scene_tree(struct wlr_scene_tree *parent,
		bool *failed) {
	// fallthrough
	if (*failed) {
		return NULL;
	}

	struct wlr_scene_tree *tree = wlr_scene_tree_create(parent);
	if (!tree) {
		sway_log(SWAY_ERROR, "Failed to allocate a scene node");
		*failed = true;
	}

	return tree;
}

void node_set_focus_warp(struct sway_node *node, enum sway_node_focus_warp warp) {
	node->focus_warp = warp;
	if (warp != FOCUS_WARP_NONE) {
		// Cursor warps at the end of a transaction, so make sure there is one
		node_set_dirty(node);
	}
}

enum sway_node_focus_warp node_get_focus_warp(struct sway_node *node) {
	return node->focus_warp;
}

void node_ref(struct sway_node *node) {
	++node->refs;
}

void node_unref(struct sway_node *node) {
	if (!sway_assert(node->refs > 0, "Node without references")) {
		return;
	}
	if (--node->refs > 0 || !node->destroying || node->dirty) {
		return;
	}
	switch (node->type) {
	case N_ROOT:
		sway_assert(false, "Never reached");
		break;
	case N_LAYER_SURFACE:
		layer_surface_destroy(node->sway_layer_surface);
		break;
	case N_LAYER_POPUP:
		layer_popup_destroy(node->sway_layer_popup);
		break;
	case N_OUTPUT:
		output_destroy(node->sway_output);
		break;
	case N_WORKSPACE:
		workspace_destroy(node->sway_workspace);
		break;
	case N_CONTAINER:
		container_destroy(node->sway_container);
		break;
	}
}
