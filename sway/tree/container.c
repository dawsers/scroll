#include <assert.h>
#include <drm_fourcc.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_subcompositor.h>
#include "sway/config.h"
#include "sway/desktop/transaction.h"
#include "sway/desktop/animate.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/ipc-server.h"
#include "sway/scene_descriptor.h"
#include "sway/sway_text_node.h"
#include "sway/output.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/node.h"
#include "sway/tree/tiler.h"
#include "sway/tree/virtual_output.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/xdg_decoration.h"
#include "sway/log.h"
#include "list.h"
#include "pango.h"
#include "stringop.h"

static struct wlr_scene_decoration *alloc_decoration_node(struct wlr_scene_tree *parent,
		struct sway_view *view, bool *failed) {
	if (*failed) {
		return NULL;
	}

	// just pass in random values. These will be overwritten when
	// they need to be used.
	struct wlr_scene_decoration *decoration = wlr_scene_decoration_create(parent, view, 0, 0);
	if (!decoration) {
		sway_log(SWAY_ERROR, "Failed to allocate a wlr_scene_decoration");
		*failed = true;
	}
	return decoration;
}

static void container_init_animation_variables(struct sway_container *con) {
	animated_variable_init(&con->animation.x, server.animation_manager, con->current.x,
		ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&con->animation.y, server.animation_manager, con->current.y,
		ANIMATED_VARIABLE_POSITION);
	animated_variable_init(&con->animation.w, server.animation_manager, con->current.width,
		ANIMATED_VARIABLE_SIZE);
	animated_variable_init(&con->animation.h, server.animation_manager, con->current.height,
		ANIMATED_VARIABLE_SIZE);
	animated_variable_init(&con->animation.a, server.animation_manager, con->current.alpha,
		ANIMATED_VARIABLE_FADE);
	animated_variable_init(&con->animation.crossfade, server.animation_manager, 0.0,
		ANIMATED_VARIABLE_FADE);
}

static void container_release_animation_variables(struct sway_container *con) {
	animated_variable_release(&con->animation.x);
	animated_variable_release(&con->animation.y);
	animated_variable_release(&con->animation.w);
	animated_variable_release(&con->animation.h);
	animated_variable_release(&con->animation.a);
	animated_variable_release(&con->animation.crossfade);
}

struct sway_container *container_create(struct sway_view *view) {
	struct sway_container *c = calloc(1, sizeof(struct sway_container));
	if (!c) {
		sway_log(SWAY_ERROR, "Unable to allocate sway_container");
		return NULL;
	}
	node_init(&c->node, N_CONTAINER, c);

	// Container tree structure
	// - scene tree
	//   - decoration
	//     - title bar
	//       - title text
	//       - marks text
	//     - full
	//     - content_tree (we put the content node here so when we disable the
	//       decoration everything gets disabled. We only render the content iff there
	//       is a decoration as well)
	//     - buffer used for output enter/leave events for foreign_toplevel
	//   - jump
	//     - text
	bool failed = false;
	c->scene_tree = alloc_scene_tree(root->staging, &failed);

	c->decoration.tree = alloc_scene_tree(c->scene_tree, &failed);
	c->title_bar.tree = alloc_scene_tree(c->decoration.tree, &failed);
	c->content_tree = alloc_scene_tree(c->decoration.tree, &failed);

	c->jump.text = NULL;
	c->jump.label = NULL;
	c->jump.tree = alloc_scene_tree(c->scene_tree, &failed);
	wlr_scene_node_set_enabled(&c->jump.tree->node, false);
	c->jump.id = -1;

	if (view) {
		// only containers with views can have borders
		c->decoration.full = alloc_decoration_node(c->decoration.tree, view, &failed);
		c->shadow = wlr_scene_shadow_create(c->decoration.tree, c->decoration.full);
		wlr_scene_node_set_enabled(&c->shadow->node, false);
		// We set the title bar at the top and the shadow at the bottom
		wlr_scene_node_lower_to_bottom(&c->shadow->node);
		wlr_scene_node_raise_to_top(&c->title_bar.tree->node);
		if (!failed) {
			c->blur = wlr_scene_blur_create(c->decoration.tree, c->decoration.full, 0, 0);
			if (c->blur) {
				wlr_scene_node_set_enabled(&c->blur->node, false);
				// The blur is right above the shadow so it can blur it too
				wlr_scene_node_place_above(&c->blur->node, &c->shadow->node);
			} else {
				sway_log(SWAY_ERROR, "Failed to allocate a wlr_scene_blur");
				failed = true;
			}
		}
	}

	if (!failed && !scene_descriptor_assign(&c->scene_tree->node,
			SWAY_SCENE_DESC_CONTAINER, c)) {
		failed = true;
	}

	if (failed) {
		wlr_scene_node_destroy(&c->scene_tree->node);
		node_map_remove(&c->node);
		free(c);
		return NULL;
	}

	if (!view) {
		c->pending.children = create_list();
		c->current.children = create_list();
	}

	c->pending.layout = L_NONE;
	c->view = view;
	if (view) {
		++view->ncontainers;
	}
	c->current.alpha = c->pending.alpha = 1.0f;
	container_init_animation_variables(c);
	c->marks = create_list();
	c->toggle_size.single = false;
	c->toggle_size.state = TOGGLE_STATE_NONE;
	c->fullscreen = false;

	wl_signal_init(&c->events.destroy);
	wl_signal_emit_mutable(&root->events.new_node, &c->node);

	container_update(c);

	return c;
}

static bool container_is_focused(struct sway_container *con, void *data) {
	return con->current.focused;
}

static bool container_has_focused_child(struct sway_container *con) {
	return container_find_child(con, container_is_focused, NULL);
}

static bool container_is_current_parent_focused(struct sway_container *con) {
	if (con->current.parent) {
		struct sway_container *parent = con->current.parent;
		return parent->current.focused || container_is_current_parent_focused(parent);
	} else if (con->current.workspace) {
		struct sway_workspace *ws = con->current.workspace;
		return ws->current.focused;
	}

	return false;
}

static struct border_colors *container_get_current_colors(
		struct sway_container *con) {
	struct border_colors *colors;

	bool urgent = con->view ?
		view_is_urgent(con->view) : container_has_urgent_child(con);

	struct sway_workspace *workspace = con->pending.workspace;
	bool pinned = false;
	if (workspace) {
		if (layout_pin_enabled(workspace)) {
			pinned = layout_pin_get_container(workspace) == container_toplevel_ancestor(con);
		}
	}

	struct sway_container *active_child;

	if (con->current.parent) {
		active_child = con->current.parent->current.focused_inactive_child;
	} else if (con->current.workspace) {
		active_child = con->current.workspace->current.focused_inactive_child;
	} else {
		active_child = NULL;
	}

	if (urgent) {
		colors = &config->border_colors.urgent;
	} else if (layout_selection_enabled(con)) {
		if (con->current.focused || container_is_current_parent_focused(con)) {
			colors = &config->border_colors.selected_focused;
		} else {
			colors = &config->border_colors.selected;
		}
	} else if (pinned) {
		if (con->current.focused || container_is_current_parent_focused(con)) {
			colors = &config->border_colors.pinned_focused;
		} else {
			colors = &config->border_colors.pinned;
		}
	} else if (container_is_sticky_or_child(con)) {
		if (con->current.focused || container_is_current_parent_focused(con)) {
			colors = &config->border_colors.sticky_focused;
		} else {
			colors = &config->border_colors.sticky;
		}
	} else if (con->current.focused || container_is_current_parent_focused(con)) {
		colors = &config->border_colors.focused;
	} else if (config->has_focused_tab_title && container_has_focused_child(con)) {
		colors = &config->border_colors.focused_tab_title;
	} else if (con == active_child) {
		colors = &config->border_colors.focused_inactive;
	} else {
		colors = &config->border_colors.unfocused;
	}

	return colors;
}

static bool container_is_current_floating(struct sway_container *container) {
	if (!container->current.parent && container->current.workspace &&
			list_find(container->current.workspace->floating, container) != -1) {
		return true;
	}
	if (container->scratchpad) {
		return true;
	}
	return false;
}

// scene border wants premultiplied colors
static void scene_border_set_colors(struct wlr_scene_decoration *decoration,
		const float top[4], const float bottom[4], const float left[4],
		const float right[4], float opacity) {
	if (!decoration->border) {
		return;
	}
	const float pre_top[] = {
		top[0] * top[3] * opacity,
		top[1] * top[3] * opacity,
		top[2] * top[3] * opacity,
		top[3] * opacity,
	};
	const float pre_bottom[] = {
		bottom[0] * bottom[3] * opacity,
		bottom[1] * bottom[3] * opacity,
		bottom[2] * bottom[3] * opacity,
		bottom[3] * opacity,
	};
	const float pre_left[] = {
		left[0] * left[3] * opacity,
		left[1] * left[3] * opacity,
		left[2] * left[3] * opacity,
		left[3] * opacity,
	};
	const float pre_right[] = {
		right[0] * right[3] * opacity,
		right[1] * right[3] * opacity,
		right[2] * right[3] * opacity,
		right[3] * opacity,
	};

	wlr_scene_decoration_set_border_color(decoration, pre_top, pre_bottom, pre_left, pre_right);
}

