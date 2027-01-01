#include <math.h>
#include <strings.h>
#include "list.h"
#include "sway/commands.h"
#include "sway/config.h"
#include "sway/input/input-manager.h"
#include "sway/input/seat.h"
#include "sway/server.h"
#include "sway/tree/arrange.h"
#include "sway/tree/container.h"
#include "sway/tree/node.h"
#include "sway/tree/tiler.h"
#include "sway/tree/workspace.h"

// Top level containers in *scroll* can adopt a semi-automatic layout. Operations
// like resize, move etc. on views of that layout need an after the fact
// arrangement so the layout keeps its intended shape.
//
// The functions in this file take care of arranging and maintaining the layouts
// and hierarchies of containers consistent.

static const char *const names[] = {
	[LAYOUT_UNSET] = "unset",
	[LAYOUT_NONE] = "none",
	[LAYOUT_SPLITV] = "splitv",
	[LAYOUT_SPLITH] = "splith",
	[LAYOUT_MASTER] = "master",
	[LAYOUT_DWINDLE] = "dwindle",
};

const char *tiler_kind_name(enum sway_layout_kind kind) {
	return names[kind];
}

bool tiler_kind_parse(const char *name, enum sway_layout_kind *kind) {
	for (int i = LAYOUT_NONE; i < LAYOUT_COUNT; ++i) {
		if (strcasecmp(name, names[i]) == 0) {
			*kind = i;
			return true;
		}
	}
	return false;
}

bool tiler_parse_edge(const char *name, enum wlr_edges *edge) {
	static const char *const edges[] = {
		[WLR_EDGE_NONE] = "none",
		[WLR_EDGE_LEFT] = "left",
		[WLR_EDGE_RIGHT] = "right",
		[WLR_EDGE_TOP] = "up",
		[WLR_EDGE_BOTTOM] = "down",
	};
	for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); ++i) {
		if (edges[i] && strcasecmp(name, edges[i]) == 0) {
			*edge = i;
			return true;
		}
	}
	return false;
}

static struct sway_container *child(struct sway_container *con, int index) {
	return con->pending.children->items[index];
}

static struct sway_container *split_root(struct sway_container *top) {
	for (int i = 0; i < top->pending.children->length; ++i) {
		if (!child(top, i)->view) {
			return child(top, i);
		}
	}
	return NULL;
}

enum sway_layout_kind tiler_kind(struct sway_container *con) {
	struct sway_container *top = container_toplevel_ancestor(con);
	const enum sway_layout_kind kind = top->tiler.kind;
	if (kind == LAYOUT_UNSET || top->view || !top->pending.workspace ||
			container_is_floating(top)) {
		return LAYOUT_NONE;
	}
	if (kind == LAYOUT_SPLITV || kind == LAYOUT_SPLITH) {
		// The user can change the split, or remove it
		struct sway_container *root = split_root(top);
		return !root ? LAYOUT_NONE :
			root->pending.layout == L_HORIZ ? LAYOUT_SPLITH : LAYOUT_SPLITV;
	}
	return kind;
}

bool tiler_is_auto(struct sway_container *con) {
	return tiler_kind(con) >= LAYOUT_MASTER;
}

static enum sway_container_layout across(enum sway_container_layout layout) {
	return layout == L_HORIZ ? L_VERT : L_HORIZ;
}

static enum sway_container_layout edge_axis(enum wlr_edges edge) {
	return edge & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT) ? L_HORIZ : L_VERT;
}

static bool edge_first(enum wlr_edges edge) {
	return edge & (WLR_EDGE_LEFT | WLR_EDGE_TOP);
}

static enum wlr_edges axis_edge(enum sway_container_layout axis, bool first) {
	return axis == L_HORIZ ? (first ? WLR_EDGE_LEFT : WLR_EDGE_RIGHT) :
		(first ? WLR_EDGE_TOP : WLR_EDGE_BOTTOM);
}

static double *fraction(struct sway_container *con, enum sway_container_layout axis) {
	return axis == L_HORIZ ? &con->width_fraction : &con->height_fraction;
}

// Change the layout of a split, its children keep their shares
static void set_layout(struct sway_container *con, enum sway_container_layout layout) {
	if (con->pending.layout == layout) {
		return;
	}
	for (int i = 0; i < con->pending.children->length; ++i) {
		*fraction(child(con, i), layout) = *fraction(child(con, i), con->pending.layout);
	}
	con->pending.layout = layout;
	container_update_representation(con);
	node_set_dirty(&con->node);
}

