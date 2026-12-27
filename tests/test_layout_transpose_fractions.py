from contextlib import ExitStack

import pytest

from test_utils import run_compositor, wayland_client, wait_for_client_map


def _find_workspace(tree, name):
    def walk(node):
        if node.get("type") == "workspace" and node.get("name") == name:
            return node
        for child in node.get("nodes", []):
            found = walk(child)
            if found is not None:
                return found
        return None

    ws = walk(tree)
    assert ws is not None, f"workspace {name!r} not found"
    return ws


def _container_and_window(compositor, title):
    found = []

    def walk(node, parent):
        if node.get("name") == title and node.get("pid") is not None:
            found.append((parent, node))
        for child in node.get("nodes", []) + node.get("floating_nodes", []):
            walk(child, node)

    walk(compositor.get_tree(), None)
    assert len(found) == 1, f"expected exactly one window titled {title!r}, found {len(found)}"
    return found[0]


def _snapshot_workspace(compositor, ws_name):
    ws = _find_workspace(compositor.get_tree(), ws_name)
    rect = ws["rect"]
    nodes = {}
    views = {}

    def walk(node):
        if node.get("type") != "workspace":
            nodes[node["id"]] = (
                node["layout"],
                (node["width_fraction"], node["height_fraction"]),
            )
        if node.get("pid") is not None:
            r = node["rect"]
            views[node["name"]] = (
                (r["x"] - rect["x"]) / rect["width"],
                (r["y"] - rect["y"]) / rect["height"],
                r["width"] / rect["width"],
                r["height"] / rect["height"],
            )
        for child in node.get("nodes", []):
            walk(child)

    walk(ws)
    return ws["layout"], nodes, views


def _flip_layout(layout):
    if layout == "horizontal":
        return "vertical"
    if layout == "vertical":
        return "horizontal"
    return layout


def _assert_transposed(before, after, *, abs_tol=1e-2):
    ws_before, nodes_before, views_before = before
    ws_after, nodes_after, views_after = after
    assert ws_after == _flip_layout(ws_before)
    assert set(nodes_after) == set(nodes_before)
    for node_id, (layout, (wf, hf)) in nodes_before.items():
        after_layout, (after_wf, after_hf) = nodes_after[node_id]
        assert after_layout == _flip_layout(layout)
        assert (after_wf, after_hf) == (hf, wf)
    assert set(views_after) == set(views_before)
    for title, (nx, ny, nw, nh) in views_before.items():
        ax, ay, aw, ah = views_after[title]
        assert (ax, ay, aw, ah) == pytest.approx((ny, nx, nh, nw), abs=abs_tol)


def _assert_fractions_approx(actual, expected, abs_tol=1e-9):
    assert actual == pytest.approx(expected, abs=abs_tol)


def test_layout_transpose_single_window(scroll_compositor_binary, tmp_path):
    config = """xwayland disable
animations enabled no
default_orientation horizontal
layout_default_width 0.5
layout_default_height 1.0
workspace 0
"""
    with run_compositor(scroll_compositor_binary, tmp_path, config) as compositor:
        compositor.ipc.sock.settimeout(10)
        with wayland_client(compositor, "single"):
            wait_for_client_map(compositor, "single")
            compositor.wait_for_idle()
            parent, window = _container_and_window(compositor, "single")
            ws_layout, nodes_before, _ = _snapshot_workspace(compositor, "0")
            assert ws_layout == "horizontal"
            assert parent["layout"] == "vertical"
            assert window["layout"] == "none"
            assert (parent["width_fraction"], parent["height_fraction"]) == (0.5, 1.0)
            assert (window["width_fraction"], window["height_fraction"]) == (0.5, 1.0)

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            parent, window = _container_and_window(compositor, "single")
            ws_layout, _, _ = _snapshot_workspace(compositor, "0")
            assert ws_layout == "vertical"
            assert parent["layout"] == "horizontal"
            assert window["layout"] == "none"
            assert (parent["width_fraction"], parent["height_fraction"]) == (1.0, 0.5)
            assert (window["width_fraction"], window["height_fraction"]) == (1.0, 0.5)

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            ws_layout, nodes_after, _ = _snapshot_workspace(compositor, "0")
            assert ws_layout == "horizontal"
            assert nodes_after == nodes_before
            assert compositor.proc.poll() is None


