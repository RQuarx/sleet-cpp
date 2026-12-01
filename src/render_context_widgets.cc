#include "render_context_internal.hh"


[[nodiscard]]
auto sleet::render_context::impl::inherited_node_foreground(const node_data &node) const noexcept
    -> std::optional<color>
{
    if (node.control == widget::control_kind::text_input
        or node.control == widget::control_kind::combo_box
        or node.control == widget::control_kind::combo_option)
        if (theme.field.fg) return theme.field.fg;

    switch (node.variant)
    {
    case widget::button_variant::primary:  return theme.accent_fg;
    case widget::button_variant::danger:   return theme.danger_fg;
    case widget::button_variant::standard:
    case widget::button_variant::ghost:    break;
    }

    switch (node.tint)
    {
    case widget::tone::accent:    return theme.accent_fg;
    case widget::tone::danger:    return theme.danger_fg;
    case widget::tone::accent_fg: return theme.accent_fg;
    case widget::tone::danger_fg: return theme.danger_fg;
    case widget::tone::muted:     return theme.muted;
    case widget::tone::none:
    case widget::tone::base:
    case widget::tone::field:
    case widget::tone::border:    break;
    }

    return std::nullopt;
}

[[nodiscard]]
auto sleet::render_context::impl::inherited_foreground(const node_data &node) const noexcept
    -> std::optional<color>
{
    for (const auto *current = &node; current != nullptr; current = current->parent)
        if (const auto inherited = inherited_node_foreground(*current)) return inherited;

    return std::nullopt;
}

[[nodiscard]]
auto sleet::render_context::impl::foreground_for(const node_data &node,
                                                 const colors    &active) const noexcept -> color
{
    if (node.visual.foreground) return *node.visual.foreground;
    if (is_disabled(node))
        return theme.disabled.fg.value_or(
            theme.muted.value_or(active.fg.value_or(color { 255, 255, 255, 255 })));
    if (const auto inherited = inherited_foreground(node)) return *inherited;

    if (node.control == widget::control_kind::text_input
        or node.control == widget::control_kind::combo_box
        or node.control == widget::control_kind::combo_option)
        if (theme.field.fg) return *theme.field.fg;

    return active.fg.value_or(color { 255, 255, 255, 255 });
}

[[nodiscard]]
auto sleet::render_context::impl::variant_background(const node_data &node) const noexcept
    -> std::optional<color>
{
    std::optional<color> result;

    switch (node.variant)
    {
    case widget::button_variant::primary:  result = theme.accent; break;
    case widget::button_variant::danger:   result = theme.danger; break;
    case widget::button_variant::ghost:
    case widget::button_variant::standard: break;
    }

    if (!result) return std::nullopt;

    // Accent and danger surfaces need their own hover/pressed feedback;
    // the generic base colors would turn them gray.
    const auto amounts = amounts_for(node);
    if (amounts.press > 0.F) *result = mix(*result, color { 0, 0, 0, 255 }, 0.18F * amounts.press);
    if (amounts.hover > 0.F)
        *result = mix(*result, color { 255, 255, 255, 255 }, 0.12F * amounts.hover);
    return result;
}

[[nodiscard]]
auto sleet::render_context::impl::control_background(const node_data &node) const noexcept
    -> std::optional<color>
{
    const auto amounts = amounts_for(node);

    switch (node.control)
    {
    case widget::control_kind::text_input:
    case widget::control_kind::combo_box:
        {
            const auto normal = theme.field.bg;
            if (theme.hover.bg and (amounts.hover > 0.F or amounts.press > 0.F))
            {
                if (!normal) return fade(*theme.hover.bg, std::max(amounts.hover, amounts.press));
                return normal->lerp(*theme.hover.bg, std::max(amounts.hover, amounts.press));
            }
            return normal;
        }
    case widget::control_kind::combo_popup: return theme.base.bg;
    case widget::control_kind::combo_option:
        {
            auto normal = theme.field.bg ? theme.field.bg : theme.base.bg;
            if (!normal) return std::nullopt;
            if (amounts.press > 0.F and theme.clicked.bg)
                normal = normal->lerp(*theme.clicked.bg, amounts.press);
            if (amounts.hover > 0.F and theme.hover.bg)
                normal = normal->lerp(*theme.hover.bg, amounts.hover);
            return normal;
        }
    case widget::control_kind::checkbox_indicator:
    case widget::control_kind::radio_indicator: return node.checked ? theme.accent : theme.field.bg;
    case widget::control_kind::slider:
    case widget::control_kind::list_view:
    case widget::control_kind::list_item:
    case widget::control_kind::tree_view:
    case widget::control_kind::tree_item:
    case widget::control_kind::none:            break;
    }

    return std::nullopt;
}