// There are new splits, or containers with a different parent
static bool changed;
// The tree is changing. Wait until re-arranging the layout shape
static int busy;

void tiler_hold(void) {
	++busy;
}

void tiler_release(void) {
	--busy;
}

static void focus_new_splits(void) {
	struct sway_seat *seat;
	wl_list_for_each(seat, &server.input->seats, link) {
		struct sway_container *focus = seat_get_focused_container(seat);
		if (changed && focus) {
			container_raise_focus_chain(seat, focus, NULL);
		}
	}
	changed = false;
}

static void replace_aligned(struct sway_container *con, struct sway_container *replacement) {
	struct sway_workspace *workspace = replacement->pending.workspace;
	if (workspace && workspace->layout.align_container == con) {
		workspace->layout.align_container = replacement;
	}
}

static struct sway_container *wrap(struct sway_container *con, enum sway_container_layout layout) {
	struct sway_container *parent = con->pending.parent;
	const int index = list_find(parent->pending.children, con);
	tiler_hold();
	container_detach(con);
	struct sway_container *split = layout_wrap_into_container(con, layout);
	container_insert_child(parent, split, index);
	replace_aligned(con, split);
	con->toggle_size.state = TOGGLE_STATE_NONE;
	changed = true;
	tiler_release();
	return split;
}

// Place `con` at `index` of `parent`
static void place(struct sway_container *con, struct sway_container *parent, int index) {
	struct sway_container *old = con->pending.parent;
	if (old == parent && list_find(parent->pending.children, con) == index) {
		return;
	}
	struct sway_container *first = child(parent, 0);
	changed = true;
	container_insert_child(parent, con, index);
	if (layout_container_is_toplevel(parent)) {
		con->width_fraction = first->width_fraction;
		con->height_fraction = first->height_fraction;
		con->toggle_size = first->toggle_size;
	} else if (old != parent) {
		*fraction(con, parent->pending.layout) = 0.0; // equal share
		con->toggle_size.state = TOGGLE_STATE_NONE;
	}
	if (old->pending.children->length == 0) {
		replace_aligned(old, con);
	}
	node_set_dirty(&con->node);
}

static void remove_empty_splits(struct sway_container *con) {
	for (int i = con->pending.children->length - 1; i >= 0; --i) {
		if (!child(con, i)->view) {
			remove_empty_splits(child(con, i));
		}
	}
	container_reap_empty(con);
}

// Shapes

struct shape {
	struct sway_container *window;
	enum sway_container_layout layout;
	double share; // of the split, 0.0 to keep the container's current one
	list_t *children; // struct shape
};

static struct shape *shape_create(struct shape *parent, struct sway_container *window,
		enum sway_container_layout layout, double share) {
	struct shape *shape = calloc(1, sizeof(struct shape));
	*shape = (struct shape){
		.window = window,
		.layout = layout,
		.share = share,
		.children = create_list()
	};
	if (parent) {
		list_add(parent->children, shape);
	}
	return shape;
}

static void shape_destroy(struct shape *shape) {
	for (int i = 0; i < shape->children->length; ++i) {
		shape_destroy(shape->children->items[i]);
	}
	list_free(shape->children);
	free(shape);
}

// Make `shape` the child `index` of `parent` container. It uses the shape's
// splits, except the ones in `used`, so nothing changes if the tree already
// has that shape
static void shape_apply(struct shape *shape, struct sway_container *parent, int index, list_t *used) {
	struct sway_container *con = shape->window;
	if (!con) {
		struct shape *first = shape;
		while (!first->window) {
			first = first->children->items[0];
		}
		con = index < parent->pending.children->length ? child(parent, index) : NULL;
		if (!con || !container_has_ancestor(first->window, con) || list_find(used, con) >= 0) {
			con = first->window->pending.parent;
		}
		if (!layout_container_is_split(con) || list_find(used, con) >= 0) {
			con = wrap(first->window, shape->layout);
		}
		list_add(used, con);
	}
	place(con, parent, index);
	if (shape->share > 0.0) {
		*fraction(con, parent->pending.layout) = shape->share;
	}
	if (!shape->window) {
		set_layout(con, shape->layout);
	}
	for (int i = 0; i < shape->children->length; ++i) {
		shape_apply(shape->children->items[i], con, i, used);
	}
}

