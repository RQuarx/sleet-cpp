#include "render_context_internal.hh"


namespace sleet::render_detail
{
    [[nodiscard]]
    auto to_sdl_rect(const rect &value) noexcept -> SDL_Rect
    {
        return {
            .x = static_cast<int>(std::floor(value.position.x)),
            .y = static_cast<int>(std::floor(value.position.y)),
            .w = std::max(0, static_cast<int>(std::ceil(value.size.x))),
            .h = std::max(0, static_cast<int>(std::ceil(value.size.y))),
        };
    }

    [[nodiscard]]
    auto to_frect(const rect &value) noexcept -> SDL_FRect
    { return { value.position.x, value.position.y, value.size.x, value.size.y }; }

    [[nodiscard]]
    auto intersect(const SDL_Rect &lhs, const SDL_Rect &rhs) noexcept -> SDL_Rect
    {
        const int x1 = std::max(lhs.x, rhs.x);
        const int y1 = std::max(lhs.y, rhs.y);
        const int x2 = std::min(lhs.x + lhs.w, rhs.x + rhs.w);
        const int y2 = std::min(lhs.y + lhs.h, rhs.y + rhs.h);

        if (x2 <= x1 or y2 <= y1) return { .x = x1, .y = y1, .w = 0, .h = 0 };
        return { .x = x1, .y = y1, .w = x2 - x1, .h = y2 - y1 };
    }

    [[nodiscard]]
    auto control_kind_name(sleet::widget::control_kind kind) noexcept -> std::string_view
    {
        using sleet::widget::control_kind;

        switch (kind)
        {
        case control_kind::none:               return "none";
        case control_kind::text_input:         return "text_input";
        case control_kind::combo_box:          return "combo_box";
        case control_kind::combo_popup:        return "combo_popup";
        case control_kind::combo_option:       return "combo_option";
        case control_kind::slider:             return "slider";
        case control_kind::checkbox_indicator: return "checkbox_indicator";
        case control_kind::radio_indicator:    return "radio_indicator";
        case control_kind::list_view:          return "list_view";
        case control_kind::list_item:          return "list_item";
        case control_kind::tree_view:          return "tree_view";
        case control_kind::tree_item:          return "tree_item";
        }

        return "none";
    }

    [[nodiscard]]
    auto control_tag_name(sleet::widget::control_kind kind) noexcept -> std::string_view
    {
        using sleet::widget::control_kind;

        switch (kind)
        {
        case control_kind::none:               return "none";
        case control_kind::text_input:         return "input";
        case control_kind::combo_box:          return "select";
        case control_kind::combo_popup:        return "popup";
        case control_kind::combo_option:       return "option";
        case control_kind::slider:             return "slider";
        case control_kind::checkbox_indicator: return "checkbox";
        case control_kind::radio_indicator:    return "radio";
        case control_kind::list_view:          return "list";
        case control_kind::list_item:          return "item";
        case control_kind::tree_view:          return "tree";
        case control_kind::tree_item:          return "tree-item";
        }

        return "none";
    }

