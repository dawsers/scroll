#include <math.h>
#include <stdlib.h>
#include <strings.h>
#include <wayland-server-core.h>
#include <wlr/config.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_security_context_v1.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/util/transform.h>
#if WLR_HAS_XWAYLAND
#include <wlr/xwayland.h>
#endif
#include "list.h"
#include "sway/log.h"
#include "sway/criteria.h"
#include "sway/commands.h"
#include "sway/desktop/transaction.h"
#include "sway/desktop/idle_inhibit_v1.h"
#include "sway/desktop/launcher.h"
#include "sway/input/cursor.h"
#include "sway/ipc-server.h"
#include "sway/output.h"
#include "sway/input/seat.h"
#include "sway/scene_descriptor.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/filter.h"
#include "sway/tree/tiler.h"
#include "sway/tree/view.h"
#include "sway/tree/workspace.h"
#include "sway/config.h"
#include "sway/xdg_decoration.h"
#include "sway/desktop/animate.h"
#include "sway/tree/focus_ring.h"

static void handle_outputs_update(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(listener, view, outputs_update);
	struct wlr_scene_outputs_update_event *event = data;

	struct wlr_foreign_toplevel_handle_v1 *toplevel = view->foreign_toplevel;
	if (toplevel) {
		struct wlr_foreign_toplevel_handle_v1_output *toplevel_output, *tmp;
		wl_list_for_each_safe(toplevel_output, tmp, &toplevel->outputs, link) {
			bool active = false;
			for (size_t i = 0; i < event->size; i++) {
				struct wlr_scene_output *scene_output = event->active[i];
				if (scene_output->output == toplevel_output->output) {
					active = true;
					break;
				}
			}

			if (!active) {
				wlr_foreign_toplevel_handle_v1_output_leave(toplevel, toplevel_output->output);
			}
		}

		for (size_t i = 0; i < event->size; i++) {
			struct wlr_scene_output *scene_output = event->active[i];
			wlr_foreign_toplevel_handle_v1_output_enter(toplevel, scene_output->output);
		}
	}
}

static bool handle_point_accepts_input(
		struct wlr_scene_buffer *buffer, double *x, double *y) {
	return false;
}

bool view_init(struct sway_view *view, enum sway_view_type type,
		const struct sway_view_impl *impl) {
	bool failed = false;
	view->scene_tree = alloc_scene_tree(root->staging, &failed);
	view->content_tree = alloc_scene_tree(view->scene_tree, &failed);
	if (failed) {
		goto err;
	}

	if (!scene_descriptor_assign(&view->scene_tree->node, SWAY_SCENE_DESC_VIEW, view)) {
		goto err;
	}

	view->output_handler = wlr_scene_buffer_create(view->scene_tree, NULL);
	if (!view->output_handler) {
		sway_log(SWAY_ERROR, "Failed to allocate a scene node");
		goto err;
	}

	view->image_capture_scene = wlr_scene_create();
	if (view->image_capture_scene == NULL) {
		goto err;
	}
	view->image_capture_scene->restack_xwayland_surfaces = false;

	view->outputs_update.notify = handle_outputs_update;
	wl_signal_add(&view->output_handler->events.outputs_update,
		&view->outputs_update);
	view->output_handler->point_accepts_input = handle_point_accepts_input;

	view->type = type;
	view->impl = impl;
	view->executed_criteria = create_list();
	view->allow_request_urgent = true;
	view->shortcuts_inhibit = SHORTCUTS_INHIBIT_DEFAULT;
	view->tearing_mode = TEARING_WINDOW_HINT;
	view->scratchpad_minimize = SCRATCHPAD_MINIMIZE_DEFAULT;
	wl_signal_init(&view->events.unmap);
	return true;

err:
	wlr_scene_node_destroy(&view->scene_tree->node);
	return false;
}

static void unmapped_views_add(struct sway_view *view) {
	if (!root) {
		return;
	}
	if (list_find(root->unmapped_views, view) < 0) {
		list_add(root->unmapped_views, view);
	}
}

static void unmapped_views_remove(struct sway_view *view) {
	if (!root) {
		return;
	}
	int index = list_find(root->unmapped_views, view);
	if (index >= 0) {
		list_del(root->unmapped_views, index);
	}
}

void view_destroy(struct sway_view *view) {
	if (!sway_assert(view->surface == NULL, "Tried to free mapped view")) {
		return;
	}
	if (!sway_assert(view->destroying,
				"Tried to free view which wasn't marked as destroying")) {
		return;
	}
	if (!sway_assert(view->container == NULL,
				"Tried to free view which still has a container "
				"(might have a pending transaction?)")) {
		return;
	}
	unmapped_views_remove(view);
	wl_list_remove(&view->events.unmap.listener_list);
	list_free(view->executed_criteria);

	view_assign_ctx(view, NULL);
	wlr_scene_node_destroy(&view->image_capture_scene->tree.node);
	wlr_scene_node_destroy(&view->scene_tree->node);
	if (view->impl->destroy) {
		view->impl->destroy(view);
	} else {
		free(view);
	}
}

void view_begin_destroy(struct sway_view *view) {
	if (!sway_assert(view->surface == NULL, "Tried to destroy a mapped view")) {
		return;
	}
	view->destroying = true;
	wl_list_remove(&view->outputs_update.link);

	if (view->ncontainers == 0) {
		view_destroy(view);
	}
}

const char *view_get_title(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_TITLE);
	}
	return NULL;
}

const char *view_get_app_id(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_APP_ID);
	}
	return NULL;
}

const char *view_get_class(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_CLASS);
	}
	return NULL;
}

const char *view_get_instance(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_INSTANCE);
	}
	return NULL;
}
#if WLR_HAS_XWAYLAND
uint32_t view_get_x11_window_id(struct sway_view *view) {
	if (view->impl->get_int_prop) {
		return view->impl->get_int_prop(view, VIEW_PROP_X11_WINDOW_ID);
	}
	return 0;
}

uint32_t view_get_x11_parent_id(struct sway_view *view) {
	if (view->impl->get_int_prop) {
		return view->impl->get_int_prop(view, VIEW_PROP_X11_PARENT_ID);
	}
	return 0;
}
#endif
const char *view_get_window_role(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_WINDOW_ROLE);
	}
	return NULL;
}

uint32_t view_get_window_type(struct sway_view *view) {
	if (view->impl->get_int_prop) {
		return view->impl->get_int_prop(view, VIEW_PROP_WINDOW_TYPE);
	}
	return 0;
}

static const struct wlr_security_context_v1_state *security_context_from_view(
		struct sway_view *view) {
	const struct wl_client *client =
		wl_resource_get_client(view->surface->resource);
	const struct wlr_security_context_v1_state *security_context =
		wlr_security_context_manager_v1_lookup_client(
				server.security_context_manager_v1, client);
	return security_context;
}

const char *view_get_sandbox_engine(struct sway_view *view) {
	const struct wlr_security_context_v1_state *security_context =
		security_context_from_view(view);
	return security_context ? security_context->sandbox_engine : NULL;
}

const char *view_get_sandbox_app_id(struct sway_view *view) {
	const struct wlr_security_context_v1_state *security_context =
		security_context_from_view(view);
	return security_context ? security_context->app_id : NULL;
}

const char *view_get_sandbox_instance_id(struct sway_view *view) {
	const struct wlr_security_context_v1_state *security_context =
		security_context_from_view(view);
	return security_context ? security_context->instance_id : NULL;
}

const char *view_get_tag(struct sway_view *view) {
	if (view->impl->get_string_prop) {
		return view->impl->get_string_prop(view, VIEW_PROP_TAG);
	}
	return NULL;
}

const char *view_get_shell(struct sway_view *view) {
	switch(view->type) {
	case SWAY_VIEW_XDG_SHELL:
		return "xdg_shell";
#if WLR_HAS_XWAYLAND
	case SWAY_VIEW_XWAYLAND:
		return "xwayland";
#endif
	}
	return "unknown";
}

void view_get_constraints(struct sway_view *view, double *min_width,
		double *max_width, double *min_height, double *max_height) {
	if (view->impl->get_constraints) {
		view->impl->get_constraints(view,
				min_width, max_width, min_height, max_height);
	} else {
		*min_width = 1;
		*max_width = DBL_MAX;
		*min_height = 1;
		*max_height = DBL_MAX;
	}
}

// Use this function instead of round() so the integer distance between two
// coordinates, one positive and one negative is correct in all cases
// dist(-0.5, 0.5): round(0.5) - round(-0.5) = 2; snap(0.5) - snap(-0.5) = 1
static double snap(double value) {
	return floor(value + 0.5);
}

// Disance between two edges of a box after rounding them
static int snap_size(double position, double size) {
	if (size == floor(size)) {
		return size;
	}
	return snap(position + size) - snap(position);
}

