scroll-ipc(7)

# NAME

scroll-ipc - IPC protocol for scroll

# DESCRIPTION

This details the interprocess communication (IPC) protocol for *scroll*(1). This
IPC protocol can be used to control or obtain information from a scroll process.

The IPC protocol uses a UNIX socket as the method of communication. The path
to the socket is stored in the environment variable _SCROLLSOCK_ and, for
backwards compatibility with i3 and sway, _I3SOCK_ and _SWAYSOCK_.
You can also retrieve the socket path by calling _scroll --get-socketpath_.

# MESSAGE AND REPLY FORMAT

The format for messages and replies is:
	<magic-string> <payload-length> <payload-type> <payload>
Where++
	<magic-string> is _i3-ipc_, for compatibility with i3++
	<payload-length> is a 32-bit integer in native byte order++
	<payload-type> is a 32-bit integer in native byte order

For example, sending the _exit_ command would look like the following hexdump:
```
00000000 | 69 33 2d 69 70 63 04 00 00 00 00 00 00 00 65 78 |i3-ipc........ex|
00000010 | 69 74                                           |it              |
```

The payload for replies will be a valid serialized JSON data structure.

# MESSAGES AND REPLIES

The following message types and their corresponding reply types are currently
supported. *For all replies, any properties not listed are subject to removal.*