[[nodiscard]]
auto sleet::render_context::impl::enabled_background(const node_data &node,
                                                     const colors    &active) const noexcept
    -> std::optional<color>
{
    if (node.visual.background) return node.visual.background;

    // Selected rows and other selected widgets use the theme's selection
    // color as their surface, with the same hover and press feedback as
    // other interactive widgets. Selection wins over a semantic surface
    // tint so a selected table row remains visible.
    if (node.selected and theme.selection)
    {
        auto       fill    = *theme.selection;
        const auto amounts = amounts_for(node);
        if (amounts.press > 0.F)
            fill = mix(fill, color { 0, 0, 0, 255 }, 0.18F * amounts.press);
        else if (amounts.hover > 0.F)
            fill = mix(fill, color { 255, 255, 255, 255 }, 0.12F * amounts.hover);
        return fill;
    }

    // A themed surface resolves its fill against the active theme so
    // callers do not need to know concrete colors.
    if (node.background_tint != widget::tone::none) return theme_color(node.background_tint);

    // A ghost button stays transparent except while hovered or pressed.
    if (node.variant == widget::button_variant::ghost)
    {
        const auto amounts = amounts_for(node);
        if (amounts.press > 0.F and theme.clicked.bg) return fade(*theme.clicked.bg, amounts.press);
        if (amounts.hover > 0.F and theme.hover.bg) return fade(*theme.hover.bg, amounts.hover);
        return std::nullopt;
    }

    // Menu rows only paint a background while highlighted.
    if (node.control == widget::control_kind::combo_option) return control_background(node);

    if (const auto variant = variant_background(node)) return variant;
    if (const auto control = control_background(node)) return control;
    if (const auto tinted = theme_color(node.tint)) return tinted;

    if (!node.action.empty() or node.focusable) return active.bg;
    return std::nullopt;
}

[[nodiscard]]
auto sleet::render_context::impl::background_for(const node_data &node,
                                                 const colors    &active) const noexcept
    -> std::optional<color>
{
    const auto normal = enabled_background(node, active);
    if (!is_disabled(node)) return normal;

    // Recolor existing surfaces instead of adding one to every descendant;
    // otherwise a disabled container paints a box behind each label. Mute
    // toward the disabled color rather than replacing every surface with
    // it, so thumbs, tracks, and filled indicators keep their shapes.
    if (!normal) return std::nullopt;
    if (!theme.disabled.bg) return normal;
    return mix(*normal, *theme.disabled.bg, 0.6F);
}

[[nodiscard]]
auto sleet::render_context::impl::enabled_border(const node_data &node) const noexcept
    -> std::optional<color>
{
    if (node.visual.border) return node.visual.border;

    // Sliders draw their own focus ring around the thumb.
    if (node.control == widget::control_kind::slider) return std::nullopt;

    std::optional<color> normal;

    if (node.border_tint != widget::tone::none) { normal = theme_color(node.border_tint); }
    else
    {
        switch (node.control)
        {
        case widget::control_kind::text_input:
        case widget::control_kind::combo_box:
        case widget::control_kind::combo_popup:        normal = theme.border; break;
        case widget::control_kind::checkbox_indicator:
        case widget::control_kind::radio_indicator:
            normal = node.checked ? theme.accent : theme.border;
            break;
        case widget::control_kind::combo_option: break;
        case widget::control_kind::slider:
        case widget::control_kind::list_view:
        case widget::control_kind::list_item:
        case widget::control_kind::tree_view:
        case widget::control_kind::tree_item:
        case widget::control_kind::none:         break;
        }
    }

    if (!normal and node.variant != widget::button_variant::ghost and !node.action.empty())
        normal = theme.border;

    const auto focus_amount = amounts_for(node).focus;
    if (focus_amount <= 0.F or !theme.focus) return normal;

    if (!normal) return fade(*theme.focus, focus_amount);
    return normal->lerp(*theme.focus, focus_amount);
}

[[nodiscard]]
auto sleet::render_context::impl::border_for(const node_data &node) const noexcept
    -> std::optional<color>
{
    const auto normal = enabled_border(node);
    if (!is_disabled(node) or !normal) return normal;
    return theme.disabled_border.value_or(*normal);
}