// Returns the view configure size. Positions are in layout coordinates, and
// sizes in surface units
static void view_get_configure_size(struct sway_view *view, double lx, double ly,
		double width, double height, int *configure_width, int *configure_height) {
	double ox = 0.0, oy = 0.0;
	struct sway_container *con = view->container;
	if (con && con->pending.workspace && con->pending.workspace->output) {
		ox = con->pending.workspace->output->lx;
		oy = con->pending.workspace->output->ly;
	}
	const double units = view_get_surface_units(view);
	*configure_width = fmax(1, snap_size((lx - ox) * units, width));
	*configure_height = fmax(1, snap_size((ly - oy) * units, height));
}

void view_get_configure_box(struct sway_view *view, double lx, double ly,
		double width, double height, struct wlr_box *box) {
	view_get_configure_size(view, lx, ly, width, height, &box->width, &box->height);
	box->x = snap(lx);
	box->y = snap(ly);
#if WLR_HAS_XWAYLAND
	if (view->type == SWAY_VIEW_XWAYLAND) {
		view_get_xwayland_position(view, lx, ly, box->width, box->height, &box->x, &box->y);
	}
#endif
}

uint32_t view_configure(struct sway_view *view, double lx, double ly, double width,
		double height) {
	if (view->impl->configure) {
		struct wlr_box box;
		view_get_configure_box(view, lx, ly, width, height, &box);
		return view->impl->configure(view, box.x, box.y, box.width, box.height);
	}
	return 0;
}

bool view_inhibit_idle(struct sway_view *view) {
	if (server.session_lock.lock) {
		return false;
	}

	struct sway_idle_inhibitor_v1 *user_inhibitor =
		sway_idle_inhibit_v1_user_inhibitor_for_view(view);

	struct sway_idle_inhibitor_v1 *application_inhibitor =
		sway_idle_inhibit_v1_application_inhibitor_for_view(view);

	if (!user_inhibitor && !application_inhibitor) {
		return false;
	}

	if (!user_inhibitor) {
		return sway_idle_inhibit_v1_is_active(application_inhibitor);
	}

	if (!application_inhibitor) {
		return sway_idle_inhibit_v1_is_active(user_inhibitor);
	}

	return sway_idle_inhibit_v1_is_active(user_inhibitor)
		|| sway_idle_inhibit_v1_is_active(application_inhibitor);
}

bool view_ancestor_is_only_visible(struct sway_view *view) {
	bool only_visible = true;
	struct sway_container *con = view->container;
	while (con) {
		list_t *siblings = container_get_siblings(con);
		if (siblings && siblings->length > 1) {
			only_visible = false;
		}
		con = con->pending.parent;
	}
	return only_visible;
}

static bool view_is_only_visible(struct sway_view *view) {
	struct sway_container *con = view->container;
	while (con) {
		list_t *siblings = container_get_siblings(con);
		if (siblings && siblings->length > 1) {
			return false;
		}

		con = con->pending.parent;
	}

	return true;
}

static bool gaps_to_edge(struct sway_view *view) {
	struct side_gaps gaps = view->container->pending.workspace->current_gaps;
	return gaps.top > 0 || gaps.right > 0 || gaps.bottom > 0 || gaps.left > 0;
}

void view_position(struct sway_container *view, bool *left, bool *right,
		bool *top, bool *bottom) {
	*left = false; *right = false; *top = false; *bottom = false;

	struct sway_workspace *workspace = view->pending.workspace;
	if (!workspace) {
		return;
	}
	// At an edge if it is at that edge of every container above it
	*left = *right = *top = *bottom = true;
	for (struct sway_container *con = view; con; con = con->pending.parent) {
		struct sway_container *parent = con->pending.parent;
		list_t *siblings = parent ? parent->pending.children : workspace->tiling;
		enum sway_container_layout layout = parent ? parent->pending.layout :
			layout_get_type(workspace);
		int idx = list_find(siblings, con);
		if (layout == L_HORIZ) {
			*left = *left && idx == 0;
			*right = *right && idx == siblings->length - 1;
		} else if (layout == L_VERT) {
			*top = *top && idx == 0;
			*bottom = *bottom && idx == siblings->length - 1;
		}
	}
}

// The size in layout coordinates of content of `size` surface units when it
// is rendered (a whole number of output pixels)
static double view_content_to_layout(struct sway_view *view, double size) {
	return container_snap_length(view->container, view_surface_to_layout(view, size));
}

// Returns the biggest content size (in surface units) that, when rendered, fits
// in `length` (in layout coordinates)
static double view_fit_content(struct sway_view *view, double length) {
	// Sizes come from fractions, so they are not exact
	length += 0.01;
	double size = ceil(view_layout_to_surface(view, length));
	while (size > 1.0 && view_content_to_layout(view, size) > length) {
		--size;
	}
	return fmax(size, 1.0);
}

void view_autoconfigure(struct sway_view *view) {
	struct sway_container *con = view->container;
	struct sway_workspace *ws = con->pending.workspace;

	if (container_is_scratchpad_hidden(con) &&
			con->pending.fullscreen_mode != FULLSCREEN_GLOBAL) {
		return;
	}
	struct sway_output *output = ws ? ws->output : NULL;

	if (output && (con->pending.fullscreen_mode == FULLSCREEN_WORKSPACE ||
		con->pending.fullscreen_layout == FULLSCREEN_ENABLED)) {
		struct wlr_box *box = ws ? workspace_get_output_area(ws) : NULL;
		con->pending.content_x = box ? box->x : output->lx;
		con->pending.content_y = box ? box->y : output->ly;
		con->pending.content_width = box ? box->width : output->width;
		con->pending.content_height = box ? box->height : output->height;
		con->pending.content_width = view_layout_to_surface(view, con->pending.content_width);
		con->pending.content_height = view_layout_to_surface(view, con->pending.content_height);
		return;
	} else if (con->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		con->pending.content_x = root->x;
		con->pending.content_y = root->y;
		con->pending.content_width = root->width;
		con->pending.content_height = root->height;
		con->pending.content_width = view_layout_to_surface(view, con->pending.content_width);
		con->pending.content_height = view_layout_to_surface(view, con->pending.content_height);
		return;
	}

	con->pending.border_top = con->pending.border_bottom = true;
	con->pending.border_left = con->pending.border_right = true;

	if (!container_is_floating_or_child(con) && ws) {
		bool left, right, top, bottom;
		if (config->hide_edge_borders != E_NONE) {
			view_position(con, &left, &right, &top, &bottom);
		}
		if (config->hide_edge_borders == E_BOTH
				|| config->hide_edge_borders == E_VERTICAL) {
			con->pending.border_left = !left;
			con->pending.border_right = !right;
		}

		if (config->hide_edge_borders == E_BOTH
				|| config->hide_edge_borders == E_HORIZONTAL) {
			con->pending.border_top = !top;
			con->pending.border_bottom = !bottom;
		}

		bool smart = config->hide_edge_borders_smart == ESMART_ON ||
			(config->hide_edge_borders_smart == ESMART_NO_GAPS &&
			!gaps_to_edge(view));
		if (smart) {
			bool show_border = !view_is_only_visible(view);
			con->pending.border_left &= show_border;
			con->pending.border_right &= show_border;
			con->pending.border_top &= show_border;
			con->pending.border_bottom &= show_border;
		}
	}

	double border = con->pending.border == B_PIXEL || con->pending.border == B_NORMAL ?
		con->pending.border_thickness : 0.0;
	double title_bar = con->pending.border == B_NORMAL ? container_titlebar_height() : 0.0;
	const bool floating = container_is_floating(con);
	const double snapped_border = container_snap_length(con, border);
	const double snapped_title_bar = container_snap_length(con, title_bar);
	if (!floating) {
		border = snapped_border;
		title_bar = snapped_title_bar;
	}
	const double width = con->pending.width
		- border * con->pending.border_left - border * con->pending.border_right;
	const double height = con->pending.height - title_bar
		- border * con->pending.border_top - border * con->pending.border_bottom;

	con->pending.content_x = con->pending.x + snapped_border * con->pending.border_left;
	con->pending.content_y = con->pending.y + snapped_title_bar +
		snapped_border * con->pending.border_top;
	if (floating) {
		con->pending.content_width = fmax(1.0, round(view_layout_to_surface(view, width)));
		con->pending.content_height = fmax(1.0, round(view_layout_to_surface(view, height)));
	} else {
		con->pending.content_width = view_fit_content(view, width);
		con->pending.content_height = view_fit_content(view, height);
		con->pending.width += view_content_to_layout(view, con->pending.content_width) - width;
		con->pending.height += view_content_to_layout(view, con->pending.content_height) - height;
	}
}

