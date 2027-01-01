---@meta
---
---
local scroll = {}

---
--- Add message to the DEBUG log of scroll
---
--- @param message string
---
function scroll.log(message) end

---
--- Get the maximum verbosity of the logging system
--- Possible values are "silent", "error", "info", or "debug".
---
--- @return string
function scroll.log_get_verbosity() end

---
--- Set the maximum verbosity of the logging system
--- Possible values are "silent", "error", "info", or "debug".
---
--- @param verbosity string
---
function scroll.log_set_verbosity(verbosity) end

---
--- Sets key = value in the script's state.
--- This value will be preserved between script runs
---
--- @param state userdata
--- @param key string
--- @param value any
---
function scroll.state_set_value(state, key, value) end

---
--- Returns the value stored at key in the script's state.
---
--- @param state userdata
--- @param key string
---
--- @return any
function scroll.state_get_value(state, key) end

---
--- Encodes and sends 'data' (a Lua table as complex as needed) as a json
--- object through the IPC interface, generating a new LUA event with 'id'
--- (string)
---
--- @param id string
--- @param data table
---
function scroll.ipc_send(id, data) end

---
--- Returns a table with the elements of `json` which is a string containing
--- a JSON object.
---
--- @param json string
---
--- @return table|nil
function scroll.json_to_lua(json) end

---
--- Returns a string containing the JSON representation of table.
---
--- @param table table
---
--- @return string|nil
function scroll.lua_to_json(table) end

---
--- Returns true/false if animations are enabled/disabled.
---
--- @return boolean
function scroll.animations_get_enabled() end

---
--- Enable/Disable animations if enable is true/false.
---
--- @param enable boolean
---
function scroll.animations_set_enabled(enable) end

---
--- Execute a scroll command with container or workspace as its context.
--- If the first argument is nil, use the default context, usually the
--- focused container or workspace.
--- opts is a table with optional parameters:
---   commit: true(default)|false Commit the transaction, possibly ending
---           ongoing animations
---
--- Returns all the results/errors in an array.
---
--- @param context integer|nil
--- @param command string
--- @param opts table
---
--- @return string[]
function scroll.command(context, command, opts) end

---
--- Execute a command in the shell.
---
--- If successful, it will teturn a table with members:
---   `pid`: the PID of the running command
---   `activation_token`: the activation token generated when running the command.
---
--- @param command string
---
--- @return table
function scroll.exec_process(command) end

---
--- Returns the type of the given node as a string.
--- Possible values are: "root", "output", "workspace", "container", "layer_surface", "layer_popup".
--- Returns nil if the node ID is invalid or not found.
---
--- @param node integer
---
--- @return string|nil
function scroll.node_get_type(node) end

---
--- Returns the focused view ID or nil if none.
---
--- @return integer|nil
function scroll.focused_view() end

---
--- Returns the focused container ID or nil if none.
---
--- @return integer|nil
function scroll.focused_container() end

---
--- Returns the container ID of the execution context if the command/script
--- was run via criteria (e.g. `[class="XTerm"] lua script.lua`), or nil if
--- there is no context (run globally).
---
--- @return integer|nil
function scroll.context_container() end

---
--- Returns the focused workspace ID or nil if none.
---
--- @return integer|nil
function scroll.focused_workspace() end

---
--- Returns the current urgent view ID or nil if none.
---
--- @return integer|nil
function scroll.urgent_view() end

---
--- Returns true if view is mapped (exists), otherwise returns false
---
--- @param view integer
---
--- @return boolean
function scroll.view_mapped(view) end

---
--- Returns the container ID associated to view, or nil if none.
---
--- @param view integer
---
--- @return integer|nil
function scroll.view_get_container(view) end

---
--- Returns the app_id string for view, or nil if any error happens
---
--- @param view integer
---
--- @return string|nil
function scroll.view_get_app_id(view) end

---
--- Returns the class string for view, or nil if any error happens
---
--- @param view userdata
---
--- @return string|nil
function scroll.view_get_class(view) end