// Split `ref` with `con`, which has no parent and gets `share` of its space
static void split(struct sway_container *ref, struct sway_container *con,
		enum wlr_edges edge, double share) {
	const enum sway_container_layout axis = edge_axis(edge);
	wrap(ref, axis);
	container_add_sibling(ref, con, !edge_first(edge));
	con->width_fraction = ref->width_fraction;
	con->height_fraction = ref->height_fraction;
	*fraction(con, axis) *= share;
	*fraction(ref, axis) *= 1.0 - share;
	con->toggle_size.state = TOGGLE_STATE_NONE;
}

// Master layout

// Its windows in order
struct areas {
	list_t *master, *stack;
};

static void collect(struct sway_container *con, void *data) {
	struct areas *areas = data;
	if (con->view) {
		const bool master = con->tiler.master && tiler_kind(con) == LAYOUT_MASTER;
		list_add(master ? areas->master : areas->stack, con);
	}
}

static void set_master(struct sway_container *con, void *master) {
	con->tiler.master = *(bool *)master;
}

void tiler_set_master(struct sway_container *con, bool master) {
	set_master(con, &master);
	container_for_each_child(con, set_master, &master);
}

static struct sway_container *first_window(struct sway_container *con) {
	while (!con->view) {
		con = child(con, 0);
	}
	return con;
}

static struct areas areas_create(struct sway_container *top) {
	struct areas areas = {
		.master = create_list(),
		.stack = create_list()
	};
	container_for_each_child(top, collect, &areas);
	return areas;
}

static void areas_destroy(struct areas *areas) {
	list_free(areas->master);
	list_free(areas->stack);
}

static list_t *windows_create(struct sway_container *con) {
	struct areas areas = areas_create(con);
	list_cat(areas.master, areas.stack);
	list_free(areas.stack);
	return areas.master;
}

static struct sway_container *window_at(list_t *windows, int index) {
	return windows->items[index < 0 ? windows->length + index : index];
}

// Add the windows from `begin` to `end` to `root`
static void add_area(struct shape *root, list_t *windows, int begin, int end, double share) {
	struct shape *area = end - begin > 1 ?
		shape_create(root, NULL, across(root->layout), share) : root;
	for (int i = begin; i < end; ++i) {
		shape_create(area, windows->items[i], L_NONE, area == root ? share : 0.0);
	}
}

static void master_arrange(struct sway_container *top) {
	const struct sway_tiler *tiler = &top->tiler;
	struct areas areas = areas_create(top);
	list_t *master = areas.master, *stack = areas.stack;
	// There is always a master, and a stack if there are more windows
	if (master->length == 0) {
		window_at(stack, 0)->tiler.master = true;
		list_add(master, window_at(stack, 0));
		list_del(stack, 0);
	} else if (stack->length == 0 && master->length > 1) {
		window_at(master, -1)->tiler.master = false;
		list_add(stack, window_at(master, -1));
		list_del(master, master->length - 1);
	}
	struct shape *root;
	if (stack->length == 0) {
		root = shape_create(NULL, window_at(master, 0), L_NONE, 0.0);
	} else {
		root = shape_create(NULL, NULL, edge_axis(tiler->side), 0.0);
		// The windows of the stack that go before the master area
		const bool centered = tiler->centered && stack->length > 1;
		const int before = centered ? stack->length / 2 :
			edge_first(tiler->side) ? 0 : stack->length;
		const double share = (1.0 - tiler->ratio) / (centered ? 2 : 1);
		add_area(root, stack, 0, before, share);
		add_area(root, master, 0, master->length, tiler->ratio);
		add_area(root, stack, before, stack->length, share);
	}
	list_t *used = create_list();
	shape_apply(root, top, 0, used);
	list_free(used);
	shape_destroy(root);
	areas_destroy(&areas);
}

// Dwindle layout

static enum wlr_edges dwindle_edge(struct sway_container *con, bool first) {
	struct sway_workspace *workspace = con->pending.workspace;
	// Use the fractions, because its size may be toggled
	const double width = con->width_fraction * workspace->width *
		config->layout_options[LAYOUT_DWINDLE].split_width_multiplier;
	return axis_edge(width > con->height_fraction * workspace->height ? L_HORIZ : L_VERT, first);
}