void view_set_activated(struct sway_view *view, bool activated) {
	if (view->impl->set_activated) {
		view->impl->set_activated(view, activated);
	}
	if (view->foreign_toplevel) {
		wlr_foreign_toplevel_handle_v1_set_activated(
				view->foreign_toplevel, activated);
	}
}

void view_request_activate(struct sway_view *view, struct sway_seat *seat) {
	struct sway_workspace *ws = view->container->pending.workspace;
	if (!seat) {
		seat = input_manager_current_seat();
	}

	switch (config->focus_on_window_activation) {
	case FOWA_SMART:
		if (ws && workspace_is_visible(ws)) {
			seat_set_focus_container(seat, view->container);
			container_raise_floating(view->container);
		} else {
			view_set_urgent(view, true);
		}
		break;
	case FOWA_URGENT:
		view_set_urgent(view, true);
		break;
	case FOWA_FOCUS:
		if (container_is_scratchpad_hidden_or_child(view->container)) {
			root_scratchpad_show(view->container);
		} else {
			seat_set_focus_container(seat, view->container);
			container_raise_floating(view->container);
		}
		break;
	case FOWA_NONE:
		break;
	}
	transaction_commit_dirty();
}

void view_request_urgent(struct sway_view *view) {
	if (config->focus_on_window_activation != FOWA_NONE) {
		view_set_urgent(view, true);
		transaction_commit_dirty();
	}
}

void view_set_csd_from_server(struct sway_view *view, bool enabled) {
	sway_log(SWAY_DEBUG, "Telling view %p to set CSD to %i", view, enabled);
	if (view->xdg_decoration) {
		uint32_t mode = enabled ?
			WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE :
			WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
		wlr_xdg_toplevel_decoration_v1_set_mode(
				view->xdg_decoration->wlr_xdg_decoration, mode);
	}
	view->using_csd = enabled;
}

void view_update_csd_from_client(struct sway_view *view, bool enabled) {
	sway_log(SWAY_DEBUG, "View %p updated CSD to %i", view, enabled);
	struct sway_container *con = view->container;
	if (enabled && con && con->pending.border != B_CSD) {
		con->saved_border = con->pending.border;
		if (container_is_floating(con)) {
			con->pending.border = B_CSD;
		}
	} else if (!enabled && con && con->pending.border == B_CSD) {
		con->pending.border = con->saved_border;
	}
	view->using_csd = enabled;
}

void view_set_tiled(struct sway_view *view, bool tiled) {
	if (view->impl->set_tiled) {
		view->impl->set_tiled(view, tiled);
	}
}

void view_close(struct sway_view *view) {
	if (view->impl->close) {
		view->impl->close(view);
	}
}

void view_close_popups(struct sway_view *view) {
	if (view->impl->close_popups) {
		view->impl->close_popups(view);
	}
}

static bool view_has_executed_criteria(struct sway_view *view,
		struct criteria *criteria) {
	for (int i = 0; i < view->executed_criteria->length; ++i) {
		struct criteria *item = view->executed_criteria->items[i];
		if (criteria_is_equal(item, criteria)) {
			return true;
		}
	}
	return false;
}

void view_execute_criteria(struct sway_view *view) {
	list_t *criterias = criteria_for_view(view, CT_COMMAND);
	for (int i = 0; i < criterias->length; i++) {
		struct criteria *criteria = criterias->items[i];
		sway_log(SWAY_DEBUG, "Checking criteria %s", criteria->raw);
		if (view_has_executed_criteria(view, criteria)) {
			sway_log(SWAY_DEBUG, "Criteria already executed");
			continue;
		}
		sway_log(SWAY_DEBUG, "for_window '%s' matches view %p, cmd: '%s'",
				criteria->raw, view, criteria->cmdlist);
		struct criteria *duplicate = criteria_duplicate(criteria);
		list_add(view->executed_criteria, duplicate);
		list_t *res_list = execute_command(criteria->cmdlist, NULL, view->container);
		while (res_list->length) {
			struct cmd_results *res = res_list->items[0];
			if (res->status != CMD_SUCCESS) {
				sway_log(SWAY_ERROR, "for_window '%s' failed: %s", criteria->raw, res->error);
			}
			free_cmd_results(res);
			list_del(res_list, 0);
		}
		list_free(res_list);
	}
	list_free(criterias);
}

static void view_populate_pid(struct sway_view *view) {
	pid_t pid;
	switch (view->type) {
#if WLR_HAS_XWAYLAND
	case SWAY_VIEW_XWAYLAND:;
		struct wlr_xwayland_surface *surf =
			wlr_xwayland_surface_try_from_wlr_surface(view->surface);
		pid = surf->pid;
		break;
#endif
	case SWAY_VIEW_XDG_SHELL:;
		struct wl_client *client =
			wl_resource_get_client(view->surface->resource);
		wl_client_get_credentials(client, &pid, NULL, NULL);
		break;
	}
	view->pid = pid;
}

void view_assign_ctx(struct sway_view *view, struct launcher_ctx *ctx) {
	if (view->ctx) {
		// This ctx has been replaced
		launcher_ctx_destroy(view->ctx);
		view->ctx = NULL;
	}
	if (ctx == NULL) {
		return;
	}
	launcher_ctx_consume(ctx);

	view->ctx = ctx;
}

static struct sway_workspace *select_workspace(struct sway_view *view) {
	struct sway_seat *seat = input_manager_current_seat();

	// Check if there's any `assign` criteria for the view
	list_t *criterias = criteria_for_view(view,
			CT_ASSIGN_WORKSPACE | CT_ASSIGN_WORKSPACE_NUMBER | CT_ASSIGN_OUTPUT);
	struct sway_workspace *ws = NULL;
	for (int i = 0; i < criterias->length; ++i) {
		struct criteria *criteria = criterias->items[i];
		if (criteria->type == CT_ASSIGN_OUTPUT) {
			struct sway_output *output = output_by_name_or_id(criteria->target);
			if (output) {
				ws = output_get_active_workspace(output);
				break;
			}
		} else {
			// CT_ASSIGN_WORKSPACE(_NUMBER)
			ws = criteria->type == CT_ASSIGN_WORKSPACE_NUMBER ?
				workspace_by_number(criteria->target) :
				workspace_by_name(criteria->target);

			if (!ws) {
				if (strcasecmp(criteria->target, "back_and_forth") == 0) {
					if (seat->prev_workspace_name) {
						ws = workspace_create(NULL, seat->prev_workspace_name);
					}
				} else {
					ws = workspace_create(NULL, criteria->target);
				}
			}
			break;
		}
	}
	list_free(criterias);
	if (ws) {
		view_assign_ctx(view, NULL);
		return ws;
	}

	// Check if there's a PID mapping
	ws = view->ctx ? launcher_ctx_get_workspace(view->ctx) : NULL;
	if (ws) {
		view_assign_ctx(view, NULL);
		return ws;
	}

	// Use the focused workspace
	struct sway_node *node = seat_get_focus_inactive(seat, &root->node);
	if (node && node->type == N_WORKSPACE) {
		return node->sway_workspace;
	} else if (node && node->type == N_CONTAINER) {
		return node->sway_container->pending.workspace;
	}

	// When there's no outputs connected, the above should match a workspace on
	// the noop output.
	sway_assert(false, "Expected to find a workspace");
	return NULL;
}

static void update_ext_foreign_toplevel(struct sway_view *view) {
	struct wlr_ext_foreign_toplevel_handle_v1_state toplevel_state = {
		.app_id = view_get_app_id(view),
		.title = view_get_title(view),
	};
	wlr_ext_foreign_toplevel_handle_v1_update_state(view->ext_foreign_toplevel, &toplevel_state);
}

static bool should_focus(struct sway_view *view) {
	struct sway_seat *seat = input_manager_current_seat();
	struct sway_container *prev_con = seat_get_focused_container(seat);
	struct sway_workspace *prev_ws = seat_get_focused_workspace(seat);
	struct sway_workspace *map_ws = view->container->pending.workspace;

	if (view->container->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
		return true;
	}

	// View opened "under" global fullscreen view should not be given focus.
	if (root->fullscreen_global || !map_ws) {
		return false;
	}

	// View opened "under" fullscreen view should not be given focus unless
	// fullscreen_movefocus is set.
	if (map_ws->fullscreen) {
		return config->fullscreen_movefocus != FULLSCREEN_MOVEFOCUS_NONE ? true : false;
	}

	// Views can only take focus if they are mapped into the active workspace
	if (prev_ws != map_ws) {
		return false;
	}

	// If the view is the only one in the focused workspace, it'll get focus
	// regardless of any no_focus criteria.
	if (!view->container->pending.parent && !prev_con) {
		size_t num_children = view->container->pending.workspace->tiling->length +
			view->container->pending.workspace->floating->length;
		if (num_children == 1) {
			return true;
		}
	}

	// Check no_focus criteria
	list_t *criterias = criteria_for_view(view, CT_NO_FOCUS);
	size_t len = criterias->length;
	list_free(criterias);
	return len == 0;
}