---
--- Returns the title string for view, or nil if any error happens
---
--- @param view integer
---
--- @return string|nil
function scroll.view_get_title(view) end

---
--- Returns the pid number for view, or nil if any error happens
---
--- @param view integer
---
--- @return integer|nil
function scroll.view_get_pid(view) end

---
--- Returns the value of `env_variable` in the environment of the
--- application that owns the view, or nil if the variable doesn't exist.
---
--- @param view integer
--- @param env_variable string
---
--- @return string|nil
function scroll.view_get_env(view, env_variable) end

---
--- Returns the view whose pid is the parent of the application running
--- in view, or nil if it has no parent view.
---
--- @param view integer
---
--- @return integer|nil
function scroll.view_get_parent_view(view) end

---
--- If the view has the urgent attribute set, return true, otherwise false.
---
--- @param view integer
---
--- @return boolean
function scroll.view_get_urgent(view) end

---
--- Sets the view urgent attribute
---
--- @param view integer
--- @param urgent boolean
---
function scroll.view_set_urgent(view, urgent) end

---
--- Returns `xdg_shell` if the application running in view is a Wayland
--- application. If it is an X windows application, returns `xwayland`.
---
--- @param view integer
---
--- @return string|nil
function scroll.view_get_shell(view) end

---
--- Returns the tag string property for view, or nil if any error happens.
---
--- @param view integer
---
--- @return string|nil
function scroll.view_get_tag(view) end

---
--- Close/kill view
---
--- @param view integer
---
function scroll.view_close(view) end

---
--- Sets the focus on container.
---
--- @param container integer
---
function scroll.container_set_focus(container) end

---
--- Returns the container's parent workspace ID, or nil if none.
---
--- @param container integer
---
--- @return integer|nil
function scroll.container_get_workspace(container) end

---
--- Returns an array with all the marks associated to container.
---
--- @param container integer
---
--- @return string[]
function scroll.container_get_marks(container) end

---
--- Returns true if the container is floating, false if it is tiled.
---
--- @param container integer
---
--- @return boolean
function scroll.container_get_floating(container) end

---
--- Returns the numerical value for the container's opacity.
---
--- @param container integer
---
--- @return number
function scroll.container_get_opacity(container) end

---
--- Returns true if the container is sticky, otherwise false.
---
--- @param container integer
---
--- @return boolean
function scroll.container_get_sticky(container) end

---
--- Returns true if the container is floating on top of the other floating
--- containers, otherwise false.
---
--- @param container integer
---
--- @return boolean
function scroll.container_get_floating_on_top(container) end

---
--- Returns true if the container is in the scratchpad, otherwise false.
---
--- @param container integer
---
--- @return boolean
function scroll.container_get_scratchpad(container) end

---
--- Returns the value for the container's width fraction.
--- This value is used to compute the width of the container.
---
--- @param container integer
---
--- @return number
function scroll.container_get_width_fraction(container) end

---
--- Returns the value for the container's height fraction.
--- This value is used to compute the height of the container.
---
--- @param container integer
---
--- @return number
function scroll.container_get_height_fraction(container) end

---
--- Returns a floating point value with the container's width in pixels.
---
--- @param container integer
---
--- @return number
function scroll.container_get_width(container) end

---
--- Returns a floating point value with the container's height in pixels.
---
--- @param container integer
---
--- @return number
function scroll.container_get_height(container) end

--- Returns a table with the container's geometry (in layout coordinates),
--- reflecting the final position after any animations complete, or nil if the
--- container is invalid.
--- The keys and values of that table are:
---   x: number
---   y: number
---   width: number
---   height: number
---
--- @param container integer
---
--- @return table|nil
function scroll.container_get_geometry(container) end

---
--- Returns a table with the container's animated geometry (in layout coordinates),
--- or nil if the container is invalid.
--- This reflects the current animated position and size if an animation is running.
--- The keys and values of that table are:
---   x: number
---   y: number
---   width: number
---   height: number
---
--- @param container integer
---
--- @return table|nil
function scroll.container_get_animated_geometry(container) end