// Split `ref` for `con`
static void dwindle_split(struct sway_container *ref, struct sway_container *con, enum wlr_edges edge) {
	split(ref, con, edge, 1.0 - config->layout_options[LAYOUT_DWINDLE].ratio);
}

static void dwindle_arrange(struct sway_container *con, int max) {
	list_t *children = con->pending.children;
	while (children->length > max) {
		struct sway_container *next = child(con, max);
		struct sway_container *last = child(con, max - 1);
		container_detach(next);
		while (!last->view) {
			last = child(last, last->pending.children->length - 1);
		}
		dwindle_split(last, next, dwindle_edge(last, false));
	}
	for (int i = children->length - 1; i >= 0; --i) {
		if (!child(con, i)->view) {
			dwindle_arrange(child(con, i), 2);
		}
	}
	if (max > 1 && children->length == 1) {
		container_flatten(con);
		changed = true;
	}
}

// Common

static void split_arrange(struct sway_container *top) {
	struct sway_container *root = split_root(top);
	for (int i = 0; child(top, 0) != root; ++i) {
		place(child(top, 0), root, i);
	}
	while (top->pending.children->length > 1) {
		place(child(top, 1), root, root->pending.children->length);
	}
}

static void find_empty(struct sway_container *con, void *data) {
	if (!con->view && con->pending.children->length == 0) {
		*(bool *)data = true;
	}
}

void tiler_arrange(struct sway_container *top) {
	if (busy || top->view) {
		return;
	}
	bool empty = top->pending.children->length == 0;
	container_for_each_child(top, find_empty, &empty);
	if (empty) {
		return;
	}
	const enum sway_layout_kind kind = tiler_kind(top);
	if (top->tiler.kind < LAYOUT_MASTER) {
		top->tiler.kind = kind;
	}
	if (kind == LAYOUT_NONE) {
		return;
	}
	tiler_hold();
	const enum sway_container_layout axis = across(top->pending.layout);
	*fraction(child(top, 0), axis) = *fraction(top, axis);
	if (kind == LAYOUT_MASTER) {
		master_arrange(top);
	} else if (kind == LAYOUT_DWINDLE) {
		dwindle_arrange(top, 1);
	} else {
		split_arrange(top);
	}
	remove_empty_splits(top);
	tiler_release();
	focus_new_splits();
}

void tiler_init(struct sway_container *top, enum sway_layout_kind kind) {
	const struct sway_layout_options *options = &config->layout_options[kind];
	top->tiler = (struct sway_tiler){
		.kind = kind,
		.side = options->side,
		.centered = options->centered,
		.ratio = options->ratio
	};
	tiler_set_master(top, false);
	if (kind == LAYOUT_SPLITV || kind == LAYOUT_SPLITH) {
		wrap(child(top, 0), kind == LAYOUT_SPLITH ? L_HORIZ : L_VERT);
	}
}

void tiler_convert(struct sway_container *top, enum sway_layout_kind kind) {
	list_t *windows = windows_create(top);
	tiler_hold();
	for (int i = 0; i < windows->length; ++i) {
		place(window_at(windows, i), top, i);
	}
	remove_empty_splits(top);
	tiler_release();
	list_free(windows);
	layout_toplevel_set_kind(top, kind);
}

static bool insert_first(struct sway_workspace *workspace) {
	const enum sway_layout_insert pos = layout_modifiers_get_insert(workspace);
	return pos == INSERT_BEFORE || pos == INSERT_BEGINNING;
}

enum wlr_edges tiler_next_edge(struct sway_container *window) {
	const struct sway_tiler *tiler = &container_toplevel_ancestor(window)->tiler;
	const bool first = insert_first(window->pending.workspace);
	if (tiler->kind == LAYOUT_DWINDLE) {
		return tiler->preselect != WLR_EDGE_NONE ? tiler->preselect : dwindle_edge(window, first);
	} else if (config->layout_options[LAYOUT_MASTER].new_master) {
		return tiler->side;
	}
	const enum sway_container_layout axis = edge_axis(tiler->side);
	return window->tiler.master ? axis_edge(axis, !edge_first(tiler->side)) : // the stack
		axis_edge(across(axis), first);
}