static void handle_foreign_activate_request(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(
			listener, view, foreign_activate_request);
	struct wlr_foreign_toplevel_handle_v1_activated_event *event = data;
	struct sway_seat *seat = event->seat->data;
	if (container_is_scratchpad_hidden_or_child(view->container)) {
		root_scratchpad_show(view->container);
	}

	seat_set_focus_container(seat, view->container);
	seat_consider_warp_to_focus(seat);
	container_raise_floating(view->container);
	transaction_commit_dirty();
}

static void handle_foreign_fullscreen_request(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(
			listener, view, foreign_fullscreen_request);
	struct wlr_foreign_toplevel_handle_v1_fullscreen_event *event = data;

	// Match fullscreen command behavior for scratchpad hidden views
	struct sway_container *container = view->container;
	if (!container->pending.workspace) {
		while (container->pending.parent) {
			container = container->pending.parent;
		}
	}

	if (event->fullscreen && event->output && event->output->data) {
		struct sway_output *output = event->output->data;
		struct sway_workspace *ws = output_get_active_workspace(output);
		if (ws && !container_is_scratchpad_hidden_or_child(view->container)) {
			if (container_is_floating(view->container)) {
				workspace_add_floating(ws, view->container);
			} else {
				workspace_add_tiling(ws, view->container);
			}
		}
	}

	container_handle_fullscreen_request(container, event->fullscreen);
	if (event->fullscreen) {
		arrange_root();
	} else {
		if (container->pending.parent) {
			arrange_container(container->pending.parent);
		} else if (container->pending.workspace) {
			arrange_workspace(container->pending.workspace);
		}
	}
	transaction_commit_dirty();
}

static void handle_foreign_close_request(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(
			listener, view, foreign_close_request);
	view_close(view);
}

static void handle_foreign_destroy(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(
			listener, view, foreign_destroy);

	wl_list_remove(&view->foreign_activate_request.link);
	wl_list_remove(&view->foreign_fullscreen_request.link);
	wl_list_remove(&view->foreign_close_request.link);
	if (view->foreign_minimize.notify) {
		wl_list_remove(&view->foreign_minimize.link);
	}
	wl_list_remove(&view->foreign_destroy.link);
}

static void handle_foreign_minimize(
		struct wl_listener *listener, void *data) {
	struct sway_view *view = wl_container_of(
			listener, view, foreign_minimize);
	struct wlr_foreign_toplevel_handle_v1_minimized_event *event = data;
	struct sway_container *container = view->container;
	if (!container->pending.workspace) {
		while (container->pending.parent) {
			container = container->pending.parent;
		}
	}
	if(event->minimized) {
		if (container->pending.workspace) {
			struct sway_workspace *workspace = container->pending.workspace;
			if (!container->scratchpad) {
				root_scratchpad_add_container(container, NULL);
			} else {
				root_scratchpad_hide(container);
			}
			arrange_workspace(workspace);
			transaction_commit_dirty();
		}
	} else if(container->scratchpad) {
		root_scratchpad_show(container);
		struct sway_workspace *workspace = container->pending.workspace;
		if (workspace) {
			container_set_floating(container, false);
			arrange_workspace(workspace);
			transaction_commit_dirty();
		}
	}
}

void view_map(struct sway_view *view, struct wlr_surface *wlr_surface,
			  bool fullscreen, struct wlr_output *fullscreen_output,
			  bool decoration) {
	if (!sway_assert(view->surface == NULL, "cannot map mapped view")) {
		return;
	}
	view->lua.mapped = true;
	view->surface = wlr_surface;
	view_populate_pid(view);
	// X11 clients can remap an unmapped view, so make sure we remove it
	unmapped_views_remove(view);
	// and drop the frame we kept for its fade out animation
	if (view->saved_surface_tree) {
		view_remove_saved_buffer(view);
	}
	view_end_crossfade(view);
	view->container = container_create(view);

	if (view->ctx == NULL) {
		struct launcher_ctx *ctx = launcher_ctx_find_pid(view->pid);
		if (ctx != NULL) {
			view_assign_ctx(view, ctx);
		}
	}

	// If there is a request to be opened fullscreen on a specific output, try
	// to honor that request. Otherwise, fallback to assigns, pid mappings,
	// focused workspace, etc
	struct sway_workspace *ws = NULL;
	if (fullscreen_output && fullscreen_output->data) {
		struct sway_output *output = fullscreen_output->data;
		ws = output_get_active_workspace(output);
	}
	if (!ws) {
		ws = select_workspace(view);
	}

	if (ws && ws->output) {
		// Once the output is determined, we can notify the client early about
		// scale to reduce startup jitter.
		float scale = ws->output->wlr_output->scale;
		wlr_fractional_scale_v1_notify_scale(wlr_surface, scale);
		wlr_surface_set_preferred_buffer_scale(wlr_surface, ceil(scale));
	}

	struct sway_seat *seat = input_manager_current_seat();
	struct sway_node *node =
		seat_get_focus_inactive(seat, ws ? &ws->node : &root->node);
	struct sway_container *target_sibling = NULL;
	if (node && node->type == N_CONTAINER) {
		if (container_is_floating(node->sway_container)) {
			// If we're about to launch the view into the floating container, then
			// launch it as a tiled view instead.
			if (ws) {
				target_sibling = seat_get_focus_inactive_tiling(seat, ws);
				if (target_sibling) {
					struct sway_container *con =
						seat_get_focus_inactive_view(seat, &target_sibling->node);
					if (con)  {
						target_sibling = con;
					}
				}
			} else {
				ws = seat_get_last_known_workspace(seat);
			}
		} else {
			target_sibling = node->sway_container;
		}
	}

	struct wlr_ext_foreign_toplevel_handle_v1_state foreign_toplevel_state = {
		.app_id = view_get_app_id(view),
		.title = view_get_title(view),
	};
	view->ext_foreign_toplevel =
		wlr_ext_foreign_toplevel_handle_v1_create(server.foreign_toplevel_list, &foreign_toplevel_state);
	view->ext_foreign_toplevel->data = view;

	view->foreign_toplevel =
		wlr_foreign_toplevel_handle_v1_create(server.foreign_toplevel_manager);
	view->foreign_activate_request.notify = handle_foreign_activate_request;
	wl_signal_add(&view->foreign_toplevel->events.request_activate,
			&view->foreign_activate_request);
	view->foreign_fullscreen_request.notify = handle_foreign_fullscreen_request;
	wl_signal_add(&view->foreign_toplevel->events.request_fullscreen,
			&view->foreign_fullscreen_request);
	view->foreign_close_request.notify = handle_foreign_close_request;
	wl_signal_add(&view->foreign_toplevel->events.request_close,
			&view->foreign_close_request);
	view->foreign_destroy.notify = handle_foreign_destroy;
	wl_signal_add(&view->foreign_toplevel->events.destroy,
			&view->foreign_destroy);
	if (view_can_minimize_to_scratchpad(view)) {
		view->foreign_minimize.notify = handle_foreign_minimize;
		wl_signal_add(&view->foreign_toplevel->events.request_minimize,
				&view->foreign_minimize);
	}

	struct sway_container *container = view->container;
	view->container->current.alpha = 0.0f;
	// We need the tiled border definition in case the user wants natural size fractions
	view->container->pending.border = config->border;
	view->container->pending.border_thickness = config->border_thickness;
	layout_add_view(ws, target_sibling, container);
	ipc_event_window(view->container, "new");

	if (decoration) {
		view_update_csd_from_client(view, decoration);
	}

	view->container->pending.decoration.border_radius = config->decoration.border_radius;
	view->container->pending.decoration.dim = config->decoration.dim;
	view->container->pending.decoration.dim_color_r = config->decoration.dim_color[0];
	view->container->pending.decoration.dim_color_g = config->decoration.dim_color[1];
	view->container->pending.decoration.dim_color_b = config->decoration.dim_color[2];
	view->container->pending.decoration.dim_color_a = config->decoration.dim_color[3];
	view->container->pending.decoration.shadow = config->decoration.shadow;
	view->container->pending.decoration.shadow_dynamic = config->decoration.shadow_dynamic;
	view->container->pending.decoration.shadow_size = config->decoration.shadow_size;
	view->container->pending.decoration.shadow_blur = config->decoration.shadow_blur;
	view->container->pending.decoration.shadow_offset_x = config->decoration.shadow_offset[0];
	view->container->pending.decoration.shadow_offset_y = config->decoration.shadow_offset[1];
	view->container->pending.decoration.shadow_color_r = config->decoration.shadow_color[0];
	view->container->pending.decoration.shadow_color_g = config->decoration.shadow_color[1];
	view->container->pending.decoration.shadow_color_b = config->decoration.shadow_color[2];
	view->container->pending.decoration.shadow_color_a = config->decoration.shadow_color[3];
	view->container->pending.decoration.blur = config->decoration.blur;
	view->container->pending.decoration.blur_passes = config->decoration.blur_passes;
	view->container->pending.decoration.blur_size = config->decoration.blur_size;
	if (layout_modifiers_get_floating(ws) ||
			(view->impl->wants_floating && view->impl->wants_floating(view))) {
		view->container->pending.border = config->floating_border;
		view->container->pending.border_thickness = config->floating_border_thickness;
		container_set_floating(view->container, true);
	} else {
		if (view->container->pending.border == B_CSD) {
			view_set_csd_from_server(view, true);
		}
		view_set_tiled(view, true);
	}

	if (config->popup_during_fullscreen == POPUP_LEAVE &&
			container->pending.workspace &&
			container->pending.workspace->fullscreen &&
			container->pending.workspace->fullscreen->view) {
		struct sway_container *fs = container->pending.workspace->fullscreen;
		if (view_is_transient_for(view, fs->view)) {
			container_set_fullscreen(fs, FULLSCREEN_NONE);
		}
	}

	view_update_title(view, false);
	container_update_representation(container);

	if (fullscreen) {
		container_handle_fullscreen_request(container, fullscreen);
	}
	if (container->pending.workspace) {
		arrange_workspace(container->pending.workspace);
	}

	view_execute_criteria(view);

	// Lua callbacks
	lua_execute_view_map_cbs(view);
	lua_flush_events();
	ws = container->pending.workspace;
	if (ws && !container_is_floating(container)) {
		tiler_placed(container);
	}

	if (!fullscreen && ws && ws->fullscreen) {
		if (config->fullscreen_movefocus == FULLSCREEN_MOVEFOCUS_FOLLOW) {
			container_pass_fullscreen(ws->fullscreen, view->container);
		} else {
			container_fullscreen_disable(ws->fullscreen);
			arrange_workspace(ws);
		}
	}

	bool set_focus = should_focus(view);
	if (ws && set_focus && !container_is_floating(container)) {
		set_focus = layout_modifiers_get_focus(ws);
	}

#if WLR_HAS_XWAYLAND
	struct wlr_xwayland_surface *xsurface;
	if ((xsurface = wlr_xwayland_surface_try_from_wlr_surface(wlr_surface))) {
		set_focus &= wlr_xwayland_surface_icccm_input_model(xsurface) !=
				WLR_ICCCM_INPUT_MODEL_NONE;
	}
#endif

	if (set_focus) {
		input_manager_set_focus(&view->container->node);
	}

	filter_apply();
	view->container->current.filtered = view->container->pending.filtered;

	if (view->ext_foreign_toplevel) {
		update_ext_foreign_toplevel(view);
	}

	const char *app_id;
	const char *class;
	if ((app_id = view_get_app_id(view)) != NULL) {
		wlr_foreign_toplevel_handle_v1_set_app_id(view->foreign_toplevel, app_id);
	} else if ((class = view_get_class(view)) != NULL) {
		wlr_foreign_toplevel_handle_v1_set_app_id(view->foreign_toplevel, class);
	}

	focus_ring_add_view(root->focus_ring, view);
	transaction_set_animation(ANIMATION_WINDOW_OPEN);
}

