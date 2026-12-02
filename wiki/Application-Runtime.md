# Application runtime

`application<State, Message>` owns the window, renderer, and event loop:

- `on_boot` returns `kei::result<std::pair<State, Message>>`.
- `on_update` receives `State &` and `const Message &`; the three-argument form
  also receives a `message_emitter` for follow-up messages.
- `on_view` returns any widget value (or `node_data`), which the runtime
  finalizes and lays out.
- `on_event` maps a framework `event` to `std::optional<Message>`.
- `on_subscription` is polled by the loop and can emit a message.

`run()` returns the process exit code. `boot`, `update`, and `view` are
required; the other callbacks are optional.

## Events

Framework events carry the hit-tested `target` widget id, the nearest `on_click`
`action`, logical pointer coordinates, scroll deltas, key codes, text input, and
the current `modifiers` mask. A left-button release reports an `action` only when
the press began on the same action widget, so dragging off a button cancels the
click. Only the primary (left) button changes the pressed visual state. The
`button` field is still available for user mappings, and middle-button presses
also pan the nearest scrollable viewport while held.

Event kinds: `quit`, `resize`, `mouse_move`, `mouse_down`, `mouse_up`, `scroll`,
`key_down`, `key_up`, `text_input`, and the control kinds described in
[[Controls]]: `text_edit`, `submit`, `selection_changed`, `slider_changed`, and
`activate`. System kinds are `file_hovered`, `file_dropped`, `file_hover_left`,
`text_dropped`, `system_theme_changed`, and `window_focus_changed`.

Pointer events set `touch` when the primary finger produced them. File drags
report logical coordinates plus `path` for `file_dropped`; dropped text is in
`text`. `system_theme_changed` carries the new `appearance`, and
`window_focus_changed` carries `focused`.

Multi-select containers report `selection_changed` with the clicked row in
`target`, its action in `action`, and the full selected set in `selection`. Row
keys are their actions, or their text when no action is set. The runtime owns the
selection set: a plain click replaces it, Shift-click selects a range from the
anchor, Ctrl/Cmd-click toggles one row, and Ctrl+Space toggles the focused row.
`selected_rows(id)`, `set_selected_rows(id, rows)`, and `clear_selection(id)`
read or replace the set from an update callback. See [[Widgets]] for enabling
multi-select on a list, table, or tree.

```cpp
.on_event([](const sleet::event &input) -> std::optional<message>
          {
              if (input.type == sleet::event::kind::mouse_up
                  and input.button == SDL_BUTTON_LEFT)
                  return action_message(input.action);

              if (input.type == sleet::event::kind::activate)
                  return action_message(input.action);

              if (input.type == sleet::event::kind::text_edit
                  and input.action == "name")
                  return message::name_changed(input.text);

              return std::nullopt;
          })
```

## Runtime details

The runtime owns the SDL window, renderer, and event loop. Layout and event
coordinates are logical window points; the renderer converts them to physical
pixels from the current output size, so high-DPI windows stay sharp without
changing application code. Resize, pixel-size, display-change, and display-scale
events update the viewport and scale, then mark the frame dirty.
`request_quit()` stops the loop after the current iteration and works from
subscriptions and update callbacks, not just window-close events.

Context menus are runtime state too. `context_menu(menu)` attaches a menu to a
widget; a secondary click on it, or on a descendant without its own menu, opens
the menu at the pointer. The runtime injects the panel as the topmost modal,
clamps it to the window, traps focus, and dismisses it on Escape, an outside
click, window focus loss, or when the owning widget disappears. Item actions
dispatch normally and then close the menu.

Tooltips are runtime state. The deepest hovered node with `tooltip()` on itself
or an ancestor starts a 550 ms timer; pointer motion, clicks, scrolling, and
focus changes hide the bubble. `set_tooltip_delay(ms)` changes that delay. Only
nodes that can actually show a tooltip wake the idle loop, so resting the pointer
on ordinary widgets leaves the window asleep. Toasts created with
`notify(text, seconds)` live in the runtime too, fading and sliding in, stacking
bottom-right, and expiring without any view state.

