
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <getopt.h>
#include <stdint.h>
#include <sys/un.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <ctype.h>
#include <unistd.h>
#include <json.h>
#include "stringop.h"
#include <readline/readline.h>
#include <readline/history.h>
#include "ipc-client.h"
#include "log.h"

static bool success_object(json_object *result) {
	json_object *success;

	if (!json_object_object_get_ex(result, "success", &success)) {
		return true;
	}

	return json_object_get_boolean(success);
}

// Iterate results array and return false if any of them failed
static bool success(json_object *r, bool fallback) {
	if (!json_object_is_type(r, json_type_array)) {
		if (json_object_is_type(r, json_type_object)) {
			return success_object(r);
		}
		return fallback;
	}

	size_t results_len = json_object_array_length(r);
	if (!results_len) {
		return fallback;
	}

	for (size_t i = 0; i < results_len; ++i) {
		json_object *result = json_object_array_get_idx(r, i);

		if (!success_object(result)) {
			return false;
		}
	}

	return true;
}

static void pretty_print_cmd(json_object *r) {
	if (!success_object(r)) {
		json_object *error;
		if (!json_object_object_get_ex(r, "error", &error)) {
			printf("An unknown error occurred");
		} else {
			printf("Error: %s\n", json_object_get_string(error));
		}
	}
}

static void pretty_print_workspace(json_object *w) {
	json_object *name, *rect, *visible, *output, *urgent, *layout,
				*representation, *focused, *vo, *vo_visible;
	json_object_object_get_ex(w, "name", &name);
	json_object_object_get_ex(w, "rect", &rect);
	json_object_object_get_ex(w, "visible", &visible);
	json_object_object_get_ex(w, "output", &output);
	json_object_object_get_ex(w, "virtual_output", &vo);
	json_object_object_get_ex(w, "virtual_output_visible", &vo_visible);
	json_object_object_get_ex(w, "urgent", &urgent);
	json_object_object_get_ex(w, "layout", &layout);
	json_object_object_get_ex(w, "representation", &representation);
	json_object_object_get_ex(w, "focused", &focused);
	printf(
		"Workspace %s%s%s%s\n"
		"  Output: %s\n"
		"  Virtual output: %s%s\n"
		"  Layout: %s\n"
		"  Representation: %s\n\n",
		json_object_get_string(name),
		json_object_get_boolean(focused) ? " (focused)" : "",
		!json_object_get_boolean(visible) ? " (off-screen)" : "",
		json_object_get_boolean(urgent) ? " (urgent)" : "",
		json_object_get_string(output),
		json_object_get_string(vo),
		!json_object_get_boolean(vo_visible) ? " (hidden)" : "",
		json_object_get_string(layout),
		json_object_get_string(representation)
	);
}

static const char *pretty_type_name(const char *name) {
	// TODO these constants probably belong in the common lib
	struct {
		const char *a;
		const char *b;
	} type_names[] = {
		{ "keyboard", "Keyboard" },
		{ "pointer", "Pointer" },
		{ "touchpad", "Touchpad" },
		{ "tablet_pad", "Tablet pad" },
		{ "tablet_tool", "Tablet tool" },
		{ "touch", "Touch" },
		{ "switch", "Switch" },
	};

	for (size_t i = 0; i < sizeof(type_names) / sizeof(type_names[0]); ++i) {
		if (strcmp(type_names[i].a, name) == 0) {
			return type_names[i].b;
		}
	}

	return name;
}

static void pretty_print_input(json_object *i) {
	json_object *id, *name, *type, *product, *vendor, *kbdlayout, *libinput;
	json_object_object_get_ex(i, "identifier", &id);
	json_object_object_get_ex(i, "name", &name);
	json_object_object_get_ex(i, "type", &type);
	json_object_object_get_ex(i, "product", &product);
	json_object_object_get_ex(i, "vendor", &vendor);

	const char *fmt =
		"Input device: %s\n"
		"  Type: %s\n"
		"  Identifier: %s\n"
		"  Product ID: %d\n"
		"  Vendor ID: %d\n";


	printf(fmt, json_object_get_string(name),
		pretty_type_name(json_object_get_string(type)),
		json_object_get_string(id),
		json_object_get_int(product),
		json_object_get_int(vendor));

	if (json_object_object_get_ex(i, "xkb_active_layout_name", &kbdlayout)) {
		const char *layout = json_object_get_string(kbdlayout);
		printf("  Active Keyboard Layout: %s\n", layout ? layout : "(unnamed)");
	}

	if (json_object_object_get_ex(i, "libinput", &libinput)) {
		json_object *events;
		if (json_object_object_get_ex(libinput, "send_events", &events)) {
			printf("  Libinput Send Events: %s\n",
					json_object_get_string(events));
		}
	}

	printf("\n");
}

static void pretty_print_seat(json_object *i) {
	json_object *name, *capabilities, *devices;
	json_object_object_get_ex(i, "name", &name);
	json_object_object_get_ex(i, "capabilities", &capabilities);
	json_object_object_get_ex(i, "devices", &devices);

	const char *fmt =
		"Seat: %s\n"
		"  Capabilities: %d\n";

	printf(fmt, json_object_get_string(name),
		json_object_get_int(capabilities));

	size_t devices_len = json_object_array_length(devices);
	if (devices_len > 0) {
		printf("  Devices:\n");
		for (size_t i = 0; i < devices_len; ++i) {
			json_object *device = json_object_array_get_idx(devices, i);

			json_object *device_name;
			json_object_object_get_ex(device, "name", &device_name);

			printf("    %s\n", json_object_get_string(device_name));
		}
	}

	printf("\n");
}