void container_update(struct sway_container *con) {
	struct border_colors *colors = container_get_current_colors(con);
	float alpha = con->pending.alpha;

	const float transparent[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	float top[4], bottom[4], left[4], right[4], title_border[4];
	memcpy(top, con->pending.border_top ? colors->child_border : transparent, sizeof(top));
	memcpy(bottom, con->pending.border_bottom ? colors->child_border : transparent, sizeof(bottom));
	memcpy(left, con->pending.border_left ? colors->child_border : transparent, sizeof(left));
	memcpy(right, con->pending.border_right ? colors->child_border : transparent, sizeof(right));
	memcpy(title_border, colors->border, sizeof(title_border));

	if (!container_is_current_floating(con)) {
		struct sway_workspace *workspace = con->current.workspace;
		if (workspace && con->current.focused) {
			enum sway_container_layout mode = layout_modifiers_get_mode(workspace);
			struct sway_container *parent = con->pending.parent;
			if (layout_container_is_split(parent)) {
				mode = parent->pending.layout;
			}
			enum sway_layout_insert insert = layout_modifiers_get_insert(workspace);
			if (con->view && tiler_is_auto(con)) {
				const enum wlr_edges edge = tiler_next_edge(con);
				mode = edge & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT) ? L_HORIZ : L_VERT;
				insert = edge & (WLR_EDGE_LEFT | WLR_EDGE_TOP) ? INSERT_BEFORE : INSERT_AFTER;
			}
			switch (insert) {
			case INSERT_BEFORE:
			case INSERT_BEGINNING:
				if (mode == L_HORIZ) {
					memcpy(left, con->pending.border_left ? colors->indicator : transparent, sizeof(left));
				} else if (mode == L_VERT) {
					memcpy(top, con->pending.border_top ? colors->indicator : transparent, sizeof(top));
					memcpy(title_border, colors->indicator, sizeof(title_border));
				}
				break;
			case INSERT_AFTER:
			case INSERT_END:
				if (mode == L_HORIZ) {
					memcpy(right, con->pending.border_right ? colors->indicator : transparent, sizeof(right));
				} else if (mode == L_VERT) {
					memcpy(bottom, con->pending.border_bottom ? colors->indicator : transparent, sizeof(bottom));
				}
				break;
			default:
				break;
			}
		}
	}

	if (con->view) {
		bool border = con->pending.border != B_NONE && con->pending.border_thickness > 0 &&
			con->pending.border != B_CSD;
		wlr_scene_decoration_set_border_enable(con->decoration.full, border);
		scene_border_set_colors(con->decoration.full, top, bottom, left, right, alpha);
		if (con->pending.decoration.dim && !(con->current.focused || container_is_current_parent_focused(con))) {
			// scene decoration needs premultiplied colors
			const float dim_alpha = con->pending.decoration.dim_color_a;
			float color[4] = {
				con->pending.decoration.dim_color_r * dim_alpha,
				con->pending.decoration.dim_color_g * dim_alpha,
				con->pending.decoration.dim_color_b * dim_alpha,
				dim_alpha
			};
			wlr_scene_decoration_set_dimming(con->decoration.full, con->pending.decoration.dim, color);
		} else {
			wlr_scene_decoration_set_dimming(con->decoration.full, false, transparent);
		}
	}

	if (con->title_bar.title_text) {
		sway_text_node_set_color(con->title_bar.title_text, colors->text);
		sway_text_node_set_background(con->title_bar.title_text, colors->background);
	}

	if (con->title_bar.marks_text) {
		sway_text_node_set_color(con->title_bar.marks_text, colors->text);
		sway_text_node_set_background(con->title_bar.marks_text, colors->background);
	}
	if (con->decoration.full) {
		const float premultiplied[] = {
			colors->background[0] * colors->background[3] * alpha,
			colors->background[1] * colors->background[3] * alpha,
			colors->background[2] * colors->background[3] * alpha,
			colors->background[3] * alpha,
		};
		wlr_scene_decoration_set_title_bar_color(con->decoration.full, premultiplied);
	}
}

void container_update_itself_and_parents(struct sway_container *con) {
	container_update(con);

	if (con->current.parent) {
		container_update_itself_and_parents(con->current.parent);
	}
}

void container_arrange_title_bar(struct sway_container *con) {
	if (con->pending.border != B_NORMAL) {
		return;
	}

	enum alignment title_align = config->title_align;
	int marks_buffer_width = 0;
	double width = con->title_width;
	int height = container_titlebar_height();

	struct sway_workspace *workspace = con->pending.workspace;
	double scale = workspace ? (layout_scale_enabled(workspace) ? layout_scale_get(workspace) : 1.0) : 1.0;

	if (con->title_bar.marks_text) {
		struct sway_text_node *node = con->title_bar.marks_text;
		marks_buffer_width = node->width;

		double h_padding;
		if (title_align == ALIGN_RIGHT) {
			h_padding = config->titlebar_h_padding;
		} else {
			h_padding = width - config->titlebar_h_padding - marks_buffer_width;
		}

		h_padding = fmax(h_padding, config->titlebar_h_padding);

		double alloc_width = fmin(node->width,
			width - h_padding - config->titlebar_h_padding);
		alloc_width = fmax(alloc_width, 0.0);

		sway_text_node_set_max_width(node, round(alloc_width));
		wlr_scene_node_set_position(node->node,
			scale * h_padding, scale * (height - node->height) * 0.5);
		sway_text_node_scale(node, scale);
	}

	if (con->title_bar.title_text) {
		struct sway_text_node *node = con->title_bar.title_text;

		double h_padding;
		if (title_align == ALIGN_RIGHT) {
			h_padding = width - config->titlebar_h_padding - node->width;
		} else if (title_align == ALIGN_CENTER) {
			h_padding = (width - marks_buffer_width - node->width) * 0.5;
		} else {
			h_padding = config->titlebar_h_padding;
		}

		h_padding = fmax(h_padding, config->titlebar_h_padding);

		double alloc_width = fmin(node->width,
			width - h_padding - config->titlebar_h_padding);
		alloc_width = fmax(alloc_width, 0.0);

		sway_text_node_set_max_width(node, round(alloc_width));
		wlr_scene_node_set_position(node->node,
			scale * h_padding, scale * (height - node->height) * 0.5);
		sway_text_node_scale(node, scale);
	}

	if (width <= 0 || height <= 0) {
		return;
	}

	wlr_scene_decoration_set_title_bar(con->decoration.full, true,
		container_snap_length(con, scale * height), scale * config->titlebar_border_radius);

	container_update(con);
}

void container_update_marks(struct sway_container *con) {
	char *buffer = NULL;

	if (config->show_marks && con->marks->length) {
		size_t len = 0;
		for (int i = 0; i < con->marks->length; ++i) {
			char *mark = con->marks->items[i];
			if (mark[0] != '_') {
				len += strlen(mark) + 2;
			}
		}
		buffer = calloc(len + 1, 1);
		char *part = malloc(len + 1);

		if (!sway_assert(buffer && part, "Unable to allocate memory")) {
			free(buffer);
			return;
		}

		for (int i = 0; i < con->marks->length; ++i) {
			char *mark = con->marks->items[i];
			if (mark[0] != '_') {
				snprintf(part, len + 1, "[%s]", mark);
				strcat(buffer, part);
			}
		}
		free(part);
	}

	if (!buffer) {
		if (con->title_bar.marks_text) {
			wlr_scene_node_destroy(con->title_bar.marks_text->node);
			con->title_bar.marks_text = NULL;
		}
	} else if (!con->title_bar.marks_text) {
		struct border_colors *colors = container_get_current_colors(con);

		con->title_bar.marks_text = sway_text_node_create(con->title_bar.tree,
			buffer, colors->text, false);
	} else {
		sway_text_node_set_text(con->title_bar.marks_text, buffer);
	}

	container_arrange_title_bar(con);
	free(buffer);
}

void container_update_title_text(struct sway_container *con) {
	if (!con->current.formatted_title || !*con->current.formatted_title) {
		if (con->title_bar.title_text) {
			wlr_scene_node_destroy(con->title_bar.title_text->node);
			con->title_bar.title_text = NULL;
		}
		return;
	}

	if (!con->title_bar.title_text) {
		struct border_colors *colors = container_get_current_colors(con);
		con->title_bar.title_text = sway_text_node_create(con->title_bar.tree,
			con->current.formatted_title, colors->text, config->pango_markup);
	} else {
		sway_text_node_set_text(con->title_bar.title_text,
			con->current.formatted_title);
	}
}

void container_update_title_bar(struct sway_container *con) {
	if (con->title_bar.title_text) {
		wlr_scene_node_destroy(con->title_bar.title_text->node);
		con->title_bar.title_text = NULL;
	}

	if (con->current.formatted_title && *con->current.formatted_title) {
		struct border_colors *colors = container_get_current_colors(con);
		con->title_bar.title_text = sway_text_node_create(con->title_bar.tree,
			con->current.formatted_title, colors->text, config->pango_markup);
	}

	// we always have to remake these text buffers completely for text font
	// changes etc...
	if (con->title_bar.marks_text) {
		wlr_scene_node_destroy(con->title_bar.marks_text->node);
		con->title_bar.marks_text = NULL;
	}

	container_update_marks(con);
	container_arrange_title_bar(con);
}

void container_destroy(struct sway_container *con) {
	if (!sway_assert(con->node.destroying,
				"Tried to free container which wasn't marked as destroying")) {
		return;
	}
	if (!sway_assert(con->node.refs == 0, "Tried to free container "
				"which is still referenced")) {
		return;
	}
	container_release_animation_variables(con);
	node_map_remove(&con->node);
	free(con->title);
	free(con->pending.formatted_title);
	free(con->current.formatted_title);
	free(con->title_format);
	list_free(con->pending.children);
	list_free(con->current.children);

	list_free_items_and_destroy(con->marks);

	struct sway_view *view = con->view;
	if (view) {
		if (view->container == con) {
			view->container = NULL;
			if (!view->destroying && view->saved_surface_tree) {
				// The view was unmapped, not destroyed, remove fade buffer
				view_remove_saved_buffer(view);
			}
		}
		if (--view->ncontainers == 0 && view->destroying) {
			view_destroy(view);
		}
	}

	scene_node_disown_children(con->content_tree);
	wlr_scene_node_destroy(&con->scene_tree->node);
	// A closing parent was kept alive for the closing animation of a child
	struct sway_container *exiting_parent = con->exiting_parent;
	free(con);
	if (exiting_parent) {
		node_unref(&exiting_parent->node);
	}
}

static void container_dereference_from_layouts(struct sway_container *con) {
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		for (int j = 0; j < output->workspaces->length; ++j) {
			struct sway_workspace *workspace = output->workspaces->items[j];
			if (workspace->layout.overview.fullscreen == con) {
				workspace->layout.overview.fullscreen = NULL;
			}
			if (workspace->layout.pin.container == con) {
				workspace->layout.pin.container = NULL;
			}
			if (workspace->layout.toggle_size.container == con) {
				workspace->layout.toggle_size.container = NULL;
			}
			if (workspace->layout.align_container == con) {
				layout_workspace_set_align(workspace, ALIGN_NONE);
			}
		}
	}
}

void container_begin_destroy(struct sway_container *con) {
	// The workspace must have the fullscreen pointer cleared so that the
	// seat code can find an appropriate new focus.
	if (con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE && con->pending.workspace) {
		con->pending.workspace->fullscreen = NULL;
	}

	container_dereference_from_layouts(con);

	if (con->scratchpad && con->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		container_fullscreen_disable(con);
	}

	wl_signal_emit_mutable(&con->node.events.destroy, &con->node);

	container_end_mouse_operation(con);

	node_set_dirty(&con->node);
	con->node.destroying = true;

	if (con->scratchpad) {
		root_scratchpad_remove_container(con);
	}

	if (con->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		container_fullscreen_disable(con);
	}

	if (con->pending.parent || con->pending.workspace) {
		container_detach(con);
	}
}

void container_reap_empty(struct sway_container *con) {
	if (con->view || con->node.destroying) {
		return;
	}
	struct sway_workspace *ws = con->pending.workspace;
	while (con) {
		if (con->pending.children->length) {
			return;
		}
		struct sway_container *parent = con->pending.parent;
		container_begin_destroy(con);
		con = parent;
	}
	if (ws) {
		workspace_consider_destroy(ws);
	}
}

struct sway_container *container_find_child(struct sway_container *container,
		bool (*test)(struct sway_container *con, void *data), void *data) {
	if (!container->pending.children) {
		return NULL;
	}
	for (int i = 0; i < container->pending.children->length; ++i) {
		struct sway_container *child = container->pending.children->items[i];
		if (test(child, data)) {
			return child;
		}
		struct sway_container *res = container_find_child(child, test, data);
		if (res) {
			return res;
		}
	}
	return NULL;
}