void view_unmap(struct sway_view *view) {
	view->lua.mapped = false;
	// Lua callbacks
	lua_execute_view_unmap_cbs(view);
	ipc_event_window(view->container, "close");
	lua_flush_events();

	wl_signal_emit_mutable(&view->events.unmap, view);

	for (int i = 0; i < view->executed_criteria->length; ++i) {
		criteria_destroy(view->executed_criteria->items[i]);
	}
	view->executed_criteria->length = 0;

	if (view->urgent_timer) {
		wl_event_source_remove(view->urgent_timer);
		view->urgent_timer = NULL;
	}

	if (view->ext_foreign_toplevel) {
		wlr_ext_foreign_toplevel_handle_v1_destroy(view->ext_foreign_toplevel);
		view->ext_foreign_toplevel = NULL;
	}

	if (view->foreign_toplevel) {
		wlr_foreign_toplevel_handle_v1_destroy(view->foreign_toplevel);
		view->foreign_toplevel = NULL;
	}

	layout_trail_remove_view(view);
	focus_ring_remove_view(root->focus_ring, view);
	struct sway_workspace *ws = view->container->pending.workspace;
	if (ws && layout_workspace_get_align_container(ws) == view->container) {
		layout_workspace_set_align(ws, ALIGN_NONE);
	}

	struct sway_container *parent = view->container->pending.parent;
	const bool fullscreen = view->container->fullscreen;
	unmapped_views_add(view);
	view->container->pending.alpha = 0.0f;
	tiler_hold();
	container_begin_destroy(view->container);
	if (parent) {
		container_reap_empty(parent);
	} else if (ws) {
		workspace_consider_destroy(ws);
	}
	tiler_release();

	if (root->fullscreen_global) {
		// Container may have been a child of the root fullscreen container
		arrange_root();
	} else if (ws && !ws->node.destroying) {
		layout_maximize_if_single(ws);
		arrange_workspace(ws);
		workspace_detect_urgent(ws);
	}

	struct sway_seat *seat = input_manager_get_default_seat();
	struct sway_node *node = seat_get_focus(seat);
	if (node) {
		if (node->type == N_WORKSPACE) {
			output_layer_shell_enable(node->sway_workspace->output, LAYER_SHELL_ALL);
		} else if (node->type == N_CONTAINER) {
			struct sway_container *con = container_get_active_container(node->sway_container);
			if (con && (con->fullscreen || (fullscreen && config->fullscreen_movefocus == FULLSCREEN_MOVEFOCUS_FOLLOW))) {
				container_set_fullscreen(con, FULLSCREEN_WORKSPACE);
				container_set_fullscreen_container(con, FULLSCREEN_ENABLED);
				arrange_root();
			}
		}
	}

	wl_list_for_each(seat, &server.input->seats, link) {
		seat->cursor->image_surface = NULL;
		if (seat->cursor->active_constraint) {
			struct wlr_surface *constrain_surface =
				seat->cursor->active_constraint->surface;
			if (view_from_wlr_surface(constrain_surface) == view) {
				sway_cursor_constrain(seat->cursor, NULL);
			}
		}
		seat_consider_warp_to_focus(seat);
	}

	transaction_commit_dirty();
	view->surface = NULL;
}

void view_update_size(struct sway_view *view) {
	struct sway_container *con = view->container;
	con->pending.content_width = view->geometry.width;
	con->pending.content_height = view->geometry.height;
	container_set_geometry_from_content(con);
}

void view_center_and_clip_surface(struct sway_view *view) {
	struct sway_container *con = view->container;

	bool clip_to_geometry = true;

	if (container_is_floating(con) || con->pending.fullscreen_mode != FULLSCREEN_NONE) {
		// We always center the current coordinates rather than the next, as the
		// geometry immediately affects the currently active rendering.
		double x = fmax(0, 0.5 * (con->current.content_width - view->geometry.width));
		double y = fmax(0, 0.5 * (con->current.content_height - view->geometry.height));
		clip_to_geometry = !view->using_csd;

		wlr_scene_node_set_position(&view->content_tree->node, x, y);
	} else {
		wlr_scene_node_set_position(&view->content_tree->node, 0, 0);
	}

	// only make sure to clip the content if there is content to clip
	if (!wl_list_empty(&con->view->content_tree->children)) {
		struct wlr_box clip = {0};
		if (clip_to_geometry) {
			clip.x = con->view->geometry.x;
			clip.y = con->view->geometry.y;
			view_get_configure_size(view, con->current.content_x, con->current.content_y,
				con->current.content_width, con->current.content_height,
				&clip.width, &clip.height);
		}
		wlr_scene_subsurface_tree_set_clip(&con->view->content_tree->node, &clip);
	}
}

struct sway_view *view_from_wlr_surface(struct wlr_surface *wlr_surface) {
	struct wlr_xdg_surface *xdg_surface;
	if ((xdg_surface = wlr_xdg_surface_try_from_wlr_surface(wlr_surface))) {
		return view_from_wlr_xdg_surface(xdg_surface);
	}
#if WLR_HAS_XWAYLAND
	struct wlr_xwayland_surface *xsurface;
	if ((xsurface = wlr_xwayland_surface_try_from_wlr_surface(wlr_surface))) {
		return view_from_wlr_xwayland_surface(xsurface);
	}
#endif
	struct wlr_subsurface *subsurface;
	if ((subsurface = wlr_subsurface_try_from_wlr_surface(wlr_surface))) {
		return view_from_wlr_surface(subsurface->parent);
	}
	if (wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface) != NULL) {
		return NULL;
	}
	if (wlr_session_lock_surface_v1_try_from_wlr_surface(wlr_surface) != NULL) {
		return NULL;
	}

	const char *role = wlr_surface->role ? wlr_surface->role->name : NULL;
	sway_log(SWAY_DEBUG, "Surface of unknown type (role %s): %p",
		role, wlr_surface);
	return NULL;
}