def test_layout_transpose_nested_split(scroll_compositor_binary, tmp_path):
    config = """xwayland disable
animations enabled no
default_border none
gaps inner 0
gaps outer 0
default_orientation horizontal
layout_default_width 0.5
layout_default_height 1.0
workspace 0
"""
    with run_compositor(scroll_compositor_binary, tmp_path, config) as compositor:
        compositor.ipc.sock.settimeout(10)
        with ExitStack() as clients:
            clients.enter_context(wayland_client(compositor, "left"))
            wait_for_client_map(compositor, "left")
            compositor.cmd("split h")
            clients.enter_context(wayland_client(compositor, "top-right"))
            wait_for_client_map(compositor, "top-right")
            compositor.cmd("split v")
            clients.enter_context(wayland_client(compositor, "bottom-right"))
            wait_for_client_map(compositor, "bottom-right")
            compositor.wait_for_idle()

            before = _snapshot_workspace(compositor, "0")
            ws = _find_workspace(compositor.get_tree(), "0")
            assert ws["layout"] == "horizontal"
            column = ws["nodes"][0]
            assert column["layout"] == "vertical"
            assert (column["width_fraction"], column["height_fraction"]) == (0.5, 1.0)
            outer_split = column["nodes"][0]
            assert outer_split["layout"] == "horizontal"
            assert (outer_split["width_fraction"], outer_split["height_fraction"]) == (0.5, 1.0)
            left, inner_split = outer_split["nodes"]
            assert left["name"] == "left"
            assert left["layout"] == "none"
            assert (left["width_fraction"], left["height_fraction"]) == (0.25, 1.0)
            assert inner_split["layout"] == "vertical"
            assert (inner_split["width_fraction"], inner_split["height_fraction"]) == (0.25, 1.0)
            top_right, bottom_right = inner_split["nodes"]
            assert top_right["name"] == "top-right"
            assert top_right["layout"] == "none"
            assert (top_right["width_fraction"], top_right["height_fraction"]) == (0.25, 0.5)
            assert bottom_right["name"] == "bottom-right"
            assert bottom_right["layout"] == "none"
            assert (bottom_right["width_fraction"], bottom_right["height_fraction"]) == (0.25, 0.5)

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            after = _snapshot_workspace(compositor, "0")
            _assert_transposed(before, after)

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            restored = _snapshot_workspace(compositor, "0")
            assert restored[0] == before[0]
            assert restored[1] == before[1]
            for title, rect in before[2].items():
                assert restored[2][title] == pytest.approx(rect, abs=1e-2)
            assert compositor.proc.poll() is None


def test_move_container_across_orientations(scroll_compositor_binary, tmp_path):
    config = """xwayland disable
animations enabled no
default_border none
gaps inner 0
gaps outer 0
default_orientation horizontal
layout_default_width 0.5
layout_default_height 1.0
output HEADLESS-2 layout_type vertical
output HEADLESS-2 layout_default_width 1.0
output HEADLESS-2 layout_default_height 0.5
workspace 0 output HEADLESS-1
workspace 1 output HEADLESS-2
workspace 0
"""
    with run_compositor(scroll_compositor_binary, tmp_path, config) as compositor:
        compositor.ipc.sock.settimeout(10)
        compositor.cmd("create_output")
        compositor.wait_for_idle()
        compositor.cmd("workspace 1")
        compositor.wait_for_idle()
        assert _find_workspace(compositor.get_tree(), "1")["layout"] == "vertical"
        compositor.cmd("workspace 0")
        compositor.wait_for_idle()

        with ExitStack() as clients:
            clients.enter_context(wayland_client(compositor, "a"))
            wait_for_client_map(compositor, "a")
            compositor.cmd("split h")
            clients.enter_context(wayland_client(compositor, "b"))
            wait_for_client_map(compositor, "b")
            compositor.wait_for_idle()

            before = _snapshot_workspace(compositor, "0")
            assert before[0] == "horizontal"
            _, a_before = _container_and_window(compositor, "a")
            _, b_before = _container_and_window(compositor, "b")
            assert (a_before["width_fraction"], a_before["height_fraction"]) == (0.25, 1.0)
            assert (b_before["width_fraction"], b_before["height_fraction"]) == (0.25, 1.0)

            compositor.cmd("move container to workspace 1")
            compositor.cmd("workspace 1")
            compositor.wait_for_idle()
            after = _snapshot_workspace(compositor, "1")
            _assert_transposed(before, after)

            compositor.cmd("move container to workspace 0")
            compositor.cmd("workspace 0")
            compositor.wait_for_idle()
            restored = _snapshot_workspace(compositor, "0")
            assert restored[0] == before[0]
            assert restored[1] == before[1]
            for title, rect in before[2].items():
                assert restored[2][title] == pytest.approx(rect, abs=1e-2)
            assert compositor.proc.poll() is None


