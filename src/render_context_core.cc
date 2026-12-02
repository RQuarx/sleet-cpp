#include "render_context_internal.hh"


sleet::render_context::impl::impl(SDL_Renderer *sdl_renderer, widget::theme initial_theme)
    : renderer { sdl_renderer }, theme { std::move(initial_theme) }
{
}


sleet::render_context::impl::~impl()
{
    clear_text_cache();
    clear_wrap_cache();
    clear_fonts();
}

void sleet::render_context::impl::clear_text_cache() noexcept
{
    for (auto &[key, entry] : text_cache)
        if (entry.texture != nullptr) SDL_DestroyTexture(entry.texture);
    text_cache.clear();
}

void sleet::render_context::impl::clear_wrap_cache() noexcept { wrap_cache.clear(); }

void sleet::render_context::impl::clear_fonts() noexcept
{
    for (auto &[key, font] : fonts)
        if (font != nullptr) TTF_CloseFont(font);
    fonts.clear();
    family_cache.clear();
    fallback_cache.clear();
}

[[nodiscard]]
auto sleet::render_context::impl::to_physical(const rect &logical) const noexcept -> rect
{
    return {
        { logical.position.x * pixel_scale, logical.position.y * pixel_scale },
        { logical.size.x * pixel_scale,     logical.size.y * pixel_scale     },
    };
}

[[nodiscard]]
auto sleet::render_context::impl::to_physical(vec2 logical) const noexcept -> vec2
{ return { logical.x * pixel_scale, logical.y * pixel_scale }; }

void sleet::render_context::impl::set_pixel_scale(float scale)
{
    if (!std::isfinite(scale) or scale <= 0.F) scale = 1.F;
    if (std::abs(scale - pixel_scale) < 0.0001F) return;

    pixel_scale = scale;
    clear_text_cache();
    clear_wrap_cache();
    clear_fonts();
}