void container_for_each_child(struct sway_container *container,
		void (*f)(struct sway_container *container, void *data),
		void *data) {
	if (container->pending.children)  {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *child = container->pending.children->items[i];
			f(child, data);
			container_for_each_child(child, f, data);
		}
	}
}

struct sway_container *container_obstructing_fullscreen_container(struct sway_container *container)
{
	struct sway_workspace *workspace = container->pending.workspace;

	if (workspace && workspace->fullscreen && !container_is_fullscreen_or_child(container)) {
		if (container_is_transient_for(container, workspace->fullscreen)) {
			return NULL;
		}
		return workspace->fullscreen;
	}

	struct sway_container *fullscreen_global = root->fullscreen_global;
	if (fullscreen_global && container != fullscreen_global && !container_has_ancestor(container, fullscreen_global)) {
		if (container_is_transient_for(container, fullscreen_global)) {
			return NULL;
		}
		return fullscreen_global;
	}

	return NULL;
}

bool container_has_ancestor(struct sway_container *descendant,
		struct sway_container *ancestor) {
	while (descendant) {
		descendant = descendant->pending.parent;
		if (descendant == ancestor) {
			return true;
		}
	}
	return false;
}

static char *escape_pango_markup(const char *buffer) {
	size_t length = escape_markup_text(buffer, NULL);
	char *escaped_title = calloc(length + 1, sizeof(char));
	escape_markup_text(buffer, escaped_title);
	return escaped_title;
}

static size_t append_prop(char *buffer, const char *value) {
	if (!value) {
		return 0;
	}
	// If using pango_markup in font, we need to escape all markup chars
	// from values to make sure tags are not inserted by clients
	if (config->pango_markup) {
		char *escaped_value = escape_pango_markup(value);
		lenient_strcat(buffer, escaped_value);
		size_t len = strlen(escaped_value);
		free(escaped_value);
		return len;
	} else {
		lenient_strcat(buffer, value);
		return strlen(value);
	}
}

/**
 * Calculate and return the length of the formatted title.
 * If buffer is not NULL, also populate the buffer with the formatted title.
 */
size_t parse_title_format(struct sway_container *container, char *buffer) {
	if (!container->title_format || strcmp(container->title_format, "%title") == 0) {
		if (container->view) {
			return append_prop(buffer, view_get_title(container->view));
		} else {
			return container_build_representation(container->pending.layout, container->pending.children, buffer);
		}
	}

	size_t len = 0;
	char *format = container->title_format;
	char *next = strchr(format, '%');
	while (next) {
		// Copy everything up to the %
		lenient_strncat(buffer, format, next - format);
		len += next - format;
		format = next;

		if (has_prefix(next, "%title")) {
			if (container->view) {
				len += append_prop(buffer, view_get_title(container->view));
			} else {
				len += container_build_representation(container->pending.layout, container->pending.children, buffer);
			}
			format += strlen("%title");
		} else if (container->view) {
			if (has_prefix(next, "%app_id")) {
				len += append_prop(buffer, view_get_app_id(container->view));
				format += strlen("%app_id");
			} else if (has_prefix(next, "%class")) {
				len += append_prop(buffer, view_get_class(container->view));
				format += strlen("%class");
			} else if (has_prefix(next, "%instance")) {
				len += append_prop(buffer, view_get_instance(container->view));
				format += strlen("%instance");
			} else if (has_prefix(next, "%shell")) {
				len += append_prop(buffer, view_get_shell(container->view));
				format += strlen("%shell");
			} else if (has_prefix(next, "%sandbox_engine")) {
				len += append_prop(buffer, view_get_sandbox_engine(container->view));
				format += strlen("%sandbox_engine");
			} else if (has_prefix(next, "%sandbox_app_id")) {
				len += append_prop(buffer, view_get_sandbox_app_id(container->view));
				format += strlen("%sandbox_app_id");
			} else if (has_prefix(next, "%sandbox_instance_id")) {
				len += append_prop(buffer, view_get_sandbox_instance_id(container->view));
				format += strlen("%sandbox_instance_id");
			} else {
				lenient_strcat(buffer, "%");
				++format;
				++len;
			}
		} else {
			lenient_strcat(buffer, "%");
			++format;
			++len;
		}
		next = strchr(format, '%');
	}
	lenient_strcat(buffer, format);
	len += strlen(format);

	return len;
}

/**
 * Calculate and return the length of the tree representation.
 * An example tree representation is: V[Terminal, Firefox]
 * If buffer is not NULL, also populate the buffer with the representation.
 */
size_t container_build_representation(enum sway_container_layout layout,
		list_t *children, char *buffer) {
	size_t len = 2;
	switch (layout) {
	case L_VERT:
		lenient_strcat(buffer, "V[");
		break;
	case L_HORIZ:
		lenient_strcat(buffer, "H[");
		break;
	case L_NONE:
		lenient_strcat(buffer, "D[");
		break;
	}
	for (int i = 0; i < children->length; ++i) {
		if (i != 0) {
			++len;
			lenient_strcat(buffer, " ");
		}
		struct sway_container *child = children->items[i];
		const char *identifier = NULL;
		if (child->view) {
			identifier = view_get_class(child->view);
			if (!identifier) {
				identifier = view_get_app_id(child->view);
			}
		} else {
			identifier = child->pending.formatted_title;
		}
		if (identifier) {
			len += strlen(identifier);
			lenient_strcat(buffer, identifier);
		} else {
			len += strlen("(null)");
			lenient_strcat(buffer, "(null)");
		}
	}
	++len;
	lenient_strcat(buffer, "]");
	return len;
}

void container_update_representation(struct sway_container *con) {
	if (!con->view) {
		size_t len = parse_title_format(con, NULL);
		free(con->pending.formatted_title);
		con->pending.formatted_title = NULL;
		if (len) {
			con->pending.formatted_title = calloc(len + 1, sizeof(char));
			if (!sway_assert(con->pending.formatted_title,
						"Unable to allocate title string")) {
				return;
			}
			parse_title_format(con, con->pending.formatted_title);
		}
		node_set_dirty(&con->node);
	}
	if (con->pending.parent) {
		container_update_representation(con->pending.parent);
	} else if (con->pending.workspace) {
		workspace_update_representation(con->pending.workspace);
	}
}

size_t container_titlebar_height(void) {
	return config->font_height + config->titlebar_v_padding * 2;
}

double container_snap_length(struct sway_container *con, double length) {
	struct sway_workspace *ws = con->pending.workspace;
	return output_snap_length(ws ? ws->output : NULL, length);
}

void floating_calculate_constraints(int *min_width, int *max_width,
		int *min_height, int *max_height) {
	if (config->floating_minimum_width == -1) { // no minimum
		*min_width = 0;
	} else if (config->floating_minimum_width == 0) { // automatic
		*min_width = 75;
	} else {
		*min_width = config->floating_minimum_width;
	}

	if (config->floating_minimum_height == -1) { // no minimum
		*min_height = 0;
	} else if (config->floating_minimum_height == 0) { // automatic
		*min_height = 50;
	} else {
		*min_height = config->floating_minimum_height;
	}

	struct wlr_box box;
	wlr_output_layout_get_box(root->output_layout, NULL, &box);

	if (config->floating_maximum_width == -1) { // no maximum
		*max_width = INT_MAX;
	} else if (config->floating_maximum_width == 0) { // automatic
		*max_width = box.width;
	} else {
		*max_width = config->floating_maximum_width;
	}

	if (config->floating_maximum_height == -1) { // no maximum
		*max_height = INT_MAX;
	} else if (config->floating_maximum_height == 0) { // automatic
		*max_height = box.height;
	} else {
		*max_height = config->floating_maximum_height;
	}

}

void floating_fix_coordinates(struct sway_container *con,
		const struct wlr_fbox *old, const struct wlr_fbox *new) {
	if (!old->width || !old->height) {
		// Fall back to centering on the workspace.
		container_floating_move_to_center(con);
	} else {
		double rel_x = con->pending.x - old->x + (con->pending.width / 2);
		double rel_y = con->pending.y - old->y + (con->pending.height / 2);

		con->pending.x = new->x + (rel_x * new->width) / old->width - (con->pending.width / 2);
		con->pending.y = new->y + (rel_y * new->height) / old->height - (con->pending.height / 2);

		sway_log(SWAY_DEBUG, "Transformed container %p to coords (%f, %f)", con, con->pending.x, con->pending.y);
	}
}

static void floating_natural_resize(struct sway_container *con) {
	int min_width, max_width, min_height, max_height;
	floating_calculate_constraints(&min_width, &max_width,
			&min_height, &max_height);
	if (!con->view) {
		con->pending.width = fmax(min_width, fmin(con->pending.width, max_width));
		con->pending.height = fmax(min_height, fmin(con->pending.height, max_height));
	} else {
		struct sway_view *view = con->view;
		con->pending.content_width = fmax(
			ceil(view_layout_to_surface(view, min_width)),
			fmin(view->natural_width, floor(view_layout_to_surface(view, max_width))));
		con->pending.content_height = fmax(
			ceil(view_layout_to_surface(view, min_height)),
			fmin(view->natural_height, floor(view_layout_to_surface(view, max_height))));
		container_set_geometry_from_content(con);
	}
}

static void floating_workspace_box(struct sway_container *con, struct wlr_fbox *box) {
	struct sway_workspace *ws = con->pending.workspace;
	*box = (struct wlr_fbox){ ws->x, ws->y, ws->width, ws->height };
	layout_floating_box_from_global(con, box);
}

static void floating_centered_position(struct sway_container *con,
		const struct wlr_box *output_box, double *x, double *y) {
	const double width = con->view ?
		view_surface_to_layout(con->view, con->pending.content_width) : con->pending.width;
	const double height = con->view ?
		view_surface_to_layout(con->view, con->pending.content_height) : con->pending.height;
	struct wlr_fbox box;
	floating_workspace_box(con, &box);
	if (width > box.width || height > box.height) {
		box = (struct wlr_fbox) {
			output_box->x,
			output_box->y,
			output_box->width,
			output_box->height
		};
		layout_floating_box_from_global(con, &box);
	}
	*x = box.x + (box.width - width) / 2;
	*y = box.y + (box.height - height) / 2;
}

void container_floating_resize_and_center(struct sway_container *con) {
	struct sway_workspace *ws = con->pending.workspace;
	if (!ws) {
		// On scratchpad, just resize
		floating_natural_resize(con);
		return;
	}

	struct wlr_box ob;
	wlr_output_layout_get_box(root->output_layout, ws->output->wlr_output, &ob);
	if (wlr_box_empty(&ob)) {
		// On NOOP output. Will be called again when moved to an output
		con->pending.x = 0;
		con->pending.y = 0;
		con->pending.width = 0;
		con->pending.height = 0;
		return;
	}

	floating_natural_resize(con);
	double x, y;
	floating_centered_position(con, &ob, &x, &y);
	if (!con->view) {
		con->pending.x = x;
		con->pending.y = y;
	} else {
		con->pending.content_x = x;
		con->pending.content_y = y;

		// If the view's border is B_NONE then these properties are ignored.
		con->pending.border_top = con->pending.border_bottom = true;
		con->pending.border_left = con->pending.border_right = true;

		container_set_geometry_from_content(con);
	}
}