static void pretty_print_rect(const char *label, json_object *rect) {
	printf("      %s: %dx%d at %d,%d\n", label,
		json_object_get_int(json_object_object_get(rect, "width")),
		json_object_get_int(json_object_object_get(rect, "height")),
		json_object_get_int(json_object_object_get(rect, "x")),
		json_object_get_int(json_object_object_get(rect, "y")));
}

static void pretty_print_virtual_outputs(json_object *o) {
	json_object *vos = json_object_object_get(o, "virtual_outputs");
	if (!json_object_is_type(vos, json_type_array)) {
		return;
	}
	printf(
		"  Maximize virtual output: %s\n"
		"  Virtual outputs:\n",
		json_object_get_boolean(json_object_object_get(o, "maximize_virtual_output")) ? "yes" : "no");
	for (size_t i = 0; i < json_object_array_length(vos); ++i) {
		json_object *vo = json_object_array_get_idx(vos, i);
		json_object *rect = json_object_object_get(vo, "rect");
		json_object *split_rect = json_object_object_get(vo, "split_rect");
		json_object *workspaces = json_object_object_get(vo, "workspaces");
		printf("    %s%s%s\n",
			json_object_get_string(json_object_object_get(vo, "name")),
			json_object_get_boolean(json_object_object_get(vo, "active")) ? " (active)" : "",
			json_object_get_boolean(json_object_object_get(vo, "visible")) ? "" : " (hidden)");
		pretty_print_rect("Geometry", rect);
		// These only differ while the virtual output is maximized
		if (!json_object_equal(rect, split_rect)) {
			pretty_print_rect("Split geometry", split_rect);
		}
		printf("      Workspaces:");
		for (size_t j = 0; j < json_object_array_length(workspaces); ++j) {
			printf("%s %s", j > 0 ? "," : "",
				json_object_get_string(json_object_array_get_idx(workspaces, j)));
		}
		printf("\n");
	}
}

static void pretty_print_output(json_object *o) {
	json_object *name, *rect, *focused, *active, *power, *ws, *current_mode, *non_desktop;
	json_object_object_get_ex(o, "name", &name);
	json_object_object_get_ex(o, "rect", &rect);
	json_object_object_get_ex(o, "focused", &focused);
	json_object_object_get_ex(o, "active", &active);
	json_object_object_get_ex(o, "power", &power);
	json_object_object_get_ex(o, "current_workspace", &ws);
	json_object_object_get_ex(o, "non_desktop", &non_desktop);
	json_object *make, *model, *serial, *scale, *scale_filter, *subpixel,
		*transform, *max_render_time, *adaptive_sync_status, *allow_tearing,
		*hdr;
	json_object_object_get_ex(o, "make", &make);
	json_object_object_get_ex(o, "model", &model);
	json_object_object_get_ex(o, "serial", &serial);
	json_object_object_get_ex(o, "scale", &scale);
	json_object_object_get_ex(o, "scale_filter", &scale_filter);
	json_object_object_get_ex(o, "subpixel_hinting", &subpixel);
	json_object_object_get_ex(o, "transform", &transform);
	json_object_object_get_ex(o, "max_render_time", &max_render_time);
	json_object_object_get_ex(o, "adaptive_sync_status", &adaptive_sync_status);
	json_object_object_get_ex(o, "allow_tearing", &allow_tearing);
	json_object_object_get_ex(o, "hdr", &hdr);
	json_object *x, *y;
	json_object_object_get_ex(rect, "x", &x);
	json_object_object_get_ex(rect, "y", &y);
	json_object *modes;
	json_object_object_get_ex(o, "modes", &modes);
	json_object *width, *height, *refresh;
	json_object_object_get_ex(o, "current_mode", &current_mode);
	json_object_object_get_ex(current_mode, "width", &width);
	json_object_object_get_ex(current_mode, "height", &height);
	json_object_object_get_ex(current_mode, "refresh", &refresh);
	json_object *features, *features_adaptive_sync, *features_hdr;
	json_object_object_get_ex(o, "features", &features);
	json_object_object_get_ex(features, "adaptive_sync", &features_adaptive_sync);
	json_object_object_get_ex(features, "hdr", &features_hdr);

	if (json_object_get_boolean(non_desktop)) {
		printf(
			"Output %s '%s %s %s' (non-desktop)\n",
			json_object_get_string(name),
			json_object_get_string(make),
			json_object_get_string(model),
			json_object_get_string(serial)
		);
	} else if (json_object_get_boolean(active)) {
		printf(
			"Output %s '%s %s %s'%s\n"
			"  Current mode: %dx%d @ %.3f Hz\n"
			"  Power: %s\n"
			"  Position: %d,%d\n"
			"  Scale factor: %f\n"
			"  Scale filter: %s\n"
			"  Subpixel hinting: %s\n"
			"  Transform: %s\n"
			"  Workspace: %s\n",
			json_object_get_string(name),
			json_object_get_string(make),
			json_object_get_string(model),
			json_object_get_string(serial),
			json_object_get_boolean(focused) ? " (focused)" : "",
			json_object_get_int(width),
			json_object_get_int(height),
			(double)json_object_get_int(refresh) / 1000,
			json_object_get_boolean(power) ? "on" : "off",
			json_object_get_int(x), json_object_get_int(y),
			json_object_get_double(scale),
			json_object_get_string(scale_filter),
			json_object_get_string(subpixel),
			json_object_get_string(transform),
			json_object_get_string(ws)
		);

		int max_render_time_int = json_object_get_int(max_render_time);
		printf("  Max render time: ");
		printf(max_render_time_int == 0 ? "off\n" : "%d ms\n", max_render_time_int);

		printf("  Adaptive sync: %s\n",
			json_object_get_boolean(features_adaptive_sync) ?
				json_object_get_string(adaptive_sync_status) :
				"unsupported");

		printf("  Allow tearing: %s\n",
			json_object_get_boolean(allow_tearing) ? "yes" : "no");

		const char *hdr_str = "unsupported";
		if (json_object_get_boolean(features_hdr)) {
			hdr_str = json_object_get_boolean(hdr) ? "on" : "off";
		}
		printf("  HDR: %s\n", hdr_str);

		pretty_print_virtual_outputs(o);
	} else {
		printf(
			"Output %s '%s %s %s' (disabled)\n",
			json_object_get_string(name),
			json_object_get_string(make),
			json_object_get_string(model),
			json_object_get_string(serial)
		);
	}

	size_t modes_len = json_object_is_type(modes, json_type_array)
		? json_object_array_length(modes) : 0;
	if (modes_len > 0) {
		printf("  Available modes:\n");
		for (size_t i = 0; i < modes_len; ++i) {
			json_object *mode = json_object_array_get_idx(modes, i);

			json_object *mode_width, *mode_height, *mode_refresh,
				*mode_picture_aspect_ratio;
			json_object_object_get_ex(mode, "width", &mode_width);
			json_object_object_get_ex(mode, "height", &mode_height);
			json_object_object_get_ex(mode, "refresh", &mode_refresh);
			json_object_object_get_ex(mode, "picture_aspect_ratio",
				&mode_picture_aspect_ratio);

			printf("    %dx%d @ %.3f Hz", json_object_get_int(mode_width),
				json_object_get_int(mode_height),
				(double)json_object_get_int(mode_refresh) / 1000);
			if (mode_picture_aspect_ratio &&
					strcmp("none", json_object_get_string(mode_picture_aspect_ratio)) != 0) {
				printf(" (%s)", json_object_get_string(mode_picture_aspect_ratio));
			}
			printf("\n");
		}
	}

	printf("\n");
}