[[nodiscard]]
auto sleet::render_context::impl::apply_viewport_clip() -> kei::result<>
{
    if (!std::isfinite(viewport.x) or !std::isfinite(viewport.y) or viewport.x <= 0.F
        or viewport.y <= 0.F)
    {
        if (!SDL_SetRenderClipRect(renderer, nullptr))
            return sleet::sdl_error { "Failed to clear the viewport clip." }.unexpected();
        return {};
    }

    const auto     physical = to_physical(rect { 0.F, 0.F, viewport.x, viewport.y });
    const SDL_Rect clip {
        .x = 0,
        .y = 0,
        .w = std::max(0, static_cast<int>(std::ceil(physical.size.x))),
        .h = std::max(0, static_cast<int>(std::ceil(physical.size.y))),
    };
    if (!SDL_SetRenderClipRect(renderer, &clip))
        return sleet::sdl_error { "Failed to set the viewport clip." }.unexpected();
    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::state_matches(
    const node_data &node, const std::optional<widget::widget_id> &id) const noexcept -> bool
{
    for (const auto *current = &node; current != nullptr; current = current->parent)
        if (id and *id == current->id) return true;
    return false;
}

[[nodiscard]]
auto sleet::render_context::impl::is_hovered(const node_data &node) const noexcept -> bool
{ return state_matches(node, hovered); }

[[nodiscard]]
auto sleet::render_context::impl::is_pressed(const node_data &node) const noexcept -> bool
{ return state_matches(node, pressed); }

[[nodiscard]]
auto sleet::render_context::impl::amounts_for(const node_data &node) const noexcept
    -> interaction_progress
{
    if (const auto cached = amounts_cache.find(node.id.view()); cached != amounts_cache.end())
        return cached->second;

    interaction_progress result;

    if (!has_progress)
    {
        if (is_hovered(node)) result.hover = 1.F;
        if (is_pressed(node)) result.press = 1.F;
        if (focused and *focused == node.id) result.focus = 1.F;
    }
    else
    {
        // Hover and press propagate from an action widget to its
        // descendants, so merge the node's own progress with its
        // ancestors'. Focus stays local to the focused widget.
        if (const auto it = progress.find(node.id); it != progress.end()) result = it->second;

        for (const auto *cursor = node.parent; cursor != nullptr; cursor = cursor->parent)
        {
            const auto it = progress.find(cursor->id);
            if (it == progress.end()) continue;

            result.hover = std::max(result.hover, it->second.hover);
            result.press = std::max(result.press, it->second.press);
        }
    }

    amounts_cache.emplace(node.id.view(), result);
    return result;
}

[[nodiscard]]
auto sleet::render_context::impl::fade(color value, float amount) noexcept -> color
{
    value.a = static_cast<std::uint8_t>(
        std::lround(static_cast<float>(value.a) * std::clamp(amount, 0.F, 1.F)));
    return value;
}

[[nodiscard]]
auto sleet::render_context::impl::blend_colors(const colors &over,
                                               const colors &under,
                                               float         amount) noexcept -> colors
{
    const auto blend = [amount](const std::optional<color> &top,
                                const std::optional<color> &bottom) -> std::optional<color>
    {
        if (!top) return bottom;
        if (!bottom) return fade(*top, amount);
        return bottom->lerp(*top, amount);
    };

    return { blend(over.bg, under.bg), blend(over.fg, under.fg) };
}

[[nodiscard]]
auto sleet::render_context::impl::is_disabled(const node_data &node) const noexcept -> bool
{
    for (const auto *current = &node; current != nullptr; current = current->parent)
        if (current->disabled) return true;
    return false;
}

[[nodiscard]]
auto sleet::render_context::impl::radius_for(const node_data &node) const noexcept -> float
{
    if (node.visual.corner_radius) return *node.visual.corner_radius;
    if (node.parent == nullptr) return 0.F;

    if (node.control == widget::control_kind::checkbox_indicator) return theme.small_radius;

    if (node.control != widget::control_kind::none or !node.action.empty() or node.focusable)
        return theme.radius;

    // Themed surfaces are real panels, not tinted primitives, so they keep
    // the control radius.
    if (node.background_tint != widget::tone::none or node.border_tint != widget::tone::none)
        return theme.radius;

    // Tinted primitives (slider segments, separators, dots) are usually
    // pieces of a larger shape, so they stay square unless the caller asks
    // for a radius explicitly.
    if (node.tint != widget::tone::none) return 0.F;
    if (node.visual.background or node.visual.border) return theme.radius;
    return 0.F;
}

[[nodiscard]]
auto sleet::render_context::impl::theme_color(widget::tone value) const noexcept
    -> std::optional<color>
{
    switch (value)
    {
    case widget::tone::none:      return std::nullopt;
    case widget::tone::base:      return theme.base.bg;
    case widget::tone::field:     return theme.field.bg;
    case widget::tone::muted:     return theme.muted;
    case widget::tone::accent:    return theme.accent;
    case widget::tone::accent_fg: return theme.accent_fg;
    case widget::tone::danger:    return theme.danger;
    case widget::tone::danger_fg: return theme.danger_fg;
    case widget::tone::border:    return theme.border;
    }

    return std::nullopt;
}

[[nodiscard]]
auto sleet::render_context::impl::active_colors(const node_data &node) const noexcept -> colors
{
    auto       result  = theme.base;
    const auto amounts = amounts_for(node);

    if (amounts.hover > 0.F) result = blend_colors(theme.hover, result, amounts.hover);
    if (amounts.press > 0.F) result = blend_colors(theme.clicked, result, amounts.press);

    return result;
}

[[nodiscard]]
auto sleet::render_context::impl::fill_logical(const rect &logical, color fill) -> kei::result<>
{ return fill_raw(renderer, to_physical(logical), fill); }

[[nodiscard]]
auto sleet::render_context::impl::draw_border(const rect &physical,
                                              float       radius,
                                              color       border,
                                              float       width) -> kei::result<>
{ return border_rounded(renderer, physical, radius, border, width); }