// Next to `target`, in the same area and with an equal share
static void insert(struct sway_container *target, struct sway_container *con, bool after, bool master) {
	tiler_set_master(con, master);
	con->width_fraction = target->width_fraction;
	con->height_fraction = target->height_fraction;
	con->toggle_size = target->toggle_size;
	container_add_sibling(target, con, after);
	if (layout_container_is_split(con->pending.parent)) {
		*fraction(con, con->pending.parent->pending.layout) = 0.0;
		con->toggle_size.state = TOGGLE_STATE_NONE;
	}
}

void tiler_add(struct sway_container *active, struct sway_container *con) {
	struct sway_container *top = container_toplevel_ancestor(active);
	struct sway_container *window =
		seat_get_focus_inactive_view(input_manager_current_seat(), &active->node);
	if (top->tiler.kind == LAYOUT_DWINDLE) {
		active = active == top ? window : active;
		dwindle_split(active, con, tiler_next_edge(active));
		con->tiler.used_preselect = top->tiler.preselect;
		top->tiler.preselect = WLR_EDGE_NONE;
		return;
	}
	// Next to the active window, or at one end of the stack
	const enum sway_layout_insert pos =	layout_modifiers_get_insert(top->pending.workspace);
	const bool first = insert_first(top->pending.workspace);
	struct areas areas = areas_create(top);
	if (areas.stack->length > 0 &&
		(window->tiler.master || pos == INSERT_BEGINNING || pos == INSERT_END)) {
		window = window_at(areas.stack, first ? 0 : -1);
	}
	insert(window, con, !first, false);
	areas_destroy(&areas);
}

void tiler_drop(struct sway_container *target, struct sway_container *con, enum wlr_edges edge) {
	struct sway_container *top = container_toplevel_ancestor(target);
	if (top->tiler.kind == LAYOUT_DWINDLE) {
		split(target, con, edge, 0.5);
		return;
	}
	list_t *windows = windows_create(top);
	const bool only = windows->length == 1;
	list_free(windows);
	const bool master = only ? edge == top->tiler.side : target->tiler.master;
	target->tiler.master = only ? !master : master;
	insert(target, con, !edge_first(edge), master);
}

void tiler_settle(struct sway_container *group) {
	const bool dwindle = tiler_kind(group) == LAYOUT_DWINDLE;
	list_t *windows = windows_create(group);
	tiler_hold();
	// The first window takes the place of the group (parent)
	struct sway_container *last = window_at(windows, 0);
	struct sway_container *parent = last->pending.parent;
	container_replace(group, last);
	container_reap_empty(parent);
	changed = true;
	for (int i = 1; i < windows->length; ++i) {
		struct sway_container *window = window_at(windows, i);
		parent = window->pending.parent;
		container_detach(window);
		if (dwindle) {
			dwindle_split(last, window, dwindle_edge(last, false));
		} else {
			insert(last, window, true, last->tiler.master);
		}
		container_reap_empty(parent);
		last = window;
	}
	tiler_release();
	list_free(windows);
}

void tiler_swap_state(struct sway_container *con1, struct sway_container *con2) {
	if (con1->pending.parent || con2->pending.parent) {
		const bool master = first_window(con1)->tiler.master;
		tiler_set_master(con1, first_window(con2)->tiler.master);
		tiler_set_master(con2, master);
	}
}

void tiler_keep_root(struct sway_container *con) {
	const enum sway_layout_kind kind = tiler_kind(con);
	if ((kind == LAYOUT_SPLITV || kind == LAYOUT_SPLITH) &&
			split_root(container_toplevel_ancestor(con)) == con) {
		wrap(con, con->pending.layout);
	}
}

void tiler_exchange(struct sway_container *con1, struct sway_container *con2) {
	struct sway_container *parent1 = con1->pending.parent, *parent2 = con2->pending.parent;
	void **item1 = &parent1->pending.children->items[list_find(parent1->pending.children, con1)];
	void **item2 = &parent2->pending.children->items[list_find(parent2->pending.children, con2)];
	*item1 = con2;
	*item2 = con1;
	con1->pending.parent = parent2;
	con2->pending.parent = parent1;
	container_detach_update_parent_fullscreen_layout(parent1, con1);
	container_detach_update_parent_fullscreen_layout(parent2, con2);
	container_insert_update_parent_fullscreen_layout(parent2, con1);
	container_insert_update_parent_fullscreen_layout(parent1, con2);
	const double width = con1->width_fraction, height = con1->height_fraction;
	con1->width_fraction = con2->width_fraction;
	con1->height_fraction = con2->height_fraction;
	con2->width_fraction = width;
	con2->height_fraction = height;
	tiler_swap_state(con1, con2);
	container_update_representation(parent1);
	container_update_representation(parent2);
	node_set_dirty(&con1->node);
	node_set_dirty(&con2->node);
}