void container_floating_resize_in_place(struct sway_container *con) {
	struct sway_workspace *ws = con->pending.workspace;
	struct wlr_box ob = {0};
	if (ws) {
		wlr_output_layout_get_box(root->output_layout, ws->output->wlr_output, &ob);
	}
	if (!wlr_box_empty(&ob)) {
		double x, y;
		floating_centered_position(con, &ob, &x, &y);
		const double dx = x - (con->view ? con->pending.content_x : con->pending.x);
		const double dy = y - (con->view ? con->pending.content_y : con->pending.y);
		if (fabs(dx) >= 1.0 || fabs(dy) >= 1.0) {
			// It was moved from the center, don't center again
			floating_natural_resize(con);
			return;
		}
	}
	container_floating_resize_and_center(con);
}

void container_floating_set_default_size(struct sway_container *con) {
	if (!sway_assert(con->pending.workspace, "Expected a container on a workspace")) {
		return;
	}

	int min_width, max_width, min_height, max_height;
	floating_calculate_constraints(&min_width, &max_width,
			&min_height, &max_height);
	struct wlr_box box;
	workspace_get_box(con->pending.workspace, &box);

	double width = fmax(min_width, fmin(box.width * 0.5, max_width));
	double height = fmax(min_height, fmin(box.height * 0.75, max_height));
	if (!con->view) {
		con->pending.width = width;
		con->pending.height = height;
	} else {
		con->pending.content_width = view_layout_to_surface(con->view, width);
		con->pending.content_height = view_layout_to_surface(con->view, height);
		container_set_geometry_from_content(con);
	}
}


/**
 * Indicate to clients in this container that they are participating in (or
 * have just finished) an interactive resize
 */
void container_set_resizing(struct sway_container *con, bool resizing) {
	if (!con) {
		return;
	}

	if (con->view) {
		if (con->view->impl->set_resizing) {
			con->view->impl->set_resizing(con->view, resizing);
		}
	} else {
		for (int i = 0; i < con->pending.children->length; ++i ) {
			struct sway_container *child = con->pending.children->items[i];
			container_set_resizing(child, resizing);
		}
	}
}