static void pretty_print_version(json_object *v) {
	json_object *ver;
	json_object_object_get_ex(v, "human_readable", &ver);
	printf("scroll version %s\n", json_object_get_string(ver));
}

static void pretty_print_config(json_object *c) {
	json_object *config;
	json_object_object_get_ex(c, "config", &config);
	printf("%s\n", json_object_get_string(config));
}

static void pretty_print_tree(json_object *obj, int indent) {
	for (int i = 0; i < indent; i++) {
		printf("  ");
	}

	int id = json_object_get_int(json_object_object_get(obj, "id"));
	const char *name = json_object_get_string(json_object_object_get(obj, "name"));
	const char *type = json_object_get_string(json_object_object_get(obj, "type"));
	const char *shell = json_object_get_string(json_object_object_get(obj, "shell"));

	printf("#%d: %s \"%s\"", id, type, name);

	json_object *vos = json_object_object_get(obj, "virtual_outputs");
	if (json_object_is_type(vos, json_type_array)) {
		printf(" (virtual outputs:");
		for (size_t i = 0; i < json_object_array_length(vos); ++i) {
			json_object *vo = json_object_array_get_idx(vos, i);
			printf("%s \"%s\"%s%s", i > 0 ? "," : "",
				json_object_get_string(json_object_object_get(vo, "name")),
				json_object_get_boolean(json_object_object_get(vo, "active")) ? " [active]" : "",
				json_object_get_boolean(json_object_object_get(vo, "visible")) ? "" : " [hidden]");
		}
		printf(")");
	}
	const char *vo_name = json_object_get_string(json_object_object_get(obj, "virtual_output"));
	if (vo_name != NULL) {
		printf(" (virtual output: \"%s\")", vo_name);
	}

	if (shell != NULL) {
		int pid = json_object_get_int(json_object_object_get(obj, "pid"));
		const char *app_id = json_object_get_string(json_object_object_get(obj, "app_id"));
		json_object *window_props_obj = json_object_object_get(obj, "window_properties");
		const char *instance = json_object_get_string(json_object_object_get(window_props_obj, "instance"));
		const char *class = json_object_get_string(json_object_object_get(window_props_obj, "class"));
		int x11_id = json_object_get_int(json_object_object_get(obj, "window"));
		const char *foreign_toplevel_id = json_object_get_string(json_object_object_get(obj, "foreign_toplevel_identifier"));
		const char *sandbox_engine = json_object_get_string(json_object_object_get(obj, "sandbox_engine"));
		const char *sandbox_app_id = json_object_get_string(json_object_object_get(obj, "sandbox_app_id"));
		const char *sandbox_instance_id = json_object_get_string(json_object_object_get(obj, "sandbox_instance_id"));

		printf(" (%s, pid: %d", shell, pid);
		if (app_id != NULL) {
			printf(", app_id: \"%s\"", app_id);
		}
		if (instance != NULL) {
			printf(", instance: \"%s\"", instance);
		}
		if (class != NULL) {
			printf(", class: \"%s\"", class);
		}
		if (x11_id != 0) {
			printf(", X11 window: 0x%X", x11_id);
		}
		if (foreign_toplevel_id != NULL) {
			printf(", foreign_toplevel_id: \"%s\"", foreign_toplevel_id);
		}
		if (sandbox_engine != NULL) {
			printf(", sandbox_engine: \"%s\"", sandbox_engine);
		}
		if (sandbox_app_id != NULL) {
			printf(", sandbox_app_id: \"%s\"", sandbox_app_id);
		}
		if (sandbox_instance_id != NULL) {
			printf(", sandbox_instance_id: \"%s\"", sandbox_instance_id);
		}
		printf(")");
	}

	printf("\n");

	json_object *nodes_obj = json_object_object_get(obj, "nodes");
	size_t len = json_object_array_length(nodes_obj);
	for (size_t i = 0; i < len; i++) {
		pretty_print_tree(json_object_array_get_idx(nodes_obj, i), indent + 1);
	}

	json_object *floating_nodes_obj;
	json_bool floating_nodes = json_object_object_get_ex(obj, "floating_nodes", &floating_nodes_obj);
	if (floating_nodes) {
		size_t len = json_object_array_length(floating_nodes_obj);
		for (size_t i = 0; i < len; i++) {
			pretty_print_tree(json_object_array_get_idx(floating_nodes_obj, i), indent + 1);
		}
	}
}