void view_update_app_id(struct sway_view *view) {
	const char *app_id = view_get_app_id(view);

	if (view->foreign_toplevel && app_id) {
		wlr_foreign_toplevel_handle_v1_set_app_id(view->foreign_toplevel, app_id);
	}

	if (view->ext_foreign_toplevel) {
		update_ext_foreign_toplevel(view);
	}
}

void view_update_title(struct sway_view *view, bool force) {
	const char *title = view_get_title(view);

	if (!force) {
		if (title && view->container->title &&
				strcmp(title, view->container->title) == 0) {
			return;
		}
		if (!title && !view->container->title) {
			return;
		}
	}

	free(view->container->title);
	view->container->title = NULL;
	free(view->container->pending.formatted_title);
	view->container->pending.formatted_title = NULL;

	size_t len = parse_title_format(view->container, NULL);

	if (len) {
		char *buffer = calloc(len + 1, sizeof(char));
		if (!sway_assert(buffer, "Unable to allocate title string")) {
			return;
		}

		parse_title_format(view->container, buffer);
		view->container->pending.formatted_title = buffer;
	}

	view->container->title = title ? strdup(title) : NULL;

	node_set_dirty(&view->container->node);

	ipc_event_window(view->container, "title");

	if (view->foreign_toplevel && title) {
		wlr_foreign_toplevel_handle_v1_set_title(view->foreign_toplevel, title);
	}

	if (view->ext_foreign_toplevel) {
		update_ext_foreign_toplevel(view);
	}
}

bool view_is_visible(struct sway_view *view) {
	if (view->container->node.destroying) {
		return false;
	}
	struct sway_workspace *workspace = view->container->pending.workspace;
	if (!workspace && view->container->pending.fullscreen_mode != FULLSCREEN_GLOBAL) {
		bool fs_global_descendant = false;
		struct sway_container *parent = view->container->pending.parent;
		while (parent) {
			if (parent->pending.fullscreen_mode == FULLSCREEN_GLOBAL) {
				fs_global_descendant = true;
			}
			parent = parent->pending.parent;
		}
		if (!fs_global_descendant) {
			return false;
		}
	}

	if (!container_is_sticky_or_child(view->container) && workspace &&
			!workspace_is_visible(workspace)) {
		return false;
	}
	// Check view isn't hidden by another fullscreen view
	struct sway_container *fs = root->fullscreen_global ?
		root->fullscreen_global : workspace->fullscreen;
	if (fs && !container_is_fullscreen_or_child(view->container) &&
			!container_is_transient_for(view->container, fs)) {
		return false;
	}
	return true;
}

bool view_is_fully_visible(struct sway_view *view) {
	if (!view_is_visible(view)) {
		return false;
	}
	struct sway_workspace *workspace = view->container->pending.workspace;
	// Check view isn't hidden by another fullscreen view
	struct sway_container *fs = root->fullscreen_global ?
		root->fullscreen_global : workspace ? workspace->fullscreen : NULL;
	if (fs && (container_is_fullscreen_or_child(view->container) ||
			container_is_transient_for(view->container, fs))) {
		return true;
	}
	if (!workspace) {
		return false;
	}
	struct wlr_box box_c, box_o;
	layout_container_global_wlr_box(view->container, false, &box_c);
	bool floating = container_is_floating(view->container);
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
	if (!wlr_box_contains_box(&box_o, &box_c)) {
		return false;
	}
	// Now verify there is no other floating window above it
	int idx = list_find(workspace->floating, view->container);
	for (int i = 0; i < workspace->floating->length; ++ i) {
		struct sway_container *con = workspace->floating->items[i];
		if (i > idx) {
			struct wlr_box box;
			layout_container_global_wlr_box(con, false, &box);
			if (wlr_box_intersects(&box_c, &box)) {
				return false;
			}
		}
	}
	// This is missing the case where a floating window is in more than
	// one output. In that case, we only check if there are no other windows
	// above it in the current workspace. We would also need to check all the
	// other possible outputs to see if any other floating window overlaps
	// with the one we are testing, but we don't know the position of the
	// window relative to the others, because the window is not in the other
	// workspace's floating window list.
	return true;
}

void view_set_urgent(struct sway_view *view, bool enable) {
	if (view_is_urgent(view) == enable) {
		return;
	}
	if (enable) {
		struct sway_seat *seat = input_manager_current_seat();
		if (seat_get_focused_container(seat) == view->container) {
			return;
		}
		clock_gettime(CLOCK_MONOTONIC, &view->urgent);
		container_update_itself_and_parents(view->container);

		// Lua callbacks
		lua_execute_view_urgent_cbs(view);
	} else {
		view->urgent = (struct timespec){ 0 };
		if (view->urgent_timer) {
			wl_event_source_remove(view->urgent_timer);
			view->urgent_timer = NULL;
		}
	}

	ipc_event_window(view->container, "urgent");

	if (!container_is_scratchpad_hidden_or_child(view->container)) {
		workspace_detect_urgent(view->container->pending.workspace);
	}
}

bool view_is_urgent(struct sway_view *view) {
	return view->urgent.tv_sec || view->urgent.tv_nsec;
}

void view_remove_saved_buffer(struct sway_view *view) {
	if (!sway_assert(view->saved_surface_tree, "Expected a saved buffer")) {
		return;
	}

	wlr_scene_node_destroy(&view->saved_surface_tree->node);
	view->saved_surface_tree = NULL;
	wlr_scene_node_set_enabled(&view->content_tree->node, true);
}

struct sway_saved_buffer {
	struct wlr_fbox box; // in view's surface coordinates
	struct wlr_fbox src_box;
	double content_width, content_height; // view's surface coordinates
	struct wl_listener destroy;
};

static void saved_buffer_handle_destroy(struct wl_listener *listener, void *data) {
	struct sway_saved_buffer *saved = wl_container_of(listener, saved, destroy);
	wl_list_remove(&saved->destroy.link);
	free(saved);
}

static void view_save_buffer_iterator(struct wlr_scene_buffer *buffer,
		int sx, int sy, void *data) {
	struct sway_view *view = data;
	struct wlr_scene_tree *tree = view->saved_surface_tree;

	struct wlr_scene_buffer *sbuf = wlr_scene_buffer_create(tree, NULL);
	if (!sbuf) {
		sway_log(SWAY_ERROR, "Could not allocate a scene buffer when saving a surface");
		return;
	}

	// Position of a view's node is in surface coordinates
	const double scale = view_get_total_scale(view);
	const struct wlr_fbox box = {
		.x = sx / scale,
		.y = sy / scale,
		.width = buffer->dst_width / scale,
		.height = buffer->dst_height / scale,
	};
	wlr_scene_buffer_set_dest_size(sbuf,
		buffer->dst_width, buffer->dst_height);
	wlr_scene_buffer_set_radius(sbuf, buffer->radius_top, buffer->radius_bottom);
	wlr_scene_buffer_set_opaque_region(sbuf, &buffer->opaque_region);
	wlr_scene_buffer_set_opacity(sbuf, buffer->opacity);
	wlr_scene_buffer_set_filter_mode(sbuf, buffer->filter_mode);
	wlr_scene_buffer_set_transfer_function(sbuf, buffer->transfer_function);
	wlr_scene_buffer_set_primaries(sbuf, buffer->primaries);
	wlr_scene_buffer_set_source_box(sbuf, &buffer->src_box);
	wlr_scene_node_set_position(&sbuf->node, box.x, box.y);
	wlr_scene_buffer_set_transform(sbuf, buffer->transform);
	wlr_scene_buffer_set_buffer(sbuf, buffer->buffer);

	struct sway_saved_buffer *saved = calloc(1, sizeof(struct sway_saved_buffer));
	if (!saved) {
		return;
	}
	saved->box = box;
	saved->src_box = buffer->src_box;
	const double content_scale = view_is_content_scaled(view) ?	view_get_content_scale(view) : 1.0;
	view_get_animation_sizes(view, &view->container->current,
		&saved->content_width, &saved->content_height);
	saved->content_width /= content_scale;
	saved->content_height /= content_scale;
	saved->destroy.notify = saved_buffer_handle_destroy;
	wl_signal_add(&sbuf->node.events.destroy, &saved->destroy);
	sbuf->node.data = saved;
}