void container_set_floating(struct sway_container *container, bool enable) {
	if (container_is_floating(container) == enable) {
		return;
	}

	// If there is a container in full screen mode in this workspace, disable FS
	if (container->pending.workspace && container->pending.workspace->fullscreen) {
		container_set_fullscreen(container->pending.workspace->fullscreen, FULLSCREEN_NONE);
	}

	struct sway_seat *seat = input_manager_current_seat();
	struct sway_workspace *workspace = container->pending.workspace;
	struct sway_container *focus = seat_get_focused_container(seat);
	bool set_focus = focus == container;

	if (enable) {
		struct sway_container *old_parent = container->pending.parent;
		if (old_parent && layout_selection_enabled(old_parent)) {
			layout_selection_set(container, true);
		}
		layout_leave(container, workspace);
		container_detach(container);
		workspace_add_floating(workspace, container);
		if (container->view) {
			view_set_tiled(container->view, false);
			if (container->view->using_csd) {
				container->saved_border = container->pending.border;
				container->pending.border = B_CSD;
				if (container->view->xdg_decoration) {
					struct sway_xdg_decoration *deco = container->view->xdg_decoration;
					wlr_xdg_toplevel_decoration_v1_set_mode(deco->wlr_xdg_decoration,
							WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
				}
			}
		}
		container_floating_set_default_size(container);
		container_floating_resize_and_center(container);

		// Save new toggle_size sizes in case container was toggled
		container->toggle_size.x = container->pending.x;
		container->toggle_size.y = container->pending.y;
		container->toggle_size.width = container->pending.width;
		container->toggle_size.height = container->pending.height;

		if (layout_overview_workspaces_enabled()) {
			wlr_scene_node_info_set_workspace(&container->scene_tree->node, workspace);
		}

		if (old_parent) {
			if (set_focus) {
				struct sway_node *sibling =	seat_get_focus_inactive(seat, &old_parent->node);
				if (sibling) {
					seat_set_raw_focus(seat, sibling);
				}
				seat_set_raw_focus(seat, &container->node);
			}
			container_reap_empty(old_parent);
		}
	} else {
		// Returning to tiled
		if (container->view) {
			// Store the current size in case the container returns to floating mode
			container->view->natural_width = container->pending.content_width;
			container->view->natural_height = container->pending.content_height;
		}
		if (layout_overview_workspaces_enabled()) {
			wlr_scene_node_info_set_workspace(&container->scene_tree->node, NULL);
		}
		if (container->scratchpad) {
			root_scratchpad_remove_container(container);
		}
		container_detach(container);
		struct sway_container *reference =
			seat_get_focus_inactive_tiling(seat, workspace);
		layout_add_view(workspace, reference, container);
		tiler_placed(container);
		if (container->view) {
			view_set_tiled(container->view, true);
			if (container->view->using_csd) {
				container->pending.border = container->saved_border;
				if (container->view->xdg_decoration) {
					struct sway_xdg_decoration *deco = container->view->xdg_decoration;
					wlr_xdg_toplevel_decoration_v1_set_mode(deco->wlr_xdg_decoration,
							WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
				}
			}
		}
	}

	layout_maximize_if_single(workspace);

	container_end_mouse_operation(container);

	// Update lock status with change to floating/tiled
	layout_locked_refresh(container);

	ipc_event_window(container, "floating");

	layout_toggle_size_change_focus(&container->node, container, workspace);

	// Lua callbacks
	lua_execute_view_float_cbs(container->view);
	transaction_set_animation(ANIMATION_WINDOW_MOVE_FLOAT);
}

void container_set_geometry_from_content(struct sway_container *con) {
	if (!sway_assert(con->view, "Expected a view")) {
		return;
	}
	if (!sway_assert(container_is_floating(con), "Expected a floating view")) {
		return;
	}
	size_t border_width = 0;
	size_t top = 0;

	if (con->pending.border != B_CSD && !con->pending.fullscreen_mode) {
		border_width = con->pending.border_thickness * (con->pending.border != B_NONE);
		top = con->pending.border == B_NORMAL ?
			container_titlebar_height() : 0;
		top += border_width;
	}
	const double border = container_snap_length(con, border_width);
	con->pending.x = con->pending.content_x - border;
	con->pending.y = con->pending.content_y - border -
		container_snap_length(con, top - border_width);
	con->pending.width = view_surface_to_layout(con->view, con->pending.content_width) + border_width * 2;
	con->pending.height = top + border_width + view_surface_to_layout(con->view, con->pending.content_height);
	node_set_dirty(&con->node);
}

bool container_is_floating(struct sway_container *container) {
	if (!container->pending.parent && container->pending.workspace &&
			list_find(container->pending.workspace->floating, container) != -1) {
		return true;
	}
	if (container->scratchpad) {
		return true;
	}
	return false;
}

void container_get_box(struct sway_container *container, struct wlr_box *box) {
	box->x = container->pending.x;
	box->y = container->pending.y;
	box->width = container->pending.width;
	box->height = container->pending.height;
}

static double closest(double a, double b, double target) {
	return fabs(a - target) < fabs(b - target) ? a : b;
}

static double snap_gaps(struct sway_container *container) {
	if (config->snap_border_overlap) {
		return -container->pending.border_thickness;
	} else {
		return config->snap_respect_gaps_inner ? 2 * container->pending.workspace->gaps_inner : 0.0;
	}
}

static bool snap(double fx, double fy, double fw, double fh,
		double cx, double cy, double cw, double ch, double *d,
		int snap_gap, double gaps) {
	if (fy <= cy + ch + snap_gap &&	fy + fh + snap_gap >= cy) {
		bool snap = false;
		double amount = DBL_MAX;
		double diff = cx - fx;
		if (fabs(diff - *d) <= snap_gap) {
			snap = true;
			amount = closest(diff, amount, *d);
		}
		diff += cw;
		if (fabs(diff + gaps - *d) <= snap_gap) {
			snap = true;
			amount = closest(diff + gaps, amount, *d);
		}
		diff = cx - (fx + fw);
		if (fabs(diff - gaps - *d) <= snap_gap) {
			snap = true;
			amount = closest(diff - gaps, amount, *d);
		}
		diff += cw;
		if (fabs(diff - *d) <= snap_gap) {
			snap = true;
			amount = closest(diff, amount, *d);
		}
		if (snap) {
			*d = amount;
		}
		return snap;
	}
	return false;
}

static void container_snap(struct sway_container *floater,
		struct sway_container *container, double x_amount, double y_amount,
		double *dx, double *dy, bool *snap_x, bool *snap_y) {
	if (container->pending.children) {
		for (int i = 0; i < container->pending.children->length; ++i) {
			struct sway_container *con = container->pending.children->items[i];
			container_snap(floater, con, x_amount, y_amount,
				dx, dy, snap_x, snap_y);
		}
		return;
	}

	// The container may be in a different workspace with its own viewport.
	// Convert from its global corrdinates to the layout coordinates of floater
	struct wlr_fbox box;
	layout_container_global_box(container, false, &box);
	struct sway_layout_transform to;
	layout_transform_container_get(floater, false, &to);
	layout_transform_box_inv(&to, &box);

	double d = x_amount;
	if (snap(floater->pending.x, floater->pending.y + y_amount,
			 floater->pending.width, floater->pending.height,
			 box.x, box.y, box.width, box.height,
			 &d, config->snap_window_gap, snap_gaps(container))) {
		*snap_x = true;
		*dx = closest(d, *dx, x_amount);
	}
	d = y_amount;
	if (snap(floater->pending.y, floater->pending.x + x_amount,
			 floater->pending.height, floater->pending.width,
			 box.y, box.x, box.height, box.width,
			 &d, config->snap_window_gap, snap_gaps(container))) {
		*snap_y = true;
		*dy = closest(d, *dy, y_amount);
	}
}

static void container_floating_snap(struct sway_container *floater,
		double *x_amount, double *y_amount) {
	bool snap_x = false, snap_y = false;
	double dx = DBL_MAX, dy = DBL_MAX;
	if (config->snap_workspace_gap > 0) {
		struct sway_workspace *workspace = floater->pending.workspace;
		if (workspace) {
			struct wlr_fbox box;
			floating_workspace_box(floater, &box);
			if (!config->snap_respect_gaps_outer) {
				box.x -= workspace->gaps_outer.left;
				box.y -= workspace->gaps_outer.top;
				box.width += workspace->gaps_outer.left + workspace->gaps_outer.right;
				box.height += workspace->gaps_outer.top + workspace->gaps_outer.bottom;
			}
			const double wx = box.x, wy = box.y, ww = box.width, wh = box.height;
			double d = *x_amount;
			if (snap(floater->pending.x, floater->pending.y + *y_amount,
					 floater->pending.width, floater->pending.height,
					 wx, wy, ww, wh, &d, config->snap_workspace_gap, 0.0)) {
				snap_x = true;
				dx = closest(d, dx, *x_amount);
			}
			d = *y_amount;
			if (snap(floater->pending.y, floater->pending.x + *x_amount,
					 floater->pending.height, floater->pending.width,
					 wy, wx, wh, ww, &d, config->snap_workspace_gap, 0.0)) {
				snap_y = true;
				dy = closest(d, dy, *y_amount);
			}
		}
	}
	if (config->snap_window_gap > 0) {
		for (int i = 0; i < root->outputs->length; ++i) {
			struct sway_output *output = root->outputs->items[i];
			struct sway_workspace *workspace = output->current.active_workspace;
			for (int j = 0; j < workspace->floating->length; ++j) {
				struct sway_container *container = workspace->floating->items[j];
				if (floater == container) {
					continue;
				}
				container_snap(floater, container, *x_amount, *y_amount,
					&dx, &dy, &snap_x, &snap_y);
			}
			for (int j = 0; j < workspace->tiling->length; ++j) {
				struct sway_container *container = workspace->tiling->items[j];
				container_snap(floater, container, *x_amount, *y_amount,
					&dx, &dy, &snap_x, &snap_y);
			}
		}
	}
	if (snap_x) {
		*x_amount = dx;
	}
	if (snap_y) {
		*y_amount = dy;
	}
}

/**
 * Translate the container's position as well as all children.
 */
void container_floating_translate(struct sway_container *con,
		double x_amount, double y_amount, bool snap) {
	if (snap) {
		container_floating_snap(con, &x_amount, &y_amount);
	}
	con->pending.x += x_amount;
	con->pending.y += y_amount;
	con->pending.content_x += x_amount;
	con->pending.content_y += y_amount;

	if (con->pending.children) {
		for (int i = 0; i < con->pending.children->length; ++i) {
			struct sway_container *child = con->pending.children->items[i];
			container_floating_translate(child, x_amount, y_amount, false);
		}
	}

	node_set_dirty(&con->node);
}

/**
 * Choose an output for the floating container's new position.
 *
 * If the center of the container intersects an output then we'll choose that
 * one, otherwise we'll choose whichever output is closest to the container's
 * center.
 */
struct sway_output *container_floating_find_output(struct sway_container *con) {
	// Where its center is on screen
	struct wlr_fbox box;
	layout_container_global_box(con, false, &box);
	double center_x = box.x + box.width / 2;
	double center_y = box.y + box.height / 2;
	layout_overview_workspaces_global_to_screen(con->pending.workspace, &center_x, &center_y);
	struct sway_output *closest_output = NULL;
	double closest_distance = DBL_MAX;
	for (int i = 0; i < root->outputs->length; ++i) {
		struct sway_output *output = root->outputs->items[i];
		struct wlr_box output_box;
		double closest_x, closest_y;
		output_get_box(output, &output_box);
		wlr_box_closest_point(&output_box, center_x, center_y,
				&closest_x, &closest_y);
		double x_dist = closest_x - center_x;
		double y_dist = closest_y - center_y;
		double distance = x_dist * x_dist + y_dist * y_dist;
		if (distance < closest_distance) {
			closest_output = output;
			closest_distance = distance;
		}
	}
	return closest_output;
}

/*
 * Find the workspace containing the center of the floating container.
 *
 * Use this function **only** for cases where the layout is in overview
 * workspaces and/or the physical output is split into virtual outputs.
 */
static struct sway_workspace *container_floating_find_workspace(struct sway_output *output,
		struct sway_container *con) {
	// Where its center is on screen The viewport of its workspace may be panned,
	// and it may be in workspaces overview mode
	struct wlr_fbox box;
	layout_container_global_box(con, false, &box);
	double center_x = box.x + box.width / 2;
	double center_y = box.y + box.height / 2;
	layout_overview_workspaces_global_to_screen(con->pending.workspace, &center_x, &center_y);
	struct sway_workspace *closest_workspace = NULL;
	double closest_distance = DBL_MAX;
	double closest_x, closest_y;
	for (int j = 0; j < output->workspaces->length; ++j) {
		struct sway_workspace *workspace = output->workspaces->items[j];
		struct wlr_box workspace_box;
		if (layout_overview_workspaces_enabled()) {
			workspace_box = (struct wlr_box) {
				.x = output->lx + workspace->jump.x,
				.y = output->ly + workspace->jump.y,
				.width = workspace->jump.width,
				.height = workspace->jump.height
			};
			struct wlr_box *area = workspace_get_output_area(workspace);
			if (area && workspace_is_split_output(workspace)) {
				workspace_box.x += (area->x - output->lx) * workspace->jump.width / output->width;
				workspace_box.y += (area->y - output->ly) * workspace->jump.height / output->height;
				workspace_box.width = workspace->jump.width * area->width / output->width;
				workspace_box.height = workspace->jump.height * area->height / output->height;
			}
		} else {
			// Only the active workspace of a visible virtual output can be
			// the destination of a floating container
			struct sway_virtual_output *vo = workspace->virtual_output;
			if (!vo || !virtual_output_is_visible(vo) ||
					virtual_output_get_active_workspace(vo) != workspace) {
				continue;
			}
			workspace_box = vo->output_area;
		}
		wlr_box_closest_point(&workspace_box, center_x, center_y,
			&closest_x, &closest_y);
		double x_dist = closest_x - center_x;
		double y_dist = closest_y - center_y;
		double distance = x_dist * x_dist + y_dist * y_dist;
		// Prefer the current workspace on an exact center-distance tie,
		// else the first equal-distance workspace in sorted order wins
		// and the window jumps to an unrelated, lower-ordered workspace.
		if (distance < closest_distance ||
				(distance == closest_distance &&
				 workspace == con->pending.workspace)) {
			closest_workspace = workspace;
			closest_distance = distance;
		}
	}
	return closest_workspace;
}

// A point of the container in the layout coordinates of workspace `from`, to
// the ones of workspace `to`, keeping its position on screen
static void floating_rebase_point(struct sway_container *con,
		struct sway_workspace *from, struct sway_workspace *to,
		double *x, double *y) {
	layout_container_layout_to_screen(con, from, false, x, y);
	layout_container_screen_to_layout(con, to, false, x, y);
}

// Move the floating container from the layout coordinates of one workspace
// to the other's, keeping its position on screen
static void container_floating_rebase(struct sway_container *con,
		struct sway_workspace *from, struct sway_workspace *to) {
	if (!from || !to || !from->output || !to->output) {
		return;
	}
	// Keep the center, which decides the output of the container
	const double hw = 0.5 * con->pending.width, hh = 0.5 * con->pending.height;
	double x = con->pending.x + hw, y = con->pending.y + hh;
	floating_rebase_point(con, from, to, &x, &y);
	container_floating_translate(con, x - hw - con->pending.x,
		y - hh - con->pending.y, false);
	// Also the current position, so the animation starts from the right place
	const double chw = 0.5 * con->current.width, chh = 0.5 * con->current.height;
	x = con->current.x + chw;
	y = con->current.y + chh;
	floating_rebase_point(con, from, to, &x, &y);
	con->current.x = x - chw;
	con->current.y = y - chh;
}

void container_floating_keep_place(struct sway_container *con,
		double pan_x, double pan_y) {
	double x, y;
	layout_container_pan_get(con, con->pending.workspace, &x, &y);
	const double dx = pan_x - x, dy = pan_y - y;
	if (con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		con->saved_x += dx;
		con->saved_y += dy;
	} else {
		container_floating_translate(con, dx, dy, false);
		// Update the current position, so the animation starts from the right place
		con->current.x += dx;
		con->current.y += dy;
	}
}

void container_floating_update_workspace(struct sway_container *con) {
	if (!sway_assert(container_is_floating(con),
			"Expected a floating container")) {
		return;
	}
	if (container_is_scratchpad_hidden(con)) {
		return;
	}
	struct sway_workspace *old_workspace = con->pending.workspace;
	struct sway_output *new_output = container_floating_find_output(con);
	if (!sway_assert(new_output, "Unable to find any output")) {
		return;
	}
	struct sway_workspace *new_workspace;
	if (layout_overview_workspaces_enabled() ||
			output_has_multiple_visible_virtual_outputs(new_output)) {
		new_workspace = container_floating_find_workspace(new_output, con);
		if (!sway_assert(new_workspace, "Unable to find any workspace")) {
			return;
		}
	} else {
		new_workspace =	output_get_active_workspace(new_output);
	}
	if (new_workspace && old_workspace != new_workspace &&
			old_workspace != workspace_get_base(new_workspace)) {
		// The workspace transforms are different, update the positions
		container_floating_rebase(con, old_workspace, new_workspace);
		container_detach(con);
		workspace_add_floating(new_workspace, con);
		arrange_workspace(old_workspace);
		arrange_workspace(new_workspace);
		// If the moved container was a visible scratchpad container, then
		// update its transform.
		if (con->scratchpad) {
			struct wlr_box output_box;
			output_get_box(new_workspace->output, &output_box);
			con->transform = output_box;
		}
		// Add the new workspace to the focus stack because for
		// splits and overview workspaces it is not done automatically,
		// as there is no change of output.
		struct sway_seat *seat = input_manager_current_seat();
		struct sway_container *focus = seat_get_focused_container(seat);
		if (focus && (focus == con || container_has_ancestor(focus, con))) {
			seat_set_focus_workspace(seat, new_workspace);
			seat_set_focus_container(seat, focus);
		}
		workspace_detect_urgent(old_workspace);
		workspace_detect_urgent(new_workspace);
		ipc_event_window(con, "move");
	}
}

void container_floating_move_to(struct sway_container *con,
		double lx, double ly, bool snap) {
	if (!sway_assert(container_is_floating(con),
			"Expected a floating container")) {
		return;
	}
	container_floating_translate(con, lx - con->pending.x, ly - con->pending.y, snap);
	// The container can be anywhere in the unbounded canvas, only dragging it
	// or a "move to workspace" command changes workspace.
	if (con->dragging) {
		container_floating_update_workspace(con);
	}
}

void container_floating_set_dragging(struct sway_container *con, bool dragging) {
	if (con->dragging == dragging) {
		return;
	}
	con->dragging = dragging;
	// Remove clip while dragging
	node_set_dirty(&con->node);
}


void container_floating_move_to_center(struct sway_container *con) {
	if (!sway_assert(container_is_floating(con),
			"Expected a floating container")) {
		return;
	}
	struct wlr_fbox vp;
	floating_workspace_box(con, &vp);
	double new_lx = vp.x + (vp.width - con->pending.width) / 2;
	double new_ly = vp.y + (vp.height - con->pending.height) / 2;
	container_floating_translate(con, new_lx - con->pending.x, new_ly - con->pending.y, false);
}

static bool find_urgent_iterator(struct sway_container *con, void *data) {
	return con->view && view_is_urgent(con->view);
}

bool container_has_urgent_child(struct sway_container *container) {
	return container_find_child(container, find_urgent_iterator, NULL);
}

void container_end_mouse_operation(struct sway_container *container) {
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		seatop_unref(seat, container);
	}
}

static void set_fullscreen(struct sway_container *con, bool enable) {
	if (!con->view) {
		return;
	}
	if (con->view->impl->set_fullscreen) {
		con->view->impl->set_fullscreen(con->view, enable);
		if (con->view->foreign_toplevel) {
			wlr_foreign_toplevel_handle_v1_set_fullscreen(
				con->view->foreign_toplevel, enable);
		}
	}
}

static void container_fullscreen_workspace(struct sway_container *con) {
	if (!sway_assert(con->pending.fullscreen_mode == FULLSCREEN_NONE,
				"Expected a non-fullscreen container")) {
		return;
	}

	con->pending.fullscreen_mode = FULLSCREEN_WORKSPACE;
	con->fullscreen = true;

	con->saved_x = con->pending.x;
	con->saved_y = con->pending.y;
	con->saved_width = con->pending.width;
	con->saved_height = con->pending.height;

	if (con->pending.workspace) {
		con->pending.workspace->fullscreen = con;
		struct sway_seat *seat;
		struct sway_workspace *focus_ws;
		wl_list_for_each(seat, &server.input->seats, link) {
			focus_ws = seat_get_focused_workspace(seat);
			if (focus_ws == con->pending.workspace) {
				seat_set_focus_container(seat, con);
			} else {
				struct sway_node *focus =
					seat_get_focus_inactive(seat, &root->node);
				seat_set_raw_focus(seat, &con->node);
				seat_set_raw_focus(seat, focus);
			}
		}
	}

	container_end_mouse_operation(con);
	ipc_event_window(con, "fullscreen_mode");
	transaction_set_animation(ANIMATION_WINDOW_FULLSCREEN);
}

static void container_fullscreen_global(struct sway_container *con) {
	if (!sway_assert(con->pending.fullscreen_mode == FULLSCREEN_NONE,
				"Expected a non-fullscreen container")) {
		return;
	}

	root->fullscreen_global = con;
	con->saved_x = con->pending.x;
	con->saved_y = con->pending.y;
	con->saved_width = con->pending.width;
	con->saved_height = con->pending.height;
	con->pending.fullscreen_mode = FULLSCREEN_GLOBAL;
	con->fullscreen = false;

	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		struct sway_container *focus = seat_get_focused_container(seat);
		if (focus && focus != con) {
			seat_set_focus_container(seat, con);
		}
	}

	container_end_mouse_operation(con);
	ipc_event_window(con, "fullscreen_mode");
	transaction_set_animation(ANIMATION_WINDOW_FULLSCREEN);
}