void tiler_placed(struct sway_container *con) {
	con->tiler.used_preselect = WLR_EDGE_NONE;
	if (tiler_kind(con) == LAYOUT_MASTER && !first_window(con)->tiler.master &&
			config->layout_options[LAYOUT_MASTER].new_master) {
		struct areas areas = areas_create(container_toplevel_ancestor(con));
		if (areas.master->length > 0) {
			tiler_exchange(con, window_at(areas.master, 0));
			arrange_workspace(con->pending.workspace);
		}
		areas_destroy(&areas);
	}
}

bool tiler_move(struct sway_container *con, struct sway_container *target) {
	if (con->view) {
		target = seat_get_focus_inactive_view(input_manager_current_seat(), &target->node);
	} else if (tiler_kind(con) != LAYOUT_DWINDLE) {
		return false;
	}
	tiler_exchange(con, target);
	return true;
}

struct sway_container *tiler_area_end(struct sway_container *con, bool first) {
	struct areas areas = areas_create(container_toplevel_ancestor(con));
	struct sway_container *end = window_at(first_window(con)->tiler.master ?
		areas.master : areas.stack,	first ? 0 : -1);
	areas_destroy(&areas);
	return end;
}

// Move `con` next to `target`, with its size if it is in the same split
static void move_next_to(struct sway_container *con, struct sway_container *target,	bool after) {
	struct sway_container *old = con->pending.parent;
	const double width = con->width_fraction, height = con->height_fraction;
	container_detach(con);
	insert(target, con, after, target->tiler.master);
	if (con->pending.parent == old) {
		con->width_fraction = width;
		con->height_fraction = height;
	}
	container_reap_empty(old);
}

bool tiler_move_to_end(struct sway_container *con, bool first) {
	struct sway_container *end = tiler_area_end(con, first);
	if (!con->view || end == con) {
		return false;
	}
	move_next_to(con, end, !first);
	return true;
}

void tiler_resized(struct sway_container *con) {
	struct sway_container *root = layout_container_get_toplevel_child(con);
	if (tiler_kind(con) != LAYOUT_MASTER || !root || root == con) {
		return;
	}
	struct sway_container *area = con;
	while (area->pending.parent != root) {
		area = area->pending.parent;
	}
	const int stacks = root->pending.children->length - 1;
	double total = 0.0;
	for (int i = 0; i <= stacks; ++i) {
		total += *fraction(child(root, i), root->pending.layout);
	}
	const double share = *fraction(area, root->pending.layout) / total;
	// 0.05 and 0.95 are the ratio limits for the layout_options command
	const double ratio = fmax(0.05, fmin(0.95, first_window(area)->tiler.master ? share : 1.0 - stacks * share));
	container_toplevel_ancestor(con)->tiler.ratio = ratio;
	for (int i = 0; i <= stacks; ++i) {
		const bool master = first_window(child(root, i))->tiler.master;
		*fraction(child(root, i), root->pending.layout) = total * (master ? ratio : (1.0 - ratio) / stacks);
	}
}

// Commands

static struct cmd_results *master_orientation(struct sway_tiler *tiler, const char *name) {
	static const struct {
		enum wlr_edges side;
		bool centered;
	} all[] = {
		{ WLR_EDGE_LEFT, false }, { WLR_EDGE_RIGHT, false }, { WLR_EDGE_LEFT, true },
		{ WLR_EDGE_TOP, false }, { WLR_EDGE_BOTTOM, false }, { WLR_EDGE_TOP, true },
	};
	const int length = sizeof(all) / sizeof(all[0]);
	enum wlr_edges side;
	if (strcasecmp(name, "next") == 0 || strcasecmp(name, "prev") == 0) {
		int i = 0;
		while (i < length - 1 && (all[i].centered != tiler->centered || (tiler->centered ?
				edge_axis(all[i].side) != edge_axis(tiler->side) :
				all[i].side != tiler->side))) {
			++i;
		}
		i = (i + (strcasecmp(name, "next") == 0 ? 1 : length - 1)) % length;
		tiler->side = all[i].side;
		tiler->centered = all[i].centered;
	} else if (strcasecmp(name, "center") == 0) {
		tiler->centered = true;
	} else if (tiler_parse_edge(name, &side) && side != WLR_EDGE_NONE) {
		tiler->centered = false;
		tiler->side = side;
	} else {
		return cmd_results_new(CMD_INVALID, "Expected "
			"'layout master orientation <left|right|up|down|center|next|prev>'");
	}
	return NULL;
}

