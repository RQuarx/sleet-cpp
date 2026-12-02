#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "sleet/widget/node.hh"


namespace sleet::widget
{
    namespace _impl
    {
        template <typename F>
        [[nodiscard]]
        auto make_modifier(F &&fn)
        { return modifier_fn<std::decay_t<F>> { std::forward<F>(fn) }; }
    }


    [[nodiscard]]
    inline auto id(widget_id value)
    {
        return _impl::make_modifier([value = std::move(value)](node_data &data)
                                    { data.id = value; });
    }


    /// An explicit, stable key. Identical to \c id and easier to read at call
    /// sites that are built in loops.
    [[nodiscard]]
    inline auto key(widget_id value)
    { return id(std::move(value)); }

    [[nodiscard]]
    inline auto gap(float value)
    {
        return _impl::make_modifier([value](node_data &data) { data.gap = value; });
    }


    /// Selects whether a \c bar arranges its pane beside or above the content.
    [[nodiscard]]
    inline auto bar_direction(bar_orientation value)
    {
        return _impl::make_modifier([value](node_data &data)
                                    { data.bar_vertical = value == bar_orientation::vertical; });
    }


    /// Selects the edge that holds a \c bar's fixed pane.
    [[nodiscard]]
    inline auto bar_pane_side(bar_side value)
    {
        return _impl::make_modifier([value](node_data &data) { data.bar_pane_side = value; });
    }


    /// Sets the main-axis size of a \c bar's fixed pane.
    [[nodiscard]]
    inline auto bar_pane(float size)
    {
        return _impl::make_modifier(
            [size](node_data &data)
            { data.bar_pane_size = std::isfinite(size) ? std::max(0.F, size) : 0.F; });
    }


    /// Sets the gap between a \c bar's pane and content. The gap is also the
    /// divider's clickable thickness.
    [[nodiscard]]
    inline auto bar_divider(float size)
    {
        return _impl::make_modifier(
            [size](node_data &data)
            {
                const auto value      = std::isfinite(size) ? std::max(0.F, size) : 0.F;
                data.bar_divider_size = value;
                data.gap              = value;
            });
    }