static void pretty_print_scroller(json_object *i) {
	json_object *s;
	json_object_object_get_ex(i, "scroller", &s);

	json_object *workspace, *overview, *scaled, *scale, *mode, *insert, *focus,
		*center_horiz, *center_vert, *reorder, *floating, *infinite;

	json_object_object_get_ex(s, "workspace", &workspace);
	json_object_object_get_ex(s, "overview", &overview);
	json_object_object_get_ex(s, "scaled", &scaled);
	json_object_object_get_ex(s, "scale", &scale);
	json_object_object_get_ex(s, "mode", &mode);
	json_object_object_get_ex(s, "insert", &insert);
	json_object_object_get_ex(s, "focus", &focus);
	json_object_object_get_ex(s, "center_horizontal", &center_horiz);
	json_object_object_get_ex(s, "center_vertical", &center_vert);
	json_object_object_get_ex(s, "reorder", &reorder);
	json_object_object_get_ex(s, "floating", &floating);
	json_object_object_get_ex(s, "infinite", &infinite);

	const char *fmt =
		"Scroller:\n"
		"  Workspace: %s\n"
		"  Overview: %s\n"
		"  Scaled: %s\n"
		"  Scale: %.2f\n"
		"  Mode: %s\n"
		"  Insert: %s\n"
		"  Focus: %s\n"
		"  Center Horizontally: %s\n"
		"  Center Vertically: %s\n"
		"  Reorder: %s\n"
		"  Floating: %s\n"
		"  Infinite: %s\n";

	printf(fmt, json_object_get_string(workspace),
		json_object_get_boolean(overview) ? "true" : "false",
		json_object_get_boolean(scaled) ? "true" : "false",
		json_object_get_double(scale),
		json_object_get_string(mode),
		json_object_get_string(insert),
		json_object_get_boolean(focus) ? "true" : "false",
		json_object_get_boolean(center_horiz) ? "true" : "false",
		json_object_get_boolean(center_vert) ? "true" : "false",
		json_object_get_string(reorder),
		json_object_get_boolean(floating) ? "true" : "false",
		json_object_get_boolean(infinite) ? "true" : "false");

	printf("\n");
}

static void pretty_print_trails(json_object *i) {
	json_object *s;
	json_object_object_get_ex(i, "trails", &s);

	json_object *length, *active, *trail_length;

	json_object_object_get_ex(s, "length", &length);
	json_object_object_get_ex(s, "active", &active);
	json_object_object_get_ex(s, "trail_length", &trail_length);

	const char *fmt =
		"Trails:\n"
		"  Number: %d\n"
		"  Active: %d\n"
		"  Active Length: %d\n";

	printf(fmt, json_object_get_int(length),
		json_object_get_int(active),
		json_object_get_int(trail_length));

	printf("\n");
}

static void pretty_print_binding(json_object *i) {
	size_t len;
	json_object *command, *modifiers, *flags, *input_code, *symbol, *input_type,
		*trigger;

	json_object_object_get_ex(i, "command", &command);
	printf("  Command: %s\n", json_object_get_string(command));

	json_object_object_get_ex(i, "event_state_mask", &modifiers);
	if (modifiers) {
		printf("  Modifiers: [ ");
		len = json_object_array_length(modifiers);
		json_object *modifier;
		for (size_t i = 0; i < len; ++i) {
			modifier = json_object_array_get_idx(modifiers, i);
			printf("%s ", json_object_get_string(modifier));
		}
		printf("]\n");
	}

	json_object_object_get_ex(i, "flags", &flags);
	printf("  Flags: [ ");
	len = json_object_array_length(flags);
	json_object *flag;
	for (size_t i = 0; i < len; ++i) {
		flag = json_object_array_get_idx(flags, i);
		printf("%s ", json_object_get_string(flag));
	}
	printf("]\n");

	json_object_object_get_ex(i, "input_code", &input_code);
	if (input_code) {
		int code = json_object_get_int(input_code);
		if (code > 0) {
			printf("  Input Code: %d\n", code);
		} else {
			json_object_object_get_ex(i, "symbol", &symbol);
			printf("  Symbol: %s\n", json_object_get_string(symbol));
		}
	}

	json_object_object_get_ex(i, "input_type", &input_type);
	printf("  Input Type: %s\n", json_object_get_string(input_type));

	json_object_object_get_ex(i, "trigger", &trigger);
	if (trigger) {
		printf("  Trigger: %s\n", json_object_get_string(trigger));
	}

	printf("\n");
}