static struct cmd_results *master_command(struct sway_container *con, struct areas *areas,
		int argc, char **argv) {
	list_t *master = areas->master, *stack = areas->stack;
	const bool is_master = con->tiler.master;
	const char *arg = argc == 2 ? argv[1] : "";
	const bool next = strcasecmp(arg, "next") == 0;
	if (strcasecmp(argv[0], "orientation") == 0) {
		return master_orientation(&container_toplevel_ancestor(con)->tiler, arg);
	} else if (strcasecmp(argv[0], "add") == 0 && argc == 1) {
		if (stack->length < 2) {
			return cmd_results_new(CMD_FAILURE, "The stack needs at least one window");
		}
		move_next_to(is_master ? window_at(stack, 0) : con, window_at(master, -1), true);
	} else if (strcasecmp(argv[0], "remove") == 0 && argc == 1) {
		if (master->length < 2) {
			return cmd_results_new(CMD_FAILURE, "The master area needs at least one window");
		}
		move_next_to(is_master ? con : window_at(master, -1), window_at(stack, 0), false);
	} else if (strcasecmp(argv[0], "swap") == 0 && argc == 1) {
		if (stack->length > 0) {
			tiler_exchange(con, window_at(is_master ? stack : master, 0));
		}
	} else if (strcasecmp(argv[0], "focus") == 0 && argc == 1) {
		seat_set_focus_container(input_manager_current_seat(), window_at(master, 0));
	} else if (strcasecmp(argv[0], "roll") == 0 && (next || strcasecmp(arg, "prev") == 0)) {
		list_cat(master, stack);
		con = window_at(master, next ? 0 : -1);
		for (int i = 1; i < master->length; ++i) {
			tiler_exchange(con, window_at(master, next ? i : -1 - i));
		}
	} else {
		return cmd_results_new(CMD_INVALID, "Expected "
			"'layout master <add|remove|swap|focus|roll <next|prev>|"
			"orientation <left|right|up|down|center|next|prev>>'");
	}
	return NULL;
}

static struct cmd_results *dwindle_command(struct sway_container *con, int argc, char **argv) {
	struct sway_container *parent = con->pending.parent;
	const bool alone = !layout_container_is_split(parent);
	if (strcasecmp(argv[0], "preselect") == 0 && argc == 2 && tiler_parse_edge(argv[1],
			&container_toplevel_ancestor(con)->tiler.preselect)) {
		return NULL;
	} else if (strcasecmp(argv[0], "toggle") == 0 && argc == 1) {
		if (!alone) {
			set_layout(parent, across(parent->pending.layout));
		}
	} else if (strcasecmp(argv[0], "swap") == 0 && argc == 1) {
		if (!alone) {
			list_swap(parent->pending.children, 0, 1);
			container_update_representation(parent);
		}
	} else {
		return cmd_results_new(CMD_INVALID, "Expected "
			"'layout dwindle <toggle|swap|preselect <left|right|up|down|none>>'");
	}
	return NULL;
}

struct cmd_results *tiler_command(struct sway_container *window, int argc, char **argv) {
	struct sway_container *top = container_toplevel_ancestor(window);
	tiler_arrange(top);
	switch (tiler_kind(window)) {
	case LAYOUT_DWINDLE:
		return dwindle_command(window, argc, argv);
	case LAYOUT_MASTER: {
		struct areas areas = areas_create(top);
		struct cmd_results *error = master_command(window, &areas, argc, argv);
		areas_destroy(&areas);
		return error;
	}
	default:
		return cmd_results_new(CMD_INVALID, "This layout doesn't support any commands");
	}
}