void container_fullscreen_disable(struct sway_container *con) {
	if (!sway_assert(con->pending.fullscreen_mode != FULLSCREEN_NONE,
				"Expected a fullscreen container")) {
		return;
	}

	con->pending.x = con->saved_x;
	con->pending.y = con->saved_y;
	con->pending.width = con->saved_width;
	con->pending.height = con->saved_height;

	// The saved position of a floating container may come from a different workspace
	const bool recenter = con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE &&
		con->pending.workspace && container_is_floating(con);
	if (con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE) {
		if (con->pending.workspace) {
			con->pending.workspace->fullscreen = NULL;
			// The current state of the workspace points to the container, and
			// the workspace won't be arranged if hidden, so dirty it.
			node_set_dirty(&con->pending.workspace->node);
		}
	} else {
		root->fullscreen_global = NULL;
	}

	// Ensure animation happens by changing the parent's current position too
	if (con->pending.parent) {
		con->pending.parent->current.x = con->current.x;
		con->pending.parent->current.y = con->current.y;
	}

	// If the container was mapped as fullscreen and set as floating by
	// criteria, it needs to be reinitialized as floating to get the proper
	// size and location
	if (container_is_floating(con) && (con->pending.width == 0 || con->pending.height == 0)) {
		container_floating_resize_and_center(con);
	}

	con->pending.fullscreen_mode = FULLSCREEN_NONE;
	if (recenter && !workspace_container_visible(con->pending.workspace, con, false)) {
		container_floating_move_to_center(con);
	}
	container_end_mouse_operation(con);
	ipc_event_window(con, "fullscreen_mode");

	if (con->scratchpad) {
		struct sway_seat *seat;
		wl_list_for_each(seat, &server.input->seats, link) {
			struct sway_container *focus = seat_get_focused_container(seat);
			if (focus == con || container_has_ancestor(focus, con)) {
				seat_set_focus(seat,
						seat_get_focus_inactive(seat, &root->node));
			}
		}
	}
	transaction_set_animation(ANIMATION_WINDOW_FULLSCREEN);
}

void container_set_fullscreen(struct sway_container *con,
		enum sway_fullscreen_mode mode) {
	if (mode != FULLSCREEN_NONE) {
		con = container_get_active_container(con);
		if (!con) {
			return;
		}
	}
	if (con->pending.fullscreen_mode == mode) {
		return;
	}

	animation_end();
	struct sway_workspace *workspace = con->pending.workspace;
	switch (mode) {
	case FULLSCREEN_NONE:
		container_fullscreen_disable(con);
		con->fullscreen = false;
		break;
	case FULLSCREEN_WORKSPACE:
		if (workspace && layout_overview_mode(workspace) == OVERVIEW_DISABLED &&
			!layout_overview_workspaces_enabled()) {
			if (root->fullscreen_global) {
				container_fullscreen_disable(root->fullscreen_global);
			}
			if (con->pending.workspace && con->pending.workspace->fullscreen) {
				container_fullscreen_disable(con->pending.workspace->fullscreen);
			}
			container_fullscreen_workspace(con);
		}
		break;
	case FULLSCREEN_GLOBAL:
		if (workspace && layout_overview_mode(workspace) == OVERVIEW_DISABLED &&
			!layout_overview_workspaces_enabled()) {
			if (root->fullscreen_global) {
				container_fullscreen_disable(root->fullscreen_global);
			}
			if (con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE) {
				container_fullscreen_disable(con);
			}
			if (workspace->fullscreen) {
				container_fullscreen_disable(workspace->fullscreen);
			}
			container_fullscreen_global(con);
		}
		break;
	}
}

// This is only called for fullscreen_move_focus true follow, so disable
// src->fullscreen when needed
void container_pass_fullscreen(struct sway_container *src, struct sway_container *dst) {
	dst = container_get_active_container(dst);
	if (!dst || src->pending.fullscreen_mode == dst->pending.fullscreen_mode) {
		return;
	}
	enum sway_fullscreen_mode mode = src->pending.fullscreen_mode;

	switch (mode) {
	case FULLSCREEN_NONE:
		container_fullscreen_disable(dst);
		break;
	case FULLSCREEN_WORKSPACE:
		if (root->fullscreen_global) {
			container_fullscreen_disable(root->fullscreen_global);
		}
		if (src->pending.workspace && src->pending.workspace->fullscreen) {
			container_fullscreen_disable(src->pending.workspace->fullscreen);
		}
		src->fullscreen = false;
		arrange_root();
		container_fullscreen_workspace(dst);
		arrange_root();
		break;
	case FULLSCREEN_GLOBAL:
		if (root->fullscreen_global) {
			container_fullscreen_disable(root->fullscreen_global);
		}
		if (src->pending.fullscreen_mode == FULLSCREEN_WORKSPACE) {
			container_fullscreen_disable(src);
		}
		arrange_root();
		container_fullscreen_global(dst);
		arrange_root();
		break;
	}
}

void container_set_fullscreen_container(struct sway_container *con,
		enum sway_fullscreen_state mode) {
	con->pending.fullscreen_container = mode;
}

void container_set_fullscreen_application(struct sway_container *con,
		enum sway_fullscreen_state mode) {
	con = container_get_active_container(con);
	if (!con || con->pending.fullscreen_application == mode) {
		return;
	}
	switch (mode) {
	case FULLSCREEN_DISABLED:
		con->pending.fullscreen_application = mode;
		set_fullscreen(con, false);
		break;
	case FULLSCREEN_ENABLED:
		con->pending.fullscreen_application = mode;
		set_fullscreen(con, true);
		break;
	}
}

static void update_ancestors_fullscreen_layout(struct sway_container *parent);

void container_set_fullscreen_layout(struct sway_container *con,
		enum sway_fullscreen_state mode) {
	con = container_get_active_container(con);
	if (!con) {
		return;
	}
	struct sway_workspace *workspace = con->pending.workspace;
	if (!workspace) {
		return;
	}
	if (layout_scale_enabled(workspace)) {
		return;
	}

	container_set_fullscreen_application(con, mode);
	con->pending.fullscreen_layout = mode;
	if (con->pending.parent) {
		node_set_dirty(&con->node);
		update_ancestors_fullscreen_layout(con->pending.parent);
		con = con->pending.parent;
		con->pending.fullscreen_application = mode;
	}
	output_layer_shell_enable(workspace->output,
		mode == FULLSCREEN_ENABLED ? LAYER_SHELL_OVERLAY : LAYER_SHELL_ALL);
	arrange_workspace(workspace);
	node_set_dirty(&workspace->node);
	node_set_dirty(&con->node);
	transaction_set_animation(ANIMATION_WINDOW_FULLSCREEN);
}

void container_handle_fullscreen_request(struct sway_container *con, bool enable) {
	enum sway_fullscreen_request_mode mode = config->fullscreen_on_request;
	// Override the request mode if the container is already in some FS mode
	if (con->pending.fullscreen_mode != FULLSCREEN_NONE ||
		container_is_floating(con)) {
		mode = FULLSCREEN_REQUEST_DEFAULT;
	} else if (con->pending.fullscreen_layout == FULLSCREEN_ENABLED) {
		mode = FULLSCREEN_REQUEST_LAYOUT;
	}
	if (enable) {
		switch (mode) {
		case FULLSCREEN_REQUEST_DEFAULT:
		default:
			// Enable app FS
			container_set_fullscreen_application(con, FULLSCREEN_ENABLED);
			if (con->pending.fullscreen_mode == FULLSCREEN_NONE) {
				container_set_fullscreen(con, enable);
			}
			break;
		case FULLSCREEN_REQUEST_LAYOUT:
			container_set_fullscreen_layout(con, FULLSCREEN_ENABLED);
			break;
		}
	} else {
		switch (mode) {
		case FULLSCREEN_REQUEST_DEFAULT:
		default:
			// Disable app FS
			container_set_fullscreen_application(con, FULLSCREEN_DISABLED);
			if (con->pending.fullscreen_container != FULLSCREEN_ENABLED) {
				container_set_fullscreen(con, enable);
			}
			break;
		case FULLSCREEN_REQUEST_LAYOUT:
			container_set_fullscreen_layout(con, FULLSCREEN_DISABLED);
			break;
		}
	}
}

struct sway_container *container_toplevel_ancestor(
		struct sway_container *container) {
	while (container->pending.parent) {
		container = container->pending.parent;
	}

	return container;
}

bool container_is_floating_or_child(struct sway_container *container) {
	return container_is_floating(container_toplevel_ancestor(container));
}