---
--- Returns a table with the container's animated values,
--- or nil if the container is invalid.
--- This reflects the current animated variable values.
--- The keys and values of that table are:
---   x: number
---   y: number
---   width: number
---   height: number
---   animating: boolean
---
--- @param container integer
---
--- @return table|nil
function scroll.container_get_animated_values(container) end

---
--- Returns a string with the fullscreen state for container.
--- Values can be `none`, `workspace` (covers only its workspace extents)
--- or `global` (covers all outputs).
---
--- @param container integer
---
--- @return string
function scroll.container_get_fullscreen_mode(container) end

---
--- Returns a string with the fullscreen_application state for container.
--- Values can be `disabled` or `enabled`.
--- See the `fullscreen application` command for details.
---
--- @param container integer
---
--- @return string
function scroll.container_get_fullscreen_app_mode(container) end

---
--- Returns a string with the fullscreen_view state for container.
--- Values can be `disabled` or `enabled`.
--- This is the internal state of the container. A container
--- can be displayed in full screen mode because an application requested it,
--- but this state can still be "disabled", so the compositor knows the
--- container should become non-full screen when the request ends.
---
--- @param container integer
---
--- @return string
function scroll.container_get_fullscreen_view_mode(container) end

---
--- Returns a string with the fullscreen_layout state for container.
--- Values can be `disabled` or `enabled`.
--- See the `fullscreen layout` command for details.
---
--- @param container integer
---
--- @return string
function scroll.container_get_fullscreen_layout_mode(container) end

---
--- Returns a string with the pin mode for container.
--- Values can be `none`, `beginning` or `end`.
--- See the pin command for details.
---
--- @param container integer
---
--- @return string
function scroll.container_get_pin_mode(container) end

---
--- Returns a string with the layout of the column/row that contains container.
--- Values can be `none`, `splitv`, `splith`, `master` or `dwindle`.
--- See the layout command for details.
---
--- @param container integer
---
--- @return string
function scroll.container_get_layout_kind(container) end

---
--- Returns the container parent of container or nil if it is a top
--- level container.
---
--- @param container integer
---
--- @return integer|nil
function scroll.container_get_parent(container) end

---
--- Returns an array with all the children containers of container, if any.
--- Containers that are not views have children, and only containers without
--- children have views.
---
--- @params container integer
---
--- @return integer[]
function scroll.container_get_children(container) end

---
--- Returns an array with all the views inside container, gathering them from
--- all its children recursively.
---
--- @param container integer
---
--- @return integer[]
function scroll.container_get_views(container) end

---
--- Returns an integer value with the unique container id, or nil if error.
---
--- @param container integer
---
--- @return integer|nil
function scroll.container_get_id(container) end

---
--- Sets the focus on the last active container of workspace.
---
--- @param workspace integer
---
function scroll.workspace_set_focus(workspace) end

---
--- Returns a string with the name of the workspace, or nil if error.
---
--- @param workspace integer
---
--- @return string|nil
function scroll.workspace_get_name(workspace) end

---
--- Returns an array with all the tiling containers inside the workspace.
---
--- @param workspace integer
---
--- @return integer[]
function scroll.workspace_get_tiling(workspace) end

---
--- Returns an array with all the floating containers inside the workspace.
---
--- @param workspace integer
---
--- @return integer[]
function scroll.workspace_get_floating(workspace) end

---
--- Returns a table with all the current mode modifiers for workspace.
--- The keys and values of that table are:
---
---   mode: "horizontal"|"vertical"|"none"
---   insert: "before"|"after"|"beginning"|"end"
---   reorder: "auto"|"lazy"
---   focus: true|false
---   center_horizontal: true|false
---   center_vertical: true|false
---   floating: true|false
---   infinite: true|false
---   layout: "none"|"splitv"|"splith"|"master"|"dwindle"
---
--- @param workspace integer
---
--- @return table
function scroll.workspace_get_mode(workspace) end