    [[nodiscard]]
    auto ellipsize(std::string_view text, std::size_t max_bytes) -> std::string
    {
        if (text.size() <= max_bytes) return std::string { text };

        auto end = max_bytes;
        while (end > 0 and (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U) --end;

        return std::format("{}...", text.substr(0, end));
    }

    [[nodiscard]]
    auto file_stem(std::string_view path) noexcept -> std::string_view
    {
        const auto slash = path.find_last_of("/\\");
        return slash == std::string_view::npos ? path : path.substr(slash + 1);
    }

    [[nodiscard]]
    auto node_source(const node_data &node) -> std::optional<std::string>
    {
        if (node.origin.file_name() == nullptr or node.origin.file_name()[0] == '\0')
            return std::nullopt;

        return std::format("{}:{}", file_stem(node.origin.file_name()), node.origin.line());
    }

    [[nodiscard]]
    auto node_id_is_generated(std::string_view id) noexcept -> bool
    { return id.find("::") != std::string_view::npos and id.find('@') != std::string_view::npos; }

    [[nodiscard]]
    auto node_short_label(const node_data &node) -> std::string
    {
        auto label = std::string { sleet::widget::node_kind_to_string(node.kind) };
        if (node.control != sleet::widget::control_kind::none)
            label += std::format(":{}", control_kind_name(node.control));

        const auto id = node.id.view();

        if (!node_id_is_generated(id))
            label += std::format("  #{}", id);
        else if (!node.text.empty())
            label += std::format("  \"{}\"",
                                 sleet::widget::sanitize_single_line(ellipsize(node.text, 28)));
        else if (!node.action.empty())
            label += std::format("  -> {}", node.action);
        else if (const auto source = node_source(node))
            label += std::format("  {}", *source);

        if (!node.visible) label += "  (hidden)";
        return label;
    }

    [[nodiscard]]
    auto node_row_label(const node_data &node, const rect *bounds) -> node_row_text
    {
        using sleet::widget::control_kind;

        auto       tokens = std::vector<node_row_token> {};
        const auto add    = [&tokens](std::string text, node_token_style style)
        { tokens.push_back({ std::move(text), style }); };

        add("<", node_token_style::punctuation);

        // The semantic control is a better element name than the primitive
        // box/row/column/text kind.
        if (node.control != control_kind::none)
            add(std::string { control_tag_name(node.control) }, node_token_style::control);
        else
            add(std::string { sleet::widget::node_kind_to_string(node.kind) },
                node_token_style::tag);

        const auto id = node.id.view();
        if (!node_id_is_generated(id)) add(std::format(" #{}", id), node_token_style::id);

        if (!node.text.empty())
        {
            const auto value_control = node.control == control_kind::text_input
                                    or node.control == control_kind::combo_box;
            add(value_control ? " value=" : " text=", node_token_style::attribute);
            add(std::format("\"{}\"",
                            sleet::widget::sanitize_single_line(ellipsize(node.text, 32))),
                node_token_style::string);
        }
        else if (!node.placeholder.empty())
        {
            add(" placeholder=", node_token_style::attribute);
            add(std::format("\"{}\"",
                            sleet::widget::sanitize_single_line(ellipsize(node.placeholder, 24))),
                node_token_style::string);
        }

        if (!node.action.empty())
        {
            add(" action=", node_token_style::attribute);
            add(std::format("\"{}\"", ellipsize(node.action, 24)), node_token_style::string);
        }

        // Only state that changes how the widget behaves or looks belongs in
        // the row. Structural flags stay in the details panel.
        if (!node.visible) add(" hidden", node_token_style::attribute);
        if (node.disabled) add(" disabled", node_token_style::attribute);
        if (node.floating) add(" floating", node_token_style::attribute);
        if (node.modal) add(" modal", node_token_style::attribute);
        if (node.multiline) add(" multiline", node_token_style::attribute);
        if (node.selected) add(" selected", node_token_style::attribute);
        if (node.checked) add(" checked", node_token_style::attribute);
        if (node.multi_select) add(" multi", node_token_style::attribute);

        add(">", node_token_style::punctuation);

        auto meta = std::string {};
        if (bounds != nullptr) meta = std::format("{:.0f}x{:.0f}", bounds->size.x, bounds->size.y);

        return { std::move(tokens), std::move(meta) };
    }

    [[nodiscard]]
    auto align_offset(sleet::widget::align alignment, float free_space) noexcept -> float
    {
        const auto free = std::max(0.F, free_space);

        switch (alignment)
        {
        case sleet::widget::align::start:  return 0.F;
        case sleet::widget::align::center: return free / 2.F;
        case sleet::widget::align::end:    return free;
        }

        return 0.F;
    }

    [[nodiscard]]
    auto vertex(SDL_FPoint point, color value) noexcept -> SDL_Vertex
    {
        return {
            .position = point,
            .color = { static_cast<float>(value.r) / 255.F, static_cast<float>(value.g) / 255.F,
                      static_cast<float>(value.b) / 255.F, static_cast<float>(value.a) / 255.F },
            .tex_coord = { 0.F, 0.F },
        };
    }

    [[nodiscard]]
    auto rounded_contour(const rect &bounds, float radius, float inflate) -> std::vector<SDL_FPoint>
    {
        const auto x = bounds.position.x - inflate;
        const auto y = bounds.position.y - inflate;
        const auto w = std::max(0.F, bounds.size.x + (inflate * 2.F));
        const auto h = std::max(0.F, bounds.size.y + (inflate * 2.F));
        const auto r = std::clamp(radius + inflate, 0.F, std::min(w, h) / 2.F);

        constexpr auto segments = 8;
        constexpr auto pi       = 3.14159265358979323846F;
        constexpr auto half_pi  = pi / 2.F;

        std::vector<SDL_FPoint> points;
        points.reserve(static_cast<std::size_t>(segments + 1) * 4);

        const auto arc = [&](float cx, float cy, float start, float end)
        {
            for (int i = 0; i <= segments; i++)
            {
                const auto angle
                    = start
                    + ((end - start) * static_cast<float>(i) / static_cast<float>(segments));
                points.push_back({ cx + (r * std::cos(angle)), cy + (r * std::sin(angle)) });
            }
        };

        // Screen coordinates point down, so this walks clockwise starting at
        // the left edge.
        arc(x + r, y + r, pi, pi + half_pi);
        arc(x + w - r, y + r, pi + half_pi, 2.F * pi);
        arc(x + w - r, y + h - r, 0.F, half_pi);
        arc(x + r, y + h - r, half_pi, pi);
        return points;
    }

    [[nodiscard]]
    auto render_geometry(SDL_Renderer *renderer, const std::vector<SDL_Vertex> &vertices)
        -> kei::result<>
    {
        if (vertices.empty()) return {};
        if (!SDL_RenderGeometry(renderer, nullptr, vertices.data(),
                                static_cast<int>(vertices.size()), nullptr, 0))
            return sleet::sdl_error { "Failed to draw a rounded shape." }.unexpected();
        return {};
    }

    void emit_triangle(std::vector<SDL_Vertex> &vertices,
                       SDL_FPoint               a,
                       SDL_FPoint               b,
                       SDL_FPoint               c,
                       color                    ca,
                       color                    cb,
                       color                    cc)
    {
        vertices.push_back(vertex(a, ca));
        vertices.push_back(vertex(b, cb));
        vertices.push_back(vertex(c, cc));
    }

    void emit_strip(std::vector<SDL_Vertex>       &vertices,
                    const std::vector<SDL_FPoint> &inner,
                    const std::vector<SDL_FPoint> &outer,
                    color                          inner_color,
                    color                          outer_color)
    {
        const auto count = std::min(inner.size(), outer.size());
        if (count < 2) return;

        for (std::size_t i = 0; i < count; i++)
        {
            const auto next = (i + 1) % count;
            emit_triangle(vertices, inner[i], outer[i], outer[next], inner_color, outer_color,
                          outer_color);
            emit_triangle(vertices, inner[i], outer[next], inner[next], inner_color, outer_color,
                          inner_color);
        }
    }

    [[nodiscard]]
    auto fill_raw(SDL_Renderer *renderer, const rect &bounds, color fill) -> kei::result<>
    {
        if (!SDL_SetRenderDrawColor(renderer, fill.r, fill.g, fill.b, fill.a))
            return sleet::sdl_error { "Failed to set the fill color." }.unexpected();

        const auto sdl_rect = to_frect(bounds);
        if (!SDL_RenderFillRect(renderer, &sdl_rect))
            return sleet::sdl_error { "Failed to fill a rectangle." }.unexpected();
        return {};
    }

    [[nodiscard]]
    auto fill_rounded(SDL_Renderer *renderer, const rect &bounds, float radius, color fill)
        -> kei::result<>
    {
        const auto limit = std::min(bounds.size.x, bounds.size.y) / 2.F;
        radius           = std::clamp(radius, 0.F, std::max(0.F, limit));

        if (radius <= 0.5F) return fill_raw(renderer, bounds, fill);
        if (bounds.size.x <= 0.F or bounds.size.y <= 0.F) return {};

        const auto solid  = rounded_contour(bounds, radius, -0.5F);
        const auto outer  = rounded_contour(bounds, radius, 0.5F);
        const auto center = SDL_FPoint { bounds.center().x, bounds.center().y };

        std::vector<SDL_Vertex> vertices;
        vertices.reserve((solid.size() * 3) + (solid.size() * 6));

        for (std::size_t i = 0; i < solid.size(); i++)
        {
            const auto next = (i + 1) % solid.size();
            emit_triangle(vertices, center, solid[i], solid[next], fill, fill, fill);
        }

        const auto faded = color { fill.r, fill.g, fill.b, 0 };
        emit_strip(vertices, solid, outer, fill, faded);
        return render_geometry(renderer, vertices);
    }

    [[nodiscard]]
    auto border_raw(SDL_Renderer *renderer, const rect &bounds, color border, float width)
        -> kei::result<>
    {
        const auto requested = std::isfinite(width) ? std::max(0.F, width) : 0.F;
        const auto thickness = std::min({ requested, bounds.size.x / 2.F, bounds.size.y / 2.F });
        if (thickness <= 0.F) return {};

        if (!SDL_SetRenderDrawColor(renderer, border.r, border.g, border.b, border.a))
            return sleet::sdl_error { "Failed to set the border color." }.unexpected();

        const SDL_FRect edges[] {
            { bounds.position.x, bounds.position.y, bounds.size.x, thickness },
            { bounds.position.x, bounds.position.y + bounds.size.y - thickness, bounds.size.x,
             thickness },
            { bounds.position.x, bounds.position.y + thickness, thickness,
             std::max(0.F, bounds.size.y - (thickness * 2.F)) },
            { bounds.position.x + bounds.size.x - thickness, bounds.position.y + thickness,
             thickness, std::max(0.F, bounds.size.y - (thickness * 2.F)) },
        };

        for (const auto &edge : edges)
            if (!SDL_RenderFillRect(renderer, &edge))
                return sleet::sdl_error { "Failed to draw a border edge." }.unexpected();
        return {};
    }

    [[nodiscard]]
    auto border_rounded(
        SDL_Renderer *renderer, const rect &bounds, float radius, color border, float width)
        -> kei::result<>
    {
        const auto limit = std::min(bounds.size.x, bounds.size.y) / 2.F;
        radius           = std::clamp(radius, 0.F, std::max(0.F, limit));
        if (radius <= 0.5F) return border_raw(renderer, bounds, border, width);

        const auto requested = std::isfinite(width) ? std::max(0.F, width) : 0.F;
        const auto thickness = std::min({ requested, bounds.size.x / 2.F, bounds.size.y / 2.F });
        if (thickness <= 0.F) return {};

        const auto inner_bounds = bounds.inset(sleet::math::edge_insets { thickness });
        const auto inner_radius = std::max(0.F, radius - thickness);

        const auto outer_fade  = rounded_contour(bounds, radius, 0.5F);
        const auto outer_solid = rounded_contour(bounds, radius, -0.5F);
        const auto inner_solid = rounded_contour(inner_bounds, inner_radius, 0.5F);
        const auto inner_fade  = rounded_contour(inner_bounds, inner_radius, -0.5F);

        const auto clear = color { border.r, border.g, border.b, 0 };

        std::vector<SDL_Vertex> vertices;
        vertices.reserve(outer_fade.size() * 18);

        emit_strip(vertices, outer_solid, outer_fade, border, clear);
        emit_strip(vertices, outer_solid, inner_solid, border, border);
        emit_strip(vertices, inner_solid, inner_fade, border, clear);
        return render_geometry(renderer, vertices);
    }

    [[nodiscard]]
    auto draw_line_aa(SDL_Renderer *renderer, vec2 from, vec2 to, float thickness, color stroke)
        -> kei::result<>
    {
        const auto dx     = to.x - from.x;
        const auto dy     = to.y - from.y;
        const auto length = std::sqrt((dx * dx) + (dy * dy));
        if (length <= 0.0001F) return {};

        const auto nx    = -dy / length;
        const auto ny    = dx / length;
        const auto half  = std::max(0.5F, thickness / 2.F);
        const auto inner = std::max(0.F, half - 0.5F);
        const auto outer = half + 0.5F;

        const auto at = [&](vec2 point, float offset)
        { return SDL_FPoint { point.x + (nx * offset), point.y + (ny * offset) }; };

        const std::vector<SDL_FPoint> inner_contour { at(from, inner), at(to, inner),
                                                      at(to, -inner), at(from, -inner) };
        const std::vector<SDL_FPoint> outer_contour { at(from, outer), at(to, outer),
                                                      at(to, -outer), at(from, -outer) };

        const auto              clear = color { stroke.r, stroke.g, stroke.b, 0 };
        std::vector<SDL_Vertex> vertices;
        vertices.reserve(30);

        // Fill the core of the line first, then feather both edges. Drawing
        // only the inner/outer strips would leave the center transparent.
        emit_triangle(vertices, inner_contour[0], inner_contour[1], inner_contour[2], stroke,
                      stroke, stroke);
        emit_triangle(vertices, inner_contour[0], inner_contour[2], inner_contour[3], stroke,
                      stroke, stroke);
        emit_strip(vertices, inner_contour, outer_contour, stroke, clear);
        return render_geometry(renderer, vertices);
    }
}