void view_save_buffer(struct sway_view *view) {
	if (!sway_assert(!view->saved_surface_tree, "Didn't expect saved buffer")) {
		view_remove_saved_buffer(view);
	}

	view->saved_surface_tree = wlr_scene_tree_create(view->scene_tree);
	if (!view->saved_surface_tree) {
		sway_log(SWAY_ERROR, "Could not allocate a scene tree node when saving a surface");
		return;
	}

	// Place the saved surface right above the real one, which it replaces.
	// That is below the content that is fading out in a crossfade, if there
	// is any, and below the output handler, which is always above the real
	// surface, so we don't send spurious events to the foreign toplevel
	// handler. Also, the saved surface tree is disabled until it is ready to
	// replace the real surface.
	wlr_scene_node_place_above(&view->saved_surface_tree->node, &view->content_tree->node);
	wlr_scene_node_set_enabled(&view->saved_surface_tree->node, false);

	wlr_scene_node_for_each_buffer(&view->content_tree->node,
		view_save_buffer_iterator, view);

	wlr_scene_node_set_enabled(&view->content_tree->node, false);
	wlr_scene_node_set_enabled(&view->saved_surface_tree->node, true);
}

void view_end_crossfade(struct sway_view *view) {
	if (view->crossfade_tree) {
		wlr_scene_node_destroy(&view->crossfade_tree->node);
		view->crossfade_tree = NULL;
	}
}

// The crossfade of the container ended, or it started another one
static void crossfade_done(void *data) {
	struct sway_container *con = data;
	struct sway_view *view = con->view;
	if (view->container == con && !con->animation.crossfade.animating) {
		view_end_crossfade(view);
	}
	node_unref(&con->node);
}

void view_begin_crossfade(struct sway_view *view,
		struct sway_animation_spec *spec) {
	struct sway_container *con = view->container;
	sway_log(SWAY_DEBUG, "Container %p: crossfade to its new content", con);
	view_end_crossfade(view);

	view->crossfade_tree = view->saved_surface_tree;
	view->saved_surface_tree = NULL;
	wlr_scene_node_set_enabled(&view->content_tree->node, true);

	// The input goes to the surface that is below
	struct wlr_scene_node *node;
	wl_list_for_each(node, &view->crossfade_tree->children, link) {
		wlr_scene_buffer_from_node(node)->point_accepts_input =	handle_point_accepts_input;
	}

	// Its opacity goes from 1 to 0. The container cannot be destroyed before the
	// animation is over.
	node_ref(&con->node);
	struct sway_workspace *ws = con->current.workspace;
	struct sway_animation_group *group = animation_group_create(
		server.animation_manager, crossfade_done, con);
	const struct sway_animation_options options = {
		.spec = spec,
		.group = group,
		.clock = ws ? output_animation_clock(ws->output) : NULL,
	};
	// Set origin (1.0) and target (0.0)
	animated_variable_set(&con->animation.crossfade, 1.0, NULL);
	animated_variable_set(&con->animation.crossfade, 0.0, &options);
	animation_group_commit(group);
	animation_group_unref(group);
}

bool view_is_transient_for(struct sway_view *child,
		struct sway_view *ancestor) {
	return child->impl->is_transient_for &&
		child->impl->is_transient_for(child, ancestor);
}

bool view_can_tear(struct sway_view *view) {
	switch (view->tearing_mode) {
	case TEARING_OVERRIDE_FALSE:
		return false;
	case TEARING_OVERRIDE_TRUE:
		return true;
	case TEARING_WINDOW_HINT:
		return view->tearing_hint ==
			WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC;
	}
	return false;
}

static void send_frame_done_iterator(struct wlr_scene_buffer *scene_buffer,
		int x, int y, void *data) {
	struct timespec *when = data;
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(scene_buffer);
	if (scene_surface == NULL) {
		return;
	}
	wlr_surface_send_frame_done(scene_surface->surface, when);
}

void view_send_frame_done(struct sway_view *view) {
	struct timespec when;
	clock_gettime(CLOCK_MONOTONIC, &when);

	struct wlr_scene_node *node;
	wl_list_for_each(node, &view->content_tree->children, link) {
		wlr_scene_node_for_each_buffer(node, send_frame_done_iterator, &when);
	}
}

const float VIEW_MIN_CONTENT_SCALE = 0.2f;
const float VIEW_MAX_CONTENT_SCALE = 4.0f;

void view_set_content_scale(struct sway_view *view, float scale) {
	if (scale < VIEW_MIN_CONTENT_SCALE) {
		scale = VIEW_MIN_CONTENT_SCALE;
	} else if (scale > VIEW_MAX_CONTENT_SCALE) {
		scale = VIEW_MAX_CONTENT_SCALE;
	}
#if WLR_HAS_XWAYLAND
	// Safeguard for Xwayland windows.Read `man 5 scroll`: scale_content.
	if (view->type == SWAY_VIEW_XWAYLAND && scale < 1.0f) {
		scale = 1.0f;
	}
#endif
	if (view->content_scale != scale) {
		view->content_scale = scale;
		arrange_container(view->container);
		transaction_commit_dirty();
	}
}

void view_increment_content_scale(struct sway_view *view, double increment) {
	double scale = increment + (view->content_scale <= 0.0f ? 1.0 : view->content_scale);
	view_set_content_scale(view, scale);
}

#if WLR_HAS_XWAYLAND
static struct wlr_xwayland_surface *xwayland_surface_from_wlr_surface(struct wlr_surface *surface) {
	while (surface) {
		struct wlr_xwayland_surface *xsurface =
			wlr_xwayland_surface_try_from_wlr_surface(surface);
		if (xsurface) {
			return xsurface;
		}
		struct wlr_subsurface *subsurface = wlr_subsurface_try_from_wlr_surface(surface);
		if (!subsurface) {
			return NULL;
		}
		surface = subsurface->parent;
	}
	return NULL;
}

static float xwayland_surface_output_scale(struct wlr_xwayland_surface *xsurface) {
	if (!xsurface || !root || !root->output_layout) {
		return 1.0f;
	}
	struct wlr_output *output = wlr_output_layout_output_at_physical(
			root->output_layout, xsurface->x, xsurface->y);
	return output ? output->scale : 1.0f;
}

static float view_get_output_scale(struct sway_view *view) {
	if (view->container) {
		struct sway_workspace *workspace = view->container->pending.workspace;
		if (workspace && workspace->output) {
			return workspace->output->wlr_output->scale;
		}
	}
	if (!config->xwayland_output_scale && view->type == SWAY_VIEW_XWAYLAND) {
		return xwayland_surface_output_scale(view->wlr_xwayland_surface);
	}
	return 1.0f;
}
#endif

float view_get_surface_content_scale(struct wlr_surface *surface) {
	struct sway_view *view = surface ? view_from_wlr_surface(surface) : NULL;
	if (view) {
		float scale = view_get_content_scale(view);
		return scale > 0.0f ? scale : 1.0f;
	}
#if WLR_HAS_XWAYLAND
	if (surface && !config->xwayland_output_scale) {
		struct wlr_xwayland_surface *xsurface = xwayland_surface_from_wlr_surface(surface);
		if (xsurface) {
			float oscale = xwayland_surface_output_scale(xsurface);
			if (oscale != 1.0f) {
				return 1.0f / oscale;
			}
		}
	}
#endif
	return 1.0f;
}

// Returns the scale we should use for clients so it is a multiple of 1/120
// as defined in the fractional scale protocol, otherwise there is a mismatch
// between the buffer's expected size and the one returned by the client
static double view_content_scale_for_client(struct sway_view *view) {
	double oscale = 1.0;
	if (view->container) {
		struct sway_workspace *workspace = view->container->pending.workspace;
		if (workspace && workspace->output) {
			oscale = workspace->output->wlr_output->scale;
		}
	}
	return round(view->content_scale * oscale * 120.0) / (120.0 * oscale);
}

float view_get_content_scale(struct sway_view *view) {
#if WLR_HAS_XWAYLAND
	if (!config->xwayland_output_scale && view->type == SWAY_VIEW_XWAYLAND) {
		float oscale = view_get_output_scale(view);
		if (oscale != 1.0f) {
			float content_scale = view->content_scale > 0.0f ? view->content_scale : 1.0f;
			return content_scale / oscale;
		}
	}
#endif
	return view->content_scale > 0.0f ?
		view_content_scale_for_client(view) : view->content_scale;
}

void view_reset_content_scale(struct sway_view *view) {
	if (view->content_scale > 0.0f) {
		view->content_scale = -1.0f;
		arrange_container(view->container);
		transaction_commit_dirty();
	}
}

bool view_is_content_scaled(struct sway_view *view) {
	return view_get_content_scale(view) > 0.0f;
}