def test_layout_transpose_toggle_size(scroll_compositor_binary, tmp_path):
    config = """xwayland disable
animations enabled no
default_border none
gaps inner 0
gaps outer 0
default_orientation horizontal
layout_default_width 0.5
layout_default_height 1.0
workspace 0
"""
    with run_compositor(scroll_compositor_binary, tmp_path, config) as compositor:
        compositor.ipc.sock.settimeout(10)
        with wayland_client(compositor, "solo"):
            wait_for_client_map(compositor, "solo")
            compositor.wait_for_idle()
            compositor.cmd("toggle_size this 1.0 1.0")
            compositor.wait_for_idle()
            parent, window = _container_and_window(compositor, "solo")
            assert (parent["width_fraction"], parent["height_fraction"]) == (1.0, 1.0)
            # In a vertical column, toggle_size owns width on the column and height on the view.
            assert (window["width_fraction"], window["height_fraction"]) == (0.5, 1.0)
            ws_solo = _find_workspace(compositor.get_tree(), "0")["rect"]
            r = window["rect"]
            assert (r["width"] / ws_solo["width"], r["height"] / ws_solo["height"]) == pytest.approx(
                (1.0, 1.0), abs=1e-2
            )

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            compositor.cmd("toggle_size this 1.0 1.0")
            compositor.wait_for_idle()
            parent, window = _container_and_window(compositor, "solo")
            assert (parent["width_fraction"], parent["height_fraction"]) == (1.0, 0.5)
            assert (window["width_fraction"], window["height_fraction"]) == (1.0, 0.5)

        compositor.wait_for_idle()
        with ExitStack() as clients:
            clients.enter_context(wayland_client(compositor, "s1"))
            wait_for_client_map(compositor, "s1")
            compositor.cmd("split h")
            clients.enter_context(wayland_client(compositor, "s2"))
            wait_for_client_map(compositor, "s2")
            compositor.wait_for_idle()

            _, s2_before = _container_and_window(compositor, "s2")
            _assert_fractions_approx(
                (s2_before["width_fraction"], s2_before["height_fraction"]),
                (0.25, 1.0),
            )
            ws_before = _find_workspace(compositor.get_tree(), "0")["rect"]
            compositor.cmd("toggle_size this 0.8 0.6")
            compositor.wait_for_idle()
            _, s2_toggled = _container_and_window(compositor, "s2")
            r = s2_toggled["rect"]
            assert (r["width"] / ws_before["width"], r["height"] / ws_before["height"]) == pytest.approx(
                (0.8, 0.6), abs=1e-2
            )

            compositor.cmd("layout_transpose")
            compositor.wait_for_idle()
            ws_after = _find_workspace(compositor.get_tree(), "0")["rect"]
            _, s2_after = _container_and_window(compositor, "s2")
            r = s2_after["rect"]
            assert (r["width"] / ws_after["width"], r["height"] / ws_after["height"]) == pytest.approx(
                (0.6, 0.8), abs=1e-2
            )

            compositor.cmd("toggle_size this 0.6 0.8")
            compositor.wait_for_idle()
            _, s2_untoggled = _container_and_window(compositor, "s2")
            _assert_fractions_approx(
                (s2_untoggled["width_fraction"], s2_untoggled["height_fraction"]),
                (1.0, 0.25),
            )
            assert compositor.proc.poll() is None