---
--- Sets the mode modifiers for workspace.
--- The modifiers table can override any number of modifiers.
--- The keys and values that table can include are at most:
---
---   mode: "horizontal"|"vertical"
---   insert: "before"|"after"|"beginning"|"end"
---   reorder: "auto"|"lazy"
---   focus: true|false
---   center_horizontal: true|false
---   center_vertical: true|false
---   floating: true|false
---   infinite: true|false
---   layout: "none"|"splitv"|"splith"|"master"|"dwindle"
---
--- @param workspace integer
--- @param modifiers table
---
function scroll.workspace_set_mode(workspace, modifiers) end

---
--- Returns the layout type, `horizontal` or `vertical`.
---
--- @param workspace integer
---
--- @return string|nil
function scroll.workspace_get_layout_type(workspace) end

---
--- Sets the workspace's layout type to layout_type,
--- which can be `horizontal` or `vertical`.
---
--- @param workspace integer
--- @param layout_type string
---
function scroll.workspace_set_layout_type(workspace, layout_type) end

---
--- Returns an integer number with the workspace's width in pixels.
---
--- @param workspace integer
---
--- @return integer|nil
function scroll.workspace_get_width(workspace) end

---
--- Returns an integer number with the workspace's height in pixels.
---
--- @param workspace integer
---
--- @return integer|nil
function scroll.workspace_get_height(workspace) end

---
--- Returns the workspace's pinned container ID, or nil if none.
---
--- @param workspace integer
---
--- @return integer|nil
function scroll.workspace_get_pin(workspace) end

---
--- Returns true if the workspace is a special workspace, false if it is not,
--- or nil if the workspace does not exist.
---
--- @param workspace integer
---
--- @return boolean|nil
function scroll.workspace_get_special(workspace) end

---
--- Returns the workspace's output ID, or nil if none.
---
--- @param workspace integer
---
--- @return integer|nil
function scroll.workspace_get_output(workspace) end

---
--- Returns true if the output (display) is enabled, or false otherwise.
---
--- @param output integer
---
--- @return boolean
function scroll.output_get_enabled(output) end

---
--- Returns the name of the output's interface. For example 'DP-3'.
---
--- @param output integer
---
--- @return string|nil
function scroll.output_get_name(output) end

---
--- Returns the workspace currently active on output.
---
--- @param output integer
---
--- @return integer|nil
function scroll.output_get_active_workspace(output) end

---
--- Returns an array with all the existing workspaces assigned to output.
---
--- @param output integer
---
--- @return integer[]
function scroll.output_get_workspaces(output) end

---
--- Returns an array with a table describing each virtual output of `output`.
--- The internal nodes of the split tree (which hold no workspaces) are not
--- included. Each table has these fields:
---
---   name: string                     Virtual output name.
---   visible: boolean                 Whether it is currently visible.
---   active: boolean                  Whether it is the active virtual output.
---   rect: table                      Effective geometry (x, y, width, height).
---   split_rect: table                Geometry without the maximize override.
---   usable_rect: table               Usable area (x, y, width, height).
---   workspaces: integer[]            IDs of its workspaces.
---   workspace_names: string[]        Names of its workspaces.
---   active_workspace: integer|nil    ID of its active workspace.
---   maximized: boolean               Output's maximize_virtual_output flag.
---
--- Returns an empty array if the output is invalid or has no virtual outputs.
---
--- @param output integer
---
--- @return table[]
function scroll.output_get_virtual_outputs(output) end

---
--- Returns an array with all the outputs (displays).
---
--- @return integer[]
function scroll.root_get_outputs() end

---
--- Returns an array with all the spaces' names.
---
--- @return integer[]
function scroll.root_get_spaces() end

---
-- Returns a table describing the space `name`, as returned by
-- `root_get_spaces()`, or nil if it doesn't exist.
-- The table contains the same data as each space in the reply of the
-- IPC GET_SPACES message (see *scroll-ipc*(7)):
--
-- name: the name of the space
-- layout: the original layout of the space
-- tiling: an array with the space's tiling containers
-- floating: an array with the space's floating containers
--
-- Each space container is a table with these keys and values:
--
-- layout: "horizontal", "vertical" or "none"
-- x, y, width, height: the saved geometry. For tiling containers,
--     in layout coordinates. For floating containers, as fractions of the
--     output's size, relative to the output's origin
-- width_fraction, height_fraction: the fraction of the viewport size
--     used by the container
-- focused: true if this is the container that was focused when the space
--     was saved
-- focused_inactive: true if this is the focused inactive child of its
--     parent container
-- children: if the container has children, an array with them
-- view: if the container is a leaf, a table describing its view, with
--     keys:
--         con_id (the ID of the view's container, nil if the view was
--             unmapped after saving the space)
--         app_id (Wayland) or class (XWayland)
--         title
--         content_scale
---
--- @param name string
---
--- @return table|nil
function scroll.space_get(name) end