static void pretty_print_bindings(json_object *i) {
	if (!success_object(i)) {
		json_object *error;
		if (!json_object_object_get_ex(i, "error", &error)) {
			printf("An unknown error occurred");
		} else {
			printf("Error: %s\n", json_object_get_string(error));
		}
		return;
	}
	json_object *mode, *bindings, *binding;
	json_object_object_get_ex(i, "mode", &mode);

	printf("Mode: %s\n", json_object_get_string(mode));

	json_object_object_get_ex(i, "bindings", &bindings);
	size_t len = json_object_array_length(bindings);
	for (size_t i = 0; i < len; ++i) {
		binding = json_object_array_get_idx(bindings, i);
		pretty_print_binding(binding);
	}

	printf("\n");
}

static void pretty_print_layer_surface(json_object *l) {
	json_object *namespace, *pid, *output, *layer, *rect, *anchor,
		*exclusive_zone, *margin, *keyboard_interactivity, *mapped, *focused;
	json_object_object_get_ex(l, "namespace", &namespace);
	json_object_object_get_ex(l, "pid", &pid);
	json_object_object_get_ex(l, "output", &output);
	json_object_object_get_ex(l, "layer", &layer);
	json_object_object_get_ex(l, "rect", &rect);
	json_object_object_get_ex(l, "anchor", &anchor);
	json_object_object_get_ex(l, "exclusive_zone", &exclusive_zone);
	json_object_object_get_ex(l, "margin", &margin);
	json_object_object_get_ex(l, "keyboard_interactivity", &keyboard_interactivity);
	json_object_object_get_ex(l, "mapped", &mapped);
	json_object_object_get_ex(l, "focused", &focused);

	printf(
		"Layer surface '%s'%s%s\n"
		"  PID: %d\n"
		"  Output: %s\n"
		"  Layer: %s\n"
		"  Geometry: %dx%d at %d,%d\n",
		json_object_get_string(namespace),
		json_object_get_boolean(focused) ? " (focused)" : "",
		json_object_get_boolean(mapped) ? "" : " (unmapped)",
		json_object_get_int(pid),
		json_object_get_string(output),
		json_object_get_string(layer),
		json_object_get_int(json_object_object_get(rect, "width")),
		json_object_get_int(json_object_object_get(rect, "height")),
		json_object_get_int(json_object_object_get(rect, "x")),
		json_object_get_int(json_object_object_get(rect, "y")));

	printf("  Anchor:");
	size_t anchor_len = json_object_array_length(anchor);
	for (size_t i = 0; i < anchor_len; ++i) {
		printf(" %s", json_object_get_string(json_object_array_get_idx(anchor, i)));
	}
	printf("%s\n", anchor_len == 0 ? " none" : "");

	printf(
		"  Exclusive zone: %d\n"
		"  Margin: top %d, right %d, bottom %d, left %d\n"
		"  Keyboard interactivity: %s\n",
		json_object_get_int(exclusive_zone),
		json_object_get_int(json_object_object_get(margin, "top")),
		json_object_get_int(json_object_object_get(margin, "right")),
		json_object_get_int(json_object_object_get(margin, "bottom")),
		json_object_get_int(json_object_object_get(margin, "left")),
		json_object_get_string(keyboard_interactivity));

	printf("\n");
}