Focus, text selection, IME preedit, undo/redo stacks, open combos, scroll
offsets, hover, press, and drag state are kept per widget id across view
rebuilds. The runtime validates saved ids against the new tree, so stale state
cannot survive a widget being removed or changing type. Disabled subtrees are
skipped by focus traversal, and disabled widgets never become pointer targets.

Overlays refine focus and input. A visible `modal()` node restricts hit testing
to its subtree: clicks outside it target the modal surface, where a release or
Escape emits its cancel action. While a modal is open, Tab and Shift+Tab cycle
inside it and the previously focused widget is restored when the modal closes.
`focus_scope()` traps Tab without blocking outside clicks. The last visible
modal in paint order wins.

### System integration

`<sleet/system.hh>` (also included by `<sleet/sleet.hh>`) exposes
`query_system_theme()` and `query_system_information()`. The former returns
`sleet::system_theme::light`, `dark`, or `unknown`; the latter reports the
platform name, active video driver, SDL version, logical CPU count, system
memory, connected displays, and appearance. The application fills in the
renderer name:

```cpp
const auto appearance = app.system_theme();
const auto information = app.system_information();
```

The runtime reports platform appearance changes as `system_theme_changed`.
Update the application theme from that event when the user follows the system
setting.

Runtime helpers cover the rest of the desktop integration:

- `clipboard_text()` and `set_clipboard_text()` read and replace clipboard text.
- `set_window_title()`, `set_window_mode(window_mode::windowed | borderless |
  fullscreen)`, `get_window_mode()`, `set_window_size()`, and
  `set_window_resizable()` change window presentation. `minimize_window()`,
  `maximize_window()`, `restore_window()`, and `request_window_attention()`
  cover the remaining window-manager operations.
- `set_window_icon(width, height, rgba)` accepts tightly packed RGBA8 pixels
  and returns an error for invalid sizes or platform rejection.
- `save_screenshot(path)` reads the current render target and writes a PNG.
  Call it after at least one frame has been rendered, for example from a
  subscription or update callback; it captures the most recent completed frame.

File drags arrive as `file_hovered` while the pointer moves over the window,
`file_dropped` with `path`, `text_dropped` with `text`, and `file_hover_left`
when the drag ends. Touch input maps the first active finger onto the normal
pointer path, so buttons, sliders, scrolling, and text selection work without
separate handlers; `event::touch` distinguishes it from a mouse. SDL's
synthesized mouse events for touch are ignored to avoid firing twice.

### Inspector

Debug builds start with the inspector enabled but not shown; press `F12` or
`Ctrl/Cmd+Shift+I` to dock it. Every visible widget gets a depth-colored
outline. The panel is docked through a `bar`, so the page lays out in the
remaining width instead of being covered. It lists the widget hierarchy and
details for the selected node: kind, control, id, rectangle, depth, parent,
flags, action, text, and source location. Details follow the pinned node first,
then the node hovered in the page, then the row hovered in the tree. Click the
divider to collapse the panel to the right edge; click the remaining handle to
expand it again.

Hovering a tree row outlines its page widget in blue and draws a matching
border around the row; hovering a page widget highlights its row in turn. Rows
use a native inspector layout rather than element-markup syntax: a colored type
label for the semantic control or primitive kind, the explicit id, a short
text, placeholder, action, or source preview, state words such as hidden or
disabled, and the resolved size in muted text. A colored rail marks the pinned
row, and faint indent guides show the hierarchy. Rows truncate to the panel
width. The details section stacks aligned key/value fields for the kind,
control, id, rectangle, parent, depth, state, action, text, placeholder,
tooltip, and source location, with a PINNED, HOVER, ROW, or ROOT status tag.

Click a row to pin it; the selected node gets an amber outline and fill, and the
row stays highlighted. Click a disclosure triangle, or double-click a row, to
expand or collapse its children. The wheel scrolls a long tree. Up and Down move
through the visible rows, Home and End jump to the ends, and Page Up and Page
Down move by a screen. Left collapses the selected node or jumps to its parent,
Right expands it or enters its first child, and Enter or Space toggles it.

Clicking the panel gives it keyboard focus. While it has focus the panel
consumes key downs and text input, and Esc releases focus. Clicking the page
returns focus to the application. A pointer press that begins on the panel keeps
ownership until release, even outside the panel, and gestures already in
progress on the page are never stolen. Below 300x180 the panel is hidden.