bool container_is_fullscreen_or_child(struct sway_container *container) {
	do {
		if (container->pending.fullscreen_mode) {
			return true;
		}
		container = container->pending.parent;
	} while (container);

	return false;
}

enum sway_container_layout container_parent_layout(struct sway_container *con) {
	if (con->pending.parent) {
		return con->pending.parent->pending.layout;
	}
	if (con->pending.workspace) {
		return layout_modifiers_get_mode(con->pending.workspace);
	}
	return L_NONE;
}

list_t *container_get_siblings(struct sway_container *container) {
	if (container->pending.parent) {
		return container->pending.parent->pending.children;
	}
	if (!container->pending.workspace) {
		return NULL;
	}
	if (list_find(container->pending.workspace->tiling, container) != -1) {
		return container->pending.workspace->tiling;
	}
	return container->pending.workspace->floating;
}

int container_sibling_index(struct sway_container *child) {
	return list_find(container_get_siblings(child), child);
}

static bool find_fullscreen_workspace(struct sway_container *con, void *data) {
	return con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE;
}

static bool find_fullscreen_global(struct sway_container *con, void *data) {
	return con->pending.fullscreen_mode == FULLSCREEN_GLOBAL;
}

void container_handle_fullscreen_reparent(struct sway_container *con) {
	struct sway_container *fs = NULL;
	// handle fullscreen global container or descendant
	if (con->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		fs = con;
	} else {
		fs = container_find_child(con, find_fullscreen_global, NULL);
	}
	// if the reparented container or descendant is global fullscreen,
	// update the root pointer and disable the previous fullscreen.
	if (fs) {
		if (root->fullscreen_global == fs) {
			return;
		}
		if (root->fullscreen_global) {
			container_fullscreen_disable(root->fullscreen_global);
		}
		root->fullscreen_global = fs;
		arrange_root();
		return;
	}
	// handle fullscreen workspace container or descendant
	if (con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE) {
		fs = con;
	} else {
		fs = container_find_child(con, find_fullscreen_workspace, NULL);
	}
	// if the reparented container or descendant is workspace fullscreen,
	// update the workspace pointer and disable the previous fullscreen.
	if (!fs || !fs->pending.workspace ||
			fs->pending.workspace->fullscreen == fs) {
		return;
	}
	if (fs->pending.workspace->fullscreen) {
		container_fullscreen_disable(fs->pending.workspace->fullscreen);
	}
	fs->pending.workspace->fullscreen = fs;
	arrange_workspace(fs->pending.workspace);
}

static void set_workspace(struct sway_container *container, void *data) {
	container->pending.workspace = container->pending.parent->pending.workspace;
}

void container_insert_update_parent_fullscreen_layout(struct sway_container *parent,
		struct sway_container *child) {
	if (child->pending.fullscreen_layout == FULLSCREEN_ENABLED) {
		for (; parent; parent = parent->pending.parent) {
			parent->pending.fullscreen_layout = FULLSCREEN_ENABLED;
		}
	}
}

static void update_ancestors_fullscreen_layout(struct sway_container *parent) {
	for (; parent; parent = parent->pending.parent) {
		parent->pending.fullscreen_layout = FULLSCREEN_DISABLED;
		list_t *children = parent->pending.children;
		for (int i = 0; i < children->length; ++i) {
			struct sway_container *child = children->items[i];
			if (child->pending.fullscreen_layout == FULLSCREEN_ENABLED) {
				parent->pending.fullscreen_layout = FULLSCREEN_ENABLED;
				break;
			}
		}
	}
}

void container_detach_update_parent_fullscreen_layout(struct sway_container *parent,
		struct sway_container *child) {
	if (child->pending.fullscreen_layout == FULLSCREEN_ENABLED) {
		update_ancestors_fullscreen_layout(parent);
	}
}

void container_insert_child(struct sway_container *parent,
		struct sway_container *child, int i) {
	if (child->pending.workspace) {
		container_detach(child);
	}
	list_insert(parent->pending.children, i, child);
	container_insert_update_parent_fullscreen_layout(parent, child);
	child->pending.parent = parent;
	child->pending.workspace = parent->pending.workspace;
	container_for_each_child(child, set_workspace, NULL);
	container_handle_fullscreen_reparent(child);
	container_update_representation(parent);
}

void container_add_sibling(struct sway_container *fixed,
		struct sway_container *active, bool after) {
	if (active->pending.workspace) {
		container_detach(active);
	}
	list_t *siblings = container_get_siblings(fixed);
	int index = list_find(siblings, fixed);
	list_insert(siblings, index + after, active);
	active->pending.parent = fixed->pending.parent;
	active->pending.workspace = fixed->pending.workspace;
	if (active->pending.parent) {
		container_insert_update_parent_fullscreen_layout(active->pending.parent,
			active);
	}
	container_for_each_child(active, set_workspace, NULL);
	container_handle_fullscreen_reparent(active);
	container_update_representation(active);
}

void container_add_child(struct sway_container *parent,
		struct sway_container *child) {
	if (child->pending.workspace) {
		container_detach(child);
	}
	list_add(parent->pending.children, child);
	container_insert_update_parent_fullscreen_layout(parent, child);
	child->pending.parent = parent;
	child->pending.workspace = parent->pending.workspace;
	container_for_each_child(child, set_workspace, NULL);
	container_handle_fullscreen_reparent(child);
	container_update_representation(parent);
	node_set_dirty(&child->node);
	node_set_dirty(&parent->node);
}

void container_detach(struct sway_container *child) {
	struct sway_workspace *old_workspace = child->pending.workspace;
	if (old_workspace && old_workspace->special) {
		// For workspace_special_close_on_empty
		old_workspace->special_lost_container = true;
	}
	// Clear the workspace's fullscreen pointer if the detached container is the
	// active fullscreen container or an ancestor of it.
	if (old_workspace && old_workspace->fullscreen &&
			(old_workspace->fullscreen == child ||
			container_has_ancestor(old_workspace->fullscreen, child))) {
		old_workspace->fullscreen = NULL;
	}
	// Clear the global fullscreen pointer if the detached container is the
	// active global fullscreen container or an ancestor of it.
	if (root->fullscreen_global &&
			(root->fullscreen_global == child ||
			container_has_ancestor(root->fullscreen_global, child))) {
		root->fullscreen_global = NULL;
	}

	struct sway_container *old_parent = child->pending.parent;
	list_t *siblings = container_get_siblings(child);
	if (siblings) {
		int index = list_find(siblings, child);
		if (index != -1) {
			list_del(siblings, index);
		}
	}
	child->pending.parent = NULL;
	child->pending.workspace = NULL;
	container_for_each_child(child, set_workspace, NULL);

	if (old_parent) {
		container_detach_update_parent_fullscreen_layout(old_parent, child);
		container_update_representation(old_parent);
		node_set_dirty(&old_parent->node);
	} else if (old_workspace) {
		workspace_update_representation(old_workspace);
		node_set_dirty(&old_workspace->node);
	}
	node_set_dirty(&child->node);
}

void container_replace(struct sway_container *container,
		struct sway_container *replacement) {
	enum sway_fullscreen_mode fullscreen = container->pending.fullscreen_mode;
	bool scratchpad = container->scratchpad;
	struct sway_workspace *ws = NULL;
	if (fullscreen != FULLSCREEN_NONE) {
		container_fullscreen_disable(container);
	}
	if (scratchpad) {
		ws = container->pending.workspace;
		root_scratchpad_show(container);
		root_scratchpad_remove_container(container);
	}
	if (container->pending.parent || container->pending.workspace) {
		struct sway_workspace *workspace = container->pending.workspace;
		float width_fraction = container->width_fraction;
		float height_fraction = container->height_fraction;
		container_add_sibling(container, replacement, 1);
		container_detach(container);
		replacement->width_fraction = width_fraction;
		replacement->height_fraction = height_fraction;
		replacement->toggle_size = container->toggle_size;
		if (!replacement->pending.parent) {
			replacement->tiler = container->tiler;
			container->tiler.kind = LAYOUT_UNSET;
		}
		container->toggle_size.state = TOGGLE_STATE_NONE;
		if (workspace && workspace->layout.pin.container == container) {
			workspace->layout.pin.container = replacement;
		}
		if (workspace && workspace->layout.align_container == container) {
			workspace->layout.align_container = replacement;
		}
	}
	if (scratchpad) {
		root_scratchpad_add_container(replacement, ws);
	}
	switch (fullscreen) {
	case FULLSCREEN_WORKSPACE:
		container_fullscreen_workspace(replacement);
		break;
	case FULLSCREEN_GLOBAL:
		container_fullscreen_global(replacement);
		break;
	case FULLSCREEN_NONE:
		// noop
		break;
	}
}

void container_raise_focus_chain(struct sway_seat *seat,
		struct sway_container *con, struct sway_container *top) {
	if (con != top && con->pending.parent) {
		container_raise_focus_chain(seat, con->pending.parent, top);
	}
	seat_set_raw_focus(seat, &con->node);
}

struct sway_container *container_split(struct sway_container *child,
		enum sway_container_layout layout) {
	// i3 doesn't split singleton H/V containers: a group or a split with a
	// single child changes its layout. Columns keep theirs
	// https://github.com/i3/i3/blob/3cd1c45eba6de073bc4300eebb4e1cc1a0c4479a/src/tree.c#L354
	struct sway_container *parent = child->pending.parent;
	if (layout_container_is_split(parent) && parent->pending.children->length == 1) {
		parent->pending.layout = layout;
		container_update_representation(parent);
		node_set_dirty(&parent->node);
		return parent;
	}

	struct sway_seat *seat = input_manager_get_default_seat();
	struct sway_node *focus = seat_get_focus(seat);
	struct sway_container *focused = focus && focus->type == N_CONTAINER ?
		focus->sway_container : NULL;
	bool set_focus = focused &&
		(focused == child || container_has_ancestor(focused, child));

	if (container_is_floating(child) && child->view) {
		view_set_tiled(child->view, true);
		if (child->view->using_csd) {
			child->pending.border = child->saved_border;
		}
	}

	struct sway_container *cont = container_create(NULL);
	cont->pending.width = child->pending.width;
	cont->pending.height = child->pending.height;
	cont->width_fraction = child->width_fraction;
	cont->height_fraction = child->height_fraction;
	cont->pending.x = child->pending.x;
	cont->pending.y = child->pending.y;
	cont->pending.layout = layout;
	cont->current.x = child->current.x;
	cont->current.y = child->current.y;
	cont->current.width = child->current.width;
	cont->current.height = child->current.height;

	container_replace(child, cont);
	container_add_child(cont, child);

	if (set_focus) {
		seat_set_raw_focus(seat, &cont->node);
		if (cont->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
			seat_set_focus(seat, &child->node);
		} else {
			container_raise_focus_chain(seat, focused, child);
		}
	}

	return cont;
}

void container_flatten(struct sway_container *container) {
	struct sway_container *child = container->pending.children->items[0];
	if (!container->pending.parent) {
		container->tiler.kind = LAYOUT_NONE;
	}
	container_replace(container, child);
	container_begin_destroy(container);
}