[- *TYPE NUMBER*
:- *MESSAGE NAME*
:- *PURPOSE*
|- 0
:  RUN_COMMAND
:[ Runs the payload as scroll commands
|- 1
:  GET_WORKSPACES
:  Get the list of current workspaces
|- 2
:  SUBSCRIBE
:  Subscribe the IPC connection to the events listed in the payload
|- 3
:  GET_OUTPUTS
:  Get the list of current outputs
|- 4
:  GET_TREE
:  Get the node layout tree
|- 5
:  GET_MARKS
:  Get the names of all the marks currently set
|- 6
:  GET_BAR_CONFIG
:  Get the specified bar config or a list of bar config names
|- 7
:  GET_VERSION
:  Get the version of scroll that owns the IPC socket
|- 8
:  GET_BINDING_MODES
:  Get the list of binding mode names
|- 9
:  GET_CONFIG
:  Returns the config that was last loaded
|- 10
:  SEND_TICK
:  Sends a tick event with the specified payload
|- 11
:  SYNC
:  Replies failure object for i3 compatibility
|- 12
:  GET_BINDING_STATE
:  Request the current binding state, e.g. the currently active binding mode name.
|- 100
:  GET_INPUTS
:  Get the list of input devices
|- 101
:  GET_SEATS
:  Get the list of seats
|- 120
:  GET_SCROLLER
:  Get the list of scroller properties
|- 121
:  GET_TRAILS
:  Get information about trails
|- 122
:  GET_SPACES
:  Get information about spaces
|- 123
:  GET_BINDINGS
:  Get a list with the bindings for the current binding mode
|- 124
:  LUA_EVAL
:  Evaluate a buffer containing LUA code
|- 125
:  GET_LAYER_SURFACES
:  Get the list of current layer surfaces

## 0. RUN_COMMAND

*MESSAGE*++
Parses and runs the payload as scroll commands

*REPLY*++
An array of objects corresponding to each command that was parsed. Each object
has the property _success_, which is a boolean indicating whether the command
was successful. The object may also contain the properties _error_ and _parse\_error_.
The _error_ property is a human readable error message while _parse\_error_ is a
boolean indicating whether the reason the command failed was because the command
was unknown or not able to be parsed.

*Example Reply:*
```
[
	{
		"success": true
	},
	{
		"success": false,
		"parse_error": true,
		"error": "Invalid/unknown command"
	}
]
```

## 1. GET_WORKSPACES

*MESSAGE*++
Retrieves the list of workspaces.

*REPLY*++
The reply is an array of objects corresponding to each workspace. Each object
has the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- num
:  integer
:[ The workspace number or -1 for workspaces that do not start with a number
|- name
:  string
:  The name of the workspace
|- visible
:  boolean
:  Whether the workspace is currently visible on any output
|- focused
:  boolean
:  Whether the workspace is currently focused by the default seat (_seat0_)
|- urgent
:  boolean
:  Whether a window on the workspace has the urgent flag set
|- rect
:  object
:  The bounds of the workspace. It consists of _x_, _y_, _width_, and _height_
|- output
:  string
:  The name of the output that the workspace is on
|- special
:  boolean
:  Whether it is a special workspace. A special workspace and the one below it
   are both visible

Special workspaces are only in the reply if *workspace_special_ipc* is _yes_
(see *scroll*(5)). Otherwise, while a special workspace has focus, the
workspace below it is the one reported as _focused_.

*Example Reply:*
```
[
	{
		"num": 1,
		"name": "1",
		"visible": true,
		"focused": true,
		"rect": {
			"x": 0,
			"y": 23,
			"width": 1920,
			"height": 1057
		},
		"output": "eDP-1"
	},
]
```

## 2. SUBSCRIBE

*MESSAGE*++
Subscribe this IPC connection to the event types specified in the message
payload. The payload should be a valid JSON array of events. See the _EVENTS_
section for the list of supported events.

*REPLY*++
A single object that contains the property _success_, which is a boolean value
indicating whether the subscription was successful or not.

*Example Reply:*
```
{
	"success": true
}
```

## 3. GET_OUTPUTS

*MESSAGE*++
Retrieve the list of outputs

*REPLY*++
An array of objects corresponding to each output. Each object has the
following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- name
:  string
:[ The name of the output. On DRM, this is the connector
|- make
:  string
:  The make of the output
|- model
:  string
:  The model of the output
|- serial
:  string
:  The output's serial number as a hexadecimal string
|- active
:  boolean
:  Whether this output is active/enabled
|- dpms
:  boolean
:  (Deprecated, use _power_ instead) Whether this output is on/off (via DPMS)
|- power
:  boolean
:  Whether this output is on/off
|- primary
:  boolean
:  For i3 compatibility, this will be false. It does not make sense in Wayland
|- scale
:  float
:  The scale currently in use on the output or _-1_ for disabled outputs
|- subpixel_hinting
:  string
:  The subpixel hinting current in use on the output. This can be _rgb_, _bgr_, _vrgb_, _vbgr_, or _none_
|- transform
:  string
:  The transform currently in use for the output. This can be _normal_, _90_,
   _180_, _270_, _flipped-90_, _flipped-180_, or _flipped-270_
|- current_workspace
:  string
:  The workspace currently visible on the output or _null_ for disabled outputs.
   If there is a special workspace open, it is the workspace below
|- special_workspace
:  string
:  The special workspace on top of _current_workspace_, or _null_
|- modes
:  array
:  An array of supported mode objects. Each object contains _width_, _height_,
   and _refresh_
|- current_mode
:  object
:  An object representing the current mode containing _width_, _height_, and
   _refresh_
|- rect
:  object
:  The bounds for the output consisting of _x_, _y_, _width_, and _height_
|- hdr
:  boolean
:  Whether HDR is enabled


*Example Reply:*
```
[
	{
		"name": "HDMI-A-2",
		"make": "Unknown",
		"model": "NS-19E310A13",
		"serial": "0x00000001",
		"active": true,
		"primary": false,
		"scale": 1.0,
		"subpixel_hinting": "rgb",
		"transform": "normal",
		"current_workspace": "1",
		"modes": [
			{
				"width": 640,
				"height": 480,
				"refresh": 59940
			},
			{
				"width": 800,
				"height": 600,
				"refresh": 60317
			},
			{
				"width": 1024,
				"height": 768,
				"refresh": 60004
			},
			{
				"width": 1920,
				"height": 1080,
				"refresh": 60000
			}
		],
		"current_mode": {
			"width": 1920,
			"height": 1080,
			"refresh": 60000
		}
	}
]
```

## 4. GET_TREE

*MESSAGE*++
Retrieve a JSON representation of the tree

*REPLY*++
An array of objects that represent the current tree. Each object represents one
node and will have the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- id
:  integer
:[ The internal unique ID for this node
|- name
:  string
:  The name of the node such as the output name or window title. For the
   scratchpad, this will be _\_\_i3\_scratch_ for compatibility with i3.
|- type
:  string
:  The node type. It can be _root_, _output_, _workspace_, _con_, or
   _floating\_con_
|- border
:  string
:  The border style for the node. It can be _normal_, _none_, _pixel_, or _csd_
|- current_border_width
:  integer
:  Number of pixels used for the border width
|- layout
:  string
:  The node's layout. It can either be _splith_, _splitv_, _stacked_,
   _tabbed_, or _output_
|- layout_kind
:  string
:  (Only tiled columns and rows) The layout of its windows. It can be _none_,
   _splitv_, _splith_, _master_, or _dwindle_
|- orientation
:  string
:  The node's orientation. It can be _vertical_, _horizontal_, or _none_
|- percent
:  float
:  The percentage of the node's parent that it takes up or _null_ for the root
   and other special nodes such as the scratchpad
|- rect
:  object
:  The absolute geometry of the node. The window decorations are excluded from
   this, but borders are included.
|- window_rect
:  object
:  The geometry of the content inside the node. These coordinates are relative
   to the node itself. Window decorations and borders are outside the
   _window_rect_
|- deco_rect
:  object
:  The geometry of the decorations for the node relative to the parent node
|- geometry
:  object
:  The natural geometry of the contents if it were to size itself
|- surface_content_rect
:  object
:  (Only windows) The geometry of the view content relative to its surface.
   This includes _x_, _y_, _width_, and _height_.
|- urgent
:  boolean
:  Whether the node or any of its descendants has the urgent hint set. Note:
   This may not exist when compiled without _xwayland_ support
|- sticky
:  boolean
:  Whether the node is sticky (shows on all workspaces)
|- floating_on_top
:  boolean
:  Whether the node stays on top of regular floating windows when it is floating
|- marks
:  array
:  List of marks assigned to the node
|- focused
:  boolean
:  Whether the node is currently focused by the default seat (_seat0_)
|- focus
:  array
:  Array of child node IDs in the current focus order
|- nodes
:  array
:  The tiling children nodes for the node
|- floating_nodes
:  array
:  The floating children nodes for the node
|- representation
:  string
:  (Only workspaces) A string representation of the layout of the workspace
   that can be used as an aid in submitting reproduction steps for bug reports
|- special
:  boolean
:  (Only workspaces) Whether it is a special workspace
|- fullscreen_mode
:  integer
:  (Only containers and windows) The fullscreen mode of the node. 0 means none, 1 means
   full workspace, and 2 means global fullscreen
|- floating
:  string
:  Floating state of container. Can be either "auto_off" or "user_on"
|- scratchpad_state
:  string
:  Whether the window is in the scratchpad. Can be either "none" or "fresh"
|- app_id
:  string
:  (Only windows) For an xdg-shell window, the name of the application, if set.
   Otherwise, _null_
|- pid
:  integer
:  (Only windows) The PID of the application that owns the window
|- foreign_toplevel_identifier
:  string
:  (Only windows) The ext-foreign-toplevel-list-v1 toplevel identifier of this node.
|- visible
:  boolean
:  (Only windows) Whether the node is visible
|- fully_visible
:  boolean
:  (Only windows) Whether the node is fully visible
|- shell
:  string
:  (Only windows) The shell of the window, such as _xdg\_shell_ or _xwayland_
|- inhibit_idle
:  boolean
:  (Only windows) Whether the window is inhibiting the idle state
|- idle_inhibitors
:  object
:  (Only windows) An object containing the state of the _application_ and _user_ idle inhibitors.
    _application_ can be _enabled_ or _none_.
    _user_ can be _focus_, _fullscreen_, _open_, _visible_ or _none_.
|- sandbox_engine
:  string
:  (Only windows) The associated sandbox engine (or _null_)
|- sandbox_app_id
:  string
:  (Only windows) The app ID provided by the associated sandbox engine (or _null_)
|- sandbox_instance_id
:  string
:  (Only windows) The instance ID provided by the associated sandbox engine (or
   _null_)
|- tag
:  string
:  (Only windows) For an xdg-shell window, tag of the toplevel, if set.
   Otherwise, _null_
|- window
:  integer
:  (Only xwayland windows) The X11 window ID for the xwayland window
|- window_properties
:  object
:  (Only xwayland windows) An object containing the _title_, _class_, _instance_,
   _window\_role_, _window\_type_, and _transient\_for_ for the window


*Example Reply:*
```
{
	"id": 1,
	"name": "root",
	"rect": {
		"x": 0,
		"y": 0,
		"width": 1920,
		"height": 1080
	},
	"focused": false,
	"focus": [
		3
	],
	"border": "none",
	"current_border_width": 0,
	"layout": "splith",
	"orientation": "horizontal",
	"percent": null,
	"window_rect": {
		"x": 0,
		"y": 0,
		"width": 0,
		"height": 0
	},
	"deco_rect": {
		"x": 0,
		"y": 0,
		"width": 0,
		"height": 0
	},
	"geometry": {
		"x": 0,
		"y": 0,
		"width": 0,
		"height": 0
	},
	"window": null,
	"urgent": false,
	"floating_nodes": [
	],
	"sticky": false,
	"type": "root",
	"nodes": [
		{
			"id": 2147483647,
			"name": "__i3",
			"rect": {
				"x": 0,
				"y": 0,
				"width": 1920,
				"height": 1080
			},
			"focused": false,
			"focus": [
				2147483646
			],
			"border": "none",
			"current_border_width": 0,
			"layout": "output",
			"orientation": "horizontal",
			"percent": null,
			"window_rect": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"deco_rect": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"geometry": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"window": null,
			"urgent": false,
			"floating_nodes": [
			],
			"sticky": false,
			"type": "output",
			"nodes": [
				{
					"id": 2147483646,
					"name": "__i3_scratch",
					"rect": {
						"x": 0,
						"y": 0,
						"width": 1920,
						"height": 1080
					},
					"focused": false,
					"focus": [
					],
					"border": "none",
					"current_border_width": 0,
					"layout": "splith",
					"orientation": "horizontal",
					"percent": null,
					"window_rect": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"deco_rect": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"geometry": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"window": null,
					"urgent": false,
					"floating_nodes": [
					],
					"sticky": false,
					"type": "workspace"
				}
			]
		},
		{
			"id": 3,
			"name": "eDP-1",
			"rect": {
				"x": 0,
				"y": 0,
				"width": 1920,
				"height": 1080
			},
			"focused": false,
			"focus": [
				4
			],
			"border": "none",
			"current_border_width": 0,
			"layout": "output",
			"orientation": "none",
			"percent": 1.0,
			"window_rect": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"deco_rect": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"geometry": {
				"x": 0,
				"y": 0,
				"width": 0,
				"height": 0
			},
			"window": null,
			"urgent": false,
			"floating_nodes": [
			],
			"sticky": false,
			"type": "output",
			"active": true,
			"primary": false,
			"make": "Unknown",
			"model": "0x38ED",
			"serial": "0x00000000",
			"scale": 1.0,
			"transform": "normal",
			"current_workspace": "1",
			"modes": [
				{
					"width": 1920,
					"height": 1080,
					"refresh": 60052
				}
			],
			"current_mode": {
				"width": 1920,
				"height": 1080,
				"refresh": 60052
			},
			"nodes": [
				{
					"id": 4,
					"name": "1",
					"rect": {
						"x": 0,
						"y": 23,
						"width": 1920,
						"height": 1057
					},
					"focused": false,
					"focus": [
						6,
						5
					],
					"border": "none",
					"current_border_width": 0,
					"layout": "splith",
					"orientation": "horizontal",
					"percent": null,
					"window_rect": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"deco_rect": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"geometry": {
						"x": 0,
						"y": 0,
						"width": 0,
						"height": 0
					},
					"window": null,
					"urgent": false,
					"floating_nodes": [
					],
					"sticky": false,
					"num": 1,
					"output": "eDP-1",
					"type": "workspace",
					"representation": "H[URxvt termite]",
					"nodes": [
						{
							"id": 5,
							"name": "urxvt",
							"rect": {
								"x": 0,
								"y": 23,
								"width": 960,
								"height": 1057
							},
							"focused": false,
							"focus": [
							],
							"border": "normal",
							"current_border_width": 2,
							"layout": "none",
							"orientation": "none",
							"percent": 0.5,
							"window_rect": {
								"x": 2,
								"y": 0,
								"width": 956,
								"height": 1030
							},
							"deco_rect": {
								"x": 0,
								"y": 0,
								"width": 960,
								"height": 25
							},
							"geometry": {
								"x": 0,
								"y": 0,
								"width": 1124,
								"height": 422
							},
							"window": 4194313,
							"urgent": false,
							"floating_nodes": [
							],
							"sticky": false,
							"type": "con",
							"fullscreen_mode": 0,
							"pid": 23959,
							"app_id": null,
							"visible": true,
							"shell": "xwayland",
							"inhibit_idle": true,
							"idle_inhibitors": {
								"application": "none",
								"user": "visible",
							},
							"window_properties": {
								"class": "URxvt",
								"instance": "urxvt",
								"title": "urxvt",
								"transient_for": null
							},
							"nodes": [
							]
						},
						{
							"id": 6,
							"name": "",
							"rect": {
								"x": 960,
								"y": 23,
								"width": 960,
								"height": 1057
							},
							"focused": true,
							"focus": [
							],
							"border": "normal",
							"current_border_width": 2,
							"layout": "none",
							"orientation": "none",
							"percent": 0.5,
							"window_rect": {
								"x": 2,
								"y": 0,
								"width": 956,
								"height": 1030
							},
							"deco_rect": {
								"x": 0,
								"y": 0,
								"width": 960,
								"height": 25
							},
							"geometry": {
								"x": 0,
								"y": 0,
								"width": 817,
								"height": 458
							},
							"window": null,
							"urgent": false,
							"floating_nodes": [
							],
							"sticky": false,
							"type": "con",
							"fullscreen_mode": 0,
							"pid": 25370,
							"app_id": "termite",
							"visible": true,
							"shell": "xdg_shell",
							"inhibit_idle": false,
							"idle_inhibitors": {
								"application": "none",
								"user": "fullscreen",
							},
							"nodes": [
							]
						}
					]
				}
			]
		}
	]
}
```

## 5. GET_MARKS

*MESSAGE*++
Retrieve the currently set marks

*REPLY*++
An array of marks currently set. Since each mark can only be set for one
container, this is a set so each value is unique and the order is undefined.

*Example Reply:*
```
[
	"one",
	"test"
]
```

## 6. GET_BAR_CONFIG (WITHOUT A PAYLOAD)

*MESSAGE*++
When sending without a payload, this retrieves the list of configured bar IDs

*REPLY*++
An array of bar IDs, which are strings

*Example Reply:*
```
[
	"bar-0",
	"bar-1"
]
```

## 6. GET_BAR_CONFIG (WITH A PAYLOAD)

*MESSAGE*++
When sent with a bar ID as the payload, this retrieves the config associated
with the bar ID specified in the payload. This is used by scrollbar, but could
also be used for third-party bars

*REPLY*++
An object that represents the configuration for the bar with the bar ID sent as
the payload. The following properties exist, with more information about their
values in *scroll-bar*(5):

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- id
:  string
:[ The bar ID
|- mode
:  string
:  The mode for the bar. It can be _dock_, _hide_, or _invisible_
|- position
:  string
:  The bar's position. It can currently either be _bottom_ or _top_
|- status_command
:  string
:  The command which should be run to generate the status line
|- font
:  string
:  The font to use for the text on the bar
|- workspace_buttons
:  boolean
:  Whether to display the workspace buttons on the bar
|- workspace_min_width
:  integer
:  Minimum width in px for the workspace buttons on the bar
|- binding_mode_indicator
:  boolean
:  Whether to display the current binding mode on the bar
|- verbose
:  boolean
:  For i3 compatibility, this will be the boolean value _false_.
|- colors
:  object
:  An object containing the _#RRGGBBAA_ colors to use for the bar. See below
   for more information
|- gaps
:  object
:  An object representing the gaps for the bar consisting of _top_, _right_,
   _bottom_, and _left_.
|- bar_height
:  integer
:  The absolute height to use for the bar or _0_ to automatically size based
   on the font
|- status_padding
:  integer
:  The vertical padding to use for the status line
|- status_edge_padding
:  integer
:  The horizontal padding to use for the status line when at the end of an
   output


The colors object contains the following properties, which are all strings
containing the _#RRGGBBAA_ representation of the color:
[- *PROPERTY*
:- *DESCRIPTION*
|- background
:[ The color to use for the bar background on unfocused outputs
|- statusline
:  The color to use for the status line text on unfocused outputs
|- separator
:  The color to use for the separator text on unfocused outputs
|- focused_background
:  The color to use for the background of the bar on the focused output
|- focused_statusline
:  The color to use for the status line text on the focused output
|- focused_separator
:  The color to use for the separator text on the focused output
|- focused_workspace_text
:  The color to use for the text of the focused workspace button
|- focused_workspace_bg
:  The color to use for the background of the focused workspace button
|- focused_workspace_border
:  The color to use for the border of the focused workspace button
|- active_workspace_text
:  The color to use for the text of the workspace buttons for the visible
   workspaces on unfocused outputs
|- active_workspace_bg
:  The color to use for the background of the workspace buttons for the visible
   workspaces on unfocused outputs
|- active_workspace_border
:  The color to use for the border of the workspace buttons for the visible
   workspaces on unfocused outputs
|- inactive_workspace_text
:  The color to use for the text of the workspace buttons for workspaces that
   are not visible
|- inactive_workspace_bg
:  The color to use for the background of the workspace buttons for workspaces
   that are not visible
|- inactive_workspace_border
:  The color to use for the border of the workspace buttons for workspaces
   that are not visible
|- urgent_workspace_text
:  The color to use for the text of the workspace buttons for workspaces that
   contain an urgent window
|- urgent_workspace_bg
:  The color to use for the background of the workspace buttons for workspaces
   that contain an urgent window
|- urgent_workspace_border
:  The color to use for the border of the workspace buttons for workspaces that
   contain an urgent window
|- binding_mode_text
:  The color to use for the text of the binding mode indicator
|- binding_mode_bg
:  The color to use for the background of the binding mode indicator
|- binding_mode_border
:  The color to use for the border of the binding mode indicator


*Example Reply:*
```
{
	"id": "bar-0",
	"mode": "dock",
	"position": "top",
	"status_command": "while date +'%Y-%m-%d %l:%M:%S %p'; do sleep 1; done",
	"font": "monospace 10",
	"gaps": {
		"top": 0,
		"right": 0,
		"bottom": 0,
		"left": 0
	},
	"bar_height": 0,
	"status_padding": 1,
	"status_edge_padding": 3,
	"workspace_buttons": true,
	"workspace_min_width": 0,
	"binding_mode_indicator": true,
	"verbose": false,
	"pango_markup": false,
	"colors": {
		"background": "#323232ff",
		"statusline": "#ffffffff",
		"separator": "#666666ff",
		"focused_background": "#323232ff",
		"focused_statusline": "#ffffffff",
		"focused_separator": "#666666ff",
		"focused_workspace_border": "#4c7899ff",
		"focused_workspace_bg": "#285577ff",
		"focused_workspace_text": "#ffffffff",
		"inactive_workspace_border": "#32323200",
		"inactive_workspace_bg": "#32323200",
		"inactive_workspace_text": "#5c5c5cff",
		"active_workspace_border": "#333333ff",
		"active_workspace_bg": "#5f676aff",
		"active_workspace_text": "#ffffffff",
		"urgent_workspace_border": "#2f343aff",
		"urgent_workspace_bg": "#900000ff",
		"urgent_workspace_text": "#ffffffff",
		"binding_mode_border": "#2f343aff",
		"binding_mode_bg": "#900000ff",
		"binding_mode_text": "#ffffffff"
	},
}
```

## 7. GET_VERSION

*MESSAGE*++
Retrieve version information about the scroll process

*REPLY*++
An object containing the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- major
:  integer
:[ The major version of the scroll process
|- minor
:  integer
:  The minor version of the scroll process
|- patch
:  integer
:  The patch version of the scroll process
|- human_readable
:  string
:  A human readable version string that will likely contain more useful
   information such as the git commit short hash and git branch
|- loaded_config_file_name
:  string
:  The path to the loaded config file


*Example Reply:*
```
{
	"human_readable": "1.0-rc1-117-g2f7247e0 (Feb 24 2019, branch 'master')",
	"major": 1,
	"minor": 0,
	"patch": 0,
	"loaded_config_file_name": "/home/redsoxfan/.config/scroll/config"
}
```

## 8. GET_BINDING_MODES

*MESSAGE*++
Retrieve the list of binding modes that are currently configured

*REPLY*++
An array of strings, with each string being the name of a binding mode. This
will always contain at least one mode (currently _default_), which is the
default binding mode

*Example Reply:*
```
[
	"default",
	"resize",
]
```

## 9. GET_CONFIG

*MESSAGE*++
Retrieve the contents of the config that was last loaded

*REPLY*++
An object with a single string property containing the contents of the config

*Example Reply:*
```
{
	"config": "set $mod Mod4\\nbindsym $mod+q exit\\n"
}
```

## 10. SEND_TICK

*MESSAGE*++
Issues a _TICK_ event to all clients subscribing to the event to ensure that
all events prior to the tick were received. If a payload is given, it will be
included in the _TICK_ event

*REPLY*++
A single object contains the property _success_, which is a boolean value
indicating whether the _TICK_ event was sent.

*Example Reply:*
```
{
	"success": true
}
```

## 11. SYNC

*MESSAGE*++
For i3 compatibility, this command will just return a failure object since it
does not make sense to implement in scroll due to the X11 nature of the command.
If you are curious about what this IPC command does in i3, refer to the i3
documentation.

*REPLY*++
A single object that contains the property _success_, which is set to the
boolean value _false_.

*Exact Reply:*
```
{
	"success": false
}
```

## 12. GET_BINDING_STATE

*MESSAGE*++
Returns the currently active binding mode.

*REPLY*++
A single object that contains the property _name_, which is set to the
currently active binding mode as a string.

*Example Reply:*
```
{
	"name": "default"
}
```


## 100. GET_INPUTS

*MESSAGE*++
Retrieve a list of the input devices currently available

*REPLY*++
An array of objects corresponding to each input device. Each object has the
following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- identifier
:  string
:[ The identifier for the input device
|- name
:  string
:  The human readable name for the device
|- vendor
:  integer
:  The vendor code for the input device
|- product
:  integer
:  The product code for the input device
|- type
:  string
:  The device type. Currently this can be _keyboard_, _pointer_, _touch_,
   _tablet\_tool_, _tablet\_pad_, or _switch_
|- xkb_active_layout_name
:  string
:  (Only keyboards) The name of the active keyboard layout
|- xkb_layout_names
:  array
:  (Only keyboards) A list a layout names configured for the keyboard
|- xkb_active_layout_index
:  integer
:  (Only keyboards) The index of the active keyboard layout
|- scroll_factor
:  floating
:  (Only pointers) Multiplier applied on scroll event values.
|- libinput
:  object
:  (Only libinput devices) An object describing the current device settings.
   See below for more information

The _libinput_ object describes the device configuration for libinput devices.
Only properties that are supported for the device will be added to the object.
In addition to the possible options listed, all string properties may also be
_unknown_, in the case that a new option is added to libinput. See
*scroll-input*(5) for information on the meaning of the possible values. The
following properties will be included for devices that support them:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- send_events
:  string
:[ Whether events are being sent by the device. It can be _enabled_,
   _disabled_, or _disabled\_on\_external\_mouse_
|- tap
:  string
:  Whether tap to click is enabled. It can be _enabled_ or _disabled_
|- tap_button_map
:  string
:  The finger to button mapping in use for tapping. It can be _lmr_, _lrm_, or
   _lrn_
|- three_finger_drag
:  string
:  Whether three-finger-drag is enabled. It can be _three_finger_, _four_finger_ or _disabled_
|- tap_drag
:  string
:  Whether tap-and-drag is enabled. It can be _enabled_ or _disabled_
|- tap_drag_lock
:  string
:  Whether drag-lock is enabled. It can be _enabled_, _disabled_ or
   _enabled_sticky_
|- accel_speed
:  double
:  The pointer-acceleration in use
|- accel_profile
:  string
:  The acceleration profile in use. It can be _none_, _flat_, or _adaptive_
|- natural_scroll
:  string
:  Whether natural scrolling is enabled. It can be _enabled_ or _disabled_
|- left_handed
:  string
:  Whether left-handed mode is enabled. It can be _enabled_ or _disabled_
|- click_method
:  string
:  The click method in use. It can be _none_, _button_areas_, or _clickfinger_
|- click_button_map
:  string
:  The finger to button mapping in use for clickfinger. It can be _lmr_ or _lrm_
|- middle_emulation
:  string
:  Whether middle emulation is enabled. It can be _enabled_ or _disabled_
|- scroll_method
:  string
:  The scroll method in use. It can be _none_, _two_finger_, _edge_, or
   _on_button_down_
|- scroll_button
:  int
:  The scroll button to use when _scroll_method_ is _on_button_down_. This
   will be given as an input event code
|- scroll_button_lock
:  string
:  Whether scroll button lock is enabled. It can be _enabled_ or _disabled_
|- dwt
:  string
:  Whether disable-while-typing is enabled. It can be _enabled_ or _disabled_
|- dwtp
:  string
:  Whether disable-while-trackpointing is enabled. It can be _enabled_ or
  _disabled_
|- calibration_matrix
:  array
:  An array of 6 floats representing the calibration matrix for absolute
   devices such as touchscreens


*Example Reply:*
```
[
	{
		"identifier": "1:1:AT_Translated_Set_2_keyboard",
		"name": "AT Translated Set 2 keyboard",
		"vendor": 1,
		"product": 1,
		"type": "keyboard",
		"xkb_active_layout_name": "English (US)",
		"libinput": {
			"send_events": "enabled"
		}
	},
	{
		"identifier": "1267:5:Elan_Touchpad",
		"name": "Elan Touchpad",
		"vendor": 1267,
		"product": 5,
		"type": "pointer",
		"libinput": {
			"send_events": "enabled",
			"tap": "enabled",
			"tap_button_map": "lmr",
			"three_finger_drag": "three_finger",
			"tap_drag": "enabled",
			"tap_drag_lock": "disabled",
			"accel_speed": 0.0,
			"accel_profile": "none",
			"natural_scroll", "disabled",
			"left_handed": "disabled",
			"click_method": "button_areas",
			"middle_emulation": "disabled",
			"scroll_method": "edge",
			"dwt": "enabled",
			"dwtp": "enabled"
		}
	},
	{
		"identifier": "3034:22494:USB2.0_VGA_UVC_WebCam:_USB2.0_V",
		"name": "USB2.0 VGA UVC WebCam: USB2.0 V",
		"vendor": 3034,
		"product": 22494,
		"type": "keyboard",
		"xkb_active_layout_name": "English (US)",
		"libinput": {
			"send_events": "enabled"
		}
	},
	{
		"identifier": "0:3:Sleep_Button",
		"name": "Sleep Button",
		"vendor": 0,
		"product": 3,
		"type": "keyboard",
		"xkb_active_layout_name": "English (US)",
		"libinput": {
			"send_events": "enabled"
		}
	},
	{
		"identifier": "0:5:Lid_Switch",
		"name": "Lid Switch",
		"vendor": 0,
		"product": 5,
		"type": "switch",
		"libinput": {
			"send_events": "enabled"
		}
	},
	{
		"identifier": "0:6:Video_Bus",
		"name": "Video Bus",
		"vendor": 0,
		"product": 6,
		"type": "keyboard",
		"xkb_active_layout_name": "English (US)",
		"libinput": {
			"send_events": "enabled"
		}
	},
	{
		"identifier": "0:1:Power_Button",
		"name": "Power Button",
		"vendor": 0,
		"product": 1,
		"type": "keyboard",
		"xkb_active_layout_name": "English (US)",
		"libinput": {
			"send_events": "enabled"
		}
	}
]
```

## 101. GET_SEATS

*MESSAGE*++
Retrieve a list of the seats currently configured

*REPLY*++
An array of objects corresponding to each seat. There will always be at least
one seat. Each object has the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- name
:  string
:] The unique name for the seat
|- capabilities
:  integer
:  The number of capabilities that the seat has
|- focus
:  integer
:  The id of the node currently focused by the seat or _0_ when the seat is
   not currently focused by a node (i.e. a surface layer or xwayland unmanaged
   has focus)
|- devices
:  array
:  An array of input devices that are attached to the seat. Currently, this
   is an array of objects that are identical to those returned by _GET\_INPUTS_


*Example Reply:*
```
[
	{
		"name": "seat0",
		"capabilities": 3,
		"focus": 7,
		"devices": [
			{
				"identifier": "1:1:AT_Translated_Set_2_keyboard",
				"name": "AT Translated Set 2 keyboard",
				"vendor": 1,
				"product": 1,
				"type": "keyboard",
				"xkb_active_layout_name": "English (US)",
				"libinput": {
					"send_events": "enabled"
				}
			},
			{
				"identifier": "1267:5:Elan_Touchpad",
				"name": "Elan Touchpad",
				"vendor": 1267,
				"product": 5,
				"type": "pointer",
				"libinput": {
					"send_events": "enabled",
					"tap": "enabled",
					"tap_button_map": "lmr",
					"three_finger_drag": "three_finger",
					"tap_drag": "enabled",
					"tap_drag_lock": "disabled",
					"accel_speed": 0.0,
					"accel_profile": "none",
					"natural_scroll", "disabled",
					"left_handed": "disabled",
					"click_method": "button_areas",
					"middle_emulation": "disabled",
					"scroll_method": "edge",
					"dwt": "enabled",
					"dwtp": "enabled"
				}
			},
			{
				"identifier": "3034:22494:USB2.0_VGA_UVC_WebCam:_USB2.0_V",
				"name": "USB2.0 VGA UVC WebCam: USB2.0 V",
				"vendor": 3034,
				"product": 22494,
				"type": "keyboard",
				"xkb_active_layout_name": "English (US)",
				"libinput": {
					"send_events": "enabled"
				}
			},
			{
				"identifier": "0:3:Sleep_Button",
				"name": "Sleep Button",
				"vendor": 0,
				"product": 3,
				"type": "keyboard",
				"xkb_active_layout_name": "English (US)",
				"libinput": {
					"send_events": "enabled"
				}
			},
			{
				"identifier": "0:5:Lid_Switch",
				"name": "Lid Switch",
				"vendor": 0,
				"product": 5,
				"type": "switch",
				"libinput": {
					"send_events": "enabled"
				}
			},
			{
				"identifier": "0:6:Video_Bus",
				"name": "Video Bus",
				"vendor": 0,
				"product": 6,
				"type": "keyboard",
				"xkb_active_layout_name": "English (US)",
				"libinput": {
					"send_events": "enabled"
				}
			},
			{
				"identifier": "0:1:Power_Button",
				"name": "Power Button",
				"vendor": 0,
				"product": 1,
				"type": "keyboard",
				"xkb_active_layout_name": "English (US)",
				"libinput": {
					"send_events": "enabled"
				}
			}
		]
	}
]
```

## 120. GET_SCROLLER

*MESSAGE*++
Retrieve the scroller properties of the current workspace

*REPLY*++
An object called "scroller", containing the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- workspace
:  string
:  The name of the workspace
|- special
:  boolean
:  Is it a special workspace?
|- overview
:  boolean
:  Overview is toggled?
|- scaled
:  boolean
:  Is the workspace scaled?
|- scale
:  double
:  The current scale of the workspace (-1.0 if not scaled)
|- mode
:  string
:  Current mode: horizontal or vertical
|- insert
:  string
:  Current insert mode: after/before/beginning/end
|- fit
:  string
:  Current fit mode: nofit/fitsplit/fitfraction
|- focus
:  boolean
:  Focus new windows?
|- center\_horizontal
:  boolean
:  Center columns?
|- center\_vertical
:  boolean
:  Center window?
|- reorder
:  string
:  auto (reorder) or lazy (no reorder)
|- floating
:  boolean
:  Open new windows as floating windows?
|- infinite
:  boolean
:  Is the workspace in infinite mode?
|- layout
:  string
:  Layout of new columns/rows: none/splitv/splith/master/dwindle

*Example Reply:*
```
{
	"scroller": {
		"workspace": "1",
		"overview": false,
		"scaled": false,
		"scale": -1.00,
		"mode": "horizontal",
		"insert": "after",
		"fit": "nofit",
		"focus": true,
		"center_horizontal": false,
		"center_vertical": false,
		"reorder": "auto",
		"floating": false,
		"infinite": false,
		"layout": "none"
	}
}
```

## 121. GET_TRAILS

*MESSAGE*++
Retrieve trails information

*REPLY*++
An object called "trails", containing the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- length
:  integer
:  Number of trails
|- active
:  integer
:  Active trail
|- trail_length
:  integer
:  Number of trailmarks in the active trail

*Example Reply:*
```
{
	"trails": {
		"length": 1,
		"active": 1,
		"trail_length": 3
	}
}
```

## 122. GET_SPACES

*MESSAGE*++
Retrieve existing spaces information

*REPLY*++
An array of space objects, each containing the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- name
:  string
:  Name of the space
|- layout
:  string
:  Original layout of the space: _horizontal_, _vertical_ or _none_
|- tiling
:  array
:  Array of tiling space container objects
|- floating
:  array
:  Array of floating space container objects

Each space container object has the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- layout
:  string
:  Original layout of the container: _horizontal_, _vertical_ or _none_
|- x
:  number
:  Saved x position. For tiling containers, in layout coordinates. For
   floating containers, a fraction of the output's width, relative to the
   output's origin
|- y
:  number
:  Saved y position, in the same units as _x_
|- width
:  number
:  Saved width. For floating containers, a fraction of the output's width
|- height
:  number
:  Saved height. For floating containers, a fraction of the output's height
|- width_fraction
:  number
:  Fraction of the viewport width the container occupies
|- height_fraction
:  number
:  Fraction of the viewport height the container occupies
|- focused
:  boolean
:  Whether this container was focused when the space was saved
|- focused_inactive
:  boolean
:  Whether this container is the focused inactive child of its parent
|- children
:  array
:  If it has children, an array with its space containers
|- view
:  space view object
:  If it has no children (leaf), the space view object

A space view object has the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- con_id
:  integer
:  Container id of the view, or _null_ if the view was unmapped after the
   space was saved
|- app_id or class
:  string
:  If a Wayland app, its app_id, if XWayland, its class
|- title
:  string
:  Title of the window
|- content_scale
:  number
:  Saved content scale of the view

*Example Reply:*
```
[
  {
    "name": "1",
	"layout": "horizontal",
    "tiling": [
      {
        "layout": "vertical",
        "x": 0.0,
        "y": 0.0,
        "width": 1280.0,
        "height": 1440.0,
        "width_fraction": 0.5,
        "height_fraction": 1.0,
        "focused": false,
        "focused_inactive": false,
        "children": [
          {
            "layout": "none",
            "x": 0.0,
            "y": 0.0,
            "width": 1280.0,
            "height": 720.0,
            "width_fraction": 0.5,
            "height_fraction": 0.5,
            "focused": true,
            "focused_inactive": true,
            "view": {
              "con_id": 6,
              "app_id": "kitty",
              "title": "~\/work",
              "content_scale": 1.0
            }
          },
          {
            "layout": "none",
            "x": 0.0,
            "y": 720.0,
            "width": 1280.0,
            "height": 720.0,
            "width_fraction": 0.5,
            "height_fraction": 0.5,
            "focused": false,
            "focused_inactive": false,
            "view": {
              "con_id": null,
              "content_scale": 1.0
            }
          }
        ]
      }
    ],
    "floating": [
      {
        "layout": "none",
        "x": 0.25,
        "y": 0.25,
        "width": 0.5,
        "height": 0.5,
        "width_fraction": 0.5,
        "height_fraction": 0.5,
        "focused": false,
        "focused_inactive": false,
        "view": {
          "con_id": 13,
          "app_id": "firefox",
          "title": "",
          "content_scale": 1.0
        }
      }
    ]
  }
]
```

## 123. GET_BINDINGS (WITH A PAYLOAD)

*MESSAGE*++
When sent with a binding mode name as the payload, it retrieves the list
of bindings active in the mode in the payload.

The format and response is the same as GET_BINDINGS without a payload.


## 123. GET_BINDINGS (WITHOUT A PAYLOAD)

*MESSAGE*++
Retrieve the list of bindings active in the current binding mode. Its own
bindings, followed by those of the modes it imports (see *import* in
*scroll*(5)).

*REPLY*++
An object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- mode
:  string
:  Current binding mode name
|- imports
:  array
:  The names of the modes the mode imports directly, in order
|- bindings
:  array
:  An array with all the bindings active in the mode

The array contains objects with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- command
:  string
:  The command associated with the binding
|- event_state_mask
:  array
:  An array of strings that correspond to each modifier key for the binding
|- flags
:  array
:  An array of flags affecting the binding ("release", "locked", "border",
   "contents", "titlebar", "code", "reload", "inhibited", "norepeat", "exact")
|- input_code
:  integer
:  For keyboard bindcodes, this is the key code for the binding. For mouse
   bindings, this is the X11 button number, if there is an equivalent. In all
   other cases, this will be _0_.
|- symbol
:  string
:  For keyboard bindsyms, this is the bindsym for the binding. Otherwise, this
   will be _null_
|- input_type
:  string
:  The input type that triggered the binding. This is either _keyboard_,
   _mouse_, _table_mode_, _lid_, or _keypad_slide_
|- trigger
:  string
:  Only available for switch bindings (_table_mode_ or _lid_): "off", "on" or
   "toggle"
|- imports
:  array
:  The names of the modes the mode imports directly, in order
|- bindings
:  array
:  An array with all the bindings active in the mode


*Example Reply:*
```
{
  "mode": "default",
  "imports": [],
  "bindings": [
    {
      "command": "kill",
      "event_state_mask": [
        "Mod4"
      ],
      "flags": [],
      "input_codes": [],
      "input_code": 0,
      "symbols": [
        "BackSpace"
      ],
      "symbol": "BackSpace",
      "input_type": "keyboard",
      "mode": "default"
    },
    {
      "command": "reload",
      "event_state_mask": [
        "Shift",
        "Mod4"
      ],
      "flags": [],
      "input_codes": [],
      "input_code": 0,
      "symbols": [
        "c"
      ],
      "symbol": "c",
      "input_type": "keyboard",
      "mode": "default"
    },
    {
      "command": "scale_workspace incr -0.05",
      "event_state_mask": [
        "Shift",
        "Mod4"
      ],
      "flags": [
        "border"
      ],
      "input_codes": [],
      "input_code": 0,
      "symbols": [
        "SWAY_SCROLL_UP"
      ],
      "symbol": "SWAY_SCROLL_UP",
      "input_type": "mouse",
      "mode": "default"
    },
    {
      "command": "scale_workspace incr 0.05",
      "event_state_mask": [
        "Shift",
        "Mod4"
      ],
      "flags": [
        "border"
      ],
      "input_codes": [],
      "input_code": 0,
      "symbols": [
        "SWAY_SCROLL_DOWN"
      ],
      "symbol": "SWAY_SCROLL_DOWN",
      "input_type": "mouse",
      "mode": "default"
    },
    {
      "command": "exec echo \"lid\"",
      "input_type": "lid",
      "trigger": "on",
      "flags": [],
      "mode": "default"
    }
  ]
}
```

## 124. LUA_EVAL

*MESSAGE*++
The payload contains the LUA code to evaluate.

*REPLY*++
A single object contains several properties:

_success_, is a boolean value indicating whether the evaluation was successful.

_error_, if _success_ is _false_, this string contains the error.

_results_, an array containing the results of the evaluation if _success_ is
_true_.

_stdout_, a string with all the output while the LUA code was evaluated.


*Example Reply:*

LUA code: print("Hello!")

```
{
	"success": true,
	"results": [],
	"stdout": "Hello!"
}
```

## 125. GET_LAYER_SURFACES

*MESSAGE*++
Retrieve the list of layer surfaces (panels, wallpapers, launchers,
notifications...) created by clients using the wlr-layer-shell protocol

*REPLY*++
An array of objects corresponding to each layer surface, grouped by output and
in the order they were created. Each object has the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- id
:  integer
:  The internal unique ID for this layer surface
|- namespace
:  string
:  The namespace the client gave to the layer surface
|- pid
:  integer
:  The PID of the client that owns the layer surface
|- output
:  string
:  The name of the output the layer surface is on
|- layer
:  string
:  The layer the layer surface is on: _background_, _bottom_, _top_ or
   _overlay_
|- mapped
:  boolean
:  Whether the layer surface is mapped (has content to show)
|- focused
:  boolean
:  Whether the layer surface has the keyboard focus
|- keyboard_interactivity
:  string
:  The keyboard interactivity the client requested: _none_, _exclusive_ or
   _on\_demand_
|- anchor
:  array
:  The output edges the layer surface is anchored to: any of _top_, _bottom_,
   _left_ and _right_
|- exclusive_zone
:  integer
:  The exclusive zone the client requested. A positive value is the space
   reserved at the anchored edge, _0_ means the layer surface moves to avoid
   the exclusive zones of others, and _-1_ means it extends under them
|- margin
:  object
:  The margins the client requested, with the properties _top_, _right_,
   _bottom_ and _left_
|- rect
:  object
:  The absolute geometry of the layer surface. The size is the one last
   acknowledged by the client, so it is _0_ until the layer surface is
   configured


*Example Reply:*
```
[
	{
		"id": 6,
		"namespace": "waybar",
		"pid": 1520,
		"output": "DP-1",
		"layer": "top",
		"mapped": true,
		"focused": false,
		"keyboard_interactivity": "none",
		"anchor": [
			"top",
			"left",
			"right"
		],
		"exclusive_zone": 30,
		"margin": {
			"top": 0,
			"right": 0,
			"bottom": 0,
			"left": 0
		},
		"rect": {
			"x": 0,
			"y": 0,
			"width": 1920,
			"height": 30
		}
	}
]
```

# EVENTS

Events are a way for clients to get notified of changes to scroll. A client can
subscribe to any events it wants to be notified of changes for. The event is
sent in the same format as a reply. The following events are currently
available:

[- *EVENT TYPE*
:- *NAME*
:- *DESCRIPTION*
|- 0x80000000
:  workspace
:[ Sent whenever an event involving a workspace occurs such as initialization
   of a new workspace or another workspace gaining focus
|- 0x80000001
:  output
:  Sent when outputs are updated
|- 0x80000002
:  mode
:  Sent whenever the binding mode changes
|- 0x80000003
:  window
:  Sent whenever an event involving a window occurs such as it being reparented,
   focused, or closed
|- 0x80000004
:  barconfig_update
:  Sent whenever a bar config changes
|- 0x80000005
:  binding
:  Sent when a configured binding is executed
|- 0x80000006
:  shutdown
:  Sent when the ipc shuts down because scroll is exiting
|- 0x80000007
:  tick
:  Sent when an ipc client sends a _SEND\_TICK_ message
|- 0x80000014
:  bar_state_update
:  Sent when the visibility of a bar should change due to a modifier
|- 0x80000015
:  input
:  Sent when something related to input devices changes
|- 0x8000001c
:  log
:  Sent by the logging system
|- 0x8000001d
:  lua
:  Sent by lua scripts
|- 0x8000001e
:  scroller
:  Sent when a scroller property for the current workspace changes
|- 0x8000001f
:  trails
:  Sent when there is a change in trails


## 0x80000000. WORKSPACE

Sent whenever a change involving a workspace occurs. The event consists of a
single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ The type of change that occurred. See below for more information
|- current
:  object
:  An object representing the affected workspace or _null_ for _reload_ changes
|- old
:  object
:  For a _focus_ change, this will be an object representing the workspace
   being switched from. Otherwise, it is _null_


The following change types are currently available:
[- *TYPE*
:- *DESCRIPTION*
|- init
:[ The workspace was created
|- empty
:  The workspace is empty and is being destroyed since it is not visible
|- focus
:  The workspace was focused. See the _old_ property for the previous focus
|- move
:  The workspace was moved to a different output
|- rename
:  The workspace was renamed
|- urgent
:  A window on the workspace has had its urgency hint set or all urgency hints
   for windows on the workspace have been cleared
|- reload
:  The configuration file has been reloaded

There are no events for special workspaces unless *workspace_special_ipc* is
_yes_ (see *scroll*(5)). Showing or hiding a special workspace is not a change
of focus for the workspace below it, and switching workspaces while a special
workspace stays on top is a change of focus for the workspace below it.

*Example Event:*
```
{
	"change": "init",
	"old": null,
	"current": {
		"id": 10,
		"name": "2",
		"rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"focused": false,
		"focus": [
		],
		"border": "none",
		"current_border_width": 0,
		"layout": "splith",
		"percent": null,
		"window_rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"deco_rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"geometry": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"window": null,
		"urgent": false,
		"floating_nodes": [
		],
		"num": 2,
		"output": "eDP-1",
		"type": "workspace",
		"representation": null,
		"nodes": [
		]
	}
}
```

## 0x80000001. OUTPUT

Sent whenever an output is added, removed, or its configuration is changed.
The event is a single object with the property _change_, which is a string
containing the reason for the change. Currently, the only value for _change_ is
_unspecified_.

*Example Event:*
```
{
	"change": "unspecified"
}
```

## 0x80000002. MODE

Sent whenever the binding mode changes. This includes moving the focus to a layout
that has its own binding mode, or out of it. See *LAYOUTS* in *scroll*(5). The event
consists of a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ The binding mode that became active
|- pango_markup
:  boolean
:  Whether the mode should be parsed as pango markup


*Example Event:*
```
{
	"change": "default",
	"pango_markup": false
}
```

## 0x80000003. WINDOW

Sent whenever a change involving a window occurs. The event consists of a single
object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ The type of change that occurred. See below for more information
|- container
:  object
:  An object representing the affected window


The following change types are currently available:
[- *TYPE*
:- *DESCRIPTION*
|- new
:[ The window was created
|- close
:  The window was closed
|- focus
:  The window was focused
|- title
:  The window's title has changed
|- fullscreen_mode
:  The window's fullscreen mode has changed
|- move
:  The window has been reparented in the tree
|- floating
:  The window has become floating or is no longer floating
|- urgent
:  The window's urgency hint has changed status
|- mark
:  A mark has been added or removed from the window


*Example Event:*
```
{
	"change": "new",
	"container": {
		"id": 12,
		"name": null,
		"rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"focused": false,
		"focus": [
		],
		"border": "none",
		"current_border_width": 0,
		"layout": "none",
		"percent": 0.0,
		"window_rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"deco_rect": {
			"x": 0,
			"y": 0,
			"width": 0,
			"height": 0
		},
		"geometry": {
			"x": 0,
			"y": 0,
			"width": 1124,
			"height": 422
		},
		"window": 4194313,
		"urgent": false,
		"floating_nodes": [
		],
		"type": "con",
		"pid": 19787,
		"app_id": null,
		"window_properties": {
			"class": "URxvt",
			"instance": "urxvt",
			"transient_for": null
		},
		"nodes": [
		]
	}
}
```

## 0x80000004. BARCONFIG_UPDATE

Sent whenever a config for a bar changes. The event is identical to that of
_GET_BAR_CONFIG_ when a bar ID is given as a payload. See _6. GET\_BAR\_CONFIG
(WITH A PAYLOAD)_ above for more information.

## 0x80000005. BINDING

Sent whenever a binding is executed. The event is a single object with the
following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ The change that occurred for the binding. Currently this will only be _run_
|- command
:  string
:  The command associated with the binding
|- event_state_mask
:  array
:  An array of strings that correspond to each modifier key for the binding
|- input_code
:  integer
:  For keyboard bindcodes, this is the key code for the binding. For mouse
   bindings, this is the X11 button number, if there is an equivalent. In all
   other cases, this will be _0_.
|- symbol
:  string
:  For keyboard bindsyms, this is the bindsym for the binding. Otherwise, this
   will be _null_
|- input_type
:  string
:  The input type that triggered the binding. This is either _keyboard_ or
   _mouse_


*Example Event:*
```
{
	"change": "run",
	"binding": {
		"command": "workspace 2",
		"event_state_mask": [
			"Mod4"
		],
		"input_code": 0,
		"symbol": "2",
		"input_type": "keyboard"
	}
}
```

## 0x80000006. SHUTDOWN

Sent whenever the IPC is shutting down. The event is a single object with the
property _change_, which is a string containing the reason for the shutdown.
Currently, the only value for _change_ is _exit_, which is issued when scroll is
exiting.

*Example Event:*
```
{
	"change": "exit"
}
```

## 0x80000007. TICK

Sent when first subscribing to tick events or by a _SEND\_TICK_ message. The
event is a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- first
:  boolean
:  Whether this event was triggered by subscribing to the tick events
|- payload
:  string
:  The payload provided in a _SEND\_TICK_ message, if any. Otherwise, an empty
   string


*Example Event:*
```
{
	"first": true
	"payload": ""
}
```

## 0x80000014. BAR_STATE_UPDATE

Sent when the visibility of a bar changes due to a modifier being pressed. The
event is a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- id
:  string
:[ The bar ID affected
|- visible_by_modifier
:  boolean
:  Whether the bar should be made visible due to a modifier being pressed


*Example Event:*
```
{
	"id": "bar-0",
	"visible_by_modifier": true
}
```

## 0x80000015. INPUT

Sent when something related to input devices changes. The event is a single
object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ What has changed
|- input
:  object
:  An object representing the input that is identical to the ones GET_INPUTS gives

The following change types are currently available:
[- *TYPE*
:- *DESCRIPTION*
|- added
:[ The input device became available
|- removed
:  The input device is no longer available
|- xkb_keymap
:  (Keyboards only) The keymap for the keyboard has changed
|- xkb_layout
:  (Keyboards only) The effective layout in the keymap has changed
|- libinput_config
:  (libinput device only) A libinput config option for the device changed

*Example Event:*
```
{
	"change": "xkb_layout",
	"input": {
		"identifier": "1:1:AT_Translated_Set_2_keyboard",
		"name": "AT Translated Set 2 keyboard",
		"vendor": 1,
		"product": 1,
		"type": "keyboard",
		"xkb_layout_names": [
			"English (US)",
			"English (Dvorak)"
		],
		"xkb_active_layout_index": 1,
		"xkb_active_layout_name": "English (Dvorak)",
		"libinput": {
			"send_events": "enabled"
		}
	}
}
```

## 0x8000001c. LOG

Sent by the logging system. The event
consists of a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- verbosity
:  string
:[ Verbosity of the entry: silent, error, info or debug
|- time
:  string
:  Time at which the message was logged
|- message
:  string
:  Message logged

## 0x8000001d. LUA

Sent by Lua scripts. The event
consists of a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- id
:  string
:[ identifier set by the script that sends the data
|- data
:  object
:  An object that contains the data sent by the script

## 0x8000001e. SCROLLER

Sent when a scroller property for the current workspace changes. The event
consists of a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- change
:  string
:[ The type of change that occurred. See below for more information
|- scroller
:  object
:  An object representing the scroller modifiers affected


The following change types are currently available:
[- *TYPE*
:- *DESCRIPTION*
|- new
:[ The workspace layout was created
|- workspace
:  The workspace changed
|- overview
:  Overview toggled
|- scale
:  Workspace scale changed
|- reorder
:  Reorder mode changed
|- mode
:  The layout mode changed
|- insert
:  The layout insertion mode changed
|- fit
:  Fit mode changed
|- focus
:  Focus mode for the workspace changed
|- center_horizontal
:  Changed mode for center horizontally
|- center_vertical
:  Changed mode for center vertically
|- floating
:  Changed the workspace floating windows mode
|- infinite
:  Changed the workspace to infinite canvas mode
|- layout
:  The layout of new columns/rows changed

For a description of the properties, see _GET_SCROLLER_

## 0x8000001f. TRAILS

Sent when there is a change in trails. The event
consists of a single object with the following properties:

[- *PROPERTY*
:- *DATA TYPE*
:- *DESCRIPTION*
|- trails
:  object
:  An object that contains the trails information

For a description of the properties in trails, see _GET_TRAILS_


# SEE ALSO

*scroll*(1) *scroll*(5) *scroll-bar*(5) *scrollmsg*(1) *scroll-input*(5) *scroll-output*(5)