The inspector separates availability from visibility. `set_inspector_enabled`
and `inspector_enabled()` control whether it can be used at all;
`set_inspector_shown` and `inspector_shown()` dock or hide the sidebar.
Enabling does not show the panel. Showing it opts in first, so release builds
can call `set_inspector_shown(true)` alone. `toggle_inspector()` flips
visibility and opts in if needed, while `F12` and `Ctrl/Cmd+Shift+I` only act
when the inspector is enabled. Disabling the inspector also hides it.
`inspector_selected()` returns the pinned node.

`SLEET_ENABLE_INSPECTOR` sets the initial availability: it defaults to 1 in
debug builds and 0 when `NDEBUG` is defined, so release builds start disabled.
Debug builds still start hidden until the panel is shown. Set the
`SLEET_INSPECTOR` environment variable to `0` to disable the inspector at
startup even in a debug build, or define `SLEET_ENABLE_INSPECTOR` before
including `<sleet/application.hh>` to choose a different default.

### Shortcuts

`on_shortcut("Ctrl+S", "save")` registers an application-wide binding; the
same overloads accept a `key_chord` or a key code and modifier mask. Chords
match on the exact modifier set, ignoring Caps Lock and Num Lock; repeats are
ignored unless `key_chord::repeat` is set. A match dispatches `key_down` with
the bound action and no target node.

A visible widget subtree can register its own bindings with `on_shortcut(...)`.
The deepest matching binding wins over shallower and application-wide bindings,
and bindings in hidden or disabled subtrees never fire. While a modal is open,
the view-scoped search is limited to the modal subtree; application bindings
remain active.

Built-in editing and control handling runs before shortcuts, so Enter, Space,
arrows, and text editing are never stolen. While a text input is focused,
shortcuts without Ctrl, Alt, or Super are skipped, except function keys, so
plain letters reach the field. Plain Tab remains focus traversal; bind a
modified Tab such as Ctrl+Tab when a shortcut is needed.

`autofocus()` focuses its node, or its first focusable descendant, when no
valid widget is focused and when its modal opens. Existing valid focus is never
stolen. `focus_group()` makes a subtree a single Tab stop: arrows move between
members, Home and End jump to the ends, and Tab returns to the member focused
last. Focus groups remember their member across view rebuilds; text inputs,
sliders, and combo boxes keep their own arrow-key behavior.

Wheel events scroll the nearest `scrollable()` ancestor by 48 logical pixels per
step and are also dispatched as `scroll` events with logical coordinates and
deltas. Native horizontal wheel deltas work directly; Shift+wheel maps a
vertical wheel to the horizontal axis for mice without a horizontal wheel. The
runtime moves 40% of the step immediately and eases the remainder, so input feels
responsive without jumping. Offsets are clamped to the measured content after
each layout and applied by translating the subtree, so hit testing and painting
use the same coordinates. Nested scroll containers are resolved bottom-up.

Visible scrollbars are interactive. Dragging a thumb scrolls one-to-one with the
pointer, clicking a track jumps the thumb to that position and continues as a
drag, and middle-button dragging pans both axes. The runtime and renderer share
`widget::scrollbar_layout_for`, so the clickable geometry always matches what is
painted. When focus moves, scrollable ancestors reveal the focused widget unless
it opts out with `ensure_visible(false)`. `set_reduced_motion()` snaps scrolling
and control transitions to their targets.

Text input supports platform IME composition. `SDL_EVENT_TEXT_EDITING` updates
the preedit shown in the focused field, and `SDL_EVENT_TEXT_INPUT` commits the
final text, replacing rather than appending to the composition. Undo and redo
snapshots are recorded before text-changing operations and are exposed through
Ctrl/Cmd+Z and Ctrl/Cmd+Shift+Z or Ctrl/Cmd+Y.

`set_theme` can be called at any time from the application thread. It applies
the new theme to the live render context, rebuilds the text cache, and requests
a redraw on the next frame.

See [[Getting-Started]] for a complete application and [[Rendering-and-Themes]]
for the rendering side of the loop.