static void pretty_print(int type, json_object *resp) {
	switch (type) {
	case IPC_SEND_TICK:
		return;
	case IPC_GET_VERSION:
		pretty_print_version(resp);
		return;
	case IPC_GET_CONFIG:
		pretty_print_config(resp);
		return;
	case IPC_GET_TREE:
		pretty_print_tree(resp, 0);
		return;
	case IPC_GET_SCROLLER:
		pretty_print_scroller(resp);
		return;
	case IPC_GET_TRAILS:
		pretty_print_trails(resp);
		return;
	case IPC_GET_BINDINGS:
		pretty_print_bindings(resp);
		return;
	case IPC_COMMAND:
	case IPC_GET_WORKSPACES:
	case IPC_GET_INPUTS:
	case IPC_GET_OUTPUTS:
	case IPC_GET_SEATS:
	case IPC_GET_LAYER_SURFACES:
		break;
	default:
		printf("%s\n", json_object_to_json_string_ext(resp,
			JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
		return;
	}

	json_object *obj;
	size_t len = json_object_array_length(resp);
	for (size_t i = 0; i < len; ++i) {
		obj = json_object_array_get_idx(resp, i);
		switch (type) {
		case IPC_COMMAND:
			pretty_print_cmd(obj);
			break;
		case IPC_GET_WORKSPACES:
			pretty_print_workspace(obj);
			break;
		case IPC_GET_INPUTS:
			pretty_print_input(obj);
			break;
		case IPC_GET_OUTPUTS:
			pretty_print_output(obj);
			break;
		case IPC_GET_SEATS:
			pretty_print_seat(obj);
			break;
		case IPC_GET_LAYER_SURFACES:
			pretty_print_layer_surface(obj);
			break;
		}
	}
}

static void print_lua_response(const char *payload) {
	json_tokener *tok = json_tokener_new_ex(JSON_MAX_DEPTH);
	if (tok == NULL) {
		sway_abort("failed allocating json_tokener");
	}
	json_object *obj = json_tokener_parse_ex(tok, payload, -1);
	enum json_tokener_error err = json_tokener_get_error(tok);
	json_tokener_free(tok);

	if (obj == NULL || err != json_tokener_success) {
		fprintf(stderr, "failed to parse lua response: %s\n",
			json_tokener_error_desc(err));
		return;
	}
	if (!success(obj, true)) {
		json_object *error = NULL;
		json_object_object_get_ex(obj, "error", &error);
		if (error && !json_object_is_type(error, json_type_null)) {
			fprintf(stderr, "%s\n", json_object_get_string(error));
		}
		return;
	}

	json_object *out = NULL;
	json_object_object_get_ex(obj, "stdout", &out);
	if (out && json_object_is_type(out, json_type_string)) {
		//printf("%s\n", json_object_to_json_string_ext(out,
		//	JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
		printf("%s\n", json_object_get_string(out));
	}

	json_object *results = NULL;
	json_object_object_get_ex(obj, "results", &results);
	if (results && !json_object_is_type(results, json_type_null)) {
		if (json_object_is_type(results, json_type_array)) {
			size_t len = json_object_array_length(results);
			for (size_t i = 0; i < len; i++) {
				json_object *val = json_object_array_get_idx(results, i);
				if (json_object_is_type(val, json_type_null)) {
					printf("nil\n");
				} else {
					printf("%s\n", json_object_to_json_string_ext(val,
						JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
				}
			}
		} else {
			if (json_object_is_type(results, json_type_null)) {
				printf("nil\n");
			} else {
				printf("%s\n", json_object_to_json_string_ext(results,
					JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
			}
		}
	}

	json_object_put(obj);
}

static void display_matches (char **matches, int num_matches, int max_length) {
    rl_display_match_list (matches, num_matches, max_length);
    rl_on_new_line ();
}

static char *keyword_completions (const char *text, int state) {
    static const char *keywords[] = {
        "and", "break", "do", "else", "elseif", "end", "false", "for",
        "function", "if", "in", "local", "nil", "not", "or",
        "repeat", "return", "then", "true", "until", "while", NULL
    };
	static int idx = -1;
    int s, t;

    if (state == 0) {
		rl_completion_append_character = ' ';
		idx = -1;
    }

    for (++idx; keywords[idx]; ++idx) {
        s = strlen (keywords[idx]);
        t = strlen(text);

        if (s >= t && !strncmp (keywords[idx], text, t)) {
            return strdup (keywords[idx]);
        }
    }

    return NULL;
}

static list_t *scroll_lib = NULL;

static char *scroll_completions(const char *text, int state) {
    static int idx = -1;
    int s, t;

    if (state == 0) {
		if (strncmp("scroll.", text, 7) != 0) {
			return NULL;
		}
		rl_completion_append_character = '\0';
        idx = -1;
    }

	for (++idx; idx < scroll_lib->length; ++idx) {
		const char *func = scroll_lib->items[idx];
        s = strlen(func);
        t = strlen(text) - 7;

        if (s >= t && !strncmp(func, text + 7, t)) {
			char *str = malloc(sizeof(char) * (strlen(func) + 8));
			sprintf(str, "scroll.%s", func);
            return str;
        }
    }

    return NULL;
}

static char *generator (const char *text, int state) {
    static int which;
    char *match = NULL;

    if (state == 0) {
        which = 0;
    }

    if (which == 0) {
        if ((match = keyword_completions (text, state))) {
            return match;
        }
        which += 1;
        state = 0;
    }

    if (which == 1) {
        if ((match = scroll_completions (text, state))) {
            return match;
        }
        which += 1;
        state = 0;
    }

    return match;
}

static void setup_scroll_completion_table(int socketfd) {
	const char *buffer = "scroll";
	uint32_t len = strlen(buffer);
	char *resp = ipc_single_command(socketfd, IPC_LUA_EVAL, buffer, &len);

	json_tokener *tok = json_tokener_new_ex(JSON_MAX_DEPTH);
	if (tok == NULL) {
		sway_abort("failed allocating json_tokener");
	}
	json_object *obj = json_tokener_parse_ex(tok, resp, -1);
	enum json_tokener_error err = json_tokener_get_error(tok);
	json_tokener_free(tok);
	free(resp);

	if (obj == NULL || err != json_tokener_success) {
		fprintf(stderr, "failed to parse lua response: %s\n",
			json_tokener_error_desc(err));
		return;
	}
	if (!success(obj, true)) {
		json_object *error = NULL;
		json_object_object_get_ex(obj, "error", &error);
		if (error && !json_object_is_type(error, json_type_null)) {
			fprintf(stderr, "%s\n", json_object_get_string(error));
		}
		return;
	}

	json_object *results = NULL;
	json_object_object_get_ex(obj, "results", &results);
	if (results && json_object_is_type(results, json_type_array)) {
		size_t len = json_object_array_length(results);
		for (size_t i = 0; i < len; ++i) {
			json_object *val = json_object_array_get_idx(results, i);
			json_object_iter iter;
			json_object_object_foreachC(val, iter) {
				list_add(scroll_lib, strdup(iter.key));
			}
		}
	}

	json_object_put(obj);
}

static void repl_loop(int socketfd) {
	static bool initialized = false;
	char *lua_buf = NULL;
	size_t lua_len = 0;
	size_t t = 0;

	// Get completions for scroll module functions
	scroll_lib = create_list();
	setup_scroll_completion_table(socketfd);

	if (!initialized) {
        rl_readline_name = "scrollmsg";
        rl_basic_word_break_characters = " \t\n`@$><=;|&{(";
        rl_completion_entry_function = generator;
        rl_completion_display_matches_hook = display_matches;

		initialized = true;
	}

	bool incomplete = false;

	while (true) {
		const char *prompt = incomplete ? ">> " : "> ";
		char *line = readline(prompt);
		if (!line) {
			free(lua_buf);
			break;
		}
		size_t len = strlen(line);
		if (len == 0) {
			incomplete = false;
		} else {
			add_history(line);
			if (line[len - 1] == '\\') {
				incomplete = true;
				line[len - 1] = '\0';
			} else {
				incomplete = false;
			}

			lua_len += len;
			if (lua_len > t) {
				lua_buf = (char *)realloc(lua_buf, lua_len + 1);
				lua_buf[t] = '\0';
				t = lua_len;
			}
			strcat(lua_buf, line);
			if (incomplete) {
				strcat(lua_buf, "\n");
			}

			if (!incomplete) {
				lua_buf[lua_len] = '\0';
				uint32_t eval_len = lua_len;
				char *resp = ipc_single_command(socketfd, IPC_LUA_EVAL, lua_buf, &eval_len);
				print_lua_response(resp);
				free(resp);

				// Clear buffer
				free(lua_buf);
				lua_buf = NULL;
				lua_len = 0;
				t = 0;
			}
		}
		free(line);
	}
	list_free_items_and_destroy(scroll_lib);
	scroll_lib = NULL;
}

int main(int argc, char **argv) {
	static bool quiet = false;
	static bool raw = false;
	static bool monitor = false;
	static bool lua_repl = false;
	char *socket_path = NULL;
	char *cmdtype = NULL;

	sway_log_init(SWAY_INFO, NULL);

	static const struct option long_options[] = {
		{"help", no_argument, NULL, 'h'},
		{"lua_repl", no_argument, NULL, 'l'},
		{"monitor", no_argument, NULL, 'm'},
		{"pretty", no_argument, NULL, 'p'},
		{"quiet", no_argument, NULL, 'q'},
		{"raw", no_argument, NULL, 'r'},
		{"socket", required_argument, NULL, 's'},
		{"type", required_argument, NULL, 't'},
		{"version", no_argument, NULL, 'v'},
		{0, 0, 0, 0}
	};

	const char *usage =
		"Usage: scrollmsg [options] [message]\n"
		"\n"
		"  -h, --help             Show help message and quit.\n"
		"  -l, --lua_repl         Enter LUA REPL mode.\n"
		"  -m, --monitor          Monitor until killed (-t SUBSCRIBE only)\n"
		"  -p, --pretty           Use pretty output even when not using a tty\n"
		"  -q, --quiet            Be quiet.\n"
		"  -r, --raw              Use raw output even if using a tty\n"
		"  -s, --socket <socket>  Use the specified socket.\n"
		"  -t, --type <type>      Specify the message type.\n"
		"  -v, --version          Show the version number and quit.\n";

	raw = !isatty(STDOUT_FILENO);

	int c;
	while (1) {
		int option_index = 0;
		c = getopt_long(argc, argv, "hlmpqrs:t:v", long_options, &option_index);
		if (c == -1) {
			break;
		}
		switch (c) {
		case 'l': // LUA REPL
			lua_repl = true;
			break;
		case 'm': // Monitor
			monitor = true;
			break;
		case 'p': // Pretty
			raw = false;
			break;
		case 'q': // Quiet
			quiet = true;
			break;
		case 'r': // Raw
			raw = true;
			break;
		case 's': // Socket
			socket_path = strdup(optarg);
			break;
		case 't': // Type
			cmdtype = strdup(optarg);
			break;
		case 'v':
			printf("scrollmsg version " SWAY_VERSION "\n");
			exit(EXIT_SUCCESS);
			break;
		default:
			fprintf(stderr, "%s", usage);
			exit(EXIT_FAILURE);
		}
	}

	if (!cmdtype) {
		cmdtype = strdup("command");
	}
	if (!socket_path) {
		socket_path = get_socketpath();
		if (!socket_path) {
			if (quiet) {
				exit(EXIT_FAILURE);
			}
			sway_abort("Unable to retrieve socket path");
		}
	}

	uint32_t type = IPC_COMMAND;

	if (strcasecmp(cmdtype, "command") == 0) {
		type = IPC_COMMAND;
	} else if (strcasecmp(cmdtype, "get_workspaces") == 0) {
		type = IPC_GET_WORKSPACES;
	} else if (strcasecmp(cmdtype, "get_seats") == 0) {
		type = IPC_GET_SEATS;
	} else if (strcasecmp(cmdtype, "get_inputs") == 0) {
		type = IPC_GET_INPUTS;
	} else if (strcasecmp(cmdtype, "get_outputs") == 0) {
		type = IPC_GET_OUTPUTS;
	} else if (strcasecmp(cmdtype, "get_tree") == 0) {
		type = IPC_GET_TREE;
	} else if (strcasecmp(cmdtype, "get_marks") == 0) {
		type = IPC_GET_MARKS;
	} else if (strcasecmp(cmdtype, "get_bar_config") == 0) {
		type = IPC_GET_BAR_CONFIG;
	} else if (strcasecmp(cmdtype, "get_version") == 0) {
		type = IPC_GET_VERSION;
	} else if (strcasecmp(cmdtype, "get_binding_modes") == 0) {
		type = IPC_GET_BINDING_MODES;
	} else if (strcasecmp(cmdtype, "get_binding_state") == 0) {
		type = IPC_GET_BINDING_STATE;
	} else if (strcasecmp(cmdtype, "get_config") == 0) {
		type = IPC_GET_CONFIG;
	} else if (strcasecmp(cmdtype, "send_tick") == 0) {
		type = IPC_SEND_TICK;
	} else if (strcasecmp(cmdtype, "subscribe") == 0) {
		type = IPC_SUBSCRIBE;
	} else if (strcasecmp(cmdtype, "get_scroller") == 0) {
		type = IPC_GET_SCROLLER;
	} else if (strcasecmp(cmdtype, "get_trails") == 0) {
		type = IPC_GET_TRAILS;
	} else if (strcasecmp(cmdtype, "get_spaces") == 0) {
		type = IPC_GET_SPACES;
	} else if (strcasecmp(cmdtype, "get_bindings") == 0) {
		type = IPC_GET_BINDINGS;
	} else if (strcasecmp(cmdtype, "get_layer_surfaces") == 0) {
		type = IPC_GET_LAYER_SURFACES;
	} else if (strcasecmp(cmdtype, "lua_eval") == 0) {
		type = IPC_LUA_EVAL;
	} else {
		if (quiet) {
			exit(EXIT_FAILURE);
		}
		sway_abort("Unknown message type %s", cmdtype);
	}

	free(cmdtype);

	if (monitor && type != IPC_SUBSCRIBE) {
		if (!quiet) {
			sway_log(SWAY_ERROR, "Monitor can only be used with -t SUBSCRIBE");
		}
		free(socket_path);
		return 1;
	}

	char *command = NULL;
	if (optind < argc) {
		command = join_args(argv + optind, argc - optind);
	} else {
		command = strdup("");
	}

	int ret = 0;
	int socketfd = ipc_open_socket(socket_path);

	if (lua_repl) {
		repl_loop(socketfd);
		close(socketfd);
		free(socket_path);
		free(command);
		return 0;
	}

	struct timeval timeout = {.tv_sec = 3, .tv_usec = 0};
	ipc_set_recv_timeout(socketfd, timeout);
	uint32_t len = strlen(command);
	char *resp = ipc_single_command(socketfd, type, command, &len);

	// pretty print the json
	json_tokener *tok = json_tokener_new_ex(JSON_MAX_DEPTH);
	if (tok == NULL) {
		if (quiet) {
			exit(EXIT_FAILURE);
		}
		sway_abort("failed allocating json_tokener");
	}
	json_object *obj = json_tokener_parse_ex(tok, resp, -1);
	enum json_tokener_error err = json_tokener_get_error(tok);
	json_tokener_free(tok);
	if (obj == NULL || err != json_tokener_success) {
		if (!quiet) {
			sway_log(SWAY_ERROR, "failed to parse payload as json: %s",
				json_tokener_error_desc(err));
		}
		ret = 1;
	} else {
		if (!success(obj, true)) {
			ret = 2;
		}
		if (!quiet && (type != IPC_SUBSCRIBE  || ret != 0)) {
			if (raw) {
				printf("%s\n", json_object_to_json_string_ext(obj,
					JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
			} else {
				pretty_print(type, obj);
			}
		}
		json_object_put(obj);
	}
	free(command);
	free(resp);

	if (type == IPC_SUBSCRIBE && ret == 0) {
		// Remove the timeout for subscribed events
		timeout.tv_sec = 0;
		timeout.tv_usec = 0;
		ipc_set_recv_timeout(socketfd, timeout);

		do {
			struct ipc_response *reply = ipc_recv_response(socketfd);
			if (!reply) {
				break;
			}

			json_tokener *tok = json_tokener_new_ex(JSON_MAX_DEPTH);
			if (tok == NULL) {
				if (quiet) {
					exit(EXIT_FAILURE);
				}
				sway_abort("failed allocating json_tokener");
			}
			json_object *obj = json_tokener_parse_ex(tok, reply->payload, -1);
			enum json_tokener_error err = json_tokener_get_error(tok);
			json_tokener_free(tok);
			if (obj == NULL || err != json_tokener_success) {
				if (!quiet) {
					sway_log(SWAY_ERROR, "failed to parse payload as json: %s",
						json_tokener_error_desc(err));
				}
				ret = 1;
				break;
			} else if (quiet) {
				json_object_put(obj);
			} else {
				if (raw) {
					printf("%s\n", json_object_to_json_string(obj));
				} else {
					printf("%s\n", json_object_to_json_string_ext(obj,
						JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_SPACED));
				}
				fflush(stdout);
				json_object_put(obj);
			}

			free_ipc_response(reply);
		} while (monitor);
	}

	close(socketfd);
	free(socket_path);
	return ret;
}