bool container_is_transient_for(struct sway_container *child,
		struct sway_container *ancestor) {
	return config->popup_during_fullscreen == POPUP_SMART &&
		child->view && ancestor->view &&
		view_is_transient_for(child->view, ancestor->view);
}

static bool find_by_mark_iterator(struct sway_container *con, void *data) {
	char *mark = data;
	return container_has_mark(con, mark);
}

struct sway_container *container_find_mark(char *mark) {
	return root_find_container(find_by_mark_iterator, mark);
}

bool container_find_and_unmark(char *mark) {
	struct sway_container *con = root_find_container(
		find_by_mark_iterator, mark);
	if (!con) {
		return false;
	}

	for (int i = 0; i < con->marks->length; ++i) {
		char *con_mark = con->marks->items[i];
		if (strcmp(con_mark, mark) == 0) {
			free(con_mark);
			list_del(con->marks, i);
			container_update_marks(con);
			ipc_event_window(con, "mark");
			return true;
		}
	}
	return false;
}

void container_clear_marks(struct sway_container *con) {
	for (int i = 0; i < con->marks->length; ++i) {
		free(con->marks->items[i]);
	}
	con->marks->length = 0;
	ipc_event_window(con, "mark");
}

bool container_has_mark(struct sway_container *con, char *mark) {
	for (int i = 0; i < con->marks->length; ++i) {
		char *item = con->marks->items[i];
		if (strcmp(item, mark) == 0) {
			return true;
		}
	}
	return false;
}

void container_add_mark(struct sway_container *con, char *mark) {
	list_add(con->marks, strdup(mark));
	ipc_event_window(con, "mark");
}

void container_raise_floating(struct sway_container *con) {
	// Bring container to front by putting it at the end of the floating list.
	struct sway_container *floater = container_toplevel_ancestor(con);
	if (container_is_floating(floater) && floater->pending.workspace) {
		// it's okay to just raise the scene directly instead of waiting
		// for the transaction to go through. We won't be reconfiguring
		// surfaces
		wlr_scene_node_raise_to_top(&floater->scene_tree->node);

		list_move_to_end(floater->pending.workspace->floating, floater);
		node_set_dirty(&floater->pending.workspace->node);
	}
}

bool container_is_scratchpad_hidden(struct sway_container *con) {
	return con->scratchpad && !con->pending.workspace;
}

bool container_is_scratchpad_hidden_or_child(struct sway_container *con) {
	con = container_toplevel_ancestor(con);
	return con->scratchpad && !con->pending.workspace;
}

bool container_is_sticky(struct sway_container *con) {
	return con->is_sticky && container_is_floating(con);
}

bool container_is_sticky_or_child(struct sway_container *con) {
	return container_is_sticky(container_toplevel_ancestor(con));
}

static void swap_places(struct sway_container *con1,
		struct sway_container *con2) {
	struct sway_container *temp = malloc(sizeof(struct sway_container));
	temp->pending.x = con1->pending.x;
	temp->pending.y = con1->pending.y;
	temp->pending.width = con1->pending.width;
	temp->pending.height = con1->pending.height;
	temp->width_fraction = con1->width_fraction;
	temp->height_fraction = con1->height_fraction;
	temp->pending.parent = con1->pending.parent;
	temp->pending.workspace = con1->pending.workspace;
	bool temp_floating = container_is_floating(con1);
	tiler_swap_state(con1, con2);

	con1->pending.x = con2->pending.x;
	con1->pending.y = con2->pending.y;
	con1->pending.width = con2->pending.width;
	con1->pending.height = con2->pending.height;
	con1->width_fraction = con2->width_fraction;
	con1->height_fraction = con2->height_fraction;

	con2->pending.x = temp->pending.x;
	con2->pending.y = temp->pending.y;
	con2->pending.width = temp->pending.width;
	con2->pending.height = temp->pending.height;
	con2->width_fraction = temp->width_fraction;
	con2->height_fraction = temp->height_fraction;

	int temp_index = container_sibling_index(con1);
	if (con2->pending.parent) {
		container_insert_child(con2->pending.parent, con1,
				container_sibling_index(con2));
	} else if (container_is_floating(con2)) {
		workspace_add_floating(con2->pending.workspace, con1);
	} else {
		workspace_insert_tiling(con2->pending.workspace, con1,
				container_sibling_index(con2));
	}
	if (temp->pending.parent) {
		container_insert_child(temp->pending.parent, con2, temp_index);
	} else if (temp_floating) {
		workspace_add_floating(temp->pending.workspace, con2);
	} else {
		workspace_insert_tiling(temp->pending.workspace, con2, temp_index);
	}

	free(temp);
}

static void swap_focus(struct sway_container *con1,
		struct sway_container *con2, struct sway_seat *seat,
		struct sway_container *focus) {
	if (focus == con1 || focus == con2) {
		struct sway_workspace *ws1 = con1->pending.workspace;
		struct sway_workspace *ws2 = con2->pending.workspace;
		if (ws1 != ws2) {
			seat_set_focus_container(seat, focus == con1 ? con2 : con1);
		} else {
			seat_set_focus_container(seat, focus);
		}
	} else {
		seat_set_focus_container(seat, focus);
	}

	if (root->fullscreen_global) {
		seat_set_focus(seat,
				seat_get_focus_inactive(seat, &root->fullscreen_global->node));
	}
}

void container_swap(struct sway_container *con1, struct sway_container *con2) {
	if (!sway_assert(con1 && con2, "Cannot swap with nothing")) {
		return;
	}
	if (!sway_assert(con1->view && con2->view, "Cannot swap parent containers")) {
		return;
	}
	if (!sway_assert(!container_has_ancestor(con1, con2)
				&& !container_has_ancestor(con2, con1),
				"Cannot swap ancestor and descendant")) {
		return;
	}

	sway_log(SWAY_DEBUG, "Swapping containers %zu and %zu",
			con1->node.id, con2->node.id);

	bool scratch1 = con1->scratchpad;
	bool hidden1 = container_is_scratchpad_hidden(con1);
	bool scratch2 = con2->scratchpad;
	bool hidden2 = container_is_scratchpad_hidden(con2);
	if (scratch1) {
		if (hidden1) {
			root_scratchpad_show(con1);
		}
		root_scratchpad_remove_container(con1);
	}
	if (scratch2) {
		if (hidden2) {
			root_scratchpad_show(con2);
		}
		root_scratchpad_remove_container(con2);
	}

	enum sway_fullscreen_mode fs1 = con1->pending.fullscreen_mode;
	if (fs1) {
		container_fullscreen_disable(con1);
	}
	enum sway_fullscreen_mode fs2 = con2->pending.fullscreen_mode;
	if (fs2) {
		container_fullscreen_disable(con2);
	}

	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *focus = seat_get_focused_container(seat);
	struct sway_workspace *vis1 =
		output_get_active_workspace(con1->pending.workspace->output);
	struct sway_workspace *vis2 =
		output_get_active_workspace(con2->pending.workspace->output);
	if (!sway_assert(vis1 && vis2, "con1 or con2 are on an output without a"
				"workspace. This should not happen")) {
		return;
	}

	char *stored_prev_name = NULL;
	if (seat->prev_workspace_name) {
		stored_prev_name = strdup(seat->prev_workspace_name);
	}

	swap_places(con1, con2);

	if (!workspace_is_visible(vis1)) {
		seat_set_focus(seat, seat_get_focus_inactive(seat, &vis1->node));
	}
	if (!workspace_is_visible(vis2)) {
		seat_set_focus(seat, seat_get_focus_inactive(seat, &vis2->node));
	}

	swap_focus(con1, con2, seat, focus);

	if (stored_prev_name) {
		free(seat->prev_workspace_name);
		seat->prev_workspace_name = stored_prev_name;
	}

	if (scratch1) {
		root_scratchpad_add_container(con2, NULL);
		if (!hidden1) {
			root_scratchpad_show(con2);
		}
	}
	if (scratch2) {
		root_scratchpad_add_container(con1, NULL);
		if (!hidden2) {
			root_scratchpad_show(con1);
		}
	}

	if (fs1) {
		container_set_fullscreen(con2, fs1);
	}
	if (fs2) {
		container_set_fullscreen(con1, fs2);
	}
}

struct sway_container *container_get_focused_inactive_child(struct sway_container *container) {
	if (container->view) {
		return container;
	}
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *focus = seat_get_active_tiling_child(seat, &container->node);
	return (focus && focus->type == N_CONTAINER) ? focus->sway_container : NULL;
}

struct sway_view *container_get_active_view(struct sway_container *container) {
	struct sway_container *active = container;
	while (active && active->view == NULL) {
		active = container_get_focused_inactive_child(active);
	}
	return active ? active->view : NULL;
}

struct sway_container *container_get_active_container(struct sway_container *con) {
	if (con->view) {
		return con;
	}
	struct sway_view *view = container_get_active_view(con);
	return view ? view->container : NULL;
}

struct sway_container *container_get_by_id(size_t id) {
	struct sway_node *node = node_by_id(id);
	return (node && node->type == N_CONTAINER && !node->destroying) ?
		node->sway_container :
		NULL;
}

static bool box_contains_box_axes(const struct wlr_box *bigger,
		const struct wlr_box *smaller, uint32_t axes) {
	if (wlr_box_empty(bigger) || wlr_box_empty(smaller)) {
		return false;
	}
	if (axes & ALIGN_AXIS_H) {
		if (smaller->x < bigger->x ||
				smaller->x + smaller->width > bigger->x + bigger->width) {
			return false;
		}
	}
	if (axes & ALIGN_AXIS_V) {
		if (smaller->y < bigger->y ||
				smaller->y + smaller->height > bigger->y + bigger->height) {
			return false;
		}
	}
	return true;
}

bool container_axes_in_viewport(struct sway_container *container, uint32_t axes) {
	struct sway_workspace *workspace = container->pending.workspace;
	if (!workspace) {
		return false;
	}
	struct wlr_box box_c, box_o;
	layout_container_global_wlr_box(container, false, &box_c);
	bool floating = container_is_floating(container);
	if (floating) {
		root_get_box(root, &box_o);
	} else {
		struct wlr_box *area = workspace_get_output_area(workspace);
		if (area) {
			box_o = *area;
		} else {
			output_get_box(workspace->output, &box_o);
		}
	}
	return box_contains_box_axes(&box_o, &box_c, axes);
}


bool container_in_viewport(struct sway_container *container) {
	return container_axes_in_viewport(container, ALIGN_AXIS_H | ALIGN_AXIS_V);
}

void container_current_geometry(struct sway_container *con, struct wlr_fbox *geometry) {
	struct sway_workspace *ws = con->pending.workspace ?
		con->pending.workspace : con->current.workspace;
	layout_container_global_box(con, true, geometry);
	// Add the y offset if in the middle of a workspace switch
	if (ws && !container_is_sticky_or_child(con)) {
		geometry->y += workspace_switch_offset(ws);
	}
}