[[nodiscard]]
auto sleet::render_context::impl::border_width_for(const node_data &node) const noexcept -> float
{
    const auto base   = node.visual.border_width;
    const auto amount = amounts_for(node).focus;
    return base + ((2.F - base) * amount);
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_frame(const node_data &node,
                                                  const rect      &bounds,
                                                  const colors    &active) -> kei::result<>
{
    const auto physical = to_physical(bounds);
    const auto radius   = radius_for(node) * pixel_scale;

    if (const auto background = background_for(node, active))
        if (auto res = fill_rounded(renderer, physical, radius, *background); !res) return res;

    if (const auto border = border_for(node))
        if (auto res = draw_border(physical, radius, *border, border_width_for(node) * pixel_scale);
            !res)
            return res;

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_check(const rect &physical, color stroke) -> kei::result<>
{
    const auto x = physical.position.x;
    const auto y = physical.position.y;
    const auto w = physical.size.x;
    const auto h = physical.size.y;

    if (auto res = draw_line_aa(renderer, { x + (w * 0.20F), y + (h * 0.52F) },
                                { x + (w * 0.42F), y + (h * 0.75F) }, 2.F * pixel_scale, stroke);
        !res)
        return res;

    return draw_line_aa(renderer, { x + (w * 0.42F), y + (h * 0.75F) },
                        { x + (w * 0.82F), y + (h * 0.26F) }, 2.F * pixel_scale, stroke);
}

[[nodiscard]]
auto sleet::render_context::impl::draw_indicator(const node_data &node, const rect &physical_bounds)
    -> kei::result<>
{
    if (!node.checked) return {};

    const auto stroke
        = is_disabled(node)
            ? theme.disabled.fg.value_or(
                  theme.muted.value_or(theme.accent_fg.value_or(color { 255, 255, 255, 255 })))
            : theme.accent_fg.value_or(theme.base.fg.value_or(color { 255, 255, 255, 255 }));

    switch (node.control)
    {
    case widget::control_kind::checkbox_indicator:
        return draw_check(physical_bounds.inset(sleet::math::edge_insets { 3.F * pixel_scale }),
                          stroke);
    case widget::control_kind::radio_indicator:
        {
            const auto inner
                = physical_bounds.inset(sleet::math::edge_insets { 5.F * pixel_scale });
            return fill_rounded(renderer, inner, std::min(inner.size.x, inner.size.y) / 2.F,
                                stroke);
        }
    case widget::control_kind::none:
    case widget::control_kind::text_input:
    case widget::control_kind::combo_box:
    case widget::control_kind::combo_popup:
    case widget::control_kind::combo_option:
    case widget::control_kind::slider:
    case widget::control_kind::list_view:
    case widget::control_kind::list_item:
    case widget::control_kind::tree_view:
    case widget::control_kind::tree_item:    return {};
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_combo_chevron(const node_data &node, const rect &bounds)
    -> kei::result<>
{
    const auto physical = to_physical(bounds);
    if (physical.size.x <= 0.F or physical.size.y <= 0.F) return {};

    const auto scale       = pixel_scale;
    const auto half_width  = 4.F * scale;
    const auto half_height = 2.5F * scale;
    const auto center_x    = physical.right() - (node.padding.right * scale) - half_width;
    const auto center_y    = physical.center().y;
    const auto stroke      = foreground_for(node, active_colors(node));
    const auto thickness   = 1.5F * scale;

    if (auto res = draw_line_aa(renderer, { center_x - half_width, center_y - half_height },
                                { center_x, center_y + half_height }, thickness, stroke);
        !res)
        return res;

    return draw_line_aa(renderer, { center_x, center_y + half_height },
                        { center_x + half_width, center_y - half_height }, thickness, stroke);
}

[[nodiscard]]
auto sleet::render_context::impl::draw_tree_chevron(const node_data &node, const rect &bounds)
    -> kei::result<>
{
    if (!node.tree_has_children) return {};

    const auto physical = to_physical(bounds);
    if (physical.size.x <= 0.F or physical.size.y <= 0.F) return {};

    const auto scale     = pixel_scale;
    const auto left      = physical.position.x
                         + ((widget::tree_row_inset
                             + (static_cast<float>(node.tree_depth) * widget::tree_indent_width))
                            * scale);
    const auto center_x  = left + ((widget::tree_chevron_width * scale) / 2.F);
    const auto center_y  = physical.center().y;
    const auto half      = std::min(4.F * scale, physical.size.y / 3.F);
    const auto thickness = 1.5F * scale;
    const auto stroke    = foreground_for(node, active_colors(node));

    if (node.tree_expanded)
    {
        if (auto res = draw_line_aa(renderer, { center_x - half, center_y - (half / 2.F) },
                                    { center_x, center_y + (half / 2.F) }, thickness, stroke);
            !res)
            return res;

        return draw_line_aa(renderer, { center_x, center_y + (half / 2.F) },
                            { center_x + half, center_y - (half / 2.F) }, thickness, stroke);
    }

    if (auto res = draw_line_aa(renderer, { center_x - (half / 2.F), center_y - half },
                                { center_x + (half / 2.F), center_y }, thickness, stroke);
        !res)
        return res;

    return draw_line_aa(renderer, { center_x + (half / 2.F), center_y },
                        { center_x - (half / 2.F), center_y + half }, thickness, stroke);
}

[[nodiscard]]
auto sleet::render_context::impl::slider_palette_for(const node_data &node) const -> slider_palette
{
    const auto disabled = is_disabled(node);
    const auto mute     = [&](color value)
    {
        if (!disabled or !theme.disabled.bg) return value;
        return mix(value, *theme.disabled.bg, 0.6F);
    };

    auto palette = slider_palette {};

    palette.track = mute(theme.field.bg.value_or(theme.base.bg.value_or(color { 0, 0, 0, 255 })));
    palette.fill  = mute(theme.accent.value_or(palette.track));
    palette.thumb = mute(theme.accent_fg.value_or(color { 255, 255, 255, 255 }));

    const auto amounts = amounts_for(node);
    if (!disabled and (amounts.hover > 0.F or amounts.press > 0.F))
    {
        if (theme.hover.bg)
            palette.track = mix(palette.track, *theme.hover.bg, 0.5F * amounts.hover);
        palette.fill = mix(palette.fill, color { 255, 255, 255, 255 }, 0.08F * amounts.press);
    }

    palette.border = disabled ? theme.disabled_border.value_or(theme.border.value_or(palette.track))
                              : theme.border.value_or(palette.track);
    palette.thumb_border = disabled
                             ? theme.disabled_border.value_or(theme.border.value_or(palette.thumb))
                             : theme.border.value_or(theme.accent.value_or(palette.thumb));

    return palette;
}

[[nodiscard]]
auto sleet::render_context::impl::draw_slider_track(const node_data      &node,
                                                    const rect           &physical,
                                                    const slider_palette &palette,
                                                    float                 scale) -> kei::result<>
{
    const auto track_height = std::min(widget::slider_track_height * scale, physical.size.y);
    const auto center_y     = physical.center().y;
    const auto track        = rect {
        physical.position.x,
        center_y - (track_height / 2.F),
        physical.size.x,
        track_height,
    };

    if (auto res = fill_rounded(renderer, track, track_height / 2.F, palette.track); !res)
        return res;

    const auto thumb_radius = std::min(widget::slider_thumb_radius * scale,
                                       std::min(physical.size.x, physical.size.y) / 2.F);
    const auto travel       = std::max(0.F, physical.size.x - (2.F * thumb_radius));
    const auto value
        = std::isfinite(node.control_value) ? std::clamp(node.control_value, 0.F, 1.F) : 0.F;
    const auto thumb_center = physical.position.x + thumb_radius + (value * travel);
    const auto fill_width   = thumb_center - physical.position.x;

    if (fill_width > 0.F)
        if (auto res = fill_rounded(
                renderer, rect { physical.position.x, track.position.y, fill_width, track_height },
                track_height / 2.F, palette.fill);
            !res)
            return res;

    if (theme.border)
        if (auto res = border_rounded(renderer, track, track_height / 2.F, palette.border,
                                      std::max(1.F, scale));
            !res)
            return res;

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_slider_thumb(const node_data            &node,
                                                    const rect                 &physical,
                                                    const slider_palette       &palette,
                                                    float                       scale,
                                                    const interaction_progress &amounts)
    -> kei::result<>
{
    const auto center_y     = physical.center().y;
    const auto thumb_radius = std::min(widget::slider_thumb_radius * scale,
                                       std::min(physical.size.x, physical.size.y) / 2.F);
    const auto travel       = std::max(0.F, physical.size.x - (2.F * thumb_radius));
    const auto value
        = std::isfinite(node.control_value) ? std::clamp(node.control_value, 0.F, 1.F) : 0.F;
    const auto thumb_center = physical.position.x + thumb_radius + (value * travel);

    const auto thumb = rect {
        thumb_center - thumb_radius,
        center_y - thumb_radius,
        thumb_radius * 2.F,
        thumb_radius * 2.F,
    };

    if (auto res = fill_rounded(renderer, thumb, thumb_radius, palette.thumb); !res) return res;
    if (auto res
        = border_rounded(renderer, thumb, thumb_radius, palette.thumb_border, std::max(1.F, scale));
        !res)
        return res;

    if (!is_disabled(node) and amounts.focus > 0.F)
    {
        const auto ring       = thumb.inset(sleet::math::edge_insets { -2.F * scale });
        const auto ring_color = fade(theme.focus.value_or(palette.fill), amounts.focus);
        if (auto res
            = border_rounded(renderer, ring, thumb_radius + (2.F * scale), ring_color, 2.F * scale);
            !res)
            return res;
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_slider(const node_data &node, const rect &bounds)
    -> kei::result<>
{
    const auto physical = to_physical(bounds);
    if (physical.size.x <= 0.F or physical.size.y <= 0.F) return {};

    const auto palette = slider_palette_for(node);
    const auto amounts = amounts_for(node);

    if (auto res = draw_slider_track(node, physical, palette, pixel_scale); !res) return res;
    return draw_slider_thumb(node, physical, palette, pixel_scale, amounts);
}

[[nodiscard]]
auto sleet::render_context::impl::draw_scrollbars(const node_data &node, const rect &bounds)
    -> kei::result<>
{
    if (!node.scrollable or !node.show_scrollbar) return {};

    const auto it = scrolls.find(node.id);
    if (it == scrolls.end()) return {};

    const auto &metrics = it->second;
    if (metrics.max.x <= 0.F and metrics.max.y <= 0.F) return {};

    const auto scale = pixel_scale;

    // Scrollbar geometry is shared with the runtime so clicks, drags, and
    // painted thumbs always agree.
    const auto bars = widget::scrollbar_layout_for(bounds, metrics);
    if (!bars.vertical.visible and !bars.horizontal.visible) return {};

    const auto track_color
        = theme.scrollbar_track.value_or(theme.field.bg.value_or(color { 0, 0, 0, 120 }));
    const auto thumb_color
        = theme.scrollbar_thumb.value_or(theme.border.value_or(color { 255, 255, 255, 90 }));
    const auto radius = widget::scrollbar_thickness * scale / 2.F;

    if (bars.vertical.visible)
    {
        const auto track = to_physical(bars.vertical.track);
        const auto thumb = to_physical(bars.vertical.thumb);

        if (auto res = fill_rounded(renderer, track, radius, track_color); !res) return res;
        if (auto res = fill_rounded(renderer, thumb, radius, thumb_color); !res) return res;
    }

    if (bars.horizontal.visible)
    {
        const auto track = to_physical(bars.horizontal.track);
        const auto thumb = to_physical(bars.horizontal.thumb);

        if (auto res = fill_rounded(renderer, track, radius, track_color); !res) return res;
        if (auto res = fill_rounded(renderer, thumb, radius, thumb_color); !res) return res;
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_tooltip() -> kei::result<>
{
    if (tooltip_text.empty() or !tooltip_anchor) return {};

    auto spec = font_spec {};
    spec.role = font_role::caption;
    auto font = get_font_covering(spec, tooltip_text);
    if (!font) return std::move(font.error()).unexpected();

    const auto bg = theme.toast_bg.value_or(theme.field.bg.value_or(color { 0, 0, 0, 235 }));
    const auto fg = theme.toast_fg.value_or(theme.base.fg.value_or(color { 255, 255, 255, 255 }));
    const auto border = theme.border.value_or(fg);

    auto entry = get_text_texture(tooltip_text, *font, fg);
    if (!entry) return std::move(entry.error()).unexpected();

    const auto scale     = pixel_scale;
    const auto text_size = vec2 { (*entry)->size.x / scale, (*entry)->size.y / scale };
    const auto bubble    = vec2 { text_size.x + 16.F, text_size.y + 10.F };
    const auto anchor    = *tooltip_anchor;
    const auto max_x     = std::max(4.F, viewport.x - bubble.x - 4.F);

    auto x = std::clamp(anchor.center().x - (bubble.x / 2.F), 4.F, max_x);
    auto y = anchor.bottom() + 6.F;

    if (y + bubble.y > viewport.y - 4.F) y = anchor.position.y - bubble.y - 6.F;
    if (y < 4.F)
        y = std::clamp(anchor.bottom() + 6.F, 4.F, std::max(4.F, viewport.y - bubble.y - 4.F));

    const auto physical = to_physical(rect { x, y, bubble.x, bubble.y });
    const auto radius   = 5.F * scale;

    if (auto res = fill_rounded(renderer, physical, radius, bg); !res) return res;
    if (auto res = draw_border(physical, radius, border, std::max(1.F, scale)); !res) return res;

    const SDL_FRect destination {
        std::round((x + 8.F) * scale),
        std::round((y + ((bubble.y - text_size.y) / 2.F)) * scale),
        (*entry)->size.x,
        (*entry)->size.y,
    };

    if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
        return sleet::sdl_error { "Failed to draw the tooltip." }.unexpected();

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_toasts() -> kei::result<>
{
    if (toasts.empty()) return {};

    const auto bg = theme.toast_bg.value_or(theme.field.bg.value_or(color { 0, 0, 0, 235 }));
    const auto fg = theme.toast_fg.value_or(theme.base.fg.value_or(color { 255, 255, 255, 255 }));
    const auto accent = theme.accent.value_or(fg);
    const auto border = theme.border.value_or(fg);
    const auto scale  = pixel_scale;

    auto y = viewport.y - 16.F;

    for (auto it = toasts.rbegin(); it != toasts.rend(); ++it)
    {
        const auto opacity = std::clamp(it->opacity, 0.F, 1.F);
        if (opacity <= 0.001F or it->text.empty()) continue;

        auto font = get_font_covering(font_spec {}, it->text);
        if (!font) return std::move(font.error()).unexpected();

        auto entry = get_text_texture(it->text, *font, fg);
        if (!entry) return std::move(entry.error()).unexpected();

        const auto text_size = vec2 { (*entry)->size.x / scale, (*entry)->size.y / scale };
        const auto width
            = std::min(std::max(180.F, text_size.x + 40.F), std::max(180.F, viewport.x - 32.F));
        const auto height = std::max(44.F, text_size.y + 20.F);

        y -= height;

        const auto x      = viewport.x - 16.F - width;
        const auto draw_y = y + it->offset;

        if (auto res = fill_rounded(renderer, to_physical(rect { x, draw_y, width, height }),
                                    (6.F * scale), fade(bg, opacity));
            !res)
            return res;

        if (auto res = fill_rounded(renderer, to_physical(rect { x, draw_y, 4.F, height }),
                                    (2.F * scale), fade(accent, opacity));
            !res)
            return res;

        if (auto res = draw_border(to_physical(rect { x, draw_y, width, height }), (6.F * scale),
                                   fade(border, opacity), std::max(1.F, scale));
            !res)
            return res;

        const SDL_FRect destination {
            std::round((x + 18.F) * scale),
            std::round((draw_y + ((height - text_size.y) / 2.F)) * scale),
            (*entry)->size.x,
            (*entry)->size.y,
        };

        (void)SDL_SetTextureAlphaMod((*entry)->texture,
                                     static_cast<std::uint8_t>(std::lround(opacity * 255.F)));
        const auto drawn = SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination);
        (void)SDL_SetTextureAlphaMod((*entry)->texture, 255);

        if (!drawn) return sleet::sdl_error { "Failed to draw a toast." }.unexpected();

        y -= 8.F;
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_bar_divider(const node_data             &node,
                                                   const widget::layout_result &layout)
    -> kei::result<>
{
    const auto divider = widget::bar_divider_rect(node, layout);
    if (!divider) return {};

    const auto tint = theme.border.value_or(color { 70, 78, 90, 220 });

    if (node.bar_vertical)
    {
        const auto line
            = rect { divider->position.x, divider->position.y + std::floor(divider->size.y / 2.F),
                     divider->size.x, 1.F };
        return fill_raw(renderer, to_physical(line), tint);
    }

    const auto line = rect { divider->position.x + std::floor(divider->size.x / 2.F),
                             divider->position.y, 1.F, divider->size.y };
    return fill_raw(renderer, to_physical(line), tint);
}

[[nodiscard]]
auto sleet::render_context::impl::draw_node_control(const node_data &node,
                                                    const rect      &bounds,
                                                    const rect      &physical) -> kei::result<>
{
    if (node.control == widget::control_kind::checkbox_indicator
        or node.control == widget::control_kind::radio_indicator)
        if (auto res = draw_indicator(node, physical); !res) return res;

    if (node.control == widget::control_kind::slider)
        if (auto res = draw_slider(node, bounds); !res) return res;

    if (node.control == widget::control_kind::combo_box)
        if (auto res = draw_combo_chevron(node, bounds); !res) return res;

    if (node.control == widget::control_kind::tree_item)
        if (auto res = draw_tree_chevron(node, bounds); !res) return res;

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_node(const node_data             &node,
                                            const widget::layout_result &layout) -> kei::result<>
{
    if (!node.visible) return {};

    const auto *bounds = layout.find(node.id);
    if (bounds == nullptr)
        return sleet::error { "No layout rectangle for widget \"{}\".", node.id.view() }
            .unexpected();

    if (node.is_text()) return draw_text(node, *bounds);

    const auto active   = active_colors(node);
    const auto physical = to_physical(*bounds);
    const auto radius   = radius_for(node) * pixel_scale;

    if (node.backdrop)
        if (const auto scrim = theme.scrim)
            if (auto res = fill_rounded(renderer, physical, radius, *scrim); !res) return res;

    if (const auto background = background_for(node, active))
        if (auto res = fill_rounded(renderer, physical, radius, *background); !res) return res;

    if (const auto border = border_for(node))
        if (auto res = draw_border(physical, radius, *border, border_width_for(node) * pixel_scale);
            !res)
            return res;

    if (node.is_bar())
        if (auto res = draw_bar_divider(node, layout); !res) return res;

    if (auto res = draw_node_control(node, *bounds, physical); !res) return res;

    auto clip = std::optional<text_clip> {};
    if (node.clip_children)
    {
        auto entered = enter_text_clip(*bounds);
        if (!entered) return std::move(entered.error()).unexpected();
        if (!*entered) return {};
        clip = **entered;
    }

    for (const auto &child : node.children)
    {
        if (child.floating) continue;
        if (auto result = draw_node(child, layout); !result)
        {
            if (clip) (void)leave_text_clip(*clip);
            return std::move(result.error()).unexpected();
        }
    }

    if (auto res = draw_scrollbars(node, *bounds); !res)
    {
        if (clip) (void)leave_text_clip(*clip);
        return res;
    }

    if (clip)
        if (auto res = leave_text_clip(*clip); !res) return res;

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::enter_ancestor_clips(const node_data             &node,
                                                       const widget::layout_result &layout)
    -> kei::result<std::optional<std::vector<text_clip>>>
{
    auto states = std::vector<text_clip> {};

    for (auto *current = node.parent; current != nullptr; current = current->parent)
    {
        if (!current->clip_children) continue;

        const auto *bounds = layout.find(current->id);
        if (bounds == nullptr) continue;

        auto entered = enter_text_clip(*bounds);
        if (!entered) return std::move(entered.error()).unexpected();
        if (!*entered)
        {
            for (auto it = states.rbegin(); it != states.rend(); ++it)
                if (auto res = leave_text_clip(*it); !res)
                    return std::move(res.error()).unexpected();
            return std::optional<std::vector<text_clip>> {};
        }

        states.push_back(**entered);
    }

    return std::optional<std::vector<text_clip>> { std::move(states) };
}

[[nodiscard]]
auto sleet::render_context::impl::draw_floating(const node_data             &node,
                                                const widget::layout_result &layout)
    -> kei::result<>
{
    // A floating node is still part of its parent's subtree. Hide it when
    // any ancestor is hidden; layout entries alone do not carry that state.
    for (const auto *current = &node; current != nullptr; current = current->parent)
        if (!current->visible) return {};

    auto clips = enter_ancestor_clips(node, layout);
    if (!clips) return std::move(clips.error()).unexpected();
    if (!*clips) return {};

    auto result = draw_node(node, layout);

    for (auto it = (*clips)->rbegin(); it != (*clips)->rend(); ++it)
    {
        auto restored = leave_text_clip(*it);
        if (!result) continue;
        if (!restored) result = std::move(restored.error()).unexpected();
    }

    return result;
}