---
--- Returns a string with the JSON description of the space `name`, or nil
--- if it doesn't exist. See `space_get(name)` or `man 5 scroll` for a description
--- of the data.
---
--- @param name string
---
--- @return string
function scroll.space_get_json(name) end

---
--- Returns an array with all the containers in the scratchpad.
---
--- @return integer[]
function scroll.scratchpad_get_containers() end

---
--- Shows container if it is in the scratchpad.
---
--- @param container integer
---
function scroll.scratchpad_show(container) end

---
--- Hide container if it is in the scratchpad.
---
--- @param container integer
---
function scroll.scratchpad_hide(container) end

---
--- Sets a cb_func callback function for event, passing cb_data data to
--- it.
---
--- event can be:
---
--- view events: cb_func is a Lua function with two parameters, view
--- (the view triggering the event) and data, the cb_data value passed when
--- creating the callback.
---
---   "view_map": application's window creation.
---   "view_unmap": right before an application's window destruction.
---   "view_urgent": a window gets the urgent attribute set.
---   "view_focus": a window gets focus.
---   "view_float" a window becomes floating or goes back to tiled.
---
--- workspace events: cb_func is Lua function with two parameters, workspace
--- (the workspace triggering the event) and  data , the  cb_data  value passed
--- when creating the callback.
---
---   "workspace_create": called when a workspace is created.
---   "workspace_focus": called when focusing a workspace.
---
--- ipc events:
---
---   "ipc_view": called every time an IPC event for a window happens. cb_func
---     is Lua function with three parameters: view  (the view triggering the event),
---     change (a string with the event name), and data, the cb_data value
---     passed when creating the callback.
---   "ipc_workspace": called every time an IPC event for a workspace happens.
---     cb_func is Lua function with four parameters: old_ws (the old workspace),
---     new_ws (the new workspace), change (a string with the event name), and
---     data, the cb_data value	passed when creating the callback.
---
--- cb_data can be any Lua variable, including a table with multiple values.
---
--- This function returns an id you need to store if you want to be able to
--- remove the callback later.
---
--- Callbacks can run any command, so they are never called while the
--- compositor is in the middle of an operation. They run as soon as the
--- operation that caused their event is complete. If it was a command, that
--- is before the next command of its list; if it was scroll.command() or
--- another function of this API, before the function returns. "view_map"
--- callbacks run when the for_window rules of the new window have been
--- applied, before it gets focus, and "view_unmap" and "close" IPC event
--- callbacks while the window still exists.
---
--- @param event string
--- @param cb_func function
--- @param cb_data any
---
--- @return lightuserdata|nil
function scroll.add_callback(event, cb_func, cb_data) end

---
--- Removes a callback set earlier using add_callback.
--- id is the unique identifier returned by add_callback.
---
--- @param id lightuserdata
---
function scroll.remove_callback(id) end

---
--- Returns true if there is an active animation running.
---
--- This is primarily intended for use via the IPC interface for testing and
--- debugging. It is generally not useful when called synchronously within a
--- Lua script, as animations only start after the script execution completes.
---
--- @return boolean
---
function scroll.animating() end

---
--- Returns true if there are pending transactions that haven't been applied yet.
---
--- This is primarily intended for use via the IPC interface for testing and
--- debugging. It is generally not useful when called synchronously within a
--- Lua script, as transactions are not processed while the script is running
--- and blocking the main thread.
---
--- @return boolean
---
function scroll.pending_transactions() end

return scroll