    /// Hides a \c bar's pane while keeping the content and divider available.
    [[nodiscard]]
    inline auto bar_collapsed(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.bar_collapsed = value; });
    }


    /// Emits \p action when the \c bar divider is clicked.
    [[nodiscard]]
    inline auto bar_toggle(std::string action)
    {
        return _impl::make_modifier([action = std::move(action)](node_data &data)
                                    { data.bar_toggle_action = action; });
    }


    [[nodiscard]]
    inline auto halign(align value)
    {
        return _impl::make_modifier([value](node_data &data) { data.alignment.x = value; });
    }

    [[nodiscard]]
    inline auto valign(align value)
    {
        return _impl::make_modifier([value](node_data &data) { data.alignment.y = value; });
    }

    [[nodiscard]]
    inline auto align_self(align value)
    {
        return _impl::make_modifier([value](node_data &data) { data.align_self = value; });
    }

    [[nodiscard]]
    inline auto justify_content(justify value)
    {
        return _impl::make_modifier([value](node_data &data) { data.main_axis = value; });
    }


    [[nodiscard]]
    inline auto hexpand(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data)
                                    { data.size.x = value ? sizing::fill() : sizing::fit(); });
    }

    [[nodiscard]]
    inline auto vexpand(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data)
                                    { data.size.y = value ? sizing::fill() : sizing::fit(); });
    }

    [[nodiscard]]
    inline auto flex(float weight)
    {
        return _impl::make_modifier([weight](node_data &data) { data.flex = weight; });
    }


    /// Sets the starting size a growing or filling node contributes on the
    /// parent's main axis. A zero basis makes sibling weights divide the
    /// available space directly, which keeps table columns aligned.
    [[nodiscard]]
    inline auto flex_basis(float value)
    {
        return _impl::make_modifier(
            [value](node_data &data)
            { data.flex_basis = std::isfinite(value) ? std::max(0.F, value) : 0.F; });
    }


    [[nodiscard]]
    inline auto width(float px)
    {
        return _impl::make_modifier([px](node_data &data) { data.size.x = sizing::fixed(px); });
    }

    [[nodiscard]]
    inline auto width(sizing value)
    {
        return _impl::make_modifier([value](node_data &data) { data.size.x = value; });
    }

    [[nodiscard]]
    inline auto height(float px)
    {
        return _impl::make_modifier([px](node_data &data) { data.size.y = sizing::fixed(px); });
    }

    [[nodiscard]]
    inline auto height(sizing value)
    {
        return _impl::make_modifier([value](node_data &data) { data.size.y = value; });
    }

    [[nodiscard]]
    inline auto size(float width, float height)
    {
        return _impl::make_modifier(
            [width, height](node_data &data)
            {
                data.size.x = sizing::fixed(width);
                data.size.y = sizing::fixed(height);
            });
    }

    [[nodiscard]]
    inline auto size(float all)
    {
        return _impl::make_modifier(
            [all](node_data &data)
            {
                data.size.x = sizing::fixed(all);
                data.size.y = sizing::fixed(all);
            });
    }

    [[nodiscard]]
    inline auto size(sizing width, sizing height)
    {
        return _impl::make_modifier(
            [width, height](node_data &data)
            {
                data.size.x = width;
                data.size.y = height;
            });
    }

    [[nodiscard]]
    inline auto size(sizing value)
    {
        return _impl::make_modifier(
            [value](node_data &data)
            {
                data.size.x = value;
                data.size.y = value;
            });
    }


    [[nodiscard]]
    inline auto margin(math::edge_insets value)
    {
        return _impl::make_modifier([value = value.sanitized()](node_data &data)
                                    { data.margin = value; });
    }

    [[nodiscard]]
    inline auto margin(float all)
    { return margin(math::edge_insets { all }); }

    [[nodiscard]]
    inline auto margin(float vertical, float horizontal)
    { return margin(math::edge_insets { vertical, horizontal }); }

    [[nodiscard]]
    inline auto padding(math::edge_insets value)
    {
        return _impl::make_modifier([value = value.clamped_non_negative()](node_data &data)
                                    { data.padding = value; });
    }

    [[nodiscard]]
    inline auto padding(float all)
    { return padding(math::edge_insets { all }); }

    [[nodiscard]]
    inline auto padding(float vertical, float horizontal)
    { return padding(math::edge_insets { vertical, horizontal }); }


    [[nodiscard]]
    inline auto text_of(std::string text)
    {
        return _impl::make_modifier([text = std::move(text)](node_data &data)
                                    { data.text = text; });
    }

    [[nodiscard]]
    inline auto text_weight(font_weight weight)
    {
        return _impl::make_modifier([weight](node_data &data) { data.font.weight = weight; });
    }

    [[nodiscard]]
    inline auto text_size(float size)
    {
        return _impl::make_modifier([size](node_data &data) { data.font.size = size; });
    }

    [[nodiscard]]
    inline auto text_role(font_role role)
    {
        return _impl::make_modifier([role](node_data &data) { data.font.role = role; });
    }


    /// Selects a font family for this text node. The name is resolved through
    /// the platform font database. An empty name clears the override and uses
    /// the theme role.
    [[nodiscard]]
    inline auto text_family(std::string family)
    {
        return _impl::make_modifier([family = std::move(family)](node_data &data)
                                    { data.font.family = family; });
    }


    [[nodiscard]]
    inline auto text_decoration(text_attribute::flag flag, bool state = true)
    {
        return _impl::make_modifier([flag, state](node_data &data)
                                    { data.font.attribute.set(flag, state); });
    }


    /// Selects how a text node wraps when its content box is constrained.
    [[nodiscard]]
    inline auto text_wrap(text_wrap_mode mode)
    {
        return _impl::make_modifier([mode](node_data &data) { data.wrap = mode; });
    }


    /// Enables multiline editing for a text input. Enter inserts a newline
    /// instead of submitting, and Up and Down move between wrapped lines.
    [[nodiscard]]
    inline auto multiline(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.multiline = value; });
    }


    /// Overrides horizontal text alignment without changing how child widgets
    /// are placed. Use \c halign for layout alignment.
    [[nodiscard]]
    inline auto text_align(text_alignment value)
    {
        return _impl::make_modifier([value](node_data &data) { data.text_align = value; });
    }


    [[nodiscard]]
    inline auto background(color value)
    {
        return _impl::make_modifier([value](node_data &data) { data.visual.background = value; });
    }

    [[nodiscard]]
    inline auto foreground(color value)
    {
        return _impl::make_modifier([value](node_data &data) { data.visual.foreground = value; });
    }

    [[nodiscard]]
    inline auto text_color(color value)
    { return foreground(value); }

    [[nodiscard]]
    inline auto border(color value, float width = 1.F)
    {
        return _impl::make_modifier(
            [value, width](node_data &data)
            {
                data.visual.border       = value;
                data.visual.border_width = width;
            });
    }

    [[nodiscard]]
    inline auto border_width(float width)
    {
        return _impl::make_modifier([width](node_data &data) { data.visual.border_width = width; });
    }


    /// Sets the corner radius in logical pixels. Values are clamped to zero.
    [[nodiscard]]
    inline auto radius(float value)
    {
        return _impl::make_modifier(
            [value](node_data &data)
            { data.visual.corner_radius = std::isfinite(value) ? std::max(0.F, value) : 0.F; });
    }

    [[nodiscard]]
    inline auto corner_radius(float value)
    { return radius(value); }


    [[nodiscard]]
    inline auto on_click(std::string action)
    {
        return _impl::make_modifier([action = std::move(action)](node_data &data)
                                    { data.action = action; });
    }


    /// Registers a keyboard shortcut that is active while this node's subtree
    /// is visible. The deepest matching binding in the tree wins.
    /// \param chord The key and exact modifier mask.
    /// \param action The action reported by the resulting \c key_down event.
    [[nodiscard]]
    inline auto on_shortcut(key_chord chord, std::string action)
    {
        chord.modifiers = shortcut_modifiers(chord.modifiers);
        return _impl::make_modifier(
            [chord, action = std::move(action)](node_data &data)
            {
                if (chord.key == 0)
                {
                    data.shortcut_error = "a shortcut needs a key";
                    return;
                }

                data.shortcuts.push_back({ chord, action });
            });
    }


    /// Registers a keyboard shortcut from text such as \c "Ctrl+Shift+S" or
    /// \c "F5". An invalid chord is reported when the widget tree is
    /// finalized.
    /// \param chord The shortcut text.
    /// \param action The action reported by the resulting \c key_down event.
    [[nodiscard]]
    inline auto on_shortcut(std::string_view chord, std::string action)
    {
        return _impl::make_modifier(
            [text = std::string { chord }, action = std::move(action)](node_data &data)
            {
                const auto parsed = parse_key_chord(text);
                if (!parsed)
                {
                    data.shortcut_error = "invalid shortcut \"" + text + "\"";
                    return;
                }

                auto value      = *parsed;
                value.modifiers = shortcut_modifiers(value.modifiers);
                data.shortcuts.push_back({ value, action });
            });
    }


    /// Registers a keyboard shortcut from a key code and modifier mask.
    /// \param key The SDL key code.
    /// \param modifiers The SDL modifier mask.
    /// \param action The action reported by the resulting \c key_down event.
    /// \param repeat Whether the shortcut also fires while the key repeats.
    [[nodiscard]]
    inline auto
    on_shortcut(std::uint32_t key, std::uint16_t modifiers, std::string action, bool repeat = false)
    { return on_shortcut(key_chord { key, modifiers, repeat }, std::move(action)); }

    [[nodiscard]]
    inline auto visible(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.visible = value; });
    }


    /// Takes a node out of its parent's flow. \c anchor_at selects the parent
    /// corner or edge, and \c placement adds an offset from it.
    [[nodiscard]]
    inline auto floating(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.floating = value; });
    }

    /// Positions a floating node against an edge or corner of its parent's
    /// content box.
    [[nodiscard]]
    inline auto anchor_at(anchor_point value)
    {
        return _impl::make_modifier([value](node_data &data) { data.placement_anchor = value; });
    }

    [[nodiscard]]
    inline auto placement(math::vec2 value)
    {
        return _impl::make_modifier([value](node_data &data) { data.placement = value; });
    }

    [[nodiscard]]
    inline auto placement(float x, float y)
    { return placement(math::vec2 { x, y }); }

    [[nodiscard]]
    inline auto offset(float x, float y)
    { return placement(x, y); }

    /// Controls paint and hit-test order among floating siblings. Higher values
    /// are painted later and tested first.
    [[nodiscard]]
    inline auto z_index(int value)
    {
        return _impl::make_modifier([value](node_data &data) { data.z_index = value; });
    }

    /// A readable alias for \c z_index.
    [[nodiscard]]
    inline auto stacking(int value)
    { return z_index(value); }


    [[nodiscard]]
    inline auto clip(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.clip_children = value; });
    }

    [[nodiscard]]
    inline auto clip_children(bool value = true)
    { return clip(value); }


    /// Makes a clipped node respond to wheel scrolling. The runtime clamps the
    /// offset to the measured content bounds.
    [[nodiscard]]
    inline auto scrollable(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.scrollable = value; });
    }


    /// Shows or hides the proportional scrollbar for a scrollable node.
    [[nodiscard]]
    inline auto scrollbar(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.show_scrollbar = value; });
    }


    /// Scrolls the nearest scrollable ancestors when this node gains focus.
    [[nodiscard]]
    inline auto ensure_visible(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.reveal_on_focus = value; });
    }


    [[nodiscard]]
    inline auto disabled(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.disabled = value; });
    }


    [[nodiscard]]
    inline auto control(control_kind value)
    {
        return _impl::make_modifier([value](node_data &data) { data.control = value; });
    }

    [[nodiscard]]
    inline auto tone_of(tone value)
    {
        return _impl::make_modifier([value](node_data &data) { data.tint = value; });
    }

    [[nodiscard]]
    inline auto variant(button_variant value)
    {
        return _impl::make_modifier([value](node_data &data) { data.variant = value; });
    }

    [[nodiscard]]
    inline auto focusable(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.focusable = value; });
    }


    /// Requests focus when nothing else is focused and when this node's modal
    /// opens. A non-focusable node focuses its first focusable descendant.
    [[nodiscard]]
    inline auto autofocus(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.autofocus = value; });
    }

    [[nodiscard]]
    inline auto checked(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.checked = value; });
    }


    /// Marks a list row, tree row, or other widget as selected. Selected
    /// widgets paint the theme's selection color behind their content.
    [[nodiscard]]
    inline auto selected(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.selected = value; });
    }


    /// Enables runtime-managed multi-selection on a list, table, or tree
    /// container. Shift-click selects a range, Ctrl/Cmd-click toggles one row,
    /// and the runtime keeps the selection set between view rebuilds. Rows
    /// marked \c selected seed the initial selection.
    [[nodiscard]]
    inline auto multi_select(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.multi_select = value; });
    }


    /// Sets the indentation depth of a tree row. Values are clamped to zero.
    /// The content inset follows the depth so labels stay in the same column
    /// as the disclosure chevron.
    [[nodiscard]]
    inline auto depth(int value)
    {
        return _impl::make_modifier(
            [value](node_data &data)
            {
                const auto next   = std::max(0, value);
                const auto delta  = static_cast<float>(next - data.tree_depth) * tree_indent_width;
                data.padding.left = std::max(0.F, data.padding.left + delta);
                data.tree_depth   = next;
            });
    }


    /// Shows or hides the children of a tree row.
    [[nodiscard]]
    inline auto expanded(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.tree_expanded = value; });
    }


    /// Declares that a tree row has children, even while they are collapsed.
    [[nodiscard]]
    inline auto has_children(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.tree_has_children = value; });
    }


    /// Sets the action reported when a tree row is expanded or collapsed. When
    /// empty, the row's normal action is used.
    [[nodiscard]]
    inline auto on_toggle(std::string action)
    {
        return _impl::make_modifier([action = std::move(action)](node_data &data)
                                    { data.tree_toggle_action = action; });
    }

    [[nodiscard]]
    inline auto control_value(float value)
    {
        return _impl::make_modifier(
            [value](node_data &data)
            { data.control_value = std::isfinite(value) ? std::clamp(value, 0.F, 1.F) : 0.F; });
    }

    [[nodiscard]]
    inline auto placeholder(std::string value)
    {
        return _impl::make_modifier([value = std::move(value)](node_data &data)
                                    { data.placeholder = value; });
    }


    /// Shows a floating tooltip after the pointer rests on the widget or one
    /// of its descendants.
    [[nodiscard]]
    inline auto tooltip(std::string text)
    {
        return _impl::make_modifier([text = std::move(text)](node_data &data)
                                    { data.tooltip_text = text; });
    }


    /// Attaches a menu that opens on secondary click. The runtime places the
    /// menu at the pointer, clamps it to the window, traps focus while it is
    /// open, and dismisses it on Escape, an outside click, window focus loss,
    /// an item action, or when the attached widget leaves the view. The menu
    /// may contain any widgets. Nested submenus are not supported, and a
    /// second attachment replaces the first.
    /// \param menu_widget The menu panel, usually built with \c menu and
    /// \c menu_item.
    template <_impl::widget_like W>
    [[nodiscard]]
    auto context_menu(W &&menu_widget)
    {
        return _impl::make_modifier(
            [menu = _impl::take_data(std::forward<W>(menu_widget))](node_data &data)
            {
                data.context_menus.clear();
                data.context_menus.push_back(menu);
            });
    }


    /// Fills the parent's content box. Full-window overlays use this to cover
    /// the window and anchor their contents.
    [[nodiscard]]
    inline auto backdrop(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.backdrop = value; });
    }


    /// Limits Tab traversal to this subtree while focus is inside it.
    [[nodiscard]]
    inline auto focus_scope(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.focus_scope = value; });
    }


    /// Treats this subtree as one Tab stop. Arrow keys move focus between its
    /// focusable descendants, Home and End jump to the first and last member,
    /// and Tab returns to the member that was focused last.
    [[nodiscard]]
    inline auto focus_group(bool value = true)
    {
        return _impl::make_modifier([value](node_data &data) { data.focus_group = value; });
    }


    /// Marks a node as modal: focus enters it and Escape dispatches \p action.
    [[nodiscard]]
    inline auto modal(std::string cancel_action = {})
    {
        return _impl::make_modifier(
            [action = std::move(cancel_action)](node_data &data)
            {
                data.modal         = true;
                data.focus_scope   = true;
                data.cancel_action = action;
            });
    }


    /// Sets the action dispatched when Escape is pressed while the node is the
    /// active modal.
    [[nodiscard]]
    inline auto on_cancel(std::string action)
    {
        return _impl::make_modifier([action = std::move(action)](node_data &data)
                                    { data.cancel_action = action; });
    }


    /// Resolves the fill color from a theme tone.
    [[nodiscard]]
    inline auto background_of(tone value)
    {
        return _impl::make_modifier([value](node_data &data) { data.background_tint = value; });
    }


    /// Resolves the border color from a theme tone.
    [[nodiscard]]
    inline auto border_of(tone value)
    {
        return _impl::make_modifier([value](node_data &data) { data.border_tint = value; });
    }


    /// Eases interactive feedback and explicit style changes over \p duration
    /// seconds. A zero duration makes the widget instant.
    [[nodiscard]]
    inline auto transition(float duration, easing curve = easing::ease_out)
    {
        return _impl::make_modifier(
            [duration, curve](node_data &data)
            {
                data.motion.duration = std::isfinite(duration) ? std::max(0.F, duration) : 0.F;
                data.motion.curve    = curve;
            });
    }

    [[nodiscard]]
    inline auto transition(transition_spec spec)
    {
        return _impl::make_modifier([spec](node_data &data) { data.motion = spec; });
    }

    /// Removes any inherited transition from this widget.
    [[nodiscard]]
    inline auto no_transition()
    { return transition(0.F); }
}