double view_get_surface_units(struct sway_view *view) {
#if WLR_HAS_XWAYLAND
	if (!config->xwayland_output_scale && view->type == SWAY_VIEW_XWAYLAND) {
		// The same arithmetic as view_get_xwayland_position()
		const float oscale = view_get_output_scale(view);
		if (oscale != 1.0f) {
			return view->content_scale > 0.0f ?
				(double)oscale / view->content_scale : oscale;
		}
	}
#endif
	return view->content_scale > 0.0f ?
		1.0 / view_content_scale_for_client(view) : 1.0;
}

double view_layout_to_surface(struct sway_view *view, double length) {
	return length * view_get_surface_units(view);
}

double view_surface_to_layout(struct sway_view *view, double length) {
	return length / view_get_surface_units(view);
}

static void view_get_borders(struct sway_view *view, const struct sway_container_state *state,
		double *border_horiz, double *border_vert) {
	*border_horiz = state->width - view_content_to_layout(view, state->content_width);
	*border_vert = state->height - view_content_to_layout(view, state->content_height);
}

void view_get_animation_sizes(struct sway_view *view,
		const struct sway_container_state *state, double *wt, double *ht) {
	struct sway_container *con = view->container;
	double border_horiz, border_vert;
	view_get_borders(view, state, &border_horiz, &border_vert);
	if (con->animation.w.animating || con->animation.h.animating) {
		*wt = fmax(con->animation.w.value - border_horiz, 0.0);
		*ht = fmax(con->animation.h.value - border_vert, 0.0);
	} else {
		*wt = fmax(con->animation.w.target - border_horiz, 0.0);
		*ht = fmax(con->animation.h.target - border_vert, 0.0);
	}
}

void view_get_animation_scales(struct sway_view *view,
		double *wscale, double *hscale) {
	*wscale = 1.0;
	*hscale = 1.0;
	if (!view || !view->container) {
		return;
	}
	struct sway_container *con = view->container;
	const bool animating = con->animation.w.animating || con->animation.h.animating;
	const double scale = layout_transform_container_scale(con, true);
	if (animating ? animation_get_config()->style != ANIM_STYLE_SCALE : scale == 1.0) {
		// The content has its size
		return;
	}
	// The content is scaled anyway, so make it fill the inside of its borders
	double wt, ht;
	view_get_animation_sizes(view, &con->pending, &wt, &ht);
	const double w1 = view_surface_to_layout(view, con->pending.content_width);
	const double h1 = view_surface_to_layout(view, con->pending.content_height);
	if (w1 > 0.0 && h1 > 0.0) {
		*wscale = container_snap_length(con, scale * wt) / (scale * w1);
		*hscale = container_snap_length(con, scale * ht) / (scale * h1);
	}
}

static void clip_view(struct sway_view *view) {
	if (!view || !view->container) {
		return;
	}

	if (wl_list_empty(&view->content_tree->children)) {
		return;
	}

	if (animation_enabled() && animation_get_config()->style == ANIM_STYLE_CLIP) {
		double wt, ht;
		view_get_animation_sizes(view, &view->container->pending, &wt, &ht);
		double content_scale = view_is_content_scaled(view) ?
			view_get_content_scale(view) : 1.0;
		// clip == {0) means no clipping, so use at least 1
		struct wlr_box clip = {
			.x = view->geometry.x,
			.y = view->geometry.y,
			.width = (int) fmax(1.0, round(wt / content_scale)),
			.height = (int) fmax(1.0, round(ht / content_scale))
		};
		wlr_scene_subsurface_tree_set_clip(&view->content_tree->node, &clip);
	} else {
		bool clip_to_geometry = true;

		if (container_is_floating(view->container)) {
			clip_to_geometry = !view->using_csd;
		}
		if (clip_to_geometry) {
			const struct sway_container_state *state = &view->container->pending;
			struct wlr_box clip = {
				.x = view->geometry.x,
				.y = view->geometry.y,
			};
			view_get_configure_size(view, state->content_x, state->content_y,
				state->content_width, state->content_height, &clip.width, &clip.height);
			wlr_scene_subsurface_tree_set_clip(&view->content_tree->node, &clip);
		}
	}
}

static void view_reconfigure_iterator(struct wlr_scene_buffer *buffer,
		int sx, int sy, void *user_data) {
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
	wlr_scene_surface_reconfigure(scene_surface);
}

// The old content of the view is still on top of the new one, fading out. It
// also follows the animation of the container's size, either scaled to its
// new size, or clipped by it.
static void view_reconfigure_crossfade(struct sway_view *view) {
	struct sway_container *con = view->container;
	if (!view->crossfade_tree || !con) {
		return;
	}
	// The old content fades out over the new one, which is opaque. When the
	// container is translucent, the new content needs to fade in at the same
	// time, so the opacity of both together is always the one of the container.
	const struct sway_animated_variable *a = &con->animation.a;
	const double alpha = a->origin != a->target ? a->value : con->pending.alpha;
	const double fade = con->animation.crossfade.value;
	if (alpha < 1.0) {
		output_configure_scene(NULL, &view->scene_tree->node,
			alpha * (1.0 - fade) / (1.0 - alpha * fade));
	}
	output_configure_scene(NULL, &view->crossfade_tree->node, alpha * fade);

	if (con->node.destroying) {
		// A view that is closing does not change size anymore
		return;
	}
	const double scale = view_get_total_scale(view);
	const double content_scale = view_is_content_scaled(view) ?
		view_get_content_scale(view) : 1.0;
	// The size of the content in this frame, in surface coordinates
	double width, height;
	view_get_animation_sizes(view, &con->pending, &width, &height);
	width /= content_scale;
	height /= content_scale;
	const bool scaled = animation_get_config()->style == ANIM_STYLE_SCALE;

	struct wlr_scene_node *node;
	wl_list_for_each(node, &view->crossfade_tree->children, link) {
		const struct sway_saved_buffer *saved = node->data;
		struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
		if (!saved || !buffer->buffer) {
			continue;
		}
		struct wlr_fbox box = saved->box;
		if (scaled) {
			const double wscale = saved->content_width > 0.0 ?
				width / saved->content_width : 1.0;
			const double hscale = saved->content_height > 0.0 ?
				height / saved->content_height : 1.0;
			box.x *= wscale;
			box.y *= hscale;
			box.width *= wscale;
			box.height *= hscale;
		}
		// Only the part inside the view's content is displayed
		const struct wlr_fbox full = box;
		box.width = fmin(box.width, width - box.x);
		box.height = fmin(box.height, height - box.y);
		const bool visible = box.width * scale >= 1.0 && box.height * scale >= 1.0;
		wlr_scene_node_set_enabled(node, visible);
		if (!visible) {
			continue;
		}
		struct wlr_fbox src_box = saved->src_box;
		if (box.width < full.width || box.height < full.height) {
			// The source box is in buffer coordinates, and the part to keep
			// (top left), is in those of the surface
			int buffer_width = buffer->buffer->width;
			int buffer_height = buffer->buffer->height;
			wlr_fbox_transform(&src_box, &src_box, buffer->transform,
				buffer_width, buffer_height);
			wlr_output_transform_coords(buffer->transform,
				&buffer_width, &buffer_height);
			src_box.width *= box.width / full.width;
			src_box.height *= box.height / full.height;
			wlr_fbox_transform(&src_box, &src_box,
				wlr_output_transform_invert(buffer->transform),
				buffer_width, buffer_height);
		}
		wlr_scene_buffer_set_source_box(buffer, &src_box);
		wlr_scene_node_set_position(node, box.x, box.y);
		wlr_scene_buffer_set_dest_size(buffer, box.width * scale, box.height * scale);
	}
}

void view_reconfigure(struct sway_view *view) {
	if (!view) {
		return;
	}
	wlr_scene_node_rescale_position(&view->content_tree->node);
	wlr_scene_node_for_each_buffer(&view->content_tree->node,
		view_reconfigure_iterator, NULL);

	clip_view(view);
	view_reconfigure_crossfade(view);
}

double view_get_total_scale(struct sway_view *view) {
	if (!view) {
		return -1.0;
	}
	struct sway_container *container = view->container;
	if (!container) {
		return -1.0;
	}
	// What is on screen, like the container position
	double scale = layout_transform_container_scale(container, true);
	if (view_is_content_scaled(view)) {
		scale *= view_get_content_scale(view);
	}
	return scale;
}

bool view_can_minimize_to_scratchpad(struct sway_view *view) {
	if (view) {
		if ((config->scratchpad_minimize && view->scratchpad_minimize == SCRATCHPAD_MINIMIZE_DEFAULT) ||
			view->scratchpad_minimize == SCRATCHPAD_MINIMIZE_TRUE) {
			return true;
		}
	}
	return false;
}
