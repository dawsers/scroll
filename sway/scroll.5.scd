scroll(5)

# NAME

scroll - configuration file and commands

# DESCRIPTION

A scroll configuration file is a list of scroll commands that are executed by scroll
on startup.  These commands usually consist of setting your preferences and
setting key bindings. An example config is likely present in /etc/scroll/config
for you to check out.

Lines in the configuration file might be extended through multiple lines by
adding a '\\' character at the end of line. e.g.:

```
bindsym Shift+XF86AudioRaiseVolume exec \\
	pactl set-sink-volume @DEFAULT_SINK@ -1%
```

Commands can also be given as a block in the form *command { <subcommands...>
}*. Anything before the opening *{* will be prepended to the lines inside the
block. For example:

```
output eDP-1 {
	background ~/wallpaper.png fill
	resolution 1920x1080
}
```

is identical to

```
output eDP-1 background ~/wallpaper.png fill
output eDP-1 resolution 1920x1080
```

These commands can be executed in your config file, via *scrollmsg*(1), or via
the bindsym command.

# COMMAND CONVENTIONS

Commands are split into several arguments using spaces. You can enclose
arguments with quotation marks (*"..."* or *'...'*) to add spaces to a single
argument. You may also run several commands in order by separating each with
*,* or *;*. Criteria is retained across commands separated by *,*, but will be
reset (and allow for new criteria, if desired) for commands separated by a *;*.

Throughout the documentation, *|* is used to distinguish between arguments for
which you may only select one. *[...]* is used for optional arguments, and
*<...>* for arguments where you are expected to supply some value.

# COMMANDS

This section only lists general commands. For input and output commands, refer
to *scroll-input*(5) and *scroll-output*(5).

## Config only commands
The following commands may only be used in the configuration file.

*align_reset_auto* <true|false>
	The default value is _true_. If _true_, alignment is reset when changing
	focus to a new window breaks the current alignment. If _false_, alignment
	can only be reset through *align reset*.

*animations* <animations-subcommands...>
	Subcommands are:

	*enabled* <yes|no>
	Default value is _yes_. Enables/disables animations globally. See the
	*animations_enable* command to enable/disable animations at run-time.

	*crossfade* <yes|no>
	Default value is _yes_. When a window changes size, its client sends new
	content for it. If _yes_, the old content of the window fades into the new
	one while the window is animated to its new size. It needs to keep the old
	content of the window until the animation ends. If _no_, the old content
	is discarded as soon as the new one arrives.

	*style* <clip|scale>
	Default is _scale_. _clip_ keeps the resolution of the client and clips the
	container while animating. This leads to a part of the container showing the
	background when resizing containers to a smaller size, but at the same time,
	the content is always the same, making it easier to read. _scale_, instead,
	scales the content of the container to the animated size of the container.
	This makes the transitions smoother, but the content may be deformed
	while animating.

	*default* enabled [duration] [var animation curve] [off animation curve]
	Default is _yes 300 var 3 [ 0.215 0.61 0.355 1 ]_.
	Defines the default animation curve. Follows the format explained below.

	*window_move* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for windows movement (`move` command).

	*window_move_float* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for floating windows movement (`move` command for
	floating windows, and `floating` command).

	*window_open* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for windows opening.

	*window_fullscreen* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for (un)setting windows full screen.

	*window_size* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for windows resizing (_cycle_size_, _set_size_,
	_fit_size_, _toggle_size_ and _resize_ commands).

	*workspace_switch* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for workspace switching animations.

	*workspace_special* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve for special workspaces sliding in and out.

	*overview* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve used when turning on/off overview mode.

	*jump* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve used when starting/ending jump mode.

	*layer_shell* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve used to animate layer shell surfaces and popups.

	*fade_in* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve used to animate an increase in opacity, also including
	that of a new window while the *window_open* animation is happening.

	*fade_out* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the curve used to animate a decrease in opacity, also used
	when a window is closing.

	*gesture* enabled [duration] [var animation curve] [off animation curve]
	Default is not defined, so it uses _default_ unless you set one up in your
	config. It is the animation used when a scrolling gesture (touchpad, or
	mouse with the middle button) ends, and windows move to their final
	positions. A _spring_ (see below) continues with the velocity the windows
	had when the gesture ended.

	Format of an animation curve:

	The first field is _enabled_. It can be _yes_ or _no_. It enables or
	disables animations for that operation. If set to _no_, you don't need to
	define the curve. If set to _yes_, you can set the _duration_ if you
	want to use the _default_ curve, or define the curves using the following
	options.

	_duration_ms_. Duration of the animation in milliseconds.

	_var_. Defines the animation curve for the variable changing in the
	operation/command. The fields are _order_ and _control_points_. _order_
	defines the order of the Bezier curve that follows, and _control_points_ is
	an array defining its control points except for the first, that is _(0, 0)_,
	and the last, _(1, 1)_. The number of values in the array will be
	_2 x (order - 1)_. A Bezier curve of _order_ needs _order + 1_ control
	points to be defined, but we set the first and last to _(0, 0)_ and _(1, 1)_.
	We use 2D Bezier curves, so the array needs _2 x (order - 1)_ numbers in it.

	*scroll* uses a different parametrization for its 2D Bezier curves than other
	compositors that only support cubic Bezier curves with two user-defined
	control points. This is because *scroll* supports Bezier curves of any _order_,
	and this may produce curves with more than one y value per x value. So
	*scroll* uses the fraction of the curve's length as parameter, to ensure
	curve points can be defined in an unique way, while those other compositors
	use the curve's x value because their curves cannot contain loops. For
	compatibility with curves from other compositors and CSS, the _var_ animation
	curve can have an optional argument, _simple_, that replaces _order_. This
	creates a compatible cubic Bezier. For example:

```
    default yes 300 var simple [ 0.6 -0.28 0.735 0.045 ]
```

	instead of:

```
    default yes 300 var 3 [ 0.6 -0.28 0.735 0.045 ]
```

	_off_. Defines the animation curve for the variable that doesn't change in the
	operation/command. The fields are _scale_ _order_ and _control_points_.
	_scale_ is a value to scale the global movement of the animation. As
	the curve is defined from _(0, 0)_ to _(1, 0)_, the movement of the point
	is mapped onto those values, and _scale_ can be used to reduce the amplitude
	of the movement generated by the curve. A value of 1 will apply the curve
	without scaling, reduce this value if the displacement during animation
	is too big.
	_order_ and _control_points_ work as in the _var_ case. But this time, the
	points you will not include are: _(0, 0)_ (first) and _(1, 0)_ (last).

	Other types of animation:

	Instead of a duration and Bezier curves, any of the animations above can
	be a spring or a decay. They do not have a fixed duration.

	_enabled_ *spring* <response_ms> <damping_ratio>

	The animation moves like a spring attached to the final value.
	_response_ms_ is roughly the time the spring takes to get there, in
	milliseconds. _damping_ratio_ says how much it bounces: with _1_ it gets
	to the final value as fast as possible without going past it, with values
	lower than _1_ it bounces past it and back, more times the lower the
	value is, and with values higher than _1_ it approaches it slowly. If the
	animation interrupts another one, or follows a gesture, a spring starts
	with the velocity the animation had at that moment, instead of starting from
	rest like a curve does. For example:

```
    window_move yes spring 350 0.8
    gesture yes spring 400 1
```

	_enabled_ *decay* <rate>

	The animation starts at its fastest and slows down like something
	stopped by friction: every second, the distance left to the final value is
	divided by _e_ (2.718...) _rate_ times. The higher the _rate_, the shorter
	the animation. For example:

```
    window_size yes decay 12
```

*bar* [<bar-id>] <bar-subcommands...>
	For details on bar subcommands, see *scroll-bar*(5).

*cursor_shake_magnify* <true|false>
	Default value is _false_. If _true_, shaking the cursor will magnify it. It
	can be useful to find the location of the cursor on very big displays.

*cursor_shake_magnify_sensitivity* <number from 0.0 to 1.0>
	Default value is _0.5_. A lower value reduces the sensitivity of the
	algorithm that detects cursor shake, so you will need to shake the pointer
	more vigorously to get the cursor magnified. A higher value makes the
	algorithm more sensitive.

*cycle_size_wrap* <true|false>
	Default value is _false_. Enables wrapping sizes in the *cycle_size* command.
	Incrementing from the last available size will start again from the
	beginning, and decrementing the first one will move to the last.

*default_orientation* <horizontal|vertical|auto>
	Sets the default container layout for tiled containers.

*focus_ring_length* <number>
	Sets the length of the focus ring. The default value is _0_, which means
	every window will be included. Values over _0_ set the length of the ring.

*focus_ring_wrap* <true|false>
	Enables wrapping the in the *focus_ring* command. Calling *focus_ring next*
	on the last window of the ring focuses the first one, and calling
	*focus_ring prev* on the first window focuses the last one.
	Default value is _false_.

*fullscreen_movefocus* <true|false> [follow|nofollow]
	Default value is _true_ and _nofollow_.

	_true_. Allows you to change focus while in full screen mode.

	_false_. Focusing other containers in the same workspace is not allowed
	until exiting full screen mode.

	_follow_. Full screen will follow focus. You can still use overview/jump to
	select a new window, and full screen state will follow.

	_nofollow_. You can focus other windows, but they will not become full
	screen. However, those in full screen mode will recover that mode when
	focusing on them again.

*gesture_scroll_enable* <true|false>
	Default value is _true_. Enables trackpad layout scrolling.

*gesture_scroll_fingers* <number>
	Default is _3_. Number of fingers assigned to the scrolling gesture.

*gesture_scroll_friction* <number>
	Default is _0_, which disables it. With a value higher than _0_, a
	scrolling gesture that ends while it is moving (a flick) continues and the
	window that gets the focus is chosen from the position where the layout
	would stop if friction slowed it down, instead of from the position where
	the gesture left it. The value is the rate of that friction, the same as
	the _rate_ of a _decay_ animation: the layout would travel its velocity (in
	pixels per second) divided by this number. Lower values travel further;
	try values between _3_ and _10_. It works best with a _spring_ for the
	_gesture_ animation, which continues with the velocity of the flick.

*gesture_scroll_sensitivity* <number>
	Default is _1.0_. Increase if you want more sensitivity when using a swiping
	device (trackpad). Changing the sign of the sensitivity modifies the
	scrolling direction: natural vs reverse.

*gesture_scroll_sensitivity_mouse* <number>
	Default is _1.0_. Increase if you want more sensitivity for layout scrolling
	gestures using the mouse. Changing the sign of the sensitivity modifies the
	scrolling direction: natural vs reverse.

*include* <paths...>
	Include files from _paths_. _paths_ can include either a full path or a
	path relative to the parent config, and expands shell syntax (see
	*wordexp*(3) for details). The same include file can only be included once;
	subsequent attempts will be ignored.

*infinite_speed_scale* <number>
	Default is _1.0_. Multiplier for the speed of the viewport when it pans
	following the pointer in the outer gaps of a workspace in infinite canvas
	mode (see *set_mode*). _0_ disables panning with the pointer.

*jump_labels_background* <color>
	Default is _#00000000_ (transparent). Color of the background of the jump
	labels.

*jump_labels_color* <color>
	Default is _#159E3080_. Color of the jump labels.

*jump_labels_keys* <string> [<array of strings>]
	Default is _1234_.

	The _<string>_ argument defines the possible characters that will be used
	to generate the jump labels and shown on screen.

	The optional _<array of strings>_ argument can be used to define a symbol
	for each character when they don't correspond one to one. These symbols are
	the same used in *bindsym*. For example	_,_ would be _comma_, but _a_
	would also be _a_. The array starts with _[_ and ends with _]_, and
	substrings are separated by spaces.

	Example:
```
	# AZERTY keyboard, numbers 1 to 4
	jump_labels_keys 1234 [ ampersand eacute quotedbl apostrophe ]
```

*jump_labels_scale* <number>
	Default is _0.5_. Scale of the label within the window.

*jump_labels_swallow* <true|false>
	Default is _false_. If _true_, pressing a key while in jump mode will update
	the labels, showing only those characters still available to press.

*layout_default_height* <number>
	Default is _1.0_. Sets the default height for new windows
	("horizontal" layouts) or rows ("vertical" layouts). _0_ means use the
	natural height of the window.

*layout_default_width* <number>
	Default is _0.5_. Sets the default width for new columns
	("horizontal" layout) or windows ("vertical" layouts). _0_ means use the
	natural width of the window.

*layout_heights* <array of numbers>
	Default is _[0.33333333 0.5 0.66666667 1.0]_. These are the fractions
	_cycle_size_ will use when resizing the height of columns/windows.

*layout_widths* <array of numbers>
	Default is _[0.33333333 0.5 0.66666667 1.0]_. These are the fractions
	_cycle_size_ will use when resizing the width of columns/windows.

*layout_default_mode* <set_mode arguments>
	Overrides some of scroll's defaults for the initial mode modifiers
	assigned to a workspace being created. See the *set_mode* command for
	arguments and meaning. It also accepts the layout of the new columns/rows
	of the workspace: _layout_none_, _layout_splitv_, _layout_splith_,
	_layout_master_ or _layout_dwindle_. See *LAYOUTS*.

	Default is _reorder_auto_ _after_ _focus_ _nocenter_horiz_ _nocenter_vert_
	_nofloating_ _noinfinite_ _layout_none_
	and the mode will be given by the type of layout assigned to the output,
	or its landscape/portrait configuration if none was assigned.

*maximize_if_single* <true|false>
	Default value is _false_. If _true_, whenever there is a single tiling
	window in the workspace, it will be maximized, unless you explicitly resize
	it.

*mouse_resize_tiling_limit* <true|false>
	Default value is _true_. If _true_, resizing a tiled window will have an
	upper limit equivalent to a fraction of 1.0. Use _false_ if you want to be
	able to have windows bigger than the workspace size, for example if you
	work with a scaled workspace and need bigger windows than the size of the
	unscaled workspace.

*scratchpad_minimize* <true|false>
	Default value is _false_. If _true_, minimizing a window through its CSD
	decoration or a taskbar, will send it to the scratchpad. When un-minimizing
	it from a taskbar, it will be inserted again into the tiling layout, until
	then, it will be like any other window in the scratchpad, with the same
	features and supporting the same commands.

*scrollnag_command* <command>
	Executes custom command for _scrollnag_. Default is _scrollnag_. Additional
	arguments may be appended to the end. This should only be used to either
	direct scroll to call scrollnag from a custom path or to provide additional
	arguments. This should be placed at the top of the config for the best
	results.

	It can be disabled by setting the command to a single dash:
	_scrollnag\_command -_

*snap_window_gap* <integer>
	Default is _0_ (disabled). When dragging a floating window, this is the
	minimum distance in pixels between the window borders and those of any other
	window, that will trigger a snapping event. Snapping will automatically
	move the dragged window to comply with the snapping options.

*snap_workspace_gap* <integer>
	Default is _0_ (disabled). When dragging a floating window, this is the
	minimum distance in pixels between the window borders and those of the
	current workspace, that will trigger a snapping event. Snapping will
	automatically move the dragged window to comply with the snapping options.

*snap_respect_gaps_inner* <true|false>
	Default is _false_. When *snap_window_gap* is enabled, setting this option
	to _true_ will make the floating window snapping algorithm to also include
	the gaps inner value when computing the distance between the two window
	borders.

*snap_respect_gaps_outer* <true|false>
	Default is _false_. When *snap_workspace_gap* is enabled, setting this
	option to _true_ will make the floating window snapping algorithm to also
	include	the gaps outer values for the workspace when computing the new
	location for the floating window.

*snap_border_overlap* <true|false>
	Default is _false_. When *snap_window_gap* is enabled, setting this
	option to _true_ will make sure the floating window snapping algorithm will
	make the closest borders of the two windows overlap.

*swaybg_command* <command>
	Executes custom background _command_. Default is _swaybg_. Refer to
	*scroll-output*(5) for more information.

	It can be disabled by setting the command to a single dash:
	_swaybg\_command -_

*workspace_labels_background* <color>
	Default is _#00000000_ (transparent). Color of the background of the
	workspace name labels.

*workspace_labels_color* <color>
	Default is _#A54242FF_. Color of the workspace name labels.

*workspace_labels_height* <integer>
	Default is _30_. Height of the workspace name labels, equal to the gap
	between workspaces in _scale_workspaces_ mode.

*workspace_layout* default|horizontal|vertical
	Specifies the initial layout for new containers in an empty workspace.

*workspace_next_on_output_create_empty* <true|false>
	The default is _true_. If _true_, when calling *workspace next_on_output*,
	if the current workspace is the last one, it will create a new workspace
	instead	of wrapping to the first one. The new workspace will be the first
	unused one for that output. If _false_, instead of creating a new workspace,
	it will focus on the first one.

*xwayland* enable|disable|force
	Enables or disables Xwayland support, which allows X11 applications to be
	used. _enable_ will lazily load Xwayland so Xwayland will not be launched
	until the first client attempts to connect. In some cases, such as slower
	machines, it may be desirable to have Xwayland started immediately by
	using _force_ instead of _enable_.

*xwayland_output_scale* <true|false>
	The default is _true_. If _true_, XWayland windows get fractional scaling.
	Make it _false_ if you want XWayland windows to ignore the output's
	fractional scaling value. This option is equivalent to applying to each
	XWayland window a content scale with value the inverse of the output's
	fractional scale.

## Runtime only commands
The following commands cannot be used directly in the configuration file.
They are expected to be used with *bindsym* or at runtime through *scrollmsg*(1).

*align* <left|right|center|up|down|middle|reset>
	Columns are generally aligned in automatic mode, always making the active
	one visible, and trying to make at least the previously focused one visible
	too if it fits the viewport, if not, the one adjacent on the other side.
	However, you can always align any column to the center, left or right
	of the monitor (in horizontal mode), or up (top), down (bottom) or to
	the center in vertical mode. For example center a column for easier
	reading, regardless of what happens to the other columns. If you want to
	go back to automatic mode, you need to call _align_ reset.

	See *align_reset_auto* for a configuration command to also reset alignment
	when changing focus to a new window would break the current alignment.

	You can also center a window on your workspace using _middle_, it will
	center its column, and also the window within the column.

*animations_enable* <yes|no|toggle>
	Enable/disable animations at run-time. It can be used as a toggle too.

*border* none|normal|csd|pixel [<n>]
	Set border style for focused window. _normal_ includes a border of
	thickness _n_ and a title bar. _pixel_ is a border without title bar _n_
	pixels thick. The title bar always shows in stacking or tabbed layouts.
	_csd_ is short for client-side-decorations, which allows the client to draw
	its own decorations. Default is _normal_ with border thickness 2.

*border* toggle
	Cycles through the available border styles.

*cycle_size* <h|v> <next|prev>
	Cycles the widths/heights of windows/columns/rows in horizontal or vertical
	modes. See the *cycle_size_wrap* option if you want to wrap from the last
	available size to the first one when incrementing, and from the first to the
	last one when decrementing.

*decoration* [border_radius <n>] [shadow true|false] [shadow_dynamic true|false] \
[shadow_size <n>] [shadow_blur <n>] [shadow_offset x y] [shadow_color #RRGGBBAA] \
[dim true|false] [dim_color #RRGGBBAA] [blur true|false] [blur_passes <n>] \
[blur_size <n>]
	Sets the focused window's decoration parameters

	_border radius_: Radius of the border, in pixels.
	_shadow_: Turns on/off shadow casting for the window.
	_shadow_dynamic_: Turns of/off dynamic shadows. Dynamic shadows make the
		shadow offset variable depending on the location of the window.
	_shadow_size_: size in pixels of the shadow.
	_shadow_blur_: Value of the blur radius in pixels, where 0 means sharp shadows.
	_shadow_offset_: Shadow's offset from the window.
	_shadow_color_: Color of the shadow.
	_dim_: Turns on/off dimming of the content when the window is not in focus.
	_dim_color_: Color used to dim the content when the window is not in focus.
	_blur_: Turns on/off window blur (_true_, _false_ or _toggle_). It works
		where the window is not opaque. See *default_decoration* for details.
	_blur_passes_: How strong the blur is. Each pass doubles its radius.
	_blur_size_: Fine control of the radius of the blur.

*exit*
	Exit scroll and end your Wayland session.

*filter* <active|all|active_only|reset> <tiling|floating|container|trailmark|visible>
	Filters the content that will be shown by the compositor.

	_reset_ resets the current filter and shows everything again
	_active_ shows only the filtered windows on the active workspace of each
	monitor, leaving the rest empty if in workspaces overview mode.
	_all_ applies the filter to all the workspaces of each monitor.
	_active_only_ applies the filter only to the active workspace of each
	monitor, rendering the rest normally.

	_tiling_ filters all the tiling containers.
	_floating_ filters only the floating containers.
	_container_ filters the active container of each workspace.
	_trilmark_ filters all the windows that are trailmarked in the current trail.
	_visible_ shows only those windows that are completely visible.

	Windows fade in or out when they become visible or hidden by a filter,
	using the _fade_in_ and _fade_out_ animations.

*fit_size* <h|v> <active|visible|all|toend|tobeg> <proportional|equal>
	Allows re-fitting the columns (horizontal mode) or windows (vertical mode)
	you want to the screen extents. It accepts an argument related to the
	columns/windows it will try to fit. The new width/height of each
	column/window will be _proportional_ to its previous width or height,
	relative to the other columns or windows affected, or _equal_ for all of them.

	_active_: It will maximize the active column/window.
	_visible_: All the currently fully or partially visible columns/windows
	will be resized to fit in the screen.
	_all_: All the columns in the row or windows in the column will be resized
	to fit in the screen.
	_toend_: All the columns or windows from the focused one to the end of the
	row/column will be affected.
	_tobeg_ or _tobeginning_: All the columns/windows from the focused one to
	the beginning of the row/column will now fit in screen.

*floating* enable|disable|toggle
	Make focused window floating, non-floating, or the opposite of what it is now.

*floating_on_top* enable|disable|toggle
	Make a floating window stay on top of other floating windows that are not
	marked _floating_on_top_. Among floating on top windows, focusing one raises
	it to the top.

<criteria> *focus*
	Moves focus to the container that matches the specified criteria.

*focus* up|right|down|left|beginning|end
	Moves focus to the next container in the specified direction.

	_beginning_ and _end_ move the focus to the first or last column/row of the
	workspace when the mode is the same as the layout type (_h_ in a horizontal
	layout). Otherwise, to the first or last window of the column/row. If it has a
	layout, they ignore the mode and stay inside of it. See *LAYOUTS*.

*focus* prev|next [sibling]
	Moves focus to the previous or next container in the current layout. By default,
	the last active child of the newly focused container will be focused. The _sibling_
	option indicates not to immediately focus a child of the container.

*focus* child
	Moves focus to the last-focused child of the focused container.

*focus* parent
	Moves focus to the parent of the focused container.

*focus* top_level
	Moves focus to the whole column ("horizontal" layout) or row ("vertical"
	layout) of the focused container. It is the same as using *focus parent*
	until there are no more parents.

*focus* window
	Moves focus to the active window of the focused container: the last-focused
	child of its last-focused child, and so on. It is the same as using *focus
	child* until the focus is on a window, so it is the opposite of *focus
	top_level*.

*focus* output up|right|down|left
	Moves focus to the next output in the specified direction. When the
	physical output is split into virtual outputs, a virtual output in that
	direction takes precedence over another physical output.

*focus* output <name>
	Moves focus to the named output. A virtual output can also be addressed
	by its name.

*focus* tiling
	Sets focus to the last focused tiling container.

*focus* floating
	Sets focus to the last focused floating container.

*focus* mode_toggle
	Moves focus between the floating and tiled layers.

*focus_ring* prev|next|first|last|set|remove
	Navigate the focus ring. The focus ring stores windows in creation order.
	You can manipulate the focus ring, changing the order of windows or removing
	them from the list. See *focus_ring_length* for an option to control the
	size of the focus ring and *focus_ring_wrap* to wrap around its ends when
	navigating with _prev_ and _next_.

	_prev_: focus the previous view in the focus ring.

	_next_: focus the next view in the focus ring.

	_first_: focus the first view in the focus ring.

	_last_: focus the last view in the focus ring.

	_set_: set the current view as the last one in the focus ring.

	_remove_: remove the current view from the focus ring.

*fullscreen* [enable|disable|toggle] [global|application|layout]
	Makes the focused window fullscreen, non-fullscreen, or the opposite of what it
	is now. If no argument is given, it does the same as _toggle_.

	_global_: the window will be fullscreen across all outputs.

	_application_: the window will be in fullscreen UI mode, while still fitting
	its container. Decouples the application's UI full screen mode with the
	compositor's full screen container mode. With different combinations of
	_fullscreen workspace_ and _fullscreen application_ you can have several
	"fake" full screen modes.

	_layout_: applies only to tiled windows. The focused window will be in full
	screen mode, but as part of the tiling layout. If you scroll away from it,
	it will still keep full screen resolution.

*gaps* inner|outer|horizontal|vertical|top|right|bottom|left all|current
set|plus|minus|toggle <amount>
	Changes the _inner_ or _outer_ gaps for either _all_ workspaces or the
	_current_ workspace. _outer_ gaps can be altered per side with _top_,
	_right_, _bottom_, and _left_ or per direction with _horizontal_ and
	_vertical_.

*inhibit_idle* focus|fullscreen|open|none|visible
	Set/unset an idle inhibitor for the window. _focus_ will inhibit idle when
	the window is focused by any seat. _fullscreen_ will inhibit idle when the
	view is fullscreen (or a descendant of a fullscreen container) and is
	visible. _open_ will inhibit idle until the window is closed (or the
	inhibitor is unset/changed). _visible_ will inhibit idle when the window is
	visible on any output. _none_ will remove any existing idle inhibitor for
	the window.

	This can also be used with criteria to set an idle inhibitor for any
	existing window or with _for_window_ to set idle inhibitors for future windows.

*jump* [container|workspaces|floating|tiling|trailmark|all|criteria <criteria>] [active|all]
	*jump* starts an overview mode where some set of windows fit in their
	monitors. Each window will have	an overlay with the combination of keys
	that will change focus to each of them and exit jump mode. Pressing any
	other combination of keys exits jump mode with no change of focus.
	Clicking on an item will also select it. There are several options to
	modify the look and content of the labels.

	_active_ (default, if this argument is not specified) will only show labels
	for the active workspace of each monitor, while _all_ will start a
	*scale_workspaces* overview mode, and show labels for every workspace.

	No arguments selects all the completely visible windows.

	Using _tiling_ selects only the tiling windows.

	The argument _workspaces_, instead creates an overview of the workspaces
	available on each monitor for a quick preview and navigation to any workspace.

	_container_ creates an overview of the windows of the active column
	(horizontal layout) or row (vertical layout), so you can quickly jump to
	any of them. It is a good replacement to tabbed navigation, because it also
	shows the content of the windows.

	_floating_ starts a similar jump mode showing all the floating windows of
	the	visible workspaces. Windows move so there are no overlaps for a better
	preview.

	_all_ starts a jump mode where each output shows every window -tiled or
	floating- of every workspace assigned to that output. You can use it to
	quickly jump to any open window on any workspace.

	_trailmark_ shows all the trailmarked windows of the active trail. See
	*trail* and *trailmark*.

	_criteria_ accepts a _<criteria>_ argument to select which windows it will
	show. For example, to only see all the Firefox windows, use:

```
	jump criteria [app_id="firefox"]
```

*layout* none|splitv|splith|master|dwindle
	Sets the layout of the new columns ("horizontal" layout) or rows ("vertical"
	layout) of the current workspace, until another command changes it. The ones
	that already exist keep theirs. See *LAYOUTS*.

	Each workspace begins with the one of *layout_default_mode*.

*layout* convert none|splitv|splith|master|dwindle
	Changes the layout of the whole column/row of the focused container. Its
	windows keep their order, but it loses its splits, and gets the size of a new
	column/row with that layout.

*layout* master <command>
	Changes the _master_ layout of the focused window. It fails if the window is
	in a layout of a different kind. The commands are:

	_add_: moves the focused window from the stack to the master area. If it is
	already there, moves the first one of the stack. When there is one window
	in the stack area, it won't move.

	_remove_: moves the focused window from the master area to the stack. If it
	is already there, moves the last one of the master area. The last window of
	the master area can't leave it.

	_swap_: exchanges the focused window with the first one of the master area,
	or, if it is there, with the first one of the stack.

	_focus_: focuses the first window of the master area.

	_roll_ next|prev: moves every window one place. With _next_, the first window
	of the stack goes to the master area, and the first one of the master area to
	the end of the stack. _prev_ is the opposite.

	_orientation_ left|right|up|down|center: places the master area on a side, or
	between the two halves of the stack. With _center_, they are at the left and
	right if the master area was on one of those sides, or above and below if it
	wasn't.

	_orientation_ next|prev: goes through all the orientations: _left_, _right_,
	_center_ (left and right), _up_, _down_, and _center_ (above and below).

*layout* dwindle <command>
	Changes the _dwindle_ layout of the focused window. It fails if the window is
	in a different layout. The commands are:

	_preselect_ left|right|up|down|none: chooses the side of the focused window
	where the next one will open. _none_ cancels it.

	_toggle_: changes the direction of the split the focused window is in.

	_swap_: exchanges the two halves of the split the focused window is in.

*layout_transpose*
	Allows you to change from one type of layout to the other at runtime. For
	example, you want to move your current workspace from a landscape monitor
	to one in portrait mode: *move* the workspace, and then call
	*layout_transpose*; it will change your existing layout from a row of
	columns to a column of rows, keeping all your windows in the same relative
	positions. You can undo it by calling *layout_transpose* again.

*max_render_time* off|<msec>
	Controls when the relevant application is told to render this window, as a
	positive number of milliseconds before the next time scroll composites the
	output. A smaller number leads to fresher rendered frames being composited
	by scroll and lower perceived input latency, but if set too low, the
	application may not finish rendering before scroll composites the output,
	leading to delayed frames.

	When set to off, the relevant application is told to render this window
	immediately after display refresh. How much time is left for rendering
	before scroll composites the output at that point depends on the output
	*max_render_time* setting.

	To set this up for optimal latency:
	. Set up *output max_render_time* (see *scroll-output*(5)).
	. Put the target application in _full-screen_ and have it continuously
	  render something.
	. Start by setting *max_render_time 1*. If the application drops
	  frames, increment by *1*.

	This setting only has an effect if a per-output *max_render_time* is in
	effect on the output the window is currently on. See *scroll-output*(5) for
	further details.

*allow_tearing* yes|no
	Allows or disallows screen tearing as a result of immediate page flips
	for a fullscreen application.

	When this option is not set, the tearing hints provided by the application
	determine whether tearing is allowed. When _yes_ is specified,
	the application allows tearing regardless of the tearing hints.
	When _no_ is specified, tearing will never be allowed on the application,
	regardless of the tearing hints.

	This setting only has an effect if tearing is allowed on the output through
	the per-output *allow_tearing* setting. See *scroll-output*(5) for further
	details.

*move* left|right|up|down|beginning|end [<px> px] [nomode]
	Moves the focused container in the direction specified. The optional _px_
	argument specifies how many pixels to move the container if it is floating.
	If unspecified,	the default is 10 pixels. Pixels are ignored when moving
	tiled containers.

	For tiled containers, _left_, _right_, _up_ and _down_ don't depend on the
	mode. In a horizontal layout, _left_ and _right_ move the column, and _up_
	and _down_ move the window within its column. In a vertical layout, _up_ and
	_down_ move the row, and _left_ and _right_ move the window within its row.
	A window (or group of windows) inside a split moves like in _sway_, and
	when it leaves its column or row, it creates a new one with the default size.

	_beginning_ and _end_ depend on the mode. When the mode is the same as the
	layout type (_h_ in a horizontal layout), they move the column/row to that
	end of the workspace. Otherwise, they move the window to that end of its
	column/row.

	Aside from that, you can use _nomode_. With that argument, windows will
	move freely. Movement will only move the active window, or the group of
	windows of a split that has the focus, leaving its column intact, regardless
	of which mode (h/v) you are currently in. For a
	horizontal layout, the movement will be like this:

	If the window is in some column with other windows, any left or right
	movement will expel it to that side, creating a new column with just that
	window. Moving it again will insert it in the column in the direction of
	movement, and so on. Moving the window up or down will simply move it in
	its current column. You can still use beginning/end to move it to the
	edges of the row if it is alone in a column, or the edges of the column
	if it has siblings in that column.

	In a column/row with a layout (see *LAYOUTS*), *move* always moves the
	focused window (or group of windows) inside of it, regardless of the mode,
	and does nothing at the edge. In _master_ and _dwindle_ it exchanges places
	with its neighbor. _nomode_ takes the window, or all the group, out of the
	layout. If there is nothing else in the column/row, *move* moves all of it,
	and _nomode_ takes the window or the group into the next one.

*move* [absolute] position <pos_x> [px|ppt] <pos_y> [px|ppt]
	Moves the focused container to the specified position in the workspace.
	The position can be specified in pixels or percentage points, omitting
	the unit defaults to pixels. If _absolute_ is used, the position is
	relative to all outputs. _absolute_ can not be used with percentage points.

*move* [absolute] position center
	Moves the focused container to be centered on the workspace. If _absolute_
	is used, it is moved to the center of all outputs.

*move* position cursor|mouse|pointer
	Moves the focused container to be centered on the cursor.

*move* [container|window] [to] mark <mark>
	Moves the focused container to the specified mark.

*move* [--no-auto-back-and-forth] [container|window] [to] workspace [number] <name>
	Moves the focused container to the specified workspace. The string _number_
	is optional and is used to match a workspace with the same number, even if
	it has a different name.

	When the mode is the same as the layout type (_h_ in a horizontal layout),
	a window that is directly in a column/row takes all of it to the other
	workspace.

	Inside a split (see *split*), or in a column/row with a layout (see
	*LAYOUTS*), only the focused window (or group of windows) moves, regardless of
	the mode, unless there is nothing else in the column/row. In a new column/row,
	it has the default size. Use *focus top_level* to focus the whole column/row
	and move it.

*move* [container|window] [to] workspace prev|next|current
	Moves the focused container to the previous, next or current workspace on
	this output, or if no workspaces remain, the previous or next output.

*move* [container|window] [to] workspace prev_on_output|next_on_output
	Moves the focused container to the previous or next workspace on this
	output, wrapping around if already at the first or last workspace.

*move* [container|window] [to] workspace back_and_forth
	Moves the focused container to previously focused workspace.

*move* [container|window] [to] output <name-or-id>|current
	Moves the focused container to the specified (virtual) output.

*move* [container|window] [to] output up|right|down|left
	Moves the focused container to next output in the specified
	direction.

*move* [container|window] [to] scratchpad
	Moves the focused container to the scratchpad.

*move* workspace [to] output <name-or-id>|current
	Moves the focused workspace to the specified (virtual) output.

*move* workspace to [output] <name-or-id>|current
	Moves the focused workspace to the specified (virtual) output.

*move* workspace [to] output up|right|down|left
	Moves the focused workspace to next output in the specified direction.
	If the physical output is split, the workspace is moved to the virtual
	output in that direction instead.

*move* workspace to [output] up|right|down|left
	Moves the focused workspace to next output in the specified direction.
	If the physical output is split, the workspace is moved to the virtual
	output in that direction instead.

*nop* <comment>
	A no operation command that can be used to override default behaviour. The
	optional comment argument is ignored, but logged for debugging purposes.

*opacity* [set|plus|minus] <value>
	Adjusts the opacity of the window between 0 (completely transparent) and
	1 (completely opaque). If the operation is omitted, _set_ will be used.

*pin* top-level container to <beginning|end>
	Pins a tiled top level container to either edge of the workspace. This may
	be useful when you have a very wide monitor, or you want to keep a column
	visible at all times. You may want to have some documentation or terminal
	always visible.

	It will *pin* the active top level container. For horizontal layouts, it
	will pin it to the left (_beginning_) or right (_end_) edge of the monitor.
	For	vertical layouts, to the top (_beginning_) or bottom (_end_) edge.
	*pin* works as a toggle, and there can only be one pin per workspace. The
	logic is as follows when you call *pin*:

	1. If the current container is already pinned: if you call *pin* with the
	same argument of the current pin, it will be unset and the container freed
	from its pin. If the argument is different, it will move the pinned
	container to the other position.
	2. If the current container is not pinned yet: it will replace the pinned
	container, if any.

	During a scrolling gesture (touchpad or mouse), the pinned container moves
	with the rest of the layout. It goes back to its position when the gesture
	ends.

*reload*
	Reloads the scroll config file and applies any changes. The config file is
	located at path specified by the command line arguments when started,
	otherwise according to the priority stated in *scroll*(1).

*rename* workspace [<old_name>] to <new_name>
	Rename either <old_name> or the focused workspace to the <new_name>

*resize* shrink|grow width|height|up|down|left|right [<amount> [px|ppt]]
	Resizes the currently focused container by _amount_, specified in pixels or
	percentage points. If the units are omitted, floating containers are resized
	in px and tiled containers by ppt. _amount_ will default to 10 if omitted.
	For floating containers, the parameter (width|height|up|down|left|right)
	determines the resize direction, with _width_ and _height_ resizing with a
	center anchor, and _up_, _down_, _left_ or _right_ defining what edge will
	be moving, leaving the opposite as anchor.

*resize* set height <height> [px|ppt]
	Sets the height of the container to _height_, specified in pixels or
	percentage points. If the units are omitted, floating containers are
	resized in px and tiled containers by ppt. If _height_ is 0, the container
	will not be resized.

*resize* set [width] <width> [px|ppt]
	Sets the width of the container to _width_, specified in pixels or
	percentage points. If the units are omitted, floating containers are
	resized in px and tiled containers by ppt. If _width_ is 0, the container
	will not be resized.

*resize* set [width] <width> [px|ppt] [height] <height> [px|ppt]
	Sets the width and height of the container to _width_ and _height_,
	specified in pixels or percentage points. If the units are omitted,
	floating containers are resized in px and tiled containers by ppt. If
	_width_ or _height_ is 0, the container will not be resized on that axis.

*scale_content* <exact number|increment number|reset>
	Scales the content of a window independently of the current monitor scale
	or fractional scale. You can have several copies of the same application
	with different scales. This works well for Wayland and XWayland windows.
	Use _exact_ and a scale to set the scale.
	Use _increment_ with a delta value (for example 0.05 or -0.05) to increment
	or decrement the current scale. Use _reset_ to recover the original scale.

	Xwayland windows cannot be scaled to values under 1.0. This is a safeguard
	to avoid issues. The reason is X11 windows are rendered position dependent,
	unlike Wayland windows. This means each client stores the window location,
	and has the notion of a display where all these windows are located at all
	times. The virtual display has a maximum resolution given by a `int16_t`
	value, effectively 16384x16384 pixels. Using content scaling with values
	under 1.0 can make X windows too big for this maximum virtual canvas.
	*scroll* can render those windows, but the underlying X server wouldn't
	accept input to areas of them that fall outside of the virtual canvas,
	creating strange issues. Another problem is the virtual canvas is the same
	for *all* X windows, so having a couple of them tiled using zoomed out
	content scaling could soon end up having the same problem.

	Someone could say "then use a bigger virtual monitor so I can use scales
	under 1.0". That would be an option, creating by default a bigger virtual
	monitor when the X server asks for monitor sizes would work, but then it
	would break full screen views, because the client would feed *scroll*
	buffers of the size of that virtual	monitor.

	If you want to have Xwayland windows at 1:1 physical monitor scale, read
	about the option *xwayland_output_scale*.

*scale_workspace* <exact number|increment number|reset|overview>
	This command will scale the workspace to an _exact_ scale, or
	incrementally by a delta value.

	_overview_ will use an automatic scale that fits all the windows of the
	workspace in the current viewport.

	You will still be able to interact with the windows normally (change focus,
	move windows, create or destroy them, type in them etc.). Use it as a way
	to see where things are and move the active focus, or reposition windows.

*scale_workspaces* enable|disable|toggle
	This command will show a global overview where each output (or virtual
	output) renders all its	workspaces. As in *scale_workspace*, you will be
	able to interact with the windows normally.

*scratchpad* show|jump
	_show_ shows a window from the scratchpad. Repeatedly using this command will
	cycle through the windows in the scratchpad.

	_jump_ will show all the scratchpad windows in a jump overview mode. As with
	the *jump* command, you can press the keys shown on a label, or click on the
	window to change focus.

*scratchpad_minimize_view* <true|false>
	Default value is whatever the global option for *scratchpad_minimize* is.
	_true_ or _false_ override that value.
	If _true_, minimizing a window through its CSD decoration or a taskbar,
	will send it to the scratchpad. When un-minimizing it from a taskbar, it
	will be inserted again into the tiling layout, until then, it will be like
	any other window in the scratchpad, with the same features and supporting
	the same commands.

*selection* toggle|reset|workspace|move|to_trail
	This command manages window/container selections. You can select several
	windows or containers at a time, even in different workspaces and/or
	from overview mode. Those windows will change the border color to the one
	specified in the option _client.selected_.

	Use _toggle_ to select/deselect a window (in window mode) or a full
	container (in top-level mode). Inside a split or a layout, the mode doesn't
	matter, it selects the window or the group of windows that has the focus.
	To select all of the column/row from there, use *focus top_level* first. If
	it is selected because its parent is, it deselects the parent.

	If you want to clear a selection, instead of "toggling" each
	window/container, you can call _reset_, which will clear all the selected
	items.

	Once you have made a selection, you can move those windows to a different
	workspace or location in the same workspace using _move_.
	The selection order and column/window configuration will be maintained.

	_workspace_ will add every window of the current workspace to the
	selection. You can use this when you want to move one workspace to a
	different one, but keeping windows positions and sizes. Use
	*selection workspace*, and then *selection move* where you want the
	windows to appear.

	_move_ uses the current mode modifiers to locate the new containers. So
	you can place the new containers _before_, _after_, at the
	beginning (_beg_) or _end_.

	If your new location has a different layout type (for example, vertical
	instead of horizontal), your containers and windows will adapt, transposing
	their positions to better fit their new destination.

	_to_trail_ creates a new trail with the contents of the selection and makes
	it active. You can create that trail to navigate through those windows
	quickly, or as storage for the selection (_trail to_selection_ can recover
	the selection from a stored trail).

*set_mode* [<h|v|t> <after|before|end|beg> <nofit|fitsplit|fitfraction>
<focus|nofocus>
<center_horiz|nocenter_horiz> <center_vert|nocenter_vert>
<reorder_auto|noreorder_auto> <floating|nofloating> <infinite|noinfinite>]
	Modes and mode modifiers are per workspace.
	At window creation time, scroll can apply several modifiers to the current
	working mode (h/v). It supports extra arguments:

	_<h|v|t>_: set horizontal, vertical, or toggle the current mode.

	_position_: It is one of after (default), before, end, beginning (or beg).
	This parameter decides the position of new windows: after the current one
	(default value), before the current one, at the end of the row/column, or
	at the beginning of the row/column.

	_fit_: One of nofit (default), fitsplit, or fitfraction. This parameter
	enables auto fitting of the windows to the viewport, similar to *fit_size*.
	nofit (default) will make *scroll* behave normally, allowing windows to be
	outside of the output. Enabling any of the two other modes will auto-fit
	all windows to fill the	output. Windows will automatically resize
	proportionally. fitsplit will split the active window in two when creating
	a new one. fitfraction will assign new windows a size fraction equal to
	1.0 divided by the total number of columns (or rows when in a column).

	_focus_: One of focus (default) or nofocus. When creating a new window,
	this parameter controls whether it will get focus or not.

	_reorder_ automatic mode: reorder_auto (default) or noreorder_auto.
	By default, scroll will reorder windows every time you change focus,
	move or create new windows. But sometimes you want to keep the current
	window in a certain position, for example when using _align_. _align_ turns
	reordering mode to noreorder_auto, and the window will keep its position
	regardless of what you do, until you set reorder_auto again.

	_center_horiz/nocenter_horiz_: It will keep the active column centered
	(or not) on the screen.

	_center_vert/nocenter_vert_: It will keep the active window centered
	(or not) in its column.

	_floating/nofloating_: floating windows mode, nofloating (default) or
	floating. When floating is set, any window that gets mapped in this
	workspace will be placed as a floating window instead of being tiled.
	It only affects new windows, existing ones are left where they are, and
	you can send any window back to the tiling layout with *floating disable*.
	_for_window_ criteria are applied after this modifier, so they can still
	send the window to tiling mode in a floating workspace. It also unlocks the
	viewport of the workspace, like _infinite_ does.

	_infinite/noinfinite_: infinite canvas mode, noinfinite (default) or
	infinite. The viewport of a workspace is either locked or not. When it is
	locked, scroll works as usual. When it is not, the workspace is an infinite
	canvas. In infinite canvas mode, a pointer in the outer gaps of a workspace
	pans the viewport (see *infinite_speed_scale*). Floating windows can be
	placed anywhere in that infinite canvas, and focusing one of them will pan
	the	viewport to show it. Floating windows are clipped to their (virtual)
	output except while being dragged, so you can move them to another workspace

	Scrolling gestures are also affected when the viewport is not locked. Focus
	doesn't change (not even if *focus_follows_mouse* is true) until clicking
	a window. In unlocked mode, scrolling with the floating modifier and mouse
	middle button works like a swipe.

	The viewport is unlocked when in _infinite_ or _floating_ mode, while
	dragging a window or some application's content, or while a floating window
	has focus. Otherwise, it is locked, and scroll works as usual.

	You can skip any number of parameters when calling the command, and
	their order doesn't matter.

*set_size* <h|v> <fraction>
	It is similar to _cycle_size_, but instead of cycling the array of values,
	it sets the width (_h_) or height (_v_) to _fraction_ directly.

*shortcuts_inhibitor* enable|disable
	Enables or disables the ability of clients to inhibit keyboard
	shortcuts for a window. This is primarily useful for virtualization and
	remote desktop software. It affects either the currently focused window
	or a set of windows selected by criteria. Subcommand _disable_
	additionally deactivates any active inhibitors for the given window(s).
	Criteria are particularly useful with the *for_window* command to
	configure a class of windows differently from the per-seat defaults
	established by the *seat* subcommand of the same name. See
	*scroll-input*(5) for more ways to affect inhibitors.

*space* <save|load|restore|restore_hide|delete> <name>
	A _space_ is a configuration of existing windows.

	_save_ stores the configuration of the current workspace, including
	window/container geometry and positions, content scale etc. under _name_.
	If there is already a space with _name_, it will overwrite it.

	_load_ recovers the windows that still exist from that space and
	applies the configuration stored under _name_ to them. This only applies
	to windows that still exist, if you have closed any windows from the space,
	they won't be recovered. You can load a space in any workspace, it doesn't
	have to be the original one. Loading the space will gather all the windows
	in the saved space from any workspace where they may currently be, and set
	them in the current workspace using the configuration under _name_.

	_restore_ is like loading a space, but any window in the workspace where
	loading happens that doesn't belong to the space, will be closed. You can
	use this if you have opened several disposable applications in your
	workspace and want to remove the clutter by restoring your original
	configuration/space.

	_restore_hide_ is like loading a space, but any window in the workspace where
	loading happens that doesn't belong to the space, will be hidden in the
	scratchpad. You can	use this if you want to temporarily use a space. First
	save the current workspace in a space, then _restore_hide_ the new
	configuration, and when you are done, _restore_hide_ the saved space.

	_delete_ deletes the space with _name_ if there is any.

*split* h|horizontal|v|vertical|t|toggle|n|none
	Splits the focused container like in _sway_: it is wrapped by a new split
	container with a horizontal (_h_) or vertical (_v_) layout, which takes its
	place and size. _t_ splits it with the opposite layout of its parent.

	_none_ undoes a split If the focused container is the only child of its
	parent, the parent is replaced by the container.

	*resize*, *set_size* and *cycle_size* resize containers within their
	split but *toggle_size* can make them bigger while toggled.

	It fails in columns/rows of automatic layouts, like _master_ or _dwindle_.

*sticky* enable|disable|toggle
	"Sticks" a floating window to the current output so that it shows up on all
	workspaces.

*swap* container with id|con_id|mark <arg>
	Swaps the position, geometry, and fullscreen status of two containers. The
	first container can be selected either by criteria or focus. The second
	container can be selected by _id_, _con_id_, or _mark_. _id_ can only be
	used with xwayland windows. If the first container has focus, it will retain
	focus unless it is moved to a different workspace or the second container
	becomes fullscreen on the same workspace as the first container. In either
	of those cases, the second container will gain focus.

*tiling_drag_level* parent|child|cycle|<level>
	Choose which container moves while dragging a tiling window with a pointing
	device (see *tiling_drag*). Every drag begins with the window under the
	pointer, which is level _0_. _parent_ selects the parent container, and
	_child_	goes back to the active child. _cycle_ cycles the list. A number
	directly selects that _level_.

	The command only works while dragging, and it is useful in cases where your
	pointing device doesn't have a scroll wheel or two buttons. A binding used
	while dragging with the _floating_modifier_ needs to include its modifier.
	For example:

```
	bindsym $mod+Ctrl+bracketleft tiling_drag_level parent
	bindsym $mod+Ctrl+bracketright tiling_drag_level child
```

*title_format* <format>
	Sets the format of window titles. The following placeholders may be used:

	*%title*
		The title supplied by the window

	*%app_id*
		The wayland app ID (applicable to wayland windows only)

	*%class*
		The X11 classname (applicable to xwayland windows only)

	*%instance*
		The X11 instance (applicable to xwayland windows only)

	*%shell*
		The protocol the window is using (typically xwayland or xdg_shell)

	*%sandbox_engine*
		The associated sandbox engine

	*%sandbox_app_id*
		The app ID provided by the associated sandbox engine

	*%sandbox_instance_id*
		The instance ID provided by the associated sandbox engine

	This command is typically used with *for_window* criteria. For example:

		for_window [title="."] title_format "<b>%title</b> (%app_id)"

	Note that markup requires pango to be enabled via the *font* command.

	The default format is "%title".

*toggle_size* <this|active|all|reset> <width_fraction> <height_fraction>
	Toggles the size for tiling windows in the current workspace. There are
	three modes of operation, and they affect the whole workspace:

	_normal_: *scroll*'s usual working mode. Only windows that call
	*toggle_size* manually (using _this_) are affected by the temporary sizing.

	_active_: set by calling *toggle_size* _active_, the _active_ (currently
	focused) window will be affected every time it changes, unless the user
	resized it explicitly while in *toggle_size* mode.

	_all_: set by calling *toggle_size* _all_, it affects all the windows in
	the workspace except for those that have been resized by the user during
	*toggle_size* mode.

	When you move a window from a workspace to another, it will be affected
	by the new workspace's mode regardless of its previous _toggle_size_ state.

	The _this_ argument doesn't set any mode, it just overrides the current
	window's state.

	_reset_ will return to _normal_ mode regardless of the current state.

	_width_fraction_ and _height_fraction_ are the new fractions to toggle. For
	example, if you wanted to always have the active window maximized, you
	could use:

```
	toggle_size active 1.0 1.0
```

	If you just want to have the current window maximized, you can call:

```
	toggle_size this 1.0 1.0
```

	*toggle_size* saves the sizes of the affected windows when you call the
	command so you can go back to them when toggling to normal mode again.

	If you resize any window while in *toggle_size* mode, the new size will
	stay when you leave the mode. Toggling *toggle_size* back on will re-apply
	the requested sizes.

*trail* new|prev|next|delete|clear|to_selection|number
	Manages trails. A _trail_ is a path of trailmarks. A _trailmark_ is an
	anonymous mark. You can create as many trailmarks as you want in a trail,
	and as many trails as you want. A view can belong to any number of trails.

	_new_: creates a new trail and makes it the active one.
	_prev_: makes the previous trail on the list the active one.
	_next_: makes the next trail on the list the active one.
	_number_ <n>: makes trail number _n_ on the list the active one.
	_delete_: deletes the active trail from the list.
	_clear_: clears all the trailmarks in the active trail.
	_to_selection_: creates a _selection_ with the trailmarks of the active
	trail. See *selection* to learn what you can do with them.

*trailmark* toggle|prev|next|jump
	When you want to navigate to certain windows frequently, you can assign them
	a trailmark. A trailmark will become an anonymous mark assigned to a trail,
	and you can navigate the trailmarks of a trail using _prev_ and _next_. This
	way you can move between frequently used application windows.

	_toggle_: assigns/removes the trailmark from the active window.
	_prev_: focus the previous trailmarked window on the active trail.
	_next_: focus the next trailmarked window on the active trail.
	_jump_: enter jump mode for the windows in the active trail.


## Config or runtime commands
The following commands may be used either in the configuration file or at
runtime.

*assign* <criteria> [→] [workspace] [number] <workspace>
	Assigns windows matching _criteria_ (see *CRITERIA* for details) to
	_workspace_. The → (U+2192) is optional and cosmetic. This command is
	equivalent to:

		for_window <criteria> move container to workspace <workspace>

*assign* <criteria> [→] output left|right|up|down|<name>
	Assigns windows matching _criteria_ (see *CRITERIA* for details) to the
	specified output. The → (U+2192) is optional and cosmetic. This command is
	equivalent to:

		for_window <criteria> move container to output <output>

*bindsym* [--whole-window] [--border] [--exclude-titlebar] [--release] [--locked] \
[--to-code] [--input-device=<device>] [--no-warn] [--no-repeat] [--inhibited] \
[--no-animations] [Group<1-4>+]<key combo> <command>
	Binds _key combo_ to execute the scroll command _command_ when pressed. You
	may use XKB key names here (*wev*(1) is a good tool for discovering these).
	With the flag _--release_, the command is executed when the key combo is
	released. If _input-device_ is given, the binding will only be executed for
	that input device and will be executed instead of any binding that is
	generic to all devices. If a group number is given, then the binding will
	only be available for that group. By default, if you overwrite a binding,
	scrollnag will give you a warning. To silence this, use the _--no-warn_ flag.

	For specifying modifier keys, you can use the XKB modifier names _Shift_,
	_Lock_ (for Caps Lock), _Control_, _Mod1_ (for Alt), _Mod2_ (for Num Lock),
	_Mod3_ (for XKB modifier Mod3), _Mod4_ (for the Logo key), and _Mod5_ (for
	AltGr). In addition, you can use the aliases  _Ctrl_ (for Control), _Alt_
	(for Alt), and _Super_ (for the Logo key).

	Unless the flag _--locked_ is set, the command will not be run when a
	screen locking program is active. If there is a matching binding with
	and without _--locked_, the one with will be preferred when locked and the
	one without will be preferred when unlocked. If there are matching bindings
	and one has both _--input-device_ and _--locked_ and the other has neither,
	the former will be preferred even when unlocked.

	Unless the flag _--inhibited_ is set, the command will not be run when
	a keyboard shortcuts inhibitor is active for the currently focused
	window. Such inhibitors are usually requested by remote desktop and
	virtualization software to enable the user to send keyboard shortcuts
	to the remote or virtual session. The _--inhibited_ flag allows one to
	define bindings which will be exempt from pass-through to such
	software. The same preference logic as for _--locked_ applies.

	Unless the flag _--no-repeat_ is set, the command will be run
	repeatedly when the key is held, according to the repeat
	settings specified in the input configuration.

	The _--no-animations__ option disables animations while the command is
	running.

	Bindings to keysyms are layout-dependent. This can be changed with the
	_--to-code_ flag. In this case, the keysyms will be translated into the
	corresponding keycodes in the first configured layout.

	Mouse bindings operate on the container under the cursor instead of the
	container that has focus. Mouse buttons can either be specified in the form
	_button[1-9]_ or by using the name of the event code (ex _BTN\_LEFT_ or
	_BTN\_RIGHT_). For the former option, the buttons will be mapped to their
	values in X11 (1=left, 2=middle, 3=right, 4=scroll up, 5=scroll down,
	6=scroll left, 7=scroll right, 8=back, 9=forward). For the latter option,
	you can find the event names using _libinput debug-events_.

	The priority for matching bindings is as follows: input device, group,
	and locked state.

	_--whole-window_, _--border_, and _--exclude-titlebar_ are mouse-only options
	which affect the region in which the mouse bindings can be triggered.  By
	default, mouse bindings are only triggered when over the title bar. With the
	_--border_ option, the border of the window will be included in this region.
	With the _--whole-window_ option, the cursor can be anywhere over a window
	including the title, border, and content. _--exclude-titlebar_ can be used in
	conjunction with any other option to specify that the titlebar should be
	excluded from the region of consideration.

	If _--whole-window_ is given, the command can be triggered when the cursor
	is over an empty workspace. Using a mouse binding over a layer surface's
	exclusive region is not currently possible.

	Example:
```
		# Execute firefox when alt, shift, and f are pressed together
		bindsym Mod1+Shift+f exec firefox
```
	Note:

	scroll treats the _--release_ flag differently than sway. In sway, releasing
	the main key triggers the binding, while in scroll you need to release the
	main key and modifiers, in any order, for the binding to activate. This
	lets you do things like in the following example. You press $mod+tab to
	enter overview mode. Then you can release tab and use the arrow keys to
	navigate windows, and as soon as you release the $mod key, you exit
	overview mode.

```
	mode "overview" {
		bindsym --release $mod scale_workspace overview; mode "default"

		bindsym --no-repeat $mod+left focus left
		bindsym --no-repeat $mod+down focus down
		bindsym --no-repeat $mod+up focus up
		bindsym --no-repeat $mod+right focus right
		bindsym --no-repeat $mod+home focus beginning
		bindsym --no-repeat $mod+end focus end
	}
	bindsym --no-repeat $mod+tab scale_workspace overview; mode "overview"
```

*bindcode* [--whole-window] [--border] [--exclude-titlebar] [--release] \
[--locked] [--input-device=<device>] [--no-warn] [--no-repeat] [--inhibited] \
[--no-animations] [Group<1-4>+]<code> <command>
	is also available for binding with key/button codes instead of key/button names.

*bindswitch* [--locked] [--no-warn] [--reload] <switch>:<state> <command>
	Binds <switch> to execute the scroll command _command_ on state changes.
	Supported switches are _lid_ (laptop lid), _tablet_ (tablet mode) and
	_keypad_slide_ (whether the device keypad is exposed or not) switches. Valid
	values for _state_ are _on_, _off_ and _toggle_. These switches are on when
	the device lid is shut, when tablet mode is active and when the keypad is
	exposed respectively. _toggle_ is also supported to run a command both when
	the switch is toggled on or off.

	Unless the flag _--locked_ is set, the command will not be run when a
	screen locking program is active. If there is a matching binding with
	and without _--locked_, the one with will be preferred when locked and the
	one without will be preferred when unlocked.

	If the _--reload_ flag is given, the binding will also be executed when
	the config is reloaded. _toggle_ bindings will not be executed on reload.
	The _--locked_ flag will operate as normal so if the config is reloaded
	while locked and _--locked_ is not given, the binding will not be executed.

	By default, if you overwrite a binding, scrollnag will give you a warning. To
	silence this, use the _--no-warn_ flag.

	Example:
```
		# Show the virtual keyboard when tablet mode is entered.
		bindswitch tablet:on busctl call --user sm.puri.OSK0 /sm/puri/OSK0 sm.puri.OSK0 SetVisible b true

		# Log a message when the laptop lid is opened or closed.
		bindswitch lid:toggle exec echo "Lid moved"
```

*bindgesture* [--exact] [--input-device=<device>] [--no-warn] \
<gesture>[:<fingers>][:directions] <command>
	Binds _gesture_ to execute the scroll command _command_ when detected.
	Currently supports the _hold_, _pinch_ or _swipe_ gesture. Optionally
	can be limited to bind to a certain number of _fingers_ or, for a
	_pinch_ or _swipe_ gesture, to certain _directions_.

[[ *type*
:[ *fingers*
:< *direction*
|  hold
:- 1 - 5
:  none
|  swipe
:  3 - 5
:  up, down, left, right
|  pinch
:  2 - 5
:  all above + inward, outward, clockwise, counterclockwise

	The _fingers_ can be limited to any sensible number or left empty to accept
	any finger counts.
	Valid directions are _up_, _down_, _left_ and _right_, as well as _inward_,
	_outward_, _clockwise_, _counterclockwise_ for the _pinch_ gesture.
	Multiple directions can be combined by a plus.

	If a _input-device_ is given, the binding will only be executed for
	that input device and will be executed instead of any binding that is
	generic to all devices. By default, if you overwrite a binding,
	scrollnag will give you a warning. To silence this, use the _--no-warn_ flag.

	The _--exact_ flag can be used to ensure a binding only matches when exactly
	all specified directions are matched and nothing more. If there is matching
	binding with _--exact_, it will be preferred.

	The priority for matching bindings is as follows: input device, then
	exact matches followed by matches with the highest number of matching
	directions.

	Gestures executed while the pointer is above a bar are not handled by scroll.
	See the respective documentation, e.g. *bindgesture* in *scroll-bar*(5).

	Example:
```
		# Allow switching between workspaces with left and right swipes
		bindgesture swipe:right workspace prev
		bindgesture swipe:left workspace next

		# Allow container movements by pinching them
		bindgesture pinch:inward+up move up
		bindgesture pinch:inward+down move down
		bindgesture pinch:inward+left move left
		bindgesture pinch:inward+right move right

```

*center_horizontal_if_fits* <true|false|toggle>
	Default value is _true_. If _true_, whenever all the columns in the
	workspace fit in the viewport, they will be centered, leaving the same
	amount of empty space on both sides.

*center_vertical_if_fits* <true|false|toggle>
	Default value is _true_. If _true_, whenever all the windows in a column
	fit in the viewport, they will be centered, leaving the same amount of
	empty space at the top and bottom.

*client.background* <color>
	This command is ignored and is only present for i3 compatibility.

*client.<class>* <border> <background> <text> [<indicator> [<child_border>]]
	Configures the color of window borders and title bars. The first three
	colors are required. When omitted _indicator_ will use a sane default and
	_child_border_ will use the color set for _background_. Colors may be
	specified in hex, either as _#RRGGBB_ or _#RRGGBBAA_.

	The available classes are:

	*client.focused*
		The window that has focus.

	*client.focused_inactive*
		The most recently focused window within a container which is not focused.

	*client.focused_tab_title*
		A window that has focused descendant container.
		Tab or stack container title that is the parent of the focused container
		but is not directly focused. Defaults to focused_inactive if not
		specified and does not use the indicator and child_border colors.

	*client.pinned*
		A pinned column/row.

	*client.pinned_focused*
		A pinned column/row that is currently focused.

	*client.selected*
		A selected view/container. See the command *selection*.

	*client.selected_focused*
		A selected view/container that is currently focused. See the command
		*selection*.

	*client.sticky*
		A sticky view/container. See the command *sticky*.

	*client.sticky_focused*
		A sticky view/container that is currently focused. See the command
		*sticky*.

	*client.placeholder*
		Ignored (present for i3 compatibility).

	*client.unfocused*
		A window that does not have focus.

	*client.urgent*
		A window with an urgency hint. *Note*: Native Wayland windows do not
		support urgency. Urgency only works for Xwayland windows.

	The meaning of each color is:

	_border_
		The border around the title bar.

	_background_
		The background of the title bar.

	_text_
		The text color of the title bar.

	_indicator_
		The color used to indicate where a new window will open. In a tiled
		container, depending on the mode (_horizontal_ or _vertical_) and the
		insert mode modifier (_before_, _after_, _beginning_, _end_), the
		corresponding border will be painted with this color, overriding the
		title border color too if there is one. This only applies to the
		currently focused window. In a _master_ or _dwindle_ layout (see
		*LAYOUTS*), it is the border closest to the place for the new window.

	_child_border_
		The border around the window itself.

The default colors are:

[- *class*
:[ _border_
:[ _background_
:[ _text_
:[ _indicator_
:[ _child_border_
|[ *background*
:  n/a
:  #ffffff
:  n/a
:  n/a
:  n/a
|  *focused*
:  #4c7899
:  #285577
:  #ffffff
:  #2e9ef4
:  #285577
|  *focused_inactive*
:  #333333
:  #5f676a
:  #ffffff
:  #484e50
:  #5f676a
|  *focused_tab_title*
:  #333333
:  #5f676a
:  #ffffff
:  n/a
:  n/a
|  *unfocused*
:  #333333
:  #222222
:  #888888
:  #292d2e
:  #222222
|  *urgent*
:  #2f343a
:  #900000
:  #ffffff
:  #900000
:  #900000
|  *pinned*
:  #beeeef
:  #000000
:  #ffffff
:  #efeebe
:  #beeeef
|  *pinned_focused*
:  #6e8eef
:  #000000
:  #ffffff
:  #efeebe
:  #6e8eef
|  *selected*
:  #009000
:  #000000
:  #ffffff
:  #00b000
:  #00b000
|  *selected_focused*
:  #009090
:  #000000
:  #ffffff
:  #00b000
:  #009090
|  *sticky*
:  #beeeef
:  #000000
:  #ffffff
:  #efeebe
:  #beeeef
|  *sticky_focused*
:  #6e8eef
:  #000000
:  #ffffff
:  #efeebe
:  #6e8eef
|  *placeholder*
:  #000000
:  #0c0c0c
:  #ffffff
:  #000000
:  #0c0c0c


*default_border* normal|none|pixel|csd [<n>]
	Set default border style for new tiled windows. Config reload won't affect
	existing windows, only newly created ones after the reload.

*default_decoration* [border_radius <n>] [shadow true|false] \
[shadow_dynamic true|false]	[shadow_size <n>] [shadow_blur <n>] \
[shadow_offset x y]	[shadow_color #RRGGBBAA] [dim true|false] \
[dim_color #RRGGBBAA] [blur true|false] [blur_passes <n>] [blur_size <n>]
	Sets the default values for window decorations.

	_border radius_: Radius of the border, in pixels. Default is 0.
	_shadow_: Turns on/off shadow casting for the window. Default is off.
	_shadow_dynamic_: Turns of/off dynamic shadows. Dynamic shadows make the
		shadow offset variable depending on the location of the window. Default
		is off.
	_shadow_size_: size in pixels of the shadow. Default is 40
	_shadow_blur_: Value of the blur radius in pixelz, where 0 means sharp
		shadows. Default is	30.
	_shadow_offset_: Shadow's offset from the window. Default is 40 40
	_shadow_color_: Color of the shadow. Default is #00000070.
	_dim_: Turns on/off dimming of the content when the window is not in focus.
		Default is off.
	_dim_color_: Color used to dim the content when the window is not in focus.
		Default is #00000040.
	_blur_: Turns on/off window blur. Default is off. Everything behind the
		window is blurred, other windows and the window's own shadow included.
		The window needs to have some transparency. See *opacity*.
		Blur needs the Vulkan renderer (default).
	_blur_passes_: How strong the blur is, from 1 to 8. Each pass doubles the
		radius of the blur, and makes it a little more expensive. 0 turns
		the blur off. Default is 3.
	_blur_size_: Fine control of the radius of the blur. It is the distance
		between the samples, in pixels, from 0 to 100. Default is 2.

*default_floating_border* normal|none|pixel|csd [<n>]
	Set default border style for new floating windows. This only applies to
	windows that are spawned in floating mode, not windows that become floating
	afterwards.

*exec* <shell command>
	Executes _shell command_ with sh.

*exec_always* <shell command>
	Like *exec*, but the shell command will be executed _again_ after *reload*.

*floating_maximum_size* <width> x <height>
	Specifies the maximum size of floating windows. -1 x -1 removes the upper
	limit. The default is 0 x 0, which will use the width and height of the
	entire output layout as the maximums

*floating_minimum_size* <width> x <height>
	Specifies the minimum size of floating windows. The default is 75 x 50.

*floating_modifier* <modifier> [normal|inverse]
	When the _modifier_ key is held down, you may hold left click to move
	windows, and right click to resize them. Setting _modifier_ to _none_
	disables this feature. If _inverse_ is specified, left click is used for
	resizing and right click for moving. While dragging a tiling window, pressing
	the other button cycles through the ancestors of the container to select
	the source for the movement, see *tiling_drag*.

*focus_follows_mouse* yes|no|always|full
	If set to _yes_ (default value), moving your mouse over a window will focus
	that window. If	set to _always_, the window under the cursor will always be
	focused, even after switching between workspaces. If set to _full_,focusing
	will only happen if the tiling window under the cursor is fully in the
	viewport. A window will not steal focus while moving or changing size unless
	you explicitly click on it.

*focus_layout* <true|false|toggle>
	Default value is _true_. If _true_, when you focus a window in a column/row
	with a layout (see *LAYOUTS*) or with splits, the workspace scrolls until all
	of the column/row is in the viewport. If _false_, it scrolls only enough to
	show the window, so nothing moves if you can already see it. Use *focus
	top_level* to show all of the column/row.

	It has no effect when there is a pinned column/row, or with the modifiers
	_center_horiz_ and _center_vert_.

*focus_on_window_activation* smart|urgent|focus|none
	This option determines what to do when a client requests window activation.
	If set to _urgent_, the urgent state will be set for that window. If set to
	_focus_, the window will become focused. If set to _smart_, the window will
	become focused only if it is already visible, otherwise the urgent state
	will be set. Default is _focus_. See also *xdg_activation_force* to force
	activation when clients don't implement the full protocol.

*focus_wrapping* yes|no|force|workspace|stay
	This option determines what to do when attempting to focus over the edge
	of a container. If set to _no_, the focused container will retain focus,
	if there are no other containers in the direction. If set to _yes_, focus
	will be wrapped to the opposite edge of the container, if there are no
	other containers in the direction. If set to _force_, focus will be wrapped
	to the opposite edge of the container, even if there are other containers
	in the direction. If set to _workspace_, focus will wrap like in the _yes_
	case and additionally wrap when moving outside of workspaces boundaries.
	If set to _stay_, there will be no wrapping, and the focus container will
	retain focus even if there are other containers in the direction.
	Default is _no_.

*font* [pango:]<font>
	Sets font to use for the title bars. To enable support for pango markup,
	preface the font name with _pango:_. For example, _monospace 10_ is the
	default font. To enable support for pango markup, _pango:monospace 10_
	should be used instead. Regardless of whether pango markup is enabled,
	_font_ should be specified as a pango font description. For more
	information on pango font descriptions, see
	https://docs.gtk.org/Pango/type_func.FontDescription.from_string.html#description

*fullscreen_on_request* default|layout
	This command/option controls what scroll does when an application requests
	full screen mode for a container. _default_ is the default value, and
	uses _fullscreen workspace_, which is the best mode for performance. scroll
	only has to display one buffer per output, so this is probably the option
	to choose for applications that require the best performance and are GPU
	bound, like games. _layout_ fulfills the request using _fullscreen layout_,
	creating a full screen window in the tiling layout that scrolls with the
	rest. See the _fullscreen_ command for more details.

*force_display_urgency_hint* <timeout> [ms]
	If an application on another workspace sets an urgency hint, switching to this
	workspace may lead to immediate focus of the application, which also means the
	window decoration color would be immediately reset to *client.focused*. This
	may make it unnecessarily hard to tell which window originally raised the
	event. This option allows one to set a _timeout_ in ms to delay the urgency hint reset.

*titlebar_border_radius* <radius>
	Radii of the top titlebar borders in pixels. Default is 0.

*titlebar_padding* <horizontal> [<vertical>]
	Padding of the text in the titlebar. _horizontal_ value affects horizontal
	padding of the text while _vertical_ value affects vertical padding (space
	above and below text). Padding includes titlebar borders so their value
	should be greater than titlebar_border_thickness. If _vertical_ value is
	not specified it is set to the _horizontal_ value.

*for_window* <criteria> <command>
	Whenever a window that matches _criteria_ appears, run list of commands.
	See *CRITERIA* for more details.

*gaps* inner|outer|horizontal|vertical|top|right|bottom|left <amount>
	Sets default _amount_ pixels of _inner_ or _outer_ gap, where the inner
	affects spacing around each window and outer affects the spacing around each
	workspace. Outer gaps are in addition to inner gaps. To reduce or remove
	outer gaps, outer gaps can be set to a negative value. _outer_ gaps can
	also be specified per side with _top_, _right_, _bottom_, and _left_ or
	per direction with _horizontal_ and _vertical_.

	This affects new workspaces only, and is used when the workspace doesn't
	have its own gaps settings (see: workspace <ws> gaps ...).

*hide_edge_borders* none|vertical|horizontal|both
	Hides window borders on the boundary of the tiled containers. If enabled,
	on the left-most container, the left border will be hidden, on the right-most
	container, the right border, and so on.	Default is _none_.

*import* <mode>
	Make the bindings of binding mode _mode_ active in the current mode, with
	lower precedence than its own. It can be used as a mode subcommand, or at
	the top level of the config, in which case it imports to the _default_ mode.
	When run as a command, imports to the active mode. A mode can import any
	number of modes, with one *import* for each.

	Imports are dynamic. They are updated with any modifications made to a
	binding mode, even at run time.

	In the config, an imported mode may be defined after the *import* statement.

	Example:
```
		# Shared bindings, active in the default and resize modes
		mode "lib" {
			bindsym XF86AudioMute exec pactl set-sink-mute @DEFAULT_SINK@ toggle
		}
		import lib

		mode "resize" {
			import lib
			bindsym h set_size h 0.25
			bindsym l set_size h 0.75
			bindsym Escape mode default
		}
```

*input* <input_device> <input-subcommands...>
	For details on input subcommands, see *scroll-input*(5).

	\* may be used in lieu of a specific device name to configure all input
	devices. A list of input device names may be obtained via *scrollmsg -t
	get_inputs*.

*seat* <seat> <seat-subcommands...>
	For details on seat subcommands, see *scroll-input*(5).

*kill* <focused>|unfocused|all
	_focused_ or no argument kills (closes) the currently focused container
	and all of its children.
	_unfocused_ kills (closes) every container in the workspace except the
	currently focused one.
	_all_ kills every container from every workspace, including the scratchpad.

*layout_options* <layout> <option> <value> [<option> <value>...]
	Sets the options of one of the layouts of columns/rows: _none_, _splitv_,
	_splith_, _master_ or _dwindle_. See *LAYOUTS* for a description of each one
	of them. The options are:

	_mode_ <name>: binding mode that replaces the _default_ one while the focus
	is in a container with this layout. It only has its own bindings and the
	ones that it imports. Without this option, the layout uses the _default_
	mode. See *LAYOUTS*.

	_width_ <number>, _height_ <number>: size of new columns/rows with this
	layout, as a fraction of the workspace. Default is _1.0_ for both. _0_ means
	use *layout_default_width* or *layout_default_height*. Layout _none_ doesn't
	have these options, because it always uses those two.

	_ratio_ <number>: in _master_, the fraction of the layout for the master
	area. Default is _0.55_. In _dwindle_, the fraction that a window keeps when
	a new one splits it. Default is _0.5_. It has to be between _0.05_ and
	_0.95_. The other layouts don't have this option.

	_orientation_ left|right|up|down|center: (_master_) side of the master area,
	or between the two halves of the stack. Default is _left_.

	_new_master_ yes|no: (_master_) if _yes_, a new window, or one that comes from
	another column/row, takes the place of the first one in the master area,
	which goes to the stack. Default is _no_.

	_split_width_multiplier_ <number>: (_dwindle_) a window splits side by side
	when its width, multiplied by this number, is larger than its height. Use a
	smaller number to get more vertical splits in wide monitors. Default is
	_1.0_.

	At run time, _width_, _height_, _orientation_ and the _ratio_ of _master_
	only change new columns/rows.

	Example:
```
	layout_options master {
		ratio 0.6
		orientation center
	}
	layout_options dwindle width 0.75
```

*smart_borders* on|no_gaps|off
	If smart_borders are _on_, borders will only be enabled if the workspace
	has more than one visible child. If smart_borders is set to _no_gaps_,
	borders will only be enabled if the workspace has more than one visible
	child and gaps equal to zero.

*smart_gaps* on|off|toggle|inverse_outer
	If smart_gaps are _on_ gaps will only be enabled if a workspace has more
	than one child. If smart_gaps are _inverse_outer_ outer gaps will only
	be enabled if a workspace has exactly one child.

*mark* --add|--replace [--toggle] <identifier>
	Marks are arbitrary labels that can be used to identify certain windows and
	then jump to them at a later time. Each _identifier_ can only be set on a
	single window at a time since they act as a unique identifier. By default,
	*mark* sets _identifier_ as the only mark on a window. _--add_ will instead
	add _identifier_ to the list of current marks for that window. If _--toggle_
	is specified mark will remove _identifier_ if it is already marked.

*mode* <mode>
	Switches to the specified mode. The default mode is _default_. If the focused
	window is in a layout with its own binding mode, _default_ switches to that
	one. See *LAYOUTS*.

*mode* [--pango_markup] <mode> <mode-subcommands...>
	The only valid _mode-subcommands..._ are *bindsym*, *bindcode*,
	*bindswitch*, *bindgesture*, *unbindsym*, *unbindcode*, *unbindswitch*,
	*unbindgesture*, *import*, and *set*. If _--pango_markup_ is given, then
	_mode_ will be interpreted as pango markup.

*mouse_warping* output|container|container_always|none
	If _output_ is specified, the mouse will be moved to new outputs as you
	move focus between them. If _container_ is specified, the mouse will be
	moved to the middle of the newly focused container, unless it is already
	inside it. If _container_always_ is specified, the mouse will be moved to
	the middle of the newly focused container even if it is already inside
	it. _none_ disables mouse warping. Default is _output_.

*no_focus* <criteria>
	Prevents windows matching <criteria> from being focused automatically when
	they're created. This has no effect on the first window in a workspace.

*output* <output_name> <output-subcommands...>
	For details on output subcommands, see *scroll-output*(5).

	\* may be used in lieu of a specific output name to configure all outputs.
	A list of output names may be obtained via *scrollmsg -t get_outputs*.

*popup_during_fullscreen* smart|ignore|leave_fullscreen
	Determines what to do when a fullscreen window opens a dialog.
	If _smart_ (the default), the dialog will be displayed. If _ignore_, the
	dialog will not be rendered. If _leave_fullscreen_, the window will exit
	fullscreen mode and the dialog will be rendered.

*primary_selection* enabled|disabled
	Enable or disable the primary selection clipboard. May only be configured
	at launch. Default is _enabled_.

*send_shortcut* [modifiers]<mouse button|key>
	It will send the modifiers/key/mouse button combination to the currently
	focused	application.

	Example:
	bindsym --whole-window button9 send_shortcut button2
	will send a middle mouse button click to the application when you press
	the back mouse button.

*set* $<name> <value>
	Sets variable $_name_ to _value_. You can use the new variable in the
	arguments of future commands. When the variable is used, it can be escaped
	with an additional $ (ie $$_name_) to have the replacement happen at run
	time instead of when reading the config. However, it does not always make
	sense for the variable to be replaced at run time since some arguments do
	need to be known at config time.

*show_marks* yes|no
	If *show_marks* is yes, marks will be displayed in the window borders.
	Any mark that starts with an underscore will not be drawn even if
	*show_marks* is yes. The default is _yes_.

*tiling_drag*  enable|disable|toggle
	Sets whether or not tiling containers can be dragged with the mouse. If
	_enabled_ (default), the _floating_mod_ can be used to drag tiling, as well
	as floating, containers. Using the left mouse button on title bars without
	the _floating_mod_ will also allow the container to be dragged. _toggle_
	should not be used in the config file.

	Dragging always begins with the window under the pointer. While dragging,
	you can choose to move any of its ancestors instead. Scroll the mouse wheel
	up to select the parent container and down to go back to the current one,
	or click the other mouse button to cycle the list of ancestors. You can also
	use the command	*tiling_drag_level* if you prefer to use a key binding.
	The moving container is highlighted with the _client.selected_ color.

*tiling_drag_threshold* <threshold>
	Sets the threshold that must be exceeded for a container to be dragged by
	its titlebar. This has no effect if _floating_mod_ is used or if
	_tiling_drag_ is set to _disable_.  Once the threshold has been exceeded
	once, the drag starts and the cursor can come back inside the threshold
	without stopping the drag.  _threshold_ is multiplied by the scale of the
	output that the cursor on.  The default is 9.

*title_align* left|center|right
	Sets the title alignment. If _right_ is selected and _show_marks_ is set
	to _yes_, the marks will be shown on the _left_ side instead of the
	_right_ side.

*unbindswitch* <switch>:<state>
	Removes a binding for when <switch> changes to <state>.

*unbindgesture* [--exact] [--input-device=<device>] \
<gesture>[:<fingers>][:directions]
	Removes a binding for the specified _gesture_, _fingers_
	and _directions_ combination.

*unbindsym* [--whole-window] [--border] [--exclude-titlebar] [--release] [--locked] \
[--to-code] [--input-device=<device>] <key combo>
	Removes the binding for _key combo_ that was previously bound with the
	given flags.  If _input-device_ is given, only the binding for that
	input device will be unbound.

	*unbindcode* [--whole-window] [--border] [--exclude-titlebar] [--release] \
[--locked] [--input-device=<device>] <code>
	is also available for unbinding with key/button codes instead of key/button names.

*unmark* [<identifier>]
	*unmark* will remove _identifier_ from the list of current marks on a
	window. If _identifier_ is omitted, all marks are removed.

*urgent* enable|disable|allow|deny
	Using _enable_ or _disable_ manually sets or unsets the window's urgent
	state. Using _allow_ or _deny_ controls the window's ability to set itself
	as urgent. By default, windows are allowed to set their own urgency.

*virtual_output* [<name>] split [left|right|up|down|reset] [<fraction>] [<gap>]
	Splits a virtual output, creating a new virtual output in the given
	direction (_right_ by default). The original virtual output keeps a
	_fraction_ (0.1-0.9) of the total size and its workspaces, except those
	assigned to the new one (see *workspace* <name> output), leaving an empty
	gap of integer _gap_ pixels between the two virtual	outputs. Each virtual
	output has its own list of workspaces and its own independent layout. A
	virtual output can be split again, so a physical output may contain any
	number of virtual outputs whose combined area is the area of the physical
	output.

	Virtual outputs are named after their position. An output that is not
	split has a single virtual output with the name of the physical output.
	Splitting a virtual output _name_ creates _name_:0 (left or top) and
	_name_:1 (right or bottom). For example, splitting _DP-2_ creates _DP-2:0_
	and _DP-2:1_, and splitting _DP-2:1_ creates _DP-2:1:0_ and _DP-2:1:1_.
	Virtual output names can be used in *focus output* and *move* commands,
	and to assign workspaces with *workspace* <name> output.

	When an output is disabled, its workspaces remember their virtual output,
	and return to it when the output is enabled again.

	Without a _name_, the command splits the virtual output of the focused
	workspace. This cannot be used in the config file.

	With a _name_, the split is stored, and it is applied whenever there is a
	virtual output with that name: when the command runs, when its output is
	enabled, and when the config is reloaded. This is the form to use in the
	config file, where it can name outputs that are not connected yet, and 
	virtual outputs created by other splits:

```
virtual_output DP-2 split right 0.6 10
virtual_output DP-2:1 split down
```

	_reset_ undoes the split containing the virtual output, moving the
	workspaces of the removed virtual outputs into the surviving one, which
	takes the name of the split virtual output. It also forgets the splits
	stored for that name and for the virtual outputs that were inside it,
	until the config is reloaded. It cannot be used in the config file.

*virtual_output* [<name>] toggle
	Maximizes/restores the virtual output. When enabled, the active virtual
	output takes the whole physical output, making the other virtual outputs
	invisible. Focusing a workspace of a different virtual output makes that
	virtual output the active one. _name_ is the name of the physical output or
	one of its virtual outputs, by default the one of the focused workspace.
	It cannot be used in the config file.

*virtual_output* <name> layout_type horizontal|vertical
	Sets the orientation of the layout for the workspaces created in this
	virtual output, instead of the one of its output.

*virtual_output* <name> layout_default_mode <set_mode arguments>
	Overrides the global and output defaults for the initial mode modifiers
	assigned to workspaces created in this virtual output. See the *set_mode*
	command for arguments and meaning. The per-workspace *layout_default_mode*
	command has priority.

	Both options can be given in the same command. They work like the ones of
	the *output* command (see *scroll-output*(5)), and they can be used in the
	config file. They also apply to their children, split virtual outputs,
	unless they have their own.

```
virtual_output DP-2 layout_type vertical layout_default_mode h
virtual_output DP-2 split right
virtual_output DP-2:1 layout_type horizontal
```

*workspace* [--no-auto-back-and-forth] [number] <[num:]name>
	Switches to the specified workspace. The _num:_ portion of the name is
	optional and will be used for ordering. If _num:_ is not given and
	_name_ is a number, then it will be also be used for ordering.

	If the _no-auto-back-and-forth_ option is given, then this command will
	not perform a back-and-forth operation when the workspace is already
	focused and _workspace_auto_back_and_forth_ is enabled.

	If the _number_ keyword is specified and a workspace with the number
	already exists, then the workspace with the number will be used. If a
	workspace with the number does not exist, a new workspace will be created
	with the name _name_.

*workspace* prev|next
	Switches to the next workspace on the current output or on the next output
	if currently on the last workspace.

*workspace* prev_on_output|next_on_output
	Switches to the next workspace on the current output. Virtual outputs are
	treated like real outputs.

*workspace_switch_wrapping* yes|no
	When switching to next/previous workspace, wrap around when reaching
	the first or last workspace on the current output. Defaults is _yes_.

*workspace* back_and_forth
	Switches to the previously focused workspace.

*workspace* <name> gaps inner|outer|horizontal|vertical|top|right|bottom|left
<amount>
	Specifies that workspace _name_ should have the given gaps settings when it
	is created.

	This command does not affect existing workspaces. To alter the gaps of an
	existing workspace, use the _gaps_ command.

*workspace* <name> output <outputs...>
	Specifies that workspace _name_ should be shown on the specified _outputs_.
	Multiple outputs can be listed and the first available will be used. If the
	workspace gets placed on an output further down the list and an output that
	is higher on the list becomes available, the workspace will be moved to the
	higher priority output. An output can also be the name of a virtual output
	(see *virtual_output*), for example _DP-2:1_. A virtual output becomes
	available when a split or reset gives it that name, which also brings the
	workspaces of its physical output that are assigned to it. The splits of
	the config are applied before the output gets its workspaces.

	This command does not affect existing workspaces. To move an existing
	workspace, use the _move_ command in combination with the _workspace_
	criteria (non-empty workspaces only) or _workspace_ command (to switch
	to the workspace before moving).

*workspace* <name> layout_default_mode <set_mode arguments>
	Overrides the global, output and virtual output defaults for the initial
	mode modifiers assigned when this workspace is created. See the *set_mode*
	command for arguments and meaning.

	There is also a global command *layout_default_mode*, that affects all
	workspaces, and another	per-output *layout_default_mode* command that only
	affects that ourput's workspaces.

	Default is _reorder_auto_ _after_ _focus_ _nocenter_horiz_ _nocenter_vert_
	_nofloating_ _noinfinite_ _layout_none_
	and the mode will be given by the type of layout assigned to the output,
	or its landscape/portrait configuration if none was assigned.

	You can combine several of these commands like this:

```
workspace 1 {
  gaps inner 4
  gaps outer 20
  output DP-2
  layout_default_mode h after nocenter_horiz focus
}
```

*workspace* <name> exec <command>
	This command has been deprecated in favor of Lua scripting, which provides
	a much more powerful rule.
	This command was used to execute a command when a workspace with _name_
	was created, for example to open applications automatically when creating
	workspace _name_.
	The best way to do this now is through this script that lets you execute
	external or even scroll commands:

```
-- workspace_exec.lua <name> <commands>
local args, state = ...

local scroll = require("scroll")

local function on_create_ws(workspace, _)
  local name = scroll.workspace_get_name(workspace)
  if name == args[1] then
    local cmd = table.concat(args, " ", 2)
    scroll.command(workspace, cmd)
  end
end

scroll.add_callback("workspace_create", on_create_ws, nil)
```

	Save it to `/home/xxxx/.config/scroll/scripts/workspace_exec.lua`, and
	then you can use it in your config file like this:

```
set $lua_scripts /home/xxxx/.config/scroll/scripts

# Examples
# split the virtual output of workspace 1 as soon as it gets created
lua $lua_scripts/workspace_exec.lua 1 virtual_output split right 0.5
# open a kitty terminal every time terminal 1 is created
lua $lua_scripts/workspace_exec.lua 1 exec kitty
```

*workspace* swap [number] <[num:]name> [name_only]
	Swaps the workspace with <name> and the currently focused one. They can be
	on different outputs. If using the optional _name_only_ argument, only the
	workspace names are swapped, leaving the containers where they are. This is
	useful if you just want to re-organize your workspace names. See the
	*rename* command if you just want to rename a workspace.

*workspace_auto_back_and_forth* yes|no
	When _yes_, repeating a workspace switch command will switch back to the
	prior workspace. For example, if you are currently on workspace 1,
	switch to workspace 2, then invoke the *workspace 2* command again, you
	will be returned to workspace 1. Default is _no_.

*workspace_special* toggle|show|hide [<name>]
	Special workspaces are workspaces named _special:<name>_. They work like
	any other workspace, but they are hidden until recalled. A specialworkspace
	is rendered above the workspace of the focused virtual output, which stays
	visible below, dimmed.

	_toggle_ hides/shows the special workspace _special:<name>_ on the current
	virtual output. _show_ shows it, and _hide_ hides it. _show_ and _toggle_
	can create it if it does not exist. _name_ may include the _special:_
	prefix, but it is not needed.

	Without a name, the command applies to the special workspace that was last
	in focus. If there are no special workspaces, _show_ and _toggle_ create
	_special:1_.

	You can use every command or window rules that take the name of a workspace,
	their names are all prefixed by _special:_.

*workspace_special_close_on_empty* yes|no
	The default is _yes_. When _yes_, a special workspace closes when losing
	its last window.

*workspace_special_dim_color* <color>
	The default is _#00000080_. The color dimming the workspace below a special
	workspace.

*workspace_special_hide_on_switch* yes|no
	The default is _no_. When _no_, if there is a special workspace on screen,
	switching to a different workspace keeps the special workspace on top.
	When _yes_, the special workspace hides.

*workspace_special_ipc* yes|no
	The default is _no_. When _no_, special workspaces are not in the reply of
	_get_workspaces_, and there are no _workspace_ events for them. For IPC
	clients like bars, the workspace below a special workspace has focus. When
	_yes_, they are listed like any other workspace. See *scroll-ipc*(7).

*workspace_special_next_prev* regular|special
	The default is _regular_. When on a special workspace,
	*workspace next|prev|next_on_output|prev_on_output* switch the _regular_
	workspace below, or the _special_ workspace, sorted by name.

*workspace_special_slide* top|bottom
	The default is _top_. Animates the special workspaces slide from the _top_
	or _bottom_, using the _workspace_special_ animation.

*xdg_activation_force* <true|false>
	The default is _false_. When _true_, clients that don't implement the
	xdg-activation protocol correctly will be able to activate focus on other
	windows. See *focus_on_window_activation* to set the state of the activated
	window to _urgent_ or _focused_.

*layer_blur* <namespace> true|false [passes <n>] [size <n>]
	Turns on/off layer surface blur for the surfaces of a _namespace_,
	for example _panel_ for scrollbar. *scrollmsg -t get_layer_surfaces* shows
	the namespace of every layer surface. _passes_ and _size_ work like
	_blur_passes_ and _blur_size_ in *default_decoration*, and default to their
	values there.

	Blur covers the whole surface, so it works better on surfaces that are
	translucent, not those with transparent gaps or rounded shapes. Like blur
	for windows, it needs the Vulkan renderer (default).

*lua* <path> [<args...>]
	Loads and executes the lua script at _path_ with optional _args_. _path_
	expands shell syntax (see *wordexp*(3) for details) and must resolve to
	exactly one file. When invoked during configuration file loading, relative
	paths are resolved against the directory of the configuration file.
	Otherwise, they are resolved against the initial working directory of the
	compositor. See *LUA* for details about the API and some examples.

*lua_eval* <name> <lua_code> [<args...>]
	Executes _lua_code_ with optional _args_. _name_ is a unique name assigned
	to the code so its local state is unique to it. See *LUA* for details about
	the API and some examples.

	Example (in your config):

```
set $lua_floating_script '\
    local args, state = ...\
    local shadow = args[2]\
    local border = args[1]\
    \
    local function on_float(cbview, _)\
      local container = scroll.view_get_container(cbview)\
      if scroll.container_get_floating(container) then\
        scroll.command(container, "decoration shadow " .. shadow .. "; border " .. border)\
      else\
        scroll.command(container, "decoration shadow false; border pixel")\
      end\
    end\
    \
    scroll.add_callback("view_float", on_float, nil)\
'

lua_eval floating $lua_floating_script normal true
```

# LAYOUTS

A workspace contains a row of columns ("horizontal" layout) or a column of rows
("vertical" layout). Each of those columns/rows can have its own layout, which
decides the place and the size of its windows:

_none_
	The windows are stacked in the column, or side by side in the row, each one
	with its own size. They can be outside of the output, and you can use *split*
	on any of them. This is the default.

_splitv_, _splith_
	The windows share the space of the column/row, one on top of the other
	(_splitv_), or side by side (_splith_). You can use *split* on any of them.

_master_
	One or more windows are in the master area, and the rest share the space next
	to it, the stack. The master area can be on any side, or in the center, with
	half of the stack on each side. *split* fails in this layout.

_dwindle_
	Every new window takes a part of the focused one, which splits along its
	longest side. *split* fails in this layout.

Columns/rows with different layouts can be in the same workspace, and you can
scroll, resize, or move them like any other. The ones with a layout other than
_none_ are as big as the workspace, unless you change it with *layout_options*.

## Choosing the layout
*layout* chooses the one of the new columns/rows of a workspace, until you
change it. With *layout_default_mode* you can choose the default layout for
workspaces: _layout_none_ (default), _layout_splitv_, _layout_splith_,
_layout_master_ and _layout_dwindle_.

```
workspace 2 layout_default_mode layout_master
```

*layout convert* changes the layout of a column/row that already exists.

## Opening windows
When the focused window is in a layout other than _none_, new windows open in that
layout, regardless of the mode. The insert mode modifier decides the place:

- _splitv_, _splith_: _before_ or _after_ the focused window, or at the
  _beginning_ or _end_ of the split it is in.
- _master_: the same, but in the stack. When the focused window is in the master
  area, new ones go to the end of the stack, or with _before_ or _beginning_, to
  its beginning. When the master area is in the center, opening a window can move
  another one to the opposite side.
- _dwindle_: on the right or bottom half of the focused window. With _before_ or
  _beginning_, on the left or top half.

To open a window in another column/row, focus the whole one that has the focus
with *focus top_level* before. Then, in a workspace with columns, the window
will open in a new column if the mode is _h_, and in the layout if it is
_v_. With rows, it is the opposite.

## Moving the focus
*focus beginning* and *focus end* ignore the mode, and move the focus inside the
layout:

- _splitv_, _splith_, _dwindle_: to the first or last container of the focused
  window split. If that container is a split, to its active window.
- _master_: to the first or last window of the focused window area, master or
  stack.

When the focus is on the whole column/row, it will move to the first or last
column/row of the workspace.

## Moving windows
*move* moves the focused window within its layout. It ignores the mode, and does
nothing when the window is at the edge. In _master_ and _dwindle_, the window
exchanges places with its neighbor. _beginning_ and _end_ move it to one end of the
master or stack areas in _master_, and of the split it is in for other layouts.

*move* <direction> _nomode_ takes a window out of its layout, and to a new
column/row on that side. It has the layout of the workspace, the one of *layout*
or *layout_default_mode*.

The only window in a layout is the same as its column/row. *move* moves it along the
workspace, *move container to workspace* takes the layout with it, and with _nomode_
the window enters the next column/row.

You can also drag windows. In _master_, the window goes next to the one you drop it
on, and in _dwindle_, it splits it. Dropping it on the center of a window exchanges
both.

## Moving groups of windows
With *focus parent* you can set the focus on a group of windows. In _dwindle_,
*move* exchanges places with its neighbor, like it does with one window.
In _master_ it does nothing. Use _layout master orientation_ to change the side
of the master area.

When a group leaves its column/row, it takes the layout of its destination. In
another layout, its windows open one by one, as if they were new, or all of them
in the master area if _new_master_ is _yes_. In a new column/row, they have the
layout of the workspace. The splits of the old layout disappear, but the ones
made with *split* stay if the group goes to a column/row without a layout. The
behavior is the same with _nomode_, *move container to workspace*, *selection*,
and when dragging the group (see *tiling_drag_level*).

## Resizing windows
To resize a whole column/row, use *focus top_level* first.

## Bindings for each layout
The option _mode_ of *layout_options* sets a binding mode that replaces the
_default_ mode while focus is in that layout. Any command that returns to the
_default_ mode, like _mode default_, returns to it. Modes that you enter with
the *mode* command are not affected.

The new mode only has its own bindings. Use *import* to include the ones of the
_default_ mode. If a combination of keys is in both, it uses the one of the new
mode. This way, each layout can have its own commands in the same keys:

```
	mode "master" {
		import default
		bindsym $mod+i layout master add
		bindsym $mod+Shift+i layout master remove
		bindsym $mod+o layout master swap
	}
	mode "dwindle" {
		import default
		bindsym $mod+i layout dwindle toggle
		bindsym $mod+o layout dwindle swap
	}
	layout_options master mode "master"
	layout_options dwindle mode "dwindle"
```

Without *import default*, the mode needs its own bindings for everything.

# CRITERIA

A criteria is a string in the form of, for example:

```
[app_id="some-application" title="[Rr]egex.*"]
```

The string contains one or more (space separated) attribute/value pairs. They
are used by some commands to choose which windows to execute actions on. All
attributes must match for the criteria to match. Criteria is retained across
commands separated by a *,*, but will be reset (and allow for new criteria, if
desired) for commands separated by a *;*.

Criteria may be used with either the *for_window* or *assign* commands to
specify operations to perform on new windows. A criteria may also be used to
perform specific commands (ones that normally act upon one window) on all windows
that match that criteria. For example:

Focus on a window with the mark "IRC":

```
[con_mark="IRC"] focus
```

Kill all windows where the title contains "Emacs":

```
[title="Emacs"] kill
```

Several attributes allow regular expressions. These use Perl-compatible regular
expressions (PCRE2), which are documented in *pcre2pattern*(3) and summarized in
*pcre2syntax*(3). For example, this moves all windows with titles ending in
"scroll" or "Scroll" to workspace 1:

```
[title="[Ss]croll$"] move workspace 1
```

You may like to use scrollmsg -t get_tree for finding the values of these
properties in practice for your applications.

The following attributes may be matched with:

*all*
	Matches all windows.

*app_id*
	Compare value against the app id. Can be a regular expression. If value is
	\_\_focused\_\_, then the app id must be the same as that of the currently
	focused window. _app_id_ are specific to Wayland applications.

*class*
	Compare value against the window class. Can be a regular expression. If
	value is \_\_focused\_\_, then the window class must be the same as that of
	the currently focused window. _class_ are specific to X11 applications and
	require XWayland.

*con_id*
	Compare against the internal container ID, which you can find via IPC. If
	value is \_\_focused\_\_, then the id must be the same as that of the
	currently focused window.

*con_mark*
	Compare against the window marks. Can be a regular expression.

*floating*
	Matches floating windows.

*id*
	Compare value against the X11 window ID. Must be numeric. id is specific to
	X11 applications and requires XWayland.

*instance*
	Compare value against the window instance. Can be a regular expression. If
	value is \_\_focused\_\_, then the window instance must be the same as that
	of the currently focused window. instance is specific to X11 applications and
	requires XWayland.

*pid*
	Compare value against the window's process ID. Must be numeric.

*shell*
	Compare value against the window shell, such as "xdg_shell" or "xwayland".
	Can be a regular expression. If value is \_\_focused\_\_, then the shell
	must be the same as that of the currently focused window.

*tag*
	Compare value against the tag. _tag_ is specific to Wayland applications.

*tiling*
	Matches tiling windows.

*title*
	Compare against the window title. Can be a regular expression. If value is
	\_\_focused\_\_, then the window title must be the same as that of the
	currently focused window.

*urgent*
	Compares the urgent state of the window. Can be _first_, _last_, _latest_,
	_newest_, _oldest_ or _recent_.

*window_role*
	Compare against the window role (WM_WINDOW_ROLE). Can be a regular
	expression. If value is \_\_focused\_\_, then the window role must be the
	same as that of the currently focused window. window_role is specific to X11
	applications and requires XWayland.

*window_type*
	Compare against the window type (\_NET_WM_WINDOW_TYPE). Possible values
	are normal, dialog, utility, toolbar, splash, menu, dropdown_menu,
	popup_menu, tooltip and notification. window_type is specific to X11
	applications and requires XWayland.

*workspace*
	Compare against the workspace name for this window. Can be a regular
	expression. If the value is \_\_focused\_\_, then all the windows on the
	currently focused workspace matches.

*sandbox_engine*
	Compare against the associated sandbox engine. Can be a regular expression.
	If the value is \_\_focused\_\_, then the sandbox engine must be the same as
	that of the currently focused window.

*sandbox_app_id*
	Compare against the app ID provided by the associated sandbox engine. Can be
	a regular expression. If the value is \_\_focused\_\_, then the sandbox app
	ID must be the same as that of the currently focused window.

*sandbox_instance_id*
	Compare against the instance ID provided by the associated sandbox engine.
	Can be a regular expression. If the value is \_\_focused\_\_, then the
	sandbox instance ID must be the same as that of the currently focused
	window.

# LUA

scroll provides a Lua API to enable scripting of the window manager. You can
access properties of the window manager, execute commands or add callbacks to
window and workspace events.

Lua scripts are a powerful way to customize scroll, but if you are not careful,
you can also make the compositor crash. The best way to debug a script before
running it in your main environment is to run it in a "nested" instance of
scroll. Wayland compositors can be run in a window, so you can run another
instance of scroll from a terminal window running in scroll, and debug your
script there. Create a simplified debug configuration file whose key bindings
don't overlap the ones currently running (for example, changing your _mod_
key to another one), and also skips bar creation and monitor configuration
(in nested mode, you virtual monitor will be called WL-1). Then start scroll
from a terminal.

```
scroll -c ~/.config/scroll/config.debug
```

You can assign scripts to keyboard bindings, or add them to your configuration
file for execution when it loads.

The module is called *scroll*.

Place the module's definition file
(https://github.com/dawsers/scroll/blob/master/scroll.lua) in one of your
development Lua runtime directories for the Lua LSP server to have access to
the API information.

A script should start by receiving its arguments and state, like:

```
local args, state = ...
```

You can call the same script many times with the same or different arguments,
and you can check the arguments passed to the script on each invocation using
the variable _args_ if you store it at startup.

_state_ is another special variable that allows you to store script-local data
preserved between script runs. These data are global to different runs of the
same script (even if using different arguments), but local to that script (not
shared with other scripts).

```
local args, state = ...

for _, arg in ipairs(args) do
  print(arg)
end

local val = scroll.state_get_value(state, "test")

if val == nil then
  scroll.state_set_value(state, "test", 1)
else
  scroll.state_set_value(state, "test", val + 1)
end

print(val)
```

Each time you run the script, it will increment and print the value for "test".

When writing Lua scripts, you can access IDs of scroll's workspaces,
containers or views. A view (window) has an immutable ID throughout its
lifetime, from creation (mapping) to destruction (unmapping). A container,
instead, can be destroyed or transformed when moving, changing workspace or in
several other circumstances. So if you want to store some references in the
state from one run of your script to another, store view IDs, never
containers. You can always get the valid enclosing container for a view using
the API when you need it.

Using an ID of a destroyed workspace or container will not crash the compositor;
the API functions will safely return nil or default values.

This is the current supported API:

*log(message)*
	Add _message_ to the DEBUG log of scroll.

*log_get_verbosity()*
	Gets the current maximum verbosity of the logging system. The result is a
	string, and can be one of: "silent", "error", "info", "debug" or "invalid".

*log_set_verbosity(verbosity)*
	Sets the current maximum verbosity of the logging system. _verbosity_ is a
	string, and can be one of: "silent", "error", "info", or "debug".

*state_set_value(state, key, value)*
	Sets _key_ = _value_ in the script's _state_. This value will be preserved
	between script runs.

*state_get_value(state, key)*
	Returns the value stored at _key_ in the script's _state_.

*ipc_send(id, data)*
	Encodes and sends _data_ (a Lua table as complex as needed) as a JSON object
	through the IPC interface, generating a new LUA event with the string _id_.

*json_to_lua(json)*
	Returns a table with the elements of _json_, which is a string containing
	a JSON object.

*lua_to_json(table)*
	Returns a string containing the JSON representation of the Lua _table_.

*animations_get_enabled()*
	Returns _true_/_false_ if animations are enabled/disabled.

*animations_set_enabled(enable)*
	Enable/Disable animations if _enable_ is _true_/_false_.

*command(container|workspace|nil, command, [opts])*
	Execute a scroll _command_ with _container_ or _workspace_ as its context.
	If the first argument is _nil_, use the default context, usually the
	focused container or workspace. Returns all the results/errors in an array.

	_opts_: optional table argument with extra options for the command:

	_opts.commit_: boolean, default _true_. Decides whether to commit the
		command transaction immediately. It is safer, but it will first end
		the previous, ongoing animation.

```
scroll.command(nil, "set_size v 0.33333333; move left nomode")
```

*exec_process(command)*
	Execute a _command_ in the shell. If successful, it will return a table
	with members _pid_ (the	PID of the running _command_), and _activation_token_
	(the activation token generated when running the command).

```
local process_data = scroll.exec_process("kitty")
```

*node_get_type(node)*
	Returns the type of the given _node_ as a string. Possible values are:
	"root", "output", "workspace", "container", "layer_surface", "layer_popup".
	Returns nil if the node ID is invalid or not found.

*focused_view()*
	Returns the focused view ID or nil if none

*focused_container()*
	Returns the focused container ID or nil if none

*context_container()*
	Returns the container ID of the execution context if the command/script
	was run via criteria (e.g. `[class="XTerm"] lua script.lua`), or nil if
	there is no context (run globally).

*focused_workspace()*
	Returns the focused workspace ID or nil if none

*urgent_view()*
	Returns the current urgent view ID or nil if none.

*view_mapped(view)*
	Returns _true_ if the _view_ is mapped (exists), otherwise returns _false_.

*view_get_container(view)*
	Returns the container ID associated to _view_.

*view_get_app_id(view)*
	Returns the _app_id_ string for _view_, or nil if any error happens.
	_app_id_ is only defined for Wayland windows.

*view_get_class(view)*
	Returns the _class_ string for _view_, or nil if any error happens. _class_
	is only defined for XWayland windows.

*view_get_title(view)*
	Returns the _title_ string for _view_, or nil if any error happens.

*view_get_pid(view)*
	Returns the _pid_ number for the program running in _view_, or nil if any
	error happens.

*view_get_env(view, env_variable)*
	Returns the value of _env_variable_ in the environment of the application
	that owns the _view_, or nil if the variable doesn't exist.

*view_get_parent_view(view)*
	Returns the view whose pid is the parent of the application running in
	_view_, or nil if it has no parent view.

*view_get_urgent(view)*
	If the _view_ has the _urgent_ attribute set, return _true_, else _false_.

*view_set_urgent(view, true|false)*
	Sets the _view's_ _urgent_ attribute.

*view_get_shell(view)*
	Returns the _xdg_shell_ string if the application running in _view_ is a
	Wayland application. If it is an X windows application, returns _xwayland_.

*view_get_tag(view)*
	Returns the _tag_ string property for _view_, or nil if any error happens.

*view_close(view)*
	Close/kill _view_.

*container_set_focus(container)*
	Sets the focus on _container_.

*container_get_workspace(container)*
	Returns the _container's_ parent workspace ID, or nil if none.

*container_get_marks(container)*
	Returns an array with all the marks associated to _container_.

*container_get_floating(container)*
	Returns _true_ if the _container_ is floating, _false_ if it is tiled.

*container_get_opacity(container)*
	Returns the numerical value for the _container's_ opacity.

*container_get_sticky(container)*
	Returns _true_ if the container is sticky, otherwise _false_.

*container_get_floating_on_top(container)*
	Returns _true_ if the container is set as floating on top, otherwise
	_false_.

*container_get_scratchpad(container)*
	Returns _true_ if the container is in the scratchpad, otherwise _false_.

*container_get_width_fraction(container)*
	Returns the value for the container's width fraction. This value is used
	to compute the width of the container. It is relative to the width of the
	workspace.

*container_get_height_fraction(container)*
	Returns the value for the container's height fraction. This value is used
	to compute the height of the container. It is relative to the height of the
	workspace.

*container_get_width(container)*
	Returns a floating point value with the _container_'s width in pixels.

*container_get_height(container)*
	Returns a floating point value with the _container_'s height in pixels.

*container_get_geometry(container)*
	Returns a table with the _container_'s geometry (in layout coordinates),
	reflecting the final position after any animations complete, or *nil* if
	the container is invalid.
	The keys of that table are "x", "y", "width" and "height", and the values
	are floating point numbers.

*container_get_animated_geometry(container)*
	Returns a table with the _container_'s animated geometry (in layout
	coordinates), or *nil* if the container is invalid.
	This reflects the current animated position and size if an animation is
	running. The keys of that table are "x", "y", "width" and "height", and the
	values are floating point numbers.

*container_get_animated_values(container)*
	Returns a table with the _container_'s animated variable values, or *nil*
	if the container is invalid.
	This reflects the current animated position and size if an animation is
	running. The keys of that table are "x", "y", "width", "height" (floating
	point values), and "animating" if the variable is currently animating.

*container_get_fullscreen_mode(container)*
	Returns a string with the _fullscreen_ state for _container_. Values can be
	"none", "workspace" (covers only its workspace extents) or "global" (covers
	all outputs).

*container_get_fullscreen_app_mode(container)*
	Returns a string with the _fullscreen_application_ state for _container_.
	Values can be "disabled" or "enabled". See the
	*fullscreen application* command for details.

*container_get_fullscreen_view_mode(container)*
	Returns a string with the _fullscreen_view_ state for _container_.
	Values can be "disabled" or "enabled". This is the internal state of the
	container. A container can be displayed in full screen mode because an
	application requested it, but this state can still be "disabled", so the
	compositor knows the container should become non-full screen when the
	request ends.

*container_get_fullscreen_layout_mode(container)*
	Returns a string with the _fullscreen_layout_ state for _container_.
	Values can be "disabled" or "enabled". See the
	*fullscreen layout* command for details.

*container_get_pin_mode(container)*
	Returns a string with the _pin_ mode for _container_.
	Values can be "none", "beginning" or "end". See the
	*pin* command for details.

*container_get_layout_kind(container)*
	Returns a string with the layout of the column/row that contains _container_.
	Values can be "none", "splitv", "splith", "master" or "dwindle". It is "none"
	for floating containers. See *LAYOUTS* for details.

*container_get_parent(container)*
	Returns the container parent of _container_ or nil if it is a top level
	container.

*container_get_children(container)*
	Returns an array with all the children containers of _container_, if any.
	Only container that are not views have children. Only containers without
	children have views.

*container_get_views(container)*
	Returns an array with all the views inside the _container_.

*container_get_id(container)*
	Returns an integer value with the unique container id, or nil if error.

*workspace_set_focus(workspace)*
	Sets the focus on the last active container of _workspace_.

*workspace_get_name(workspace)*
	Returns a string with the name of the _workspace_, or nil if error.

*workspace_get_tiling(workspace)*
	Returns an array with all the tiling containers inside the _workspace_.

*workspace_get_floating(workspace)*
	Returns an array with all the floating containers inside the _workspace_.

*workspace_get_mode(workspace)*
	Returns a table with all the current mode modifiers for _workspace_. The
	keys and values of that table are:
	
	_mode_: "horizontal"|"vertical"|"none"

	_insert_: "before"|"after"|"beginning"|"end"

	_reorder_: "auto"|"lazy"

	_focus_: true|false

	_center_horizontal_: true|false

	_center_vertical_: true|false

	_floating_: true|false

	_infinite_: true|false

	_layout_: "none"|"splitv"|"splith"|"master"|"dwindle"

*workspace_set_mode(workspace, modifiers)*
	Sets the mode _modifiers_ for _workspace_. The _modifiers_ table can
	override any number of modifiers. The keys and values that table can include
	are at most:
	
	_mode_: "horizontal"|"vertical"

	_insert_: "before"|"after"|"beginning"|"end"

	_reorder_: "auto"|"lazy"

	_focus_: true|false

	_center_horizontal_: true|false

	_center_vertical_: true|false

	_floating_: true|false

	_infinite_: true|false

	_layout_: "none"|"splitv"|"splith"|"master"|"dwindle"

*workspace_get_layout_type(workspace)*
	Returns the layout type, _"horizontal"_ or _"vertical"_.

*workspace_set_layout_type(workspace, layout_type)*
	Sets the workspace's layout type to _layout_type_, which can be
	_"horizontal"_ or _"vertical"_.

*workspace_get_width(workspace)*
	Returns an integer number with the _workspace_'s width in pixels.

*workspace_get_height(workspace)*
	Returns an integer number with the _workspace_'s height in pixels.

*workspace_get_pin(workspace)*
	Returns the _workspace's_ pinned container ID, or nil if none.

*workspace_get_special(workspace)*
	Returns _true_ if _workspace_ is a special workspace, _false_ otherwise.

*workspace_get_output(workspace)*
	Returns the _workspace's_ output ID, or nil if none.

*output_get_enabled(output)*
	Returns _true_ if the output (display) is enabled, or _false_ otherwise.

*output_get_name(output)*
	Returns the name of the _output_'s interface. For example 'DP-3'.

*output_get_active_workspace(output)*
	Returns the workspace currently active on _output_.

*output_get_workspaces(output)*
	Returns an array with all the existing workspaces assigned to _output_.

*output_get_virtual_outputs(output)*
	Returns an array with a table describing every virtual output of _output_.
	The internal nodes of the split tree, which only describe a split and hold
	no workspaces, are not included. An invalid _output_, or an output without
	virtual outputs, returns an empty array. The keys and values of each table
	are:

	_name_: the virtual output's name

	_visible_: true if the virtual output is currently visible

	_active_: true if this is the active virtual output of _output_

	_rect_: effective geometry, a table with _x_, _y_, _width_ and _height_
	fields in layout coordinates. When the physical output is maximized, the
	active virtual output covers the whole physical output

	_split_rect_: the same geometry without the maximize override

	_usable_rect_: the virtual output's usable area

	_workspaces_: an array with the IDs of its workspaces

	_workspace_names_: an array with the names of its workspaces

	_active_workspace_: the ID of its active workspace, or nil

	_maximized_: true when _maximize_virtual_output_ is enabled on _output_

*root_get_outputs()*
	Returns an array with all the outputs (displays).

*root_get_spaces()*
	Returns an array with the names of all the existing spaces.

*space_get(name)*
	Returns a table describing the space _name_, as returned by
	_root_get_spaces()_, or nil if it doesn't exist. The table contains the
	same data as each space in the reply of the IPC _GET_SPACES_ message (see
	*scroll-ipc*(7)):

	_name_: the name of the space

	_layout_: the original layout of the space

	_tiling_: an array with the space's tiling containers

	_floating_: an array with the space's floating containers

	Each space container is a table with these keys and values:

	_layout_: "horizontal", "vertical" or "none"

	_x_, _y_, _width_, _height_: the saved geometry. For tiling containers,
	in layout coordinates. For floating containers, as fractions of the
	output's size, relative to the output's origin

	_width_fraction_, _height_fraction_: the fraction of the viewport size
	the container occupies

	_focused_: true if this is the container that was focused when the space
	was saved

	_focused_inactive_: true if this is the focused inactive child of its
	parent container

	_children_: if the container has children, an array with them

	_view_: if the container is a leaf, a table describing its view, with
	keys _con_id_ (the ID of the view's container, nil if the view was
	unmapped after saving the space), _app_id_ (Wayland) or _class_
	(XWayland), _title_ and _content_scale_

*space_get_json(name)*
	Returns a string with the JSON description of the space _name_, the same
	object returned for it by the IPC _GET_SPACES_ message and described in
	_space_get(name)_, or nil if it doesn't exist. Unlike _space_get(name)_,
	unmapped views have an explicit _"con_id": null_.

*scratchpad_get_containers()*
	Returns an array with all the containers in the scratchpad.

*scratchpad_show(container)*
	Show _container_ if it is in the scratchpad.

*scratchpad_hide(container)*
	Hide _container_ if it is in the scratchpad.

*add_callback(event, cb_func, cb_data)*
	Sets a _cb_func_ callback function for _event_, passing _cb_data_ data to
	it.

	_event_:

	view events: _cb_func_ is a Lua function with two parameters, _view_
	(the view triggering the event) and _data_, the _cb_data_ value passed when
	creating the callback.

	"view_map": application's window creation, before it gets focus.

	"view_unmap": right before an application's window destruction.

	"view_urgent": a window gets the urgent attribute set.

	"view_focus": a window gets focus.

	"view_float" a window becomes floating or goes back to tiled.

	"jump_end": called when *jump* mode ends. _view_ is the focused view, or
	_nil_ if cancelled.

	workspace events: _cb_func_ is Lua function with two parameters,_workspace_
	(the workspace triggering the event) and _data_, the _cb_data_ value passed
	when creating the callback.

	"workspace_create": called when a workspace is created.

	"workspace_focus": called when focusing a workspace.

	ipc events:

	"ipc_view": called every time an IPC event for a window happens. _cb_func_
	is Lua function with three parameters:_view_ (the view triggering the event),
	_change_ (a string with the event name), and _data_, the _cb_data_ value
	passed when creating the callback.

	"ipc_workspace": called every time an IPC event for a workspace happens.
	_cb_func_ is Lua function with four parameters:_old_ws_ (the old workspace),
	_new_ws_ (the new workspace), _change_ (a string with the event name), and
	_data_, the _cb_data_ value	passed when creating the callback.

	"command_end": called when *command(container|workspace|nil, command)* ends.
	_cb_func_ is a Lua function with two parameters, _cmd_data_ (the data
	returned by the executed command), and _data_ (the _cb_data_ value passed
	when creating the callback). Currently, there are no commands that return
	any data, but this may change in the future.

	_cb_data_ can be any Lua variable, including a table with multiple values.

	This function returns an _id_ you need to store if you want to be able to
	remove the callback later.

	Callbacks can run any command, so they are never called while the
	compositor is in the middle of an operation. They run as soon as the
	operation that caused their event is complete. If it was a command, that
	is before the next command of its list; if it was *command* or another
	function of this API, before the function returns. "view_map" callbacks
	run when the *for_window* rules of the new window have been applied,
	before it gets focus, and "view_unmap" and "close" IPC event callbacks
	while the window still exists.

*remove__callback(id)*
	Removes a callback set earlier using *add_callback*. _id_ is the unique
	identifier returned by *add_callback*.

## TESTING AND DEBUGGING API

These functions are primarily intended for use via the IPC interface (see
*scroll-ipc*(7)) for testing and debugging purposes, and are generally not
useful when called synchronously from standard Lua scripts or event callbacks.

Because scroll's Lua integration executes scripts synchronously on the main
compositor thread, the event loop is blocked during execution. This means that
any compositor actions triggered by the script (such as applying window layouts
or starting animations) will only occur after the script completes.
Consequently, calling these functions synchronously within a script will not
reflect the state changes of commands run immediately before them.

*animating()*
	Returns _true_ if there is an active animation running.

*pending_transactions()*
	Returns _true_ if there are pending transactions that haven't been applied
	yet.

## EXAMPLES

Calling this script from the configuration file, you will get focus on every
window that gets the *urgent* attribute:

```
local function on_urgent(view, _)
  local container = scroll.view_get_container(view)
  local workspace = scroll.container_get_workspace(container)
  scroll.command(nil, "workspace " .. scroll.workspace_get_name(workspace))
  scroll.command(container, "focus")
end

scroll.add_callback("view_urgent", on_urgent, nil)
```

If the current focused window is a neovim instance, when called, this script
resizes neovim's window height to 0.66667, and opens a kitty terminal under
it with height 0.33333. When you close the neovim window, the terminal is
also automatically closed.

```
local scroll = require("scroll")

local id_map
local id_unmap
local data = {}

local on_create = function (cbview, cbdata)
  if scroll.view_get_app_id(cbview) == "kitty" then
    cbdata.view = cbview
    local container = scroll.view_get_container(cbview)
    scroll.command(container, "set_size v 0.33333333; move left nomode")
  end
  scroll.remove_callback(id_map)
end

local on_destroy = function (cbview, cbdata)
  if scroll.view_get_pid(cbview) == cbdata.pid then
    scroll.view_close(cbdata.view)
  end
  scroll.remove_callback(id_unmap)
end

local view = scroll.focused_view()

data.pid = scroll.view_get_pid(view)

id_map = scroll.add_callback("view_map", on_create, data)
id_unmap = scroll.add_callback("view_unmap", on_destroy, data)

if view then
  if string.find(scroll.view_get_title(view), "^nvim") then
    scroll.command(nil, 'set_size v 0.66666667; exec kitty')
  end
end
```

Select and move every tiling kitty terminal from the focused workspace to
workspace number 2.

```
local workspace = scroll.focused_workspace()
local containers = scroll.workspace_get_tiling(workspace)

for _, container in ipairs(containers) do
  local views = scroll.container_get_views(container)
  for _, view in ipairs(views) do
    local app_id = scroll.view_get_app_id(view)
    if app_id == "kitty" then
      local con = scroll.view_get_container(view)
      scroll.command(con, "selection toggle")
    end
  end
end

scroll.command(nil, "workspace number 2; selection move")
```

# SEE ALSO

*scroll*(1) *scroll-input*(5) *scroll-output*(5) *scroll-bar*(5) *scroll-ipc*(7)
*pcre2pattern*(3) *pcre2syntax*(3)
