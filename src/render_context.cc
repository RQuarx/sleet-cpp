#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <SDL3/SDL_keycode.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <utf8.h>

#include "font_backend.hh"
#include "sleet/render_context.hh"
#include "sleet/text/wrap.hh"
#include "sleet/widget/modifier.hh"
#include "sleet/widgets.hh"


namespace
{
    using sleet::color;
    using sleet::math::rect;
    using sleet::math::vec2;
    using sleet::widget::colors;
    using sleet::widget::font_role;
    using sleet::widget::font_spec;
    using sleet::widget::font_weight;
    using sleet::widget::node_data;
    using sleet::widget::text_alignment;
    using sleet::widget::text_wrap_mode;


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


    constexpr auto inspector_row_indent       = 13.F;
    constexpr auto inspector_disclosure_width = 14.F;
    constexpr auto inspector_panel_id         = "sleet.inspector.panel";
    constexpr auto inspector_tree_id          = "sleet.inspector.tree";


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


    /// Shortens a UTF-8 string without splitting a code point.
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


    /// A token in a browser-style tree row. The style selects a syntax color.
    enum class node_token_style : std::uint8_t
    {
        punctuation,
        tag,
        control,
        id,
        attribute,
        string,
    };


    struct node_row_token
    {
        std::string      text;
        node_token_style style = node_token_style::punctuation;
    };


    /// A browser-devtools-style row: a syntax-highlighted tag plus a compact
    /// size suffix. Full metadata stays in the details panel.
    struct node_row_text
    {
        std::vector<node_row_token> primary;
        std::string                 meta;
    };


    /// A compact tree label: kind, control, and either an explicit id, the
    /// node text, its action, or the source location for generated ids.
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


    struct font_key
    {
        std::string        path;
        int                index = 0;
        int                size  = 16;
        TTF_FontStyleFlags flags = TTF_STYLE_NORMAL;

        [[nodiscard]] friend auto operator==(font_key, font_key) noexcept -> bool = default;
    };


    [[nodiscard]]
    auto hash_mix(std::size_t seed, std::size_t value) noexcept -> std::size_t
    { return seed ^ (value + 0x9E3779B9U + (seed << 6U) + (seed >> 2U)); }


    struct font_key_hash
    {
        [[nodiscard]]
        auto operator()(const font_key &key) const noexcept -> std::size_t
        {
            auto seed = std::hash<std::string> {}(key.path);
            seed      = hash_mix(seed, std::hash<int> {}(key.index));
            seed      = hash_mix(seed, std::hash<int> {}(key.size));
            seed      = hash_mix(seed, std::hash<TTF_FontStyleFlags> {}(key.flags));
            return seed;
        }
    };


    struct family_key
    {
        std::string family;
        int         weight = 400;
        bool        italic = false;

        [[nodiscard]] friend auto operator==(family_key, family_key) noexcept -> bool = default;
    };


    struct family_key_hash
    {
        [[nodiscard]]
        auto operator()(const family_key &key) const noexcept -> std::size_t
        {
            auto seed = std::hash<std::string> {}(key.family);
            seed      = hash_mix(seed, std::hash<int> {}(key.weight));
            seed      = hash_mix(seed, std::hash<bool> {}(key.italic));
            return seed;
        }
    };


    struct fallback_key
    {
        std::string                family;
        int                        weight = 400;
        bool                       italic = false;
        std::vector<std::uint32_t> code_points;

        [[nodiscard]] friend auto operator==(fallback_key, fallback_key) noexcept -> bool = default;
    };


    struct fallback_key_hash
    {
        [[nodiscard]]
        auto operator()(const fallback_key &key) const noexcept -> std::size_t
        {
            auto seed = std::hash<std::string> {}(key.family);
            seed      = hash_mix(seed, std::hash<int> {}(key.weight));
            seed      = hash_mix(seed, std::hash<bool> {}(key.italic));
            for (const auto code_point : key.code_points)
                seed = hash_mix(seed, std::hash<std::uint32_t> {}(code_point));
            return seed;
        }
    };


    using family_cache_map = std::
        unordered_map<family_key, std::optional<sleet::font_backend::match>, family_key_hash>;
    using fallback_cache_map = std::
        unordered_map<fallback_key, std::optional<sleet::font_backend::match>, fallback_key_hash>;


    struct text_key
    {
        std::string text;
        TTF_Font   *font = nullptr;
        color       fg {};
    };


    /// A non-owning lookup key, so cache hits do not copy the line.
    struct text_key_view
    {
        std::string_view text;
        TTF_Font        *font = nullptr;
        color            fg {};
    };


    [[nodiscard]]
    constexpr auto packed_color(color value) noexcept -> std::uint32_t
    {
        return (static_cast<std::uint32_t>(value.r) << 24U)
             | (static_cast<std::uint32_t>(value.g) << 16U)
             | (static_cast<std::uint32_t>(value.b) << 8U) | static_cast<std::uint32_t>(value.a);
    }


    struct text_key_less
    {
        using is_transparent = void;

        template <typename Lhs, typename Rhs>
        [[nodiscard]]
        auto operator()(const Lhs &lhs, const Rhs &rhs) const noexcept -> bool
        {
            const auto order = std::string_view { lhs.text }.compare(rhs.text);
            if (order != 0) return order < 0;
            if (lhs.font != rhs.font) return std::less<const TTF_Font *> {}(lhs.font, rhs.font);
            return packed_color(lhs.fg) < packed_color(rhs.fg);
        }
    };


    struct text_entry
    {
        SDL_Texture *texture = nullptr;
        vec2         size {};
        std::size_t  last_used = 0;
    };


    struct wrap_key
    {
        std::string    text;
        TTF_Font      *font = nullptr;
        text_wrap_mode wrap = text_wrap_mode::wrap;

        /// Negative means "no width limit". Real limits are clamped to >= 0.
        float width_limit = -1.F;

        /// Editors append an empty line after a trailing newline so the caret
        /// has a line to sit on. Labels do not, so the variants stay separate.
        bool trailing_line = false;

        /// Missing glyphs are measured with a fallback face chosen from these
        /// inputs, so specs that share a primary face can still produce
        /// different line widths.
        std::string fallback_family;
        int         fallback_weight = 400;
        bool        fallback_italic = false;
    };


    struct wrap_key_view
    {
        std::string_view text;
        TTF_Font        *font          = nullptr;
        text_wrap_mode   wrap          = text_wrap_mode::wrap;
        float            width_limit   = -1.F;
        bool             trailing_line = false;
        std::string_view fallback_family;
        int              fallback_weight = 400;
        bool             fallback_italic = false;
    };


    struct wrap_key_less
    {
        using is_transparent = void;

        template <typename Lhs, typename Rhs>
        [[nodiscard]]
        auto operator()(const Lhs &lhs, const Rhs &rhs) const noexcept -> bool
        {
            if (lhs.wrap != rhs.wrap)
                return static_cast<int>(lhs.wrap) < static_cast<int>(rhs.wrap);
            if (lhs.width_limit != rhs.width_limit) return lhs.width_limit < rhs.width_limit;
            if (lhs.trailing_line != rhs.trailing_line)
                return lhs.trailing_line < rhs.trailing_line;
            if (lhs.fallback_family != rhs.fallback_family)
                return lhs.fallback_family < rhs.fallback_family;
            if (lhs.fallback_weight != rhs.fallback_weight)
                return lhs.fallback_weight < rhs.fallback_weight;
            if (lhs.fallback_italic != rhs.fallback_italic)
                return lhs.fallback_italic < rhs.fallback_italic;
            if (lhs.font != rhs.font) return std::less<const TTF_Font *> {}(lhs.font, rhs.font);
            return std::string_view { lhs.text } < rhs.text;
        }
    };


    struct wrap_entry
    {
        /// Views into the owning \c wrap_key text. The key lives in a map, so
        /// its string stays put while the entry is cached.
        std::vector<sleet::txt::wrapped_line> lines;
        std::size_t                           last_used = 0;
    };


    [[nodiscard]]
    constexpr auto mix(color first, color second, float amount) noexcept -> color
    {
        const auto t     = std::clamp(amount, 0.F, 1.F);
        const auto blend = [t](std::uint8_t a, std::uint8_t b)
        {
            return static_cast<std::uint8_t>(std::lround(
                static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t));
        };

        return { blend(first.r, second.r), blend(first.g, second.g), blend(first.b, second.b),
                 blend(first.a, second.a) };
    }


    struct text_clip
    {
        bool     had_clip = false;
        SDL_Rect previous {};
    };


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


    /// Builds a clockwise rounded-rectangle contour. \p inflate expands the
    /// rectangle and its radius; negative values shrink both.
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
        points.reserve(4 * (segments + 1));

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


struct sleet::render_context::impl
{
    SDL_Renderer *renderer = nullptr;
    widget::theme theme;
    vec2          viewport { 0.F, 0.F };

    /// Physical pixels per logical pixel.
    float pixel_scale = 1.F;

    std::optional<widget::widget_id> hovered;
    std::optional<widget::widget_id> pressed;
    std::optional<widget::widget_id> focused;
    std::optional<widget::widget_id> editing;
    widget::text_selection           selection;

    /// Vertical scroll of the editing multiline field, and the last offset
    /// reported for every field. Keeping the per-id values lets an unfocused
    /// text area retain its scroll position.
    float                                        selection_scroll = 0.F;
    std::unordered_map<widget::widget_id, float> text_scrolls;

    /// Eased interaction progress supplied by the runtime. Empty until the
    /// runtime sets it; the renderer then falls back to binary hover/press.
    std::unordered_map<widget::widget_id, interaction_progress> progress;
    bool                                                        has_progress = false;

    /// Resolved progress for the current render pass. Several paint helpers
    /// ask for the same node, and each miss otherwise repeats the ancestor
    /// walk. The map is cleared before every frame.
    mutable std::unordered_map<widget::widget_id, interaction_progress> amounts_cache;

    std::unordered_map<widget::widget_id, widget::scroll_metrics> scrolls;

    std::string                tooltip_text;
    std::optional<math::rect>  tooltip_anchor;
    std::vector<toast_message> toasts;

    bool                             inspector_enabled = false;
    std::optional<widget::widget_id> inspector_hovered;

    /// Inspector tree interaction. The hierarchy is rebuilt from the current
    /// tree on every draw, so ids remain valid across view rebuilds.
    struct inspector_node_entry
    {
        const node_data  *node = nullptr;
        widget::widget_id id;
        widget::widget_id parent;
        int               depth        = 0;
        bool              has_children = false;
    };

    std::optional<widget::widget_id>      inspector_selected;
    std::optional<widget::widget_id>      inspector_root_id;
    std::unordered_set<widget::widget_id> inspector_collapsed;
    std::optional<widget::widget_id>      inspector_row_hovered;
    std::vector<inspector_node_entry>     inspector_hierarchy;
    std::vector<std::size_t>              inspector_visible;
    std::optional<math::rect>             inspector_panel;
    std::optional<math::rect>             inspector_tree;
    float                                 inspector_scroll           = 0.F;
    float                                 inspector_row_height       = 0.F;
    float                                 inspector_content_height   = 0.F;
    std::size_t                           inspector_first_row        = 0;
    bool                                  inspector_keyboard_focus   = false;
    bool                                  inspector_pointer_captured = false;

    std::optional<widget::widget_id> preedit_id;
    std::string                      preedit_text;
    std::size_t                      preedit_caret = 0;

    std::size_t cache_clock = 0;

    std::unordered_map<font_key, TTF_Font *, font_key_hash> fonts;
    family_cache_map                                        family_cache;
    fallback_cache_map                                      fallback_cache;
    std::map<text_key, text_entry, text_key_less>           text_cache;
    std::map<wrap_key, wrap_entry, wrap_key_less>           wrap_cache;


    impl(SDL_Renderer *sdl_renderer, widget::theme initial_theme)
        : renderer { sdl_renderer }, theme { std::move(initial_theme) }
    {
    }

    ~impl()
    {
        clear_text_cache();
        clear_wrap_cache();
        clear_fonts();
    }


    void clear_text_cache() noexcept
    {
        for (auto &[key, entry] : text_cache)
            if (entry.texture != nullptr) SDL_DestroyTexture(entry.texture);
        text_cache.clear();
    }


    void clear_wrap_cache() noexcept { wrap_cache.clear(); }


    void clear_fonts() noexcept
    {
        for (auto &[key, font] : fonts)
            if (font != nullptr) TTF_CloseFont(font);
        fonts.clear();
        family_cache.clear();
        fallback_cache.clear();
    }


    [[nodiscard]]
    auto to_physical(const rect &logical) const noexcept -> rect
    {
        return {
            { logical.position.x * pixel_scale, logical.position.y * pixel_scale },
            { logical.size.x * pixel_scale,     logical.size.y * pixel_scale     },
        };
    }


    [[nodiscard]]
    auto to_physical(vec2 logical) const noexcept -> vec2
    { return { logical.x * pixel_scale, logical.y * pixel_scale }; }


    void set_pixel_scale(float scale)
    {
        if (!std::isfinite(scale) or scale <= 0.F) scale = 1.F;
        if (std::abs(scale - pixel_scale) < 0.0001F) return;

        pixel_scale = scale;
        clear_text_cache();
        clear_wrap_cache();
        clear_fonts();
    }


    [[nodiscard]]
    auto apply_viewport_clip() -> kei::result<>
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
    auto state_matches(const node_data                        &node,
                       const std::optional<widget::widget_id> &id) const noexcept -> bool
    {
        for (const auto *current = &node; current != nullptr; current = current->parent)
            if (id and *id == current->id) return true;
        return false;
    }


    [[nodiscard]]
    auto is_hovered(const node_data &node) const noexcept -> bool
    { return state_matches(node, hovered); }


    [[nodiscard]]
    auto is_pressed(const node_data &node) const noexcept -> bool
    { return state_matches(node, pressed); }


    void build_inspector_hierarchy(const node_data &node, int depth)
    {
        inspector_hierarchy.push_back({
            .node         = &node,
            .id           = node.id,
            .parent       = node.parent != nullptr ? node.parent->id : widget::widget_id {},
            .depth        = depth,
            .has_children = !node.children.empty(),
        });

        for (const auto &child : node.children) build_inspector_hierarchy(child, depth + 1);
    }


    void refresh_inspector_visible()
    {
        inspector_visible.clear();

        auto hidden_depth = -1;
        for (std::size_t i = 0; i < inspector_hierarchy.size(); i++)
        {
            const auto &entry = inspector_hierarchy[i];

            // A collapsed node hides every descendant until the walk returns
            // to a node at its depth or above.
            if (hidden_depth >= 0 and entry.depth > hidden_depth) continue;
            hidden_depth = -1;

            inspector_visible.push_back(i);
            if (entry.has_children and inspector_collapsed.contains(entry.id))
                hidden_depth = entry.depth;
        }
    }


    [[nodiscard]]
    auto inspector_row_rect(std::size_t index) const noexcept -> rect
    {
        if (!inspector_tree or index < inspector_first_row) return {};

        return {
            inspector_tree->position.x,
            inspector_tree->position.y
                + (static_cast<float>(index - inspector_first_row) * inspector_row_height),
            inspector_tree->size.x,
            inspector_row_height,
        };
    }


    [[nodiscard]]
    auto inspector_row_at(float x, float y) const noexcept -> std::optional<std::size_t>
    {
        if (!inspector_tree or inspector_row_height <= 0.F) return std::nullopt;
        if (!inspector_tree->contains({ x, y })) return std::nullopt;

        const auto offset = y - inspector_tree->position.y;
        if (offset < 0.F) return std::nullopt;

        const auto index
            = inspector_first_row + static_cast<std::size_t>(offset / inspector_row_height);
        if (index >= inspector_visible.size()) return std::nullopt;
        return index;
    }


    [[nodiscard]]
    auto inspector_max_scroll() const noexcept -> float
    {
        if (!inspector_tree) return 0.F;
        return std::max(0.F, inspector_content_height - inspector_tree->size.y);
    }


    /// Rows are rendered from the first fully visible row, so the scroll
    /// offset snaps to row boundaries.
    [[nodiscard]]
    auto inspector_snap_scroll(float value) const noexcept -> float
    {
        if (inspector_row_height <= 0.F) return 0.F;

        const auto maximum = inspector_max_scroll();
        value              = std::clamp(std::isfinite(value) ? value : 0.F, 0.F, maximum);
        return std::floor(value / inspector_row_height) * inspector_row_height;
    }


    [[nodiscard]]
    auto inspector_first_visible() const noexcept -> std::size_t
    {
        if (inspector_row_height <= 0.F) return 0;

        const auto index = static_cast<std::size_t>(
            std::floor(std::max(0.F, inspector_scroll) / inspector_row_height));
        return std::min(index, inspector_visible.size());
    }


    [[nodiscard]]
    auto inspector_selected_position() const noexcept -> std::optional<std::size_t>
    {
        if (!inspector_selected) return std::nullopt;

        for (std::size_t i = 0; i < inspector_visible.size(); i++)
            if (inspector_hierarchy[inspector_visible[i]].id == *inspector_selected) return i;

        return std::nullopt;
    }


    void ensure_inspector_visible(std::size_t index) noexcept
    {
        if (!inspector_tree or inspector_row_height <= 0.F) return;

        const auto top    = (static_cast<float>(index) * inspector_row_height) - inspector_scroll;
        const auto bottom = top + inspector_row_height;

        if (top < 0.F)
            inspector_scroll += top;
        else if (bottom > inspector_tree->size.y)
            inspector_scroll += bottom - inspector_tree->size.y;

        inspector_scroll    = inspector_snap_scroll(inspector_scroll);
        inspector_first_row = inspector_first_visible();
    }


    void toggle_inspector_collapse(const widget::widget_id &id)
    {
        if (id.empty()) return;

        if (const auto it = inspector_collapsed.find(id); it != inspector_collapsed.end())
            inspector_collapsed.erase(it);
        else
            inspector_collapsed.insert(id);

        refresh_inspector_visible();
        inspector_content_height
            = static_cast<float>(inspector_visible.size() + 1) * inspector_row_height;
        inspector_scroll    = inspector_snap_scroll(inspector_scroll);
        inspector_first_row = inspector_first_visible();

        // Collapsing an ancestor of the selection moves the selection to the
        // node that was just collapsed instead of leaving it hidden.
        if (inspector_selected and !inspector_selected_position()) inspector_selected = id;
    }


    void select_inspector_row(std::size_t index) noexcept
    {
        if (index >= inspector_visible.size()) return;
        inspector_selected = inspector_hierarchy[inspector_visible[index]].id;
        ensure_inspector_visible(index);
    }


    [[nodiscard]]
    auto amounts_for(const node_data &node) const noexcept -> interaction_progress
    {
        if (const auto cached = amounts_cache.find(node.id); cached != amounts_cache.end())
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

        amounts_cache.emplace(node.id, result);
        return result;
    }


    [[nodiscard]]
    static auto fade(color value, float amount) noexcept -> color
    {
        value.a = static_cast<std::uint8_t>(
            std::lround(static_cast<float>(value.a) * std::clamp(amount, 0.F, 1.F)));
        return value;
    }


    [[nodiscard]]
    static auto blend_colors(const colors &over, const colors &under, float amount) noexcept
        -> colors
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
    auto is_disabled(const node_data &node) const noexcept -> bool
    {
        for (const auto *current = &node; current != nullptr; current = current->parent)
            if (current->disabled) return true;
        return false;
    }


    [[nodiscard]]
    auto radius_for(const node_data &node) const noexcept -> float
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
    auto theme_color(widget::tone value) const noexcept -> std::optional<color>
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
    auto active_colors(const node_data &node) const noexcept -> colors
    {
        auto       result  = theme.base;
        const auto amounts = amounts_for(node);

        if (amounts.hover > 0.F) result = blend_colors(theme.hover, result, amounts.hover);
        if (amounts.press > 0.F) result = blend_colors(theme.clicked, result, amounts.press);

        return result;
    }


    [[nodiscard]]
    auto face_at(const font_spec &spec, int index) const noexcept -> const widget::font_face *
    {
        if (index <= 0) return &theme.fonts.face(spec.role);
        const auto fallback = static_cast<std::size_t>(index - 1);
        if (fallback >= theme.fonts.fallbacks.size()) return nullptr;
        return &theme.fonts.fallbacks[fallback];
    }


    [[nodiscard]]
    auto role_size(const font_spec &spec) const noexcept -> float
    {
        const auto &role_face = theme.fonts.face(spec.role);
        const auto  requested = spec.size.value_or(role_face.size);
        return std::clamp(std::isfinite(requested) ? requested : 16.F, 1.F, 1024.F) * pixel_scale;
    }


    [[nodiscard]]
    auto resolve_family(const std::string &family, int weight, bool italic)
        -> std::optional<sleet::font_backend::match>
    {
        const family_key key {
            .family = family,
            .weight = weight,
            .italic = italic,
        };

        if (const auto it = family_cache.find(key); it != family_cache.end()) return it->second;

        auto result = sleet::font_backend::resolve({
            .family = family,
            .weight = weight,
            .italic = italic,
        });
        family_cache.emplace(key, result);
        return result;
    }


    [[nodiscard]]
    auto resolve_face(
        const font_spec &spec, const widget::font_face &face, bool primary, int weight, bool italic)
        -> std::optional<sleet::font_backend::match>
    {
        // A widget-level family is more specific than the role's path. On a
        // fallback face, the face's own path or family wins so explicit
        // fallback lists keep working.
        if (primary and !spec.family.empty()) return resolve_family(spec.family, weight, italic);

        if (!face.path.empty())
            return sleet::font_backend::match {
                .path             = face.path,
                .index            = 0,
                .synthetic_bold   = weight >= 600,
                .synthetic_italic = italic,
            };

        if (!face.family.empty()) return resolve_family(face.family, weight, italic);

        return std::nullopt;
    }


    [[nodiscard]]
    auto open_font(const sleet::font_backend::match &match, const font_spec &spec, float size)
        -> kei::result<TTF_Font *>
    {
        TTF_FontStyleFlags flags = TTF_STYLE_NORMAL;
        if (match.synthetic_bold) flags |= TTF_STYLE_BOLD;
        if (match.synthetic_italic) flags |= TTF_STYLE_ITALIC;
        if (spec.attribute.has(widget::text_attribute::underline)) flags |= TTF_STYLE_UNDERLINE;
        if (spec.attribute.has(widget::text_attribute::strikethrough))
            flags |= TTF_STYLE_STRIKETHROUGH;

        const font_key key {
            .path  = match.path,
            .index = match.index,
            .size  = static_cast<int>(std::lround(size * 100.F)),
            .flags = flags,
        };

        if (const auto it = fonts.find(key); it != fonts.end()) return it->second;

        const auto properties = SDL_CreateProperties();
        if (properties == 0)
            return sleet::sdl_error { "Failed to create font properties." }.unexpected();

        SDL_SetStringProperty(properties, TTF_PROP_FONT_CREATE_FILENAME_STRING, match.path.c_str());
        SDL_SetFloatProperty(properties, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
        if (match.index > 0)
            SDL_SetNumberProperty(properties, TTF_PROP_FONT_CREATE_FACE_NUMBER, match.index);

        auto *font = TTF_OpenFontWithProperties(properties);
        SDL_DestroyProperties(properties);

        if (font == nullptr)
            return sleet::sdl_error { "Failed to open font '{}' at {} px", match.path, size }
                .unexpected();

        TTF_SetFontStyle(font, flags);
        fonts.emplace(key, font);
        return font;
    }


    [[nodiscard]]
    auto get_font(const font_spec &spec, int face_index = 0) -> kei::result<TTF_Font *>
    {
        const auto *face = face_at(spec, face_index);
        if (face == nullptr)
            return sleet::error { "No font configured for the {} role.",
                                  static_cast<int>(spec.role) }
                .unexpected();

        const auto weight = static_cast<int>(spec.weight.value_or(widget::font_weight::normal));
        const auto italic = spec.attribute.has(widget::text_attribute::italic);

        auto match = resolve_face(spec, *face, face_index <= 0, weight, italic);
        if (!match)
        {
            if (spec.family.empty() and face->path.empty() and face->family.empty())
                return sleet::error { "No font configured for the {} role.",
                                      static_cast<int>(spec.role) }
                    .unexpected();

            const auto &family = spec.family.empty() ? face->family : spec.family;
            return sleet::error { "Failed to resolve font family '{}' for the {} role.", family,
                                  static_cast<int>(spec.role) }
                .unexpected();
        }

        return open_font(*match, spec, role_size(spec));
    }


    [[nodiscard]]
    static auto covers_text(TTF_Font *font, std::string_view text) -> bool
    {
        auto       current = text.begin();
        const auto end     = text.end();

        while (current != end)
        {
            const auto code_point = utf8::unchecked::next(current);

            // Printable ASCII is present in every usable text face. Skipping
            // the per-glyph query is a large win on ordinary prose.
            if (code_point <= 0x7FU) continue;
            if (!TTF_FontHasGlyph(font, code_point)) return false;
        }

        return true;
    }


    [[nodiscard]]
    static auto missing_code_points(TTF_Font *font, std::string_view text)
        -> std::vector<std::uint32_t>
    {
        auto       result  = std::vector<std::uint32_t> {};
        auto       current = text.begin();
        const auto end     = text.end();

        while (current != end)
        {
            const auto code_point = utf8::unchecked::next(current);
            if (code_point <= 0x7FU) continue;
            if (TTF_FontHasGlyph(font, code_point)) continue;
            if (std::find(result.begin(), result.end(), code_point) == result.end())
                result.push_back(code_point);
        }

        std::sort(result.begin(), result.end());
        return result;
    }


    /// Resolves the primary face, or the first face that covers every glyph in
    /// the run. Explicit theme fallbacks are tried first, then the platform
    /// font database is asked for a face covering the missing code points.
    [[nodiscard]]
    auto get_font_covering(const font_spec &spec, std::string_view text) -> kei::result<TTF_Font *>
    {
        auto primary = get_font(spec, 0);
        if (!primary) return primary;
        if (text.empty() or covers_text(*primary, text)) return primary;

        for (std::size_t i = 0; i < theme.fonts.fallbacks.size(); i++)
        {
            auto fallback = get_font(spec, static_cast<int>(i + 1));
            if (!fallback) continue;
            if (covers_text(*fallback, text)) return fallback;
        }

        if (sleet::font_backend::available())
        {
            auto code_points = missing_code_points(*primary, text);
            if (!code_points.empty())
            {
                const auto &role_face = theme.fonts.face(spec.role);
                const auto  family    = spec.family.empty() ? role_face.family : spec.family;
                const auto  weight
                    = static_cast<int>(spec.weight.value_or(widget::font_weight::normal));
                const auto italic = spec.attribute.has(widget::text_attribute::italic);

                auto key = fallback_key {
                    .family      = family,
                    .weight      = weight,
                    .italic      = italic,
                    .code_points = code_points,
                };

                auto match = std::optional<sleet::font_backend::match> {};
                if (const auto it = fallback_cache.find(key); it != fallback_cache.end())
                    match = it->second;
                else
                {
                    match = sleet::font_backend::resolve_for_text(
                        { .family = family, .weight = weight, .italic = italic }, code_points);
                    fallback_cache.emplace(std::move(key), match);
                }

                if (match)
                {
                    auto fallback = open_font(*match, spec, role_size(spec));
                    if (fallback and covers_text(*fallback, text)) return fallback;
                }
            }
        }

        return primary;
    }


    [[nodiscard]]
    auto measure_line(TTF_Font *font, std::string_view line) -> kei::result<float>
    {
        if (line.empty()) return 0.F;

        int width  = 0;
        int height = 0;
        if (!TTF_GetStringSize(font, line.data(), line.size(), &width, &height))
            return sleet::sdl_error { "Failed to measure text." }.unexpected();

        return static_cast<float>(width) / pixel_scale;
    }


    /// Wraps text through a cache. Layout measurement and drawing ask for the
    /// same lines every frame, so repeating line breaking and glyph
    /// measurement was pure overhead.
    [[nodiscard]]
    auto wrapped_lines(const font_spec     &spec,
                       std::string_view     text,
                       std::optional<float> width_limit,
                       text_wrap_mode       wrap,
                       bool                 trailing_line = false)
        -> kei::result<const std::vector<sleet::txt::wrapped_line> *>
    {
        auto primary = get_font(spec);
        if (!primary) return std::move(primary.error()).unexpected();

        // Only a real trailing newline needs the synthetic line. Normalizing
        // here also lets editors share the label cache for other text.
        trailing_line = trailing_line and !text.empty() and text.back() == '\n';

        auto limit
            = width_limit.transform([](float width) noexcept { return std::max(0.F, width); });
        if (wrap == text_wrap_mode::no_wrap) limit.reset();

        // Mirror the fallback inputs used by get_font_covering(). The primary
        // face alone does not identify them: two specs can open the same face
        // and still resolve missing glyphs differently.
        const auto &role_face       = theme.fonts.face(spec.role);
        const auto  fallback_family = spec.family.empty() ? role_face.family : spec.family;
        const auto  fallback_weight
            = static_cast<int>(spec.weight.value_or(widget::font_weight::normal));
        const auto fallback_italic = spec.attribute.has(widget::text_attribute::italic);

        const auto lookup = wrap_key_view {
            .text            = text,
            .font            = *primary,
            .wrap            = wrap,
            .width_limit     = limit.value_or(-1.F),
            .trailing_line   = trailing_line,
            .fallback_family = fallback_family,
            .fallback_weight = fallback_weight,
            .fallback_italic = fallback_italic,
        };

        if (auto it = wrap_cache.find(lookup); it != wrap_cache.end())
        {
            it->second.last_used = ++cache_clock;
            return &it->second.lines;
        }

        constexpr auto cache_limit = std::size_t { 1024 };
        if (wrap_cache.size() >= cache_limit)
        {
            using iterator = decltype(wrap_cache)::iterator;
            std::vector<iterator> entries;
            entries.reserve(wrap_cache.size());
            for (auto it = wrap_cache.begin(); it != wrap_cache.end(); ++it) entries.push_back(it);

            const auto evict = entries.size() / 4;
            std::nth_element(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(evict),
                             entries.end(), [](iterator first, iterator second)
                             { return first->second.last_used < second->second.last_used; });

            for (std::size_t i = 0; i < evict; i++) wrap_cache.erase(entries[i]);
        }

        auto [it, inserted] = wrap_cache.emplace(
            wrap_key {
                .text            = std::string { text },
                .font            = *primary,
                .wrap            = wrap,
                .width_limit     = lookup.width_limit,
                .trailing_line   = trailing_line,
                .fallback_family = std::string { fallback_family },
                .fallback_weight = fallback_weight,
                .fallback_italic = fallback_italic,
            },
            wrap_entry {});
        (void)inserted;

        const auto measure = [this, &spec](std::string_view line) -> kei::result<float>
        {
            auto font = get_font_covering(spec, line);
            if (!font) return std::move(font.error()).unexpected();
            return measure_line(*font, line);
        };

        auto lines = sleet::txt::wrap(it->first.text, limit, measure,
                                      wrap == text_wrap_mode::wrap_anywhere);
        if (!lines)
        {
            wrap_cache.erase(it);
            return std::move(lines.error()).unexpected();
        }

        it->second.lines     = std::move(*lines);
        it->second.last_used = ++cache_clock;

        if (trailing_line)
            it->second.lines.push_back({ std::string_view {}, 0.F, true, text.size() });

        return &it->second.lines;
    }


    /// Wraps text for an editor. A trailing newline opens a final empty line,
    /// which \c txt::wrap does not emit because labels do not need it. The
    /// editor does, so the caret can sit on the line the user just created.
    [[nodiscard]]
    auto editor_lines(const font_spec     &spec,
                      std::string_view     text,
                      std::optional<float> width_limit,
                      text_wrap_mode wrap) -> kei::result<const std::vector<txt::wrapped_line> *>
    { return wrapped_lines(spec, text, width_limit, wrap, true); }


    [[nodiscard]]
    auto get_text_texture(std::string_view text, TTF_Font *font, color fg)
        -> kei::result<text_entry *>
    {
        const auto lookup = text_key_view { text, font, fg };

        if (const auto it = text_cache.find(lookup); it != text_cache.end())
        {
            it->second.last_used = ++cache_clock;
            return &it->second;
        }

        // Evict the least-recently-used quarter instead of throwing away the
        // whole cache. Re-rendering every visible line after one overflow was
        // the main cause of scroll and resize hitches.
        constexpr auto cache_limit = std::size_t { 2048 };
        if (text_cache.size() >= cache_limit)
        {
            using iterator = decltype(text_cache)::iterator;
            std::vector<iterator> entries;
            entries.reserve(text_cache.size());
            for (auto it = text_cache.begin(); it != text_cache.end(); ++it) entries.push_back(it);

            const auto evict = entries.size() / 4;
            std::nth_element(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(evict),
                             entries.end(), [](iterator first, iterator second)
                             { return first->second.last_used < second->second.last_used; });

            for (std::size_t i = 0; i < evict; i++)
            {
                SDL_DestroyTexture(entries[i]->second.texture);
                text_cache.erase(entries[i]);
            }
        }

        auto *surface = TTF_RenderText_Blended(font, text.data(), text.size(), fg.to_sdl());
        if (surface == nullptr) return sleet::sdl_error { "Failed to render text." }.unexpected();

        auto *texture = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_DestroySurface(surface);

        if (texture == nullptr)
            return sleet::sdl_error { "Failed to create a text texture." }.unexpected();

        float width  = 0.F;
        float height = 0.F;
        if (!SDL_GetTextureSize(texture, &width, &height))
        {
            SDL_DestroyTexture(texture);
            return sleet::sdl_error { "Failed to query the text texture size." }.unexpected();
        }

        auto [it, inserted] = text_cache.emplace(
            text_key {
                .text = std::string { text },
                   .font = font, .fg = fg
        },
            text_entry {
                .texture   = texture,
                .size      = { width, height },
                .last_used = ++cache_clock,
            });
        (void)inserted;
        return &it->second;
    }


    [[nodiscard]]
    auto fill_logical(const rect &logical, color fill) -> kei::result<>
    { return fill_raw(renderer, to_physical(logical), fill); }


    [[nodiscard]]
    auto draw_border(const rect &physical, float radius, color border, float width) -> kei::result<>
    { return border_rounded(renderer, physical, radius, border, width); }


    [[nodiscard]]
    auto inherited_node_foreground(const node_data &node) const noexcept -> std::optional<color>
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
    auto inherited_foreground(const node_data &node) const noexcept -> std::optional<color>
    {
        for (const auto *current = &node; current != nullptr; current = current->parent)
            if (const auto inherited = inherited_node_foreground(*current)) return inherited;

        return std::nullopt;
    }


    [[nodiscard]]
    auto foreground_for(const node_data &node, const colors &active) const noexcept -> color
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
    auto variant_background(const node_data &node) const noexcept -> std::optional<color>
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
        if (amounts.press > 0.F)
            *result = mix(*result, color { 0, 0, 0, 255 }, 0.18F * amounts.press);
        if (amounts.hover > 0.F)
            *result = mix(*result, color { 255, 255, 255, 255 }, 0.12F * amounts.hover);
        return result;
    }


    [[nodiscard]]
    auto control_background(const node_data &node) const noexcept -> std::optional<color>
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
                    if (!normal)
                        return fade(*theme.hover.bg, std::max(amounts.hover, amounts.press));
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
        case widget::control_kind::radio_indicator:
            return node.checked ? theme.accent : theme.field.bg;
        case widget::control_kind::slider:
        case widget::control_kind::list_view:
        case widget::control_kind::list_item:
        case widget::control_kind::tree_view:
        case widget::control_kind::tree_item:
        case widget::control_kind::none:      break;
        }

        return std::nullopt;
    }


    /// The background a node would paint while enabled. Disabled nodes use this
    /// to tell surfaces apart from labels and transparent layout containers.
    [[nodiscard]]
    auto enabled_background(const node_data &node, const colors &active) const noexcept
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
            if (amounts.press > 0.F and theme.clicked.bg)
                return fade(*theme.clicked.bg, amounts.press);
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
    auto background_for(const node_data &node, const colors &active) const noexcept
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


    /// The border a node would paint while enabled.
    [[nodiscard]]
    auto enabled_border(const node_data &node) const noexcept -> std::optional<color>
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
    auto border_for(const node_data &node) const noexcept -> std::optional<color>
    {
        const auto normal = enabled_border(node);
        if (!is_disabled(node) or !normal) return normal;
        return theme.disabled_border.value_or(*normal);
    }


    [[nodiscard]]
    auto border_width_for(const node_data &node) const noexcept -> float
    {
        const auto base   = node.visual.border_width;
        const auto amount = amounts_for(node).focus;
        return base + ((2.F - base) * amount);
    }


    [[nodiscard]]
    auto draw_text_frame(const node_data &node, const rect &bounds, const colors &active)
        -> kei::result<>
    {
        const auto physical = to_physical(bounds);
        const auto radius   = radius_for(node) * pixel_scale;

        if (const auto background = background_for(node, active))
            if (auto res = fill_rounded(renderer, physical, radius, *background); !res) return res;

        if (const auto border = border_for(node))
            if (auto res
                = draw_border(physical, radius, *border, border_width_for(node) * pixel_scale);
                !res)
                return res;

        return {};
    }


    [[nodiscard]]
    auto enter_text_clip(const rect &content) -> kei::result<std::optional<text_clip>>
    {
        text_clip state;
        state.had_clip = SDL_RenderClipEnabled(renderer);

        if (state.had_clip and !SDL_GetRenderClipRect(renderer, &state.previous))
            return sleet::sdl_error { "Failed to query the current clip rectangle." }.unexpected();

        auto clip = to_sdl_rect(to_physical(content));
        if (state.had_clip) clip = intersect(clip, state.previous);

        // SDL treats an empty clip rectangle as "clipping disabled". If the
        // content falls completely outside the current clip, or the clip box
        // itself is empty, skip it rather than let it draw over the frame.
        if (clip.w <= 0 or clip.h <= 0) return std::optional<text_clip> {};

        if (!SDL_SetRenderClipRect(renderer, &clip))
            return sleet::sdl_error { "Failed to set the text clip rectangle." }.unexpected();

        return std::optional<text_clip> { state };
    }


    [[nodiscard]]
    auto leave_text_clip(const text_clip &state) -> kei::result<>
    {
        if (!SDL_SetRenderClipRect(renderer, state.had_clip ? &state.previous : nullptr))
            return sleet::sdl_error { "Failed to restore the text clip rectangle." }.unexpected();
        return {};
    }


    /// Draws one run of text and returns its logical advance width. The width
    /// comes from the cached texture, so justified lines do not shape every
    /// word a second time just to advance the pen.
    [[nodiscard]]
    auto draw_text_run(
        std::string_view text, TTF_Font *font, color fg, float x, float top, float line_height)
        -> kei::result<float>
    {
        if (text.empty()) return 0.F;

        auto entry = get_text_texture(text, font, fg);
        if (!entry) return std::move(entry.error()).unexpected();

        const auto logical_height = (*entry)->size.y / pixel_scale;
        const auto y              = (top + ((line_height - logical_height) / 2.F)) * pixel_scale;

        // Snapping the glyph texture to a physical pixel keeps the rasterized
        // glyphs crisp instead of resampling them at a fractional offset.
        const SDL_FRect destination {
            std::round(x * pixel_scale),
            std::round(y),
            (*entry)->size.x,
            (*entry)->size.y,
        };

        if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
            return sleet::sdl_error { "Failed to draw text." }.unexpected();

        return (*entry)->size.x / pixel_scale;
    }


    /// Draws a line word by word, expanding its spaces so the line reaches the
    /// right edge. Only spaces are stretched; glyph shapes are untouched.
    [[nodiscard]]
    auto draw_justified_line(std::string_view text,
                             TTF_Font        *font,
                             color            fg,
                             const rect      &content,
                             float            line_width,
                             float            top,
                             float            line_height) -> kei::result<>
    {
        const auto gaps  = static_cast<float>(std::count(text.begin(), text.end(), ' '));
        const auto extra = content.size.x - line_width;
        if (gaps <= 0.F or extra <= 0.F) return {};

        auto space_width = measure_line(font, " ");
        if (!space_width) return std::move(space_width.error()).unexpected();

        const auto extra_per_gap = extra / gaps;
        auto       x             = content.position.x;
        auto       position      = std::size_t { 0 };

        while (position < text.size())
        {
            const auto space = text.find(' ', position);
            const auto word
                = text.substr(position, space == std::string_view::npos ? std::string_view::npos
                                                                        : space - position);

            if (!word.empty())
            {
                auto width = draw_text_run(word, font, fg, x, top, line_height);
                if (!width) return std::move(width.error()).unexpected();
                x += *width;
            }

            if (space == std::string_view::npos) break;

            x       += *space_width + extra_per_gap;
            position = space + 1;
        }

        return {};
    }


    [[nodiscard]]
    auto draw_text_line(const rect              &content,
                        const font_spec         &spec,
                        color                    fg,
                        const txt::wrapped_line &line,
                        std::size_t              index,
                        float                    line_height,
                        float                    y_offset,
                        text_alignment           alignment) -> kei::result<>
    {
        if (line.text.empty()) return {};

        auto font = get_font_covering(spec, line.text);
        if (!font) return std::move(font.error()).unexpected();

        const auto top = content.position.y + y_offset + (line_height * static_cast<float>(index));

        if (alignment == text_alignment::justify and !line.hard_break
            and line.width < content.size.x
            and std::count(line.text.begin(), line.text.end(), ' ') > 0)
            return draw_justified_line(line.text, *font, fg, content, line.width, top, line_height);

        const auto x = content.position.x
                     + widget::text_alignment_offset(alignment, content.size.x - line.width);

        auto drawn = draw_text_run(line.text, *font, fg, x, top, line_height);
        if (!drawn) return std::move(drawn.error()).unexpected();
        return {};
    }


    [[nodiscard]]
    auto draw_text_lines(const node_data                      &node,
                         const rect                           &content,
                         const font_spec                      &spec,
                         TTF_Font                             *font,
                         color                                 fg,
                         const std::vector<txt::wrapped_line> &lines,
                         text_alignment                        alignment) -> kei::result<>
    {
        const auto line_height
            = static_cast<float>(std::max(1, TTF_GetFontHeight(font))) / pixel_scale;
        const auto total_height = line_height * static_cast<float>(lines.size());
        const auto y_offset     = align_offset(node.alignment.y, content.size.y - total_height);

        for (std::size_t i = 0; i < lines.size(); i++)
            if (auto res
                = draw_text_line(content, spec, fg, lines[i], i, line_height, y_offset, alignment);
                !res)
                return res;

        return {};
    }


    struct text_input_view
    {
        float scroll  = 0.F;
        float caret_x = 0.F;
        float offset  = 0.F;
    };


    [[nodiscard]]
    auto text_input_caret(TTF_Font                     *font,
                          std::string_view              text,
                          float                         available_width,
                          const widget::text_selection &sel,
                          text_alignment                alignment,
                          float trailing_width = 0.F) -> kei::result<text_input_view>
    {
        const auto offset = widget::clamp_offset(text, sel.caret);
        auto       width  = measure_line(font, text.substr(0, offset));
        if (!width) return std::move(width.error()).unexpected();

        auto total = measure_line(font, text);
        if (!total) return std::move(total.error()).unexpected();

        text_input_view view { .caret_x = *width };

        if (*total + trailing_width <= available_width)
            view.offset = widget::text_alignment_offset(alignment,
                                                        available_width - *total - trailing_width);
        else
        {
            const auto overflow
                = view.offset + view.caret_x + trailing_width - available_width + 2.F;
            if (overflow > 0.F) view.scroll = overflow;
        }

        return view;
    }


    [[nodiscard]]
    auto
    text_selection_span(TTF_Font *font, std::string_view text, const widget::text_selection &sel)
        -> kei::result<std::pair<float, float>>
    {
        const auto first = widget::clamp_offset(text, sel.begin());
        const auto last  = widget::clamp_offset(text, sel.end());

        auto first_width = measure_line(font, text.substr(0, first));
        if (!first_width) return std::move(first_width.error()).unexpected();

        auto last_width = measure_line(font, text.substr(0, last));
        if (!last_width) return std::move(last_width.error()).unexpected();

        return std::pair { std::min(*first_width, *last_width),
                           std::max(*first_width, *last_width) };
    }


    [[nodiscard]]
    auto draw_text_selection(const rect                   &content,
                             TTF_Font                     *font,
                             std::string_view              text,
                             const widget::text_selection &sel,
                             float                         offset,
                             float                         scroll) -> kei::result<>
    {
        if (!sel.has_selection() or text.empty()) return {};

        auto span = text_selection_span(font, text, sel);
        if (!span) return std::move(span.error()).unexpected();

        const auto [x1, x2] = *span;
        const rect highlight {
            content.position.x + offset + x1 - scroll,
            content.position.y + 2.F,
            x2 - x1,
            std::max(0.F, content.size.y - 4.F),
        };

        if (highlight.size.x <= 0.F) return {};
        return fill_logical(highlight, theme.selection.value_or(color { 47, 95, 168, 255 }));
    }


    /// Returns the wrapped line that contains \p offset. A caret at the end of
    /// a line belongs to that line; one at the start of the next line belongs
    /// to the next line.
    [[nodiscard]]
    static auto line_at(const std::vector<sleet::txt::wrapped_line> &lines,
                        std::size_t                                  offset) noexcept -> std::size_t
    {
        for (std::size_t i = 0; i + 1 < lines.size(); i++)
            if (offset < lines[i + 1].begin) return i;

        return lines.size() - 1;
    }


    /// Measures the caret's horizontal position inside one wrapped line.
    [[nodiscard]]
    auto caret_x_in_line(const node_data                &node,
                         const sleet::txt::wrapped_line &line,
                         std::size_t                     offset) -> kei::result<float>
    {
        const auto end = line.begin + line.text.size();
        offset         = std::clamp(offset, line.begin, end);
        if (offset == line.begin) return 0.F;

        const auto prefix = std::string_view { node.text }.substr(line.begin, offset - line.begin);
        auto       font   = get_font_covering(node.font, prefix);
        if (!font) return std::move(font.error()).unexpected();
        return measure_line(*font, prefix);
    }


    /// Returns the closest caret offset to \p x inside one wrapped line.
    [[nodiscard]]
    auto offset_in_line(const node_data &node, const sleet::txt::wrapped_line &line, float x)
        -> kei::result<std::size_t>
    {
        const auto end = line.begin + line.text.size();
        if (line.text.empty()) return line.begin;

        auto best          = line.begin;
        auto best_distance = std::abs(x);
        auto offset        = line.begin;

        while (offset < end)
        {
            auto next = widget::next_offset(node.text, offset);
            if (next <= offset) break;
            if (next > end) next = end;

            auto width = caret_x_in_line(node, line, next);
            if (!width) return std::move(width.error()).unexpected();

            const auto distance = std::abs(*width - x);
            if (distance < best_distance)
            {
                best          = next;
                best_distance = distance;
            }

            offset = next;
        }

        return best;
    }


    struct line_caret
    {
        std::size_t line = 0;
        float       x    = 0.F;
    };


    [[nodiscard]]
    auto caret_in_lines(const node_data                             &node,
                        const std::vector<sleet::txt::wrapped_line> &lines,
                        std::size_t offset) -> kei::result<line_caret>
    {
        if (lines.empty()) return line_caret {};

        const auto index = line_at(lines, offset);
        auto       x     = caret_x_in_line(node, lines[index], offset);
        if (!x) return std::move(x.error()).unexpected();

        return line_caret { index, *x };
    }


    [[nodiscard]]
    auto draw_text_area(const node_data &node, const rect &bounds, color fg) -> kei::result<>
    {
        const auto content = bounds.inset(node.padding);
        if (content.size.x <= 0.F or content.size.y <= 0.F) return {};

        const bool is_editing = editing and *editing == node.id;
        const bool has_preedit
            = is_editing and preedit_id and *preedit_id == node.id and !preedit_text.empty();
        const auto text    = std::string_view { node.text };
        const auto display = text.empty() ? (has_preedit ? std::string_view {}
                                                         : std::string_view { node.placeholder })
                                          : text;
        const auto text_color
            = text.empty() ? (is_disabled(node) ? fg : theme.muted.value_or(fg)) : fg;

        auto alignment = widget::text_alignment_of(node);
        if (alignment == text_alignment::justify) alignment = text_alignment::left;

        auto font = get_font(node.font);
        if (!font) return std::move(font.error()).unexpected();

        auto clip = enter_text_clip(content);
        if (!clip) return std::move(clip.error()).unexpected();
        if (!*clip) return {};

        const auto restore_after = [this, &clip](kei::result<> result) -> kei::result<>
        {
            auto restored = leave_text_clip(**clip);
            if (!result) return result;
            return restored;
        };

        auto lines = editor_lines(node.font, text, content.size.x, node.wrap);
        if (!lines) return restore_after(std::move(lines.error()).unexpected());
        const auto &wrapped = **lines;

        const auto line_height
            = static_cast<float>(std::max(1, TTF_GetFontHeight(*font))) / pixel_scale;
        const auto line_count    = std::max<std::size_t>(1, wrapped.size());
        const auto total_height  = line_height * static_cast<float>(line_count);
        const auto stored_scroll = text_scrolls.contains(node.id) ? text_scrolls[node.id] : 0.F;
        const auto scroll_y
            = std::clamp(stored_scroll, 0.F, std::max(0.F, total_height - content.size.y));

        // The placeholder is a single line. Its width also positions the caret
        // when the value is empty.
        auto empty_line_width = 0.F;
        if (text.empty() and !has_preedit)
        {
            auto width = measure_line(*font, node.placeholder);
            if (width) empty_line_width = *width;
        }

        const auto line_width = [&](std::size_t index) -> float
        {
            if (wrapped.empty()) return empty_line_width;
            return wrapped[index].width;
        };

        const auto line_left = [&](std::size_t index) -> float
        {
            return content.position.x
                 + widget::text_alignment_offset(alignment, content.size.x - line_width(index));
        };

        if (is_editing and selection.has_selection() and !text.empty())
        {
            for (std::size_t i = 0; i < wrapped.size(); i++)
            {
                const auto &line  = wrapped[i];
                const auto  end   = line.begin + line.text.size();
                const auto  first = std::max(selection.begin(), line.begin);
                const auto  last  = std::min(selection.end(), end);
                const auto  top
                    = content.position.y + (line_height * static_cast<float>(i)) - scroll_y;

                if (first < last)
                {
                    auto x1 = caret_x_in_line(node, line, first);
                    if (!x1) return restore_after(std::move(x1.error()).unexpected());

                    auto x2 = caret_x_in_line(node, line, last);
                    if (!x2) return restore_after(std::move(x2.error()).unexpected());

                    const rect highlight {
                        line_left(i) + std::min(*x1, *x2),
                        top + 2.F,
                        std::abs(*x2 - *x1),
                        std::max(0.F, line_height - 4.F),
                    };

                    if (highlight.size.x > 0.F)
                        if (auto res = fill_logical(
                                highlight, theme.selection.value_or(color { 47, 95, 168, 255 }));
                            !res)
                            return restore_after(std::move(res));
                }

                // A selected newline gets a small marker after the line.
                if (end < text.size() and text[end] == '\n' and selection.begin() <= end
                    and selection.end() > end)
                {
                    auto space = measure_line(*font, " ");
                    if (!space) return restore_after(std::move(space.error()).unexpected());

                    const rect highlight {
                        line_left(i) + line.width,
                        top + 2.F,
                        *space,
                        std::max(0.F, line_height - 4.F),
                    };

                    if (auto res = fill_logical(
                            highlight, theme.selection.value_or(color { 47, 95, 168, 255 }));
                        !res)
                        return restore_after(std::move(res));
                }
            }
        }

        if (!display.empty())
        {
            if (wrapped.empty())
            {
                auto display_font = get_font_covering(node.font, display);
                if (!display_font)
                    return restore_after(std::move(display_font.error()).unexpected());

                if (auto res = draw_text_run(display, *display_font, text_color, line_left(0),
                                             content.position.y, line_height);
                    !res)
                    return restore_after(std::move(res.error()).unexpected());
            }
            else
            {
                for (std::size_t i = 0; i < wrapped.size(); i++)
                {
                    if (wrapped[i].text.empty()) continue;

                    const auto top
                        = content.position.y + (line_height * static_cast<float>(i)) - scroll_y;
                    if (top + line_height <= content.position.y
                        or top >= content.position.y + content.size.y)
                        continue;

                    auto line_font = get_font_covering(node.font, wrapped[i].text);
                    if (!line_font) return restore_after(std::move(line_font.error()).unexpected());

                    if (auto res = draw_text_run(wrapped[i].text, *line_font, text_color,
                                                 line_left(i), top, line_height);
                        !res)
                        return restore_after(std::move(res.error()).unexpected());
                }
            }
        }

        auto caret_line = std::size_t { 0 };
        auto caret_x    = 0.F;

        if (is_editing and !wrapped.empty())
        {
            auto position = caret_in_lines(node, wrapped, selection.caret);
            if (!position) return restore_after(std::move(position.error()).unexpected());
            caret_line = position->line;
            caret_x    = position->x;
        }

        if (has_preedit)
        {
            auto preedit_font = get_font_covering(node.font, preedit_text);
            if (!preedit_font) return restore_after(std::move(preedit_font.error()).unexpected());

            auto entry = get_text_texture(preedit_text, *preedit_font, fg);
            if (!entry) return restore_after(std::move(entry.error()).unexpected());

            const auto top
                = content.position.y + (line_height * static_cast<float>(caret_line)) - scroll_y;
            const auto x = line_left(caret_line) + caret_x;

            const auto      logical_height = (*entry)->size.y / pixel_scale;
            const SDL_FRect destination {
                std::round(x * pixel_scale),
                std::round((top + ((line_height - logical_height) / 2.F)) * pixel_scale),
                (*entry)->size.x,
                (*entry)->size.y,
            };

            if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
                return restore_after(sleet::sdl_error { "Failed to draw text." }.unexpected());

            auto width = measure_line(*preedit_font, preedit_text);
            if (!width) return restore_after(std::move(width.error()).unexpected());

            const rect underline { x, top + line_height - 2.F, *width, 1.F };
            if (auto res = fill_logical(underline, theme.caret.value_or(fg)); !res)
                return restore_after(std::move(res));

            const auto caret_offset = widget::clamp_offset(preedit_text, preedit_caret);
            auto prefix = measure_line(*preedit_font,
                                       std::string_view { preedit_text }.substr(0, caret_offset));
            if (!prefix) return restore_after(std::move(prefix.error()).unexpected());
            caret_x += *prefix;
        }

        if (is_editing)
        {
            const auto top
                = content.position.y + (line_height * static_cast<float>(caret_line)) - scroll_y;
            const auto caret_left
                = std::clamp(line_left(caret_line) + caret_x, content.position.x,
                             content.position.x + std::max(0.F, content.size.x - 2.F));

            const rect caret_rect {
                caret_left,
                top + 1.F,
                2.F,
                std::max(0.F, line_height - 2.F),
            };

            if (auto res = fill_logical(caret_rect, theme.caret.value_or(fg)); !res)
                return restore_after(std::move(res));
        }

        return restore_after({});
    }


    [[nodiscard]]
    auto draw_text_input(const node_data &node, const rect &bounds, color fg) -> kei::result<>
    {
        const auto content = bounds.inset(node.padding);
        if (content.size.x <= 0.F or content.size.y <= 0.F) return {};

        const bool is_editing = editing and *editing == node.id;
        const bool has_preedit
            = is_editing and preedit_id and *preedit_id == node.id and !preedit_text.empty();
        const auto text    = std::string_view { node.text };
        const auto display = text.empty() ? (has_preedit ? std::string_view {}
                                                         : std::string_view { node.placeholder })
                                          : text;
        const auto text_color
            = text.empty() ? (is_disabled(node) ? fg : theme.muted.value_or(fg)) : fg;

        auto alignment = widget::text_alignment_of(node);
        if (alignment == text_alignment::justify) alignment = text_alignment::left;

        auto font = get_font_covering(node.font, display);
        if (!font) return std::move(font.error()).unexpected();

        auto clip = enter_text_clip(content);
        if (!clip) return std::move(clip.error()).unexpected();
        if (!*clip) return {};

        const auto restore_after = [this, &clip](kei::result<> result) -> kei::result<>
        {
            auto restored = leave_text_clip(**clip);
            if (!result) return result;
            return restored;
        };

        auto        preedit_width  = 0.F;
        TTF_Font   *preedit_font   = nullptr;
        text_entry *preedit_entry  = nullptr;
        auto        preedit_prefix = 0.F;

        if (has_preedit)
        {
            auto resolved = get_font_covering(node.font, preedit_text);
            if (!resolved) return restore_after(std::move(resolved.error()).unexpected());
            preedit_font = *resolved;

            auto entry = get_text_texture(preedit_text, preedit_font, fg);
            if (!entry) return restore_after(std::move(entry.error()).unexpected());
            preedit_entry = *entry;

            auto width = measure_line(preedit_font, preedit_text);
            if (!width) return restore_after(std::move(width.error()).unexpected());
            preedit_width = *width;

            const auto caret_offset = widget::clamp_offset(preedit_text, preedit_caret);
            auto prefix = measure_line(preedit_font,
                                       std::string_view { preedit_text }.substr(0, caret_offset));
            if (!prefix) return restore_after(std::move(prefix.error()).unexpected());
            preedit_prefix = *prefix;
        }

        auto view = text_input_view {};
        {
            auto computed = text_input_caret(*font, is_editing ? text : display, content.size.x,
                                             is_editing ? selection : widget::text_selection {},
                                             alignment, preedit_width);
            if (!computed) return restore_after(std::move(computed.error()).unexpected());
            view = *computed;
        }

        if (is_editing)
            if (auto res
                = draw_text_selection(content, *font, text, selection, view.offset, view.scroll);
                !res)
                return restore_after(std::move(res));

        if (!display.empty())
        {
            auto entry = get_text_texture(display, *font, text_color);
            if (!entry) return restore_after(std::move(entry.error()).unexpected());

            const auto      logical_height = (*entry)->size.y / pixel_scale;
            const SDL_FRect destination {
                std::round((content.position.x + view.offset - view.scroll) * pixel_scale),
                std::round((content.position.y + ((content.size.y - logical_height) / 2.F))
                           * pixel_scale),
                (*entry)->size.x,
                (*entry)->size.y,
            };

            if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
                return restore_after(sleet::sdl_error { "Failed to draw text." }.unexpected());
        }

        auto caret_x = view.caret_x;

        if (has_preedit)
        {
            const auto      logical_height = preedit_entry->size.y / pixel_scale;
            const SDL_FRect destination {
                std::round((content.position.x + view.offset + caret_x - view.scroll)
                           * pixel_scale),
                std::round((content.position.y + ((content.size.y - logical_height) / 2.F))
                           * pixel_scale),
                preedit_entry->size.x,
                preedit_entry->size.y,
            };

            if (!SDL_RenderTexture(renderer, preedit_entry->texture, nullptr, &destination))
                return restore_after(sleet::sdl_error { "Failed to draw text." }.unexpected());

            const rect underline {
                content.position.x + view.offset + caret_x - view.scroll,
                content.position.y + content.size.y - 2.F,
                preedit_width,
                1.F,
            };
            if (auto res = fill_logical(underline, theme.caret.value_or(fg)); !res)
                return restore_after(std::move(res));

            caret_x += preedit_prefix;
        }

        if (is_editing)
        {
            // A caret at the end of a full line would otherwise sit entirely
            // outside the text clip. Keep its left edge visible.
            const auto caret_left = std::clamp(
                content.position.x + view.offset + caret_x - view.scroll, content.position.x,
                content.position.x + std::max(0.F, content.size.x - 2.F));

            const rect caret_rect {
                caret_left,
                content.position.y + 2.F,
                2.F,
                std::max(0.F, content.size.y - 4.F),
            };

            if (auto res = fill_logical(caret_rect, theme.caret.value_or(fg)); !res)
                return restore_after(std::move(res));
        }

        return restore_after({});
    }


    [[nodiscard]]
    auto draw_text(const node_data &node, const rect &bounds) -> kei::result<>
    {
        auto font = get_font(node.font);
        if (!font) return std::move(font.error()).unexpected();

        const auto content = bounds.inset(node.padding);
        const auto active  = active_colors(node);
        const auto fg      = foreground_for(node, active);

        if (auto res = draw_text_frame(node, bounds, active); !res) return res;

        if (node.control == widget::control_kind::text_input)
        {
            if (node.multiline) return draw_text_area(node, bounds, fg);
            return draw_text_input(node, bounds, fg);
        }

        if (content.size.x <= 0.F or content.size.y <= 0.F) return {};

        auto lines = wrapped_lines(node.font, node.text, content.size.x, node.wrap);
        if (!lines) return std::move(lines.error()).unexpected();
        if ((*lines)->empty()) return {};

        auto clip = enter_text_clip(content);
        if (!clip) return std::move(clip.error()).unexpected();
        if (!*clip) return {};

        auto drawn    = draw_text_lines(node, content, node.font, *font, fg, **lines,
                                        widget::text_alignment_of(node));
        auto restored = leave_text_clip(**clip);

        if (!drawn) return drawn;
        if (!restored) return restored;
        return {};
    }


    [[nodiscard]]
    auto draw_check(const rect &physical, color stroke) -> kei::result<>
    {
        const auto x = physical.position.x;
        const auto y = physical.position.y;
        const auto w = physical.size.x;
        const auto h = physical.size.y;

        if (auto res
            = draw_line_aa(renderer, { x + (w * 0.20F), y + (h * 0.52F) },
                           { x + (w * 0.42F), y + (h * 0.75F) }, 2.F * pixel_scale, stroke);
            !res)
            return res;

        return draw_line_aa(renderer, { x + (w * 0.42F), y + (h * 0.75F) },
                            { x + (w * 0.82F), y + (h * 0.26F) }, 2.F * pixel_scale, stroke);
    }


    [[nodiscard]]
    auto draw_indicator(const node_data &node, const rect &physical_bounds) -> kei::result<>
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
    auto draw_combo_chevron(const node_data &node, const rect &bounds) -> kei::result<>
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
    auto draw_tree_chevron(const node_data &node, const rect &bounds) -> kei::result<>
    {
        if (!node.tree_has_children) return {};

        const auto physical = to_physical(bounds);
        if (physical.size.x <= 0.F or physical.size.y <= 0.F) return {};

        const auto scale    = pixel_scale;
        const auto left     = physical.position.x
                            + ((widget::tree_row_inset
                                + (static_cast<float>(node.tree_depth) * widget::tree_indent_width))
                               * scale);
        const auto center_x = left + ((widget::tree_chevron_width * scale) / 2.F);
        const auto center_y = physical.center().y;
        const auto half     = std::min(4.F * scale, physical.size.y / 3.F);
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
    auto draw_slider(const node_data &node, const rect &bounds) -> kei::result<>
    {
        const auto physical = to_physical(bounds);
        if (physical.size.x <= 0.F or physical.size.y <= 0.F) return {};

        const auto disabled = is_disabled(node);
        const auto mute     = [&](color value)
        {
            if (!disabled or !theme.disabled.bg) return value;
            return mix(value, *theme.disabled.bg, 0.6F);
        };

        auto track_color
            = mute(theme.field.bg.value_or(theme.base.bg.value_or(color { 0, 0, 0, 255 })));
        auto       fill_color  = mute(theme.accent.value_or(track_color));
        const auto thumb_color = mute(theme.accent_fg.value_or(color { 255, 255, 255, 255 }));

        const auto amounts = amounts_for(node);
        if (!disabled and (amounts.hover > 0.F or amounts.press > 0.F))
        {
            if (theme.hover.bg)
                track_color = mix(track_color, *theme.hover.bg, 0.5F * amounts.hover);
            fill_color = mix(fill_color, color { 255, 255, 255, 255 }, 0.08F * amounts.press);
        }

        const auto border_color
            = disabled ? theme.disabled_border.value_or(theme.border.value_or(track_color))
                       : theme.border.value_or(track_color);
        const auto thumb_border
            = disabled ? theme.disabled_border.value_or(theme.border.value_or(thumb_color))
                       : theme.border.value_or(theme.accent.value_or(thumb_color));

        const auto scale        = pixel_scale;
        const auto track_height = std::min(widget::slider_track_height * scale, physical.size.y);
        const auto center_y     = physical.center().y;
        const auto track        = rect {
            physical.position.x,
            center_y - (track_height / 2.F),
            physical.size.x,
            track_height,
        };

        if (auto res = fill_rounded(renderer, track, track_height / 2.F, track_color); !res)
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
                    renderer,
                    rect { physical.position.x, track.position.y, fill_width, track_height },
                    track_height / 2.F, fill_color);
                !res)
                return res;

        if (theme.border)
            if (auto res = border_rounded(renderer, track, track_height / 2.F, border_color,
                                          std::max(1.F, scale));
                !res)
                return res;

        const auto thumb = rect {
            thumb_center - thumb_radius,
            center_y - thumb_radius,
            thumb_radius * 2.F,
            thumb_radius * 2.F,
        };

        if (auto res = fill_rounded(renderer, thumb, thumb_radius, thumb_color); !res) return res;
        if (auto res
            = border_rounded(renderer, thumb, thumb_radius, thumb_border, std::max(1.F, scale));
            !res)
            return res;

        if (!disabled and amounts.focus > 0.F)
        {
            const auto ring       = thumb.inset(sleet::math::edge_insets { -2.F * scale });
            const auto ring_color = fade(theme.focus.value_or(fill_color), amounts.focus);
            if (auto res = border_rounded(renderer, ring, thumb_radius + (2.F * scale), ring_color,
                                          2.F * scale);
                !res)
                return res;
        }

        return {};
    }


    [[nodiscard]]
    auto draw_scrollbars(const node_data &node, const rect &bounds) -> kei::result<>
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
    auto draw_tooltip() -> kei::result<>
    {
        if (tooltip_text.empty() or !tooltip_anchor) return {};

        auto spec = font_spec {};
        spec.role = font_role::caption;
        auto font = get_font_covering(spec, tooltip_text);
        if (!font) return std::move(font.error()).unexpected();

        const auto bg = theme.toast_bg.value_or(theme.field.bg.value_or(color { 0, 0, 0, 235 }));
        const auto fg
            = theme.toast_fg.value_or(theme.base.fg.value_or(color { 255, 255, 255, 255 }));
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
        if (auto res = draw_border(physical, radius, border, std::max(1.F, scale)); !res)
            return res;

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
    auto draw_toasts() -> kei::result<>
    {
        if (toasts.empty()) return {};

        const auto bg = theme.toast_bg.value_or(theme.field.bg.value_or(color { 0, 0, 0, 235 }));
        const auto fg
            = theme.toast_fg.value_or(theme.base.fg.value_or(color { 255, 255, 255, 255 }));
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

            if (auto res = draw_border(to_physical(rect { x, draw_y, width, height }),
                                       (6.F * scale), fade(border, opacity), std::max(1.F, scale));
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
            const auto drawn
                = SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination);
            (void)SDL_SetTextureAlphaMod((*entry)->texture, 255);

            if (!drawn) return sleet::sdl_error { "Failed to draw a toast." }.unexpected();

            y -= 8.F;
        }

        return {};
    }


    /// Theme-derived painting values shared by the inspector helpers below.
    struct inspector_style
    {
        float scale      = 1.F;
        float line_width = 1.F;
        float row_line_h = 14.F;

        color hover      = {};
        color selected   = {};
        color foreground = {};
        color muted      = {};
        color row_hover_bg = {};
        color row_pin_bg   = {};
        color guide        = {};

        color syntax_punctuation = {};
        color syntax_tag         = {};
        color syntax_control     = {};
        color syntax_id          = {};
        color syntax_attribute   = {};
        color syntax_string      = {};
        color syntax_meta        = {};

        font_spec row_font = {};

        std::array<color, 5> palette = {};
    };


    struct inspector_detail_line
    {
        std::string label;
        std::string value;
    };


    [[nodiscard]]
    auto draw_inspector_text(float tx, float ty, std::string_view text, const font_spec &spec,
                             color fg) -> kei::result<>
    {
        auto font = get_font_covering(spec, text);
        if (!font) return std::move(font.error()).unexpected();

        auto entry = get_text_texture(text, *font, fg);
        if (!entry) return std::move(entry.error()).unexpected();

        const SDL_FRect destination {
            std::round(tx * pixel_scale),
            std::round(ty * pixel_scale),
            (*entry)->size.x,
            (*entry)->size.y,
        };

        if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
            return sleet::sdl_error { "Failed to draw the inspector text." }.unexpected();
        return {};
    }


    [[nodiscard]]
    auto inspector_text_width(std::string_view text, const font_spec &spec) -> float
    {
        auto font = get_font_covering(spec, text);
        if (!font) return 0.F;

        int width  = 0;
        int height = 0;
        if (!TTF_GetStringSize(*font, text.data(), text.size(), &width, &height)) return 0.F;
        return static_cast<float>(width) / pixel_scale;
    }


    [[nodiscard]]
    auto draw_inspector_triangle(float cx, float cy, bool expanded, color fill) -> kei::result<>
    {
        const auto point = [&](float x, float y) -> SDL_FPoint
        {
            const auto physical = to_physical(vec2 { x, y });
            return { physical.x, physical.y };
        };

        auto vertices = std::vector<SDL_Vertex> {};
        vertices.reserve(3);

        if (expanded)
            emit_triangle(vertices, point(cx - 3.F, cy - 2.5F), point(cx + 3.F, cy - 2.5F),
                          point(cx, cy + 2.5F), fill, fill, fill);
        else
            emit_triangle(vertices, point(cx - 2.5F, cy - 3.F), point(cx + 2.5F, cy),
                          point(cx - 2.5F, cy + 3.F), fill, fill, fill);

        return render_geometry(renderer, vertices);
    }


    /// Outlines stay behind the panel so the page remains readable. The
    /// selected and hovered nodes are painted last and therefore win over the
    /// depth-colored outlines of their descendants.
    [[nodiscard]]
    auto draw_inspector_outlines(const node_data             &root,
                                 const widget::layout_result &layout,
                                 const node_data             *selected,
                                 const node_data             *hovered_node,
                                 const inspector_style       &style,
                                 std::optional<rect>         &selected_bounds,
                                 std::optional<rect>         &hovered_bounds) -> kei::result<>
    {
        auto draw_outlines
            = [&](auto &&self, const node_data &node, int depth) -> kei::result<>
        {
            if (!node.visible) return {};

            const auto *bounds = layout.find(node.id);
            if (bounds == nullptr) return {};

            const bool is_selected = selected == &node;
            const bool is_hovered  = !is_selected and hovered_node == &node;
            const auto tint        = is_selected ? style.selected
                                     : is_hovered
                                         ? style.hover
                                         : style.palette[static_cast<std::size_t>(depth)
                                                         % style.palette.size()];

            if (is_selected)
                selected_bounds = *bounds;
            else if (is_hovered)
                hovered_bounds = *bounds;

            if (!is_selected and !is_hovered)
                if (auto res = draw_border(to_physical(*bounds), 0.F, tint, style.line_width); !res)
                    return res;

            for (const auto &child : node.children)
                if (auto res = self(self, child, depth + 1); !res) return res;

            return {};
        };

        if (auto res = draw_outlines(draw_outlines, root, 0); !res) return res;

        if (hovered_bounds)
        {
            if (auto res = fill_raw(renderer, to_physical(*hovered_bounds),
                                    color { style.hover.r, style.hover.g, style.hover.b, 28 });
                !res)
                return res;
            if (auto res = draw_border(to_physical(*hovered_bounds), 0.F, style.hover,
                                       style.line_width * 2.F);
                !res)
                return res;
        }

        if (selected_bounds)
        {
            if (auto res
                = fill_raw(renderer, to_physical(*selected_bounds),
                           color { style.selected.r, style.selected.g, style.selected.b, 24 });
                !res)
                return res;
            if (auto res = draw_border(to_physical(*selected_bounds), 0.F, style.selected,
                                       style.line_width * 2.5F);
                !res)
                return res;
        }

        return {};
    }


    [[nodiscard]]
    auto build_inspector_details(const node_data             &root,
                                 const widget::layout_result *layout,
                                 const node_data             *detail_node,
                                 float                        panel_width,
                                 const inspector_style &style) -> std::vector<inspector_detail_line>
    {
        auto       lines             = std::vector<inspector_detail_line> {};
        const auto detail_char_width
            = std::max(1.F, inspector_text_width("M", style.row_font));
        const auto max_detail_bytes
            = static_cast<std::size_t>(std::max(12.F, (panel_width - 32.F) / detail_char_width));
        const auto add_note = [&lines, max_detail_bytes](std::string text)
        { lines.push_back({ {}, ellipsize(text, max_detail_bytes) }); };
        const auto add_field = [&lines, max_detail_bytes](std::string_view name, std::string value)
        {
            auto       label = std::format("{:<7} ", name);
            const auto budget
                = max_detail_bytes > label.size() ? max_detail_bytes - label.size() : 0;
            lines.push_back({ std::move(label), ellipsize(value, budget) });
        };

        if (detail_node != nullptr)
        {
            add_field("kind",
                      std::format("{}   control {}", widget::node_kind_to_string(detail_node->kind),
                                  control_kind_name(detail_node->control)));

            auto depth = 0;
            for (auto *parent = detail_node->parent; parent != nullptr; parent = parent->parent)
                depth++;

            add_field("id", std::string { detail_node->id.view() });

            if (const auto *bounds = layout != nullptr ? layout->find(detail_node->id) : nullptr)
                add_field("rect",
                          std::format("{:.0f}, {:.0f}   {:.0f} x {:.0f}", bounds->position.x,
                                      bounds->position.y, bounds->size.x, bounds->size.y));
            else
                add_field("rect", "hidden");

            add_field("depth", std::format("{}   parent {}", depth,
                                           detail_node->parent != nullptr
                                               ? node_short_label(*detail_node->parent)
                                               : std::string { "-" }));

            auto       flags    = std::string {};
            const auto add_flag = [&flags](std::string_view name)
            {
                if (!flags.empty()) flags += ", ";
                flags += name;
            };

            if (detail_node->disabled) add_flag("disabled");
            if (detail_node->focusable) add_flag("focusable");
            if (detail_node->floating) add_flag("floating");
            if (detail_node->scrollable) add_flag("scrollable");
            if (detail_node->modal) add_flag("modal");
            if (detail_node->multiline) add_flag("multiline");
            if (detail_node->selected) add_flag("selected");
            if (detail_node->checked) add_flag("checked");
            if (!detail_node->visible) add_flag("hidden");
            add_field("flags", flags.empty() ? "none" : flags);

            if (!detail_node->action.empty()) add_field("action", detail_node->action);
            if (!detail_node->text.empty())
            {
                const auto snippet = ellipsize(detail_node->text, max_detail_bytes);
                add_field("text", sleet::widget::sanitize_single_line(snippet));
            }
            if (detail_node->origin.file_name() != nullptr)
                add_field("source", std::format("{}:{}", file_stem(detail_node->origin.file_name()),
                                                detail_node->origin.line()));
        }
        else
        {
            add_field("kind", std::format("{}   control {}", widget::node_kind_to_string(root.kind),
                                          control_kind_name(root.control)));
            add_field("id", std::string { root.id.view() });
            add_field("rect", std::format("{:.0f}, {:.0f}   {:.0f} x {:.0f}",
                                          layout != nullptr ? layout->root.position.x : 0.F,
                                          layout != nullptr ? layout->root.position.y : 0.F,
                                          layout != nullptr ? layout->root.size.x : 0.F,
                                          layout != nullptr ? layout->root.size.y : 0.F));
            add_field("nodes", std::format("{}", inspector_hierarchy.size()));
            add_note("Click a node to inspect it.");
        }

        return lines;
    }


    /// Theme-derived painting values shared by the inspector helpers below.
    [[nodiscard]]
    auto inspector_style_for_theme() -> inspector_style
    {
        const auto scale      = pixel_scale;
        const auto line_width = std::max(1.F, scale);
        const auto hover_color
            = theme.focus.value_or(theme.accent.value_or(color { 90, 170, 255, 230 }));
        const auto selected_color = color { 255, 205, 120, 245 };

        auto row_font   = font_spec { .role = font_role::code, .size = 12.F };
        auto row_line_h = 14.F;
        if (auto font = get_font(row_font))
            row_line_h = std::max(12.F, static_cast<float>(TTF_GetFontHeight(*font)) / scale);

        return {
            .scale      = scale,
            .line_width = line_width,
            .row_line_h = row_line_h,
            .hover      = hover_color,
            .selected   = selected_color,
            .foreground = color { 232, 235, 240, 255 },
            .muted      = color { 150, 158, 170, 255 },
            .row_hover_bg = color { 38, 43, 51, 255 },
            .row_pin_bg   = color { 38, 80, 122, 255 },
            .guide        = color { 48, 55, 66, 220 },
            .syntax_punctuation = color { 128, 138, 152, 255 },
            .syntax_tag         = color { 95, 180, 232, 255 },
            .syntax_control     = color { 78, 201, 176, 255 },
            .syntax_id          = color { 229, 192, 123, 255 },
            .syntax_attribute   = color { 198, 146, 234, 255 },
            .syntax_string      = color { 163, 209, 138, 255 },
            .syntax_meta        = color { 126, 134, 146, 255 },
            .row_font           = row_font,
            .palette =
                {
                    color { 82, 190, 255, 210 },
                    color { 120, 220, 150, 200 },
                    color { 245, 205, 110, 200 },
                    color { 230, 140, 230, 200 },
                    color { 245, 160, 120, 200 },
                },
        };
    }


    [[nodiscard]]
    auto inspector_token_color(const inspector_style &style,
                               node_token_style       token_style,
                               bool                   node_visible,
                               bool                   is_selected) const -> color
    {
        if (!node_visible and !is_selected) return style.muted;

        // Selected rows keep the syntax colors but brighten them so the
        // pinned node still reads as a browser element row.
        if (is_selected)
        {
            switch (token_style)
            {
            case node_token_style::punctuation: return color { 200, 212, 228, 255 };
            case node_token_style::tag:         return color { 135, 205, 255, 255 };
            case node_token_style::control:     return color { 120, 228, 205, 255 };
            case node_token_style::id:          return color { 255, 220, 150, 255 };
            case node_token_style::attribute:   return color { 225, 185, 255, 255 };
            case node_token_style::string:      return color { 190, 230, 170, 255 };
            }
        }

        switch (token_style)
        {
        case node_token_style::punctuation: return style.syntax_punctuation;
        case node_token_style::tag:         return style.syntax_tag;
        case node_token_style::control:     return style.syntax_control;
        case node_token_style::id:          return style.syntax_id;
        case node_token_style::attribute:   return style.syntax_attribute;
        case node_token_style::string:      return style.syntax_string;
        }

        return style.foreground;
    }


    [[nodiscard]]
    auto inspector_panel_width() const noexcept -> float
    {
        if (viewport.x < 300.F or viewport.y < 180.F) return 0.F;

        const auto width
            = std::min(std::clamp(viewport.x * 0.46F, 360.F, 620.F), viewport.x - 24.F);
        return width >= 260.F ? width : 0.F;
    }


    /// Builds the docked inspector as a normal widget subtree. The application
    /// wraps the page and this panel in a bar, so the panel takes part in
    /// layout instead of floating above the page.
    [[nodiscard]]
    auto build_inspector_panel(const node_data &root, const widget::layout_result *previous_layout)
        -> node_data
    {
        using namespace sleet::widget;

        // A view rebuild can remove the selected or hovered node. Drop stale
        // ids so the panel never references a widget that no longer exists.
        if (inspector_selected and root.find(*inspector_selected) == nullptr)
            inspector_selected.reset();
        if (inspector_row_hovered and root.find(*inspector_row_hovered) == nullptr)
            inspector_row_hovered.reset();
        std::erase_if(inspector_collapsed,
                      [&root](const widget::widget_id &id) { return root.find(id) == nullptr; });

        inspector_root_id = root.id;
        inspector_hierarchy.clear();
        build_inspector_hierarchy(root, 0);
        refresh_inspector_visible();

        const auto style       = inspector_style_for_theme();
        const auto panel_width = inspector_panel_width();
        const auto row_h       = std::max(20.F, style.row_line_h + 6.F);
        const auto indent      = inspector_row_indent;

        inspector_row_height     = row_h;
        inspector_content_height = static_cast<float>(inspector_visible.size() + 1) * row_h;
        inspector_scroll         = inspector_snap_scroll(inspector_scroll);
        inspector_first_row      = inspector_first_visible();

        const auto panel_bg     = color { 16, 18, 22, 255 };
        const auto panel_border = color { 70, 78, 90, 255 };
        const auto tree_bg      = color { 11, 13, 17, 255 };
        const auto divider      = color { 60, 66, 76, 255 };
        const auto track_bg     = color { 45, 50, 60, 255 };
        const auto thumb_bg     = color { 120, 130, 145, 255 };

        const auto  detail_id   = inspector_selected ? inspector_selected
                                : inspector_hovered  ? inspector_hovered
                                                     : inspector_row_hovered;
        const auto *detail_node = detail_id ? root.find(*detail_id) : nullptr;

        auto lines
            = build_inspector_details(root, previous_layout, detail_node, panel_width, style);

        const auto header_h        = style.row_line_h + 4.F;
        const auto details_title_h = style.row_line_h + 6.F;
        const auto details_h
            = details_title_h + (static_cast<float>(lines.size()) * (style.row_line_h + 2.F));
        const auto hint_h       = style.row_line_h;
        const auto fixed_h      = header_h + 1.F + 1.F + details_h + hint_h + (6.F * 5.F);
        const auto tree_h       = std::max(row_h * 3.F, viewport.y - 24.F - fixed_h);
        const auto visible_rows = static_cast<std::size_t>(std::ceil(tree_h / row_h)) + 2;

        auto       rows = std::vector<node_data> {};
        const auto last = std::min(inspector_visible.size(), inspector_first_row + visible_rows);
        rows.reserve(last > inspector_first_row ? last - inspector_first_row : 0);

        for (auto i = inspector_first_row; i < last; i++)
        {
            const auto &entry       = inspector_hierarchy[inspector_visible[i]];
            const bool  is_selected = inspector_selected and *inspector_selected == entry.id;
            const bool  is_row_hovered
                = inspector_row_hovered and *inspector_row_hovered == entry.id;
            const bool is_page_hovered
                = !is_row_hovered and inspector_hovered and *inspector_hovered == entry.id;
            const bool is_hovered = !is_selected and (is_row_hovered or is_page_hovered);
            const bool expanded   = !inspector_collapsed.contains(entry.id);

            const auto row_bg = is_selected ? style.row_pin_bg
                              : is_hovered  ? style.row_hover_bg
                                            : color { 0, 0, 0, 0 };

            auto cells = std::vector<node_data> {};
            cells.reserve(8);

            if (entry.depth > 0)
                cells.push_back(widget::to_data(widget::box()
                                                | width(static_cast<float>(entry.depth) * indent)));

            const auto chevron = !entry.has_children ? std::string {}
                               : expanded            ? std::string { "v" }
                                                     : std::string { ">" };
            cells.push_back(widget::to_data(
                widget::label(chevron) | width(inspector_disclosure_width)
                | text_role(font_role::code) | text_size(12.F)
                | foreground(is_selected           ? color { 255, 255, 255, 255 }
                             : entry.node->visible ? color { 170, 180, 195, 255 }
                                                   : color { 104, 111, 121, 255 })
                | text_align(text_alignment::center) | text_wrap(text_wrap_mode::no_wrap)));

            const auto row_text = node_row_label(*entry.node, previous_layout != nullptr
                                                                  ? previous_layout->find(entry.id)
                                                                  : nullptr);

            for (const auto &token : row_text.primary)
                cells.push_back(widget::to_data(
                    widget::label(token.text) | text_role(font_role::code) | text_size(12.F)
                    | foreground(
                        inspector_token_color(style, token.style, entry.node->visible, is_selected))
                    | text_wrap(text_wrap_mode::no_wrap)));

            if (!row_text.meta.empty())
            {
                cells.push_back(widget::to_data(widget::box() | hexpand()));
                cells.push_back(widget::to_data(
                    widget::label(row_text.meta) | text_role(font_role::code) | text_size(12.F)
                    | foreground(is_selected           ? color { 205, 214, 226, 255 }
                                 : entry.node->visible ? style.syntax_meta
                                                       : color { 104, 111, 121, 255 })
                    | text_wrap(text_wrap_mode::no_wrap)));
            }

            auto row = widget::to_data(
                widget::row() | id(std::format("sleet.inspector.row/{}", entry.id.view()))
                | width(sizing::fill()) | height(row_h)
                | padding(math::edge_insets { 0.F, 8.F, 0.F, 6.F }) | background(row_bg)
                | valign(widget::align::center) | clip());

            // Hovering a row highlights the corresponding page widget through
            // the outline pass; the row itself needs a border so the active
            // tree entry is readable against the tree background.
            if (is_hovered) widget::border(style.hover).apply(row);

            row.children = std::move(cells);
            rows.push_back(std::move(row));
        }

        auto tree = widget::to_data(widget::column() | id(inspector_tree_id) | width(sizing::fill())
                                    | height(sizing::fill()) | background(tree_bg) | radius(5.F)
                                    | clip());
        tree.children = std::move(rows);

        auto tree_area = widget::to_data(widget::row() | width(sizing::fill())
                                         | height(sizing::fill()) | gap(4.F));
        tree_area.children.push_back(std::move(tree));

        if (inspector_content_height > tree_h and tree_h > 0.F)
        {
            const auto max_scroll = std::max(1.F, inspector_content_height - tree_h);
            const auto thumb_h    = std::max(18.F, tree_h * tree_h / inspector_content_height);
            const auto travel     = std::max(1.F, tree_h - thumb_h);
            const auto thumb_y    = std::clamp(inspector_scroll / max_scroll, 0.F, 1.F) * travel;

            auto track = widget::to_data(widget::column() | width(5.F) | height(sizing::fill())
                                         | background(track_bg) | radius(2.5F));
            track.children.push_back(
                widget::to_data(widget::box() | width(sizing::fill()) | height(thumb_y)));
            track.children.push_back(widget::to_data(widget::box() | width(sizing::fill())
                                                     | height(thumb_h) | background(thumb_bg)
                                                     | radius(2.5F)));
            track.children.push_back(widget::to_data(widget::spacer()));
            tree_area.children.push_back(std::move(track));
        }

        auto header = widget::to_data(widget::row() | width(sizing::fill()) | height(header_h)
                                      | valign(widget::align::center));
        header.children.push_back(
            widget::to_data(widget::label("SLEET INSPECTOR") | text_role(font_role::caption)
                            | text_weight(font_weight::bold) | foreground(style.hover)));
        header.children.push_back(widget::to_data(widget::spacer()));
        header.children.push_back(
            widget::to_data(widget::label(std::format("{} nodes", inspector_hierarchy.size()))
                            | text_role(font_role::caption) | foreground(style.muted)));

        auto rule         = widget::to_data(widget::box() | width(sizing::fill()) | height(1.F)
                                            | background(divider));
        auto details_rule = widget::to_data(widget::box() | width(sizing::fill()) | height(1.F)
                                            | background(divider));

        auto details = widget::to_data(widget::column() | width(sizing::fill()) | gap(2.F));
        details.children.push_back(
            widget::to_data(widget::label(inspector_selected ? "DETAILS   pinned" : "DETAILS")
                            | text_role(font_role::caption) | text_weight(font_weight::bold)
                            | foreground(inspector_selected ? style.selected : style.muted)));

        for (const auto &line : lines)
        {
            auto row = widget::to_data(widget::row() | width(sizing::fill()) | gap(6.F));
            if (!line.label.empty())
                row.children.push_back(widget::to_data(
                    widget::label(line.label) | text_role(font_role::code) | text_size(12.F)
                    | foreground(style.syntax_meta) | text_wrap(text_wrap_mode::no_wrap)));
            row.children.push_back(widget::to_data(
                widget::label(line.value) | text_role(font_role::code) | text_size(12.F)
                | foreground(style.foreground) | text_wrap(text_wrap_mode::no_wrap)));
            details.children.push_back(std::move(row));
        }

        auto hint = widget::to_data(
            widget::label(
                ellipsize("Click to pin  |  arrows navigate  |  Esc release",
                          static_cast<std::size_t>(std::max(12.F, (panel_width - 32.F) / 6.4F))))
            | text_role(font_role::caption) | foreground(style.muted)
            | text_wrap(text_wrap_mode::no_wrap));

        auto panel
            = widget::to_data(widget::column() | id(inspector_panel_id) | width(sizing::fill())
                              | height(sizing::fill()) | padding(12.F) | gap(6.F)
                              | background(panel_bg) | border(panel_border) | clip());
        panel.children.push_back(std::move(header));
        panel.children.push_back(std::move(rule));
        panel.children.push_back(std::move(tree_area));
        panel.children.push_back(std::move(details_rule));
        panel.children.push_back(std::move(details));
        panel.children.push_back(std::move(hint));

        return panel;
    }


    /// Drops every cached inspector geometry and interaction flag. Called when
    /// the inspector is disabled or the viewport is too small to host it.
    void reset_inspector_state() noexcept
    {
        inspector_panel.reset();
        inspector_tree.reset();
        inspector_root_id.reset();
        inspector_hierarchy.clear();
        inspector_visible.clear();
        inspector_row_height     = 0.F;
        inspector_content_height = 0.F;
        inspector_first_row      = 0;
        inspector_row_hovered.reset();
        inspector_keyboard_focus   = false;
        inspector_pointer_captured = false;
    }


    /// Paints the diagnostic overlay around page widgets. The panel itself is
    /// an ordinary widget subtree, so it is drawn by draw_node with the rest of
    /// the page.
    [[nodiscard]]
    auto draw_inspector(const node_data &root, const widget::layout_result &layout) -> kei::result<>
    {
        if (!inspector_enabled)
        {
            reset_inspector_state();
            return {};
        }

        // The application docks the page inside a bar together with the
        // inspector panel. Outlines and details belong to the page subtree,
        // not to the dock wrapper or the panel's own widgets.
        const auto *page_root = inspector_root_id ? root.find(*inspector_root_id) : nullptr;
        if (page_root == nullptr) page_root = &root;

        if (inspector_selected and page_root->find(*inspector_selected) == nullptr)
            inspector_selected.reset();
        if (inspector_row_hovered and page_root->find(*inspector_row_hovered) == nullptr)
            inspector_row_hovered.reset();
        std::erase_if(inspector_collapsed, [page_root](const widget::widget_id &id)
                      { return page_root->find(id) == nullptr; });

        inspector_panel.reset();
        inspector_tree.reset();
        if (const auto *panel = layout.find(inspector_panel_id)) inspector_panel = *panel;
        if (const auto *tree = layout.find(inspector_tree_id)) inspector_tree = *tree;

        if (!inspector_panel)
        {
            inspector_row_height     = 0.F;
            inspector_content_height = 0.F;
            inspector_first_row      = 0;
            inspector_row_hovered.reset();
            inspector_keyboard_focus   = false;
            inspector_pointer_captured = false;
        }

        const auto style = inspector_style_for_theme();

        const auto *selected = inspector_selected ? page_root->find(*inspector_selected) : nullptr;
        const auto *hovered_node
            = inspector_row_hovered
                ? page_root->find(*inspector_row_hovered)
                : (inspector_hovered ? page_root->find(*inspector_hovered) : nullptr);

        auto selected_bounds = std::optional<rect> {};
        auto hovered_bounds  = std::optional<rect> {};
        if (auto res = draw_inspector_outlines(*page_root, layout, selected, hovered_node, style,
                                               selected_bounds, hovered_bounds);
            !res)
            return res;

        // A small chip above the page widget names it without requiring the
        // pointer to travel to the tree.
        if (inspector_hovered)
        {
            const auto *chip_node   = page_root->find(*inspector_hovered);
            const auto *chip_bounds = chip_node != nullptr ? layout.find(chip_node->id) : nullptr;

            if (chip_node != nullptr and chip_bounds != nullptr)
            {
                const auto label = ellipsize(node_short_label(*chip_node), 48);
                const auto width
                    = inspector_text_width(label, font_spec { .role = font_role::caption });

                if (width > 0.F)
                {
                    const auto chip = vec2 { width + 12.F, style.row_line_h + 6.F };

                    auto x = std::clamp(chip_bounds->position.x, 4.F,
                                        std::max(4.F, viewport.x - chip.x - 4.F));
                    auto y = chip_bounds->position.y - chip.y - 2.F;
                    if (y < 4.F)
                        y = std::min(std::max(4.F, viewport.y - chip.y - 4.F),
                                     chip_bounds->bottom() + 2.F);
                    y = std::max(4.F, y);

                    const auto chip_rect = rect { x, y, chip.x, chip.y };
                    if (auto res = fill_rounded(renderer, to_physical(chip_rect), 4.F * pixel_scale,
                                                color { 16, 18, 22, 236 });
                        !res)
                        return res;
                    if (auto res = draw_border(to_physical(chip_rect), 4.F * pixel_scale,
                                               style.hover, style.line_width);
                        !res)
                        return res;
                    if (auto res = draw_inspector_text(x + 6.F, y + 3.F, label,
                                                       font_spec { .role = font_role::caption },
                                                       style.foreground);
                        !res)
                        return res;
                }
            }
        }

        return {};
    }


    [[nodiscard]]
    auto draw_node(const node_data &node, const widget::layout_result &layout) -> kei::result<>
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
            if (auto res
                = draw_border(physical, radius, *border, border_width_for(node) * pixel_scale);
                !res)
                return res;

        if (node.is_bar())
            if (const auto divider = widget::bar_divider_rect(node, layout))
            {
                const auto tint = theme.border.value_or(color { 70, 78, 90, 220 });

                if (node.bar_vertical)
                {
                    const auto line
                        = rect { divider->position.x,
                                 divider->position.y + std::floor(divider->size.y / 2.F),
                                 divider->size.x, 1.F };
                    if (auto res = fill_raw(renderer, to_physical(line), tint); !res) return res;
                }
                else
                {
                    const auto line
                        = rect { divider->position.x + std::floor(divider->size.x / 2.F),
                                 divider->position.y, 1.F, divider->size.y };
                    if (auto res = fill_raw(renderer, to_physical(line), tint); !res) return res;
                }
            }

        if (node.control == widget::control_kind::checkbox_indicator
            or node.control == widget::control_kind::radio_indicator)
            if (auto res = draw_indicator(node, physical); !res) return res;

        if (node.control == widget::control_kind::slider)
            if (auto res = draw_slider(node, *bounds); !res) return res;

        if (node.control == widget::control_kind::combo_box)
            if (auto res = draw_combo_chevron(node, *bounds); !res) return res;

        if (node.control == widget::control_kind::tree_item)
            if (auto res = draw_tree_chevron(node, *bounds); !res) return res;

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


    /// Applies every clipping ancestor of a floating node. Floating nodes are
    /// painted in a separate pass, so they cannot rely on draw_node's recursive
    /// clip stack.
    [[nodiscard]]
    auto enter_ancestor_clips(const node_data &node, const widget::layout_result &layout)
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
    auto draw_floating(const node_data &node, const widget::layout_result &layout) -> kei::result<>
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
};


sleet::render_context::render_context(SDL_Renderer *renderer, widget::theme theme)
    : m_impl { std::make_unique<impl>(renderer, std::move(theme)) }
{
    if (renderer == nullptr) throw kei::error { "render_context requires a renderer." };

    if (!SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND))
        throw sleet::sdl_error { "Failed to enable alpha blending." };

    auto body_font = m_impl->get_font(widget::font_spec {});
    if (!body_font) throw std::move(body_font.error());
}


sleet::render_context::~render_context()                                              = default;
sleet::render_context::render_context(render_context &&) noexcept                     = default;
auto sleet::render_context::operator=(render_context &&) noexcept -> render_context & = default;


auto sleet::render_context::measure_text(std::string_view         text,
                                         const widget::font_spec &font,
                                         std::optional<float>     width_limit,
                                         widget::text_wrap_mode   wrap) -> kei::result<math::vec2>
{
    auto ttf_font = m_impl->get_font(font);
    if (!ttf_font) return std::move(ttf_font.error()).unexpected();

    if (text.empty()) return vec2 { 0.F, 0.F };

    auto lines = m_impl->wrapped_lines(font, text, width_limit, wrap);
    if (!lines) return std::move(lines.error()).unexpected();
    if ((*lines)->empty()) return vec2 { 0.F, 0.F };

    float width = 0.F;
    for (const auto &line : **lines) width = std::max(width, line.width);

    const auto font_height  = static_cast<float>(std::max(1, TTF_GetFontHeight(*ttf_font)));
    const auto line_height  = font_height / m_impl->pixel_scale;
    const auto total_height = line_height * static_cast<float>((*lines)->size());
    return vec2 { width, total_height };
}


auto sleet::render_context::line_height(const widget::font_spec &font) -> kei::result<float>
{
    auto ttf_font = m_impl->get_font(font);
    if (!ttf_font) return std::move(ttf_font.error()).unexpected();

    return static_cast<float>(std::max(1, TTF_GetFontHeight(*ttf_font))) / m_impl->pixel_scale;
}


auto sleet::render_context::measure_lines(std::string_view         text,
                                          const widget::font_spec &font,
                                          std::optional<float>     width_limit,
                                          widget::text_wrap_mode   wrap)
    -> kei::result<std::vector<text_line>>
{
    if (text.empty()) return std::vector<text_line> { text_line {} };

    auto lines = m_impl->editor_lines(font, text, width_limit, wrap);
    if (!lines) return std::move(lines.error()).unexpected();

    std::vector<text_line> result;
    result.reserve((*lines)->size());

    for (const auto &line : **lines)
        result.push_back({ line.begin, line.begin + line.text.size(), line.width });

    if (result.empty()) result.push_back(text_line {});
    return result;
}


auto sleet::render_context::render(const widget::node_data     &root,
                                   const widget::layout_result &layout) -> kei::result<>
{
    // Interaction state is fixed for the duration of a frame.
    m_impl->amounts_cache.clear();

    const auto background = m_impl->theme.base.bg.value_or(color { 0, 0, 0, 255 });
    if (!SDL_SetRenderDrawColor(m_impl->renderer, background.r, background.g, background.b,
                                background.a))
        return sleet::sdl_error { "Failed to set the clear color." }.unexpected();

    if (!SDL_RenderClear(m_impl->renderer))
        return sleet::sdl_error { "Failed to clear the renderer." }.unexpected();

    if (auto res = m_impl->apply_viewport_clip(); !res) return res;

    auto result = m_impl->draw_node(root, layout);

    // Floating content (combo-box popups and other overlays) is painted above
    // every in-flow node, in ascending z-order.
    if (result)
        for (const auto &entry : layout.floating)
        {
            const auto *node = root.find(entry.id);
            if (node == nullptr or node == &root) continue;
            if (auto drawn = m_impl->draw_floating(*node, layout); !drawn)
            {
                result = std::move(drawn.error()).unexpected();
                break;
            }
        }

    if (result) result = m_impl->draw_tooltip();
    if (result) result = m_impl->draw_toasts();
    if (result) result = m_impl->draw_inspector(root, layout);

    const bool cleared = SDL_SetRenderClipRect(m_impl->renderer, nullptr);

    if (!result) return result;
    if (!cleared)
        return sleet::sdl_error { "Failed to clear the render clip rectangle." }.unexpected();

    return {};
}


void sleet::render_context::set_theme(widget::theme theme)
{
    auto previous = std::move(m_impl->theme);

    m_impl->clear_text_cache();
    m_impl->clear_wrap_cache();
    m_impl->clear_fonts();
    m_impl->theme = std::move(theme);

    // Validate the new theme before the next frame. If the body face cannot be
    // opened, restore the old theme so the context remains usable.
    if (auto body_font = m_impl->get_font(widget::font_spec {}); !body_font)
    {
        m_impl->clear_text_cache();
        m_impl->clear_wrap_cache();
        m_impl->clear_fonts();
        m_impl->theme = std::move(previous);
        throw std::move(body_font.error());
    }
}

void sleet::render_context::set_hovered(std::optional<widget::widget_id> id) noexcept
{ m_impl->hovered = std::move(id); }

void sleet::render_context::set_pressed(std::optional<widget::widget_id> id) noexcept
{ m_impl->pressed = std::move(id); }

void sleet::render_context::set_interaction_progress(
    std::unordered_map<widget::widget_id, interaction_progress> progress) noexcept
{
    m_impl->progress     = std::move(progress);
    m_impl->has_progress = true;
}

void sleet::render_context::set_scroll_metrics(
    std::unordered_map<widget::widget_id, widget::scroll_metrics> metrics) noexcept
{ m_impl->scrolls = std::move(metrics); }

void sleet::render_context::set_tooltip(std::string text, math::rect anchor)
{
    m_impl->tooltip_text   = std::move(text);
    m_impl->tooltip_anchor = anchor;
}

void sleet::render_context::clear_tooltip() noexcept
{
    m_impl->tooltip_text.clear();
    m_impl->tooltip_anchor.reset();
}

void sleet::render_context::set_toasts(std::vector<toast_message> toasts)
{ m_impl->toasts = std::move(toasts); }

void sleet::render_context::set_inspector(inspector_state state) noexcept
{
    m_impl->inspector_enabled = state.enabled;
    m_impl->inspector_hovered = std::move(state.hovered);
}

auto sleet::render_context::inspector_selected() const noexcept -> std::optional<widget::widget_id>
{ return m_impl->inspector_selected; }

auto sleet::render_context::inspector_has_keyboard_focus() const noexcept -> bool
{ return m_impl->inspector_keyboard_focus; }

auto sleet::render_context::inspector_panel_rect() const noexcept -> std::optional<math::rect>
{ return m_impl->inspector_panel; }

auto sleet::render_context::inspector_tree_rect() const noexcept -> std::optional<math::rect>
{ return m_impl->inspector_tree; }

auto sleet::render_context::inspector_panel_width() const noexcept -> float
{ return m_impl->inspector_panel_width(); }

auto sleet::render_context::inspector_panel_node(const widget::node_data     &page_root,
                                                 const widget::layout_result *previous_layout)
    -> std::optional<widget::node_data>
{
    if (!m_impl->inspector_enabled) return std::nullopt;
    if (m_impl->inspector_panel_width() <= 0.F) return std::nullopt;

    return m_impl->build_inspector_panel(page_root, previous_layout);
}

auto sleet::render_context::inspector_contains(float x, float y) const noexcept -> bool
{
    return m_impl->inspector_enabled and m_impl->inspector_panel
       and m_impl->inspector_panel->contains({ x, y });
}

auto sleet::render_context::inspector_pointer_move(float x, float y) -> bool
{
    if (!m_impl->inspector_enabled) return false;

    if (m_impl->inspector_panel and m_impl->inspector_panel->contains({ x, y }))
    {
        if (const auto row = m_impl->inspector_row_at(x, y))
            m_impl->inspector_row_hovered
                = m_impl->inspector_hierarchy[m_impl->inspector_visible[*row]].id;
        else
            m_impl->inspector_row_hovered.reset();

        return true;
    }

    m_impl->inspector_row_hovered.reset();
    return m_impl->inspector_pointer_captured;
}

auto sleet::render_context::inspector_pointer_down(float x, float y, int clicks) -> bool
{
    if (!m_impl->inspector_enabled or !m_impl->inspector_panel) return false;
    if (!m_impl->inspector_panel->contains({ x, y })) return false;

    m_impl->inspector_keyboard_focus   = true;
    m_impl->inspector_pointer_captured = true;

    const auto row_index = m_impl->inspector_row_at(x, y);
    if (!row_index) return true;

    const auto &entry      = m_impl->inspector_hierarchy[m_impl->inspector_visible[*row_index]];
    const auto  row        = m_impl->inspector_row_rect(*row_index);
    const auto  disclosure
        = rect { row.position.x + 6.F + (static_cast<float>(entry.depth) * inspector_row_indent),
                                    row.position.y, inspector_disclosure_width, row.size.y };

    if (entry.has_children and disclosure.contains({ x, y }))
    {
        // The first press already toggled the row; a double-click on the
        // triangle should not toggle it back.
        if (clicks <= 1) m_impl->toggle_inspector_collapse(entry.id);
        return true;
    }

    if (clicks >= 2 and entry.has_children)
        m_impl->toggle_inspector_collapse(entry.id);
    else
        m_impl->select_inspector_row(*row_index);

    return true;
}

auto sleet::render_context::inspector_pointer_up(float x, float y) -> bool
{
    (void)x;
    (void)y;

    if (!m_impl->inspector_enabled)
    {
        m_impl->inspector_pointer_captured = false;
        return false;
    }

    const bool captured                = m_impl->inspector_pointer_captured;
    m_impl->inspector_pointer_captured = false;
    return captured;
}

auto sleet::render_context::inspector_wheel(float x, float y, float delta) -> bool
{
    if (!m_impl->inspector_enabled or !m_impl->inspector_panel) return false;
    if (!m_impl->inspector_panel->contains({ x, y })) return false;

    if (m_impl->inspector_tree and m_impl->inspector_tree->contains({ x, y })
        and m_impl->inspector_content_height > m_impl->inspector_tree->size.y
        and std::isfinite(delta))
    {
        m_impl->inspector_scroll = m_impl->inspector_snap_scroll(
            m_impl->inspector_scroll - (delta * m_impl->inspector_row_height * 3.F));
        m_impl->inspector_first_row = m_impl->inspector_first_visible();

        // The pointer stays put while the rows move under it, so refresh the
        // hovered row against the new offset.
        if (const auto row = m_impl->inspector_row_at(x, y))
            m_impl->inspector_row_hovered
                = m_impl->inspector_hierarchy[m_impl->inspector_visible[*row]].id;
        else
            m_impl->inspector_row_hovered.reset();
    }

    return true;
}

auto sleet::render_context::inspector_key(std::uint32_t key) -> bool
{
    if (!m_impl->inspector_enabled or !m_impl->inspector_keyboard_focus) return false;

    if (key == SDLK_ESCAPE)
    {
        m_impl->inspector_keyboard_focus = false;
        return true;
    }

    const auto count   = m_impl->inspector_visible.size();
    const auto current = m_impl->inspector_selected_position();
    const auto select  = [this](std::size_t index) { m_impl->select_inspector_row(index); };

    if (key == SDLK_DOWN)
    {
        if (count > 0) select(current ? std::min(*current + 1, count - 1) : 0);
        return true;
    }

    if (key == SDLK_UP)
    {
        if (count > 0) select(current ? (*current == 0 ? 0 : *current - 1) : count - 1);
        return true;
    }

    if (key == SDLK_HOME)
    {
        if (count > 0) select(0);
        return true;
    }

    if (key == SDLK_END)
    {
        if (count > 0) select(count - 1);
        return true;
    }

    if (key == SDLK_PAGEUP or key == SDLK_PAGEDOWN)
    {
        if (count == 0) return true;

        auto page = std::size_t { 1 };
        if (m_impl->inspector_tree and m_impl->inspector_row_height > 0.F)
            page = std::max<std::size_t>(1, static_cast<std::size_t>(m_impl->inspector_tree->size.y
                                                                     / m_impl->inspector_row_height)
                                                - 1);

        if (!current)
            select(key == SDLK_PAGEUP ? 0 : count - 1);
        else if (key == SDLK_PAGEUP)
            select(*current > page ? *current - page : 0);
        else
            select(std::min(*current + page, count - 1));

        return true;
    }

    if (key == SDLK_LEFT)
    {
        if (!current) return true;

        const auto &entry = m_impl->inspector_hierarchy[m_impl->inspector_visible[*current]];

        if (entry.has_children and !m_impl->inspector_collapsed.contains(entry.id))
        {
            m_impl->toggle_inspector_collapse(entry.id);
            if (const auto position = m_impl->inspector_selected_position())
                m_impl->ensure_inspector_visible(*position);
        }
        else if (!entry.parent.empty())
        {
            for (std::size_t i = *current; i > 0; i--)
            {
                const auto &candidate
                    = m_impl->inspector_hierarchy[m_impl->inspector_visible[i - 1]];
                if (candidate.id == entry.parent)
                {
                    select(i - 1);
                    break;
                }
            }
        }

        return true;
    }

    if (key == SDLK_RIGHT)
    {
        if (!current)
        {
            if (count > 0) select(0);
            return true;
        }

        const auto &entry = m_impl->inspector_hierarchy[m_impl->inspector_visible[*current]];

        if (entry.has_children and m_impl->inspector_collapsed.contains(entry.id))
        {
            m_impl->toggle_inspector_collapse(entry.id);
        }
        else if (entry.has_children and *current + 1 < count)
        {
            const auto &child
                = m_impl->inspector_hierarchy[m_impl->inspector_visible[*current + 1]];
            if (child.depth == entry.depth + 1) select(*current + 1);
        }

        return true;
    }

    if (key == SDLK_RETURN or key == SDLK_KP_ENTER or key == SDLK_SPACE)
    {
        if (current)
        {
            const auto &entry = m_impl->inspector_hierarchy[m_impl->inspector_visible[*current]];
            if (entry.has_children) m_impl->toggle_inspector_collapse(entry.id);
        }
        return true;
    }

    // While the inspector owns keyboard navigation, keep stray typing out of
    // the application behind it. Clicking the page returns focus.
    return true;
}

void sleet::render_context::inspector_release_focus() noexcept
{ m_impl->inspector_keyboard_focus = false; }

void sleet::render_context::inspector_clear_selection() noexcept
{ m_impl->inspector_selected.reset(); }

void sleet::render_context::set_focused(std::optional<widget::widget_id> id) noexcept
{ m_impl->focused = std::move(id); }

void sleet::render_context::set_text_selection(std::optional<widget::widget_id> id,
                                               widget::text_selection           selection,
                                               float                            scroll_y) noexcept
{
    m_impl->editing          = std::move(id);
    m_impl->selection        = selection;
    m_impl->selection_scroll = std::isfinite(scroll_y) ? std::max(0.F, scroll_y) : 0.F;

    if (m_impl->editing) m_impl->text_scrolls[*m_impl->editing] = m_impl->selection_scroll;
}

void sleet::render_context::set_viewport(math::vec2 viewport) noexcept
{ m_impl->viewport = viewport; }

void sleet::render_context::set_pixel_scale(float scale) noexcept
{ m_impl->set_pixel_scale(scale); }

void sleet::render_context::set_preedit(std::optional<widget::widget_id> id,
                                        std::string                      text,
                                        std::size_t                      caret) noexcept
{
    m_impl->preedit_id    = std::move(id);
    m_impl->preedit_text  = std::move(text);
    m_impl->preedit_caret = caret;
}


auto sleet::render_context::text_input_caret_rect(const widget::node_data      &node,
                                                  const math::rect             &bounds,
                                                  const widget::text_selection &selection)
    -> std::optional<math::rect>
{
    if (node.control != widget::control_kind::text_input) return std::nullopt;

    const auto content = bounds.inset(node.padding);
    if (content.size.x <= 0.F or content.size.y <= 0.F) return std::nullopt;

    auto font = m_impl->get_font_covering(node.font, node.text);
    if (!font) return std::nullopt;

    auto       preedit_width  = 0.F;
    auto       preedit_prefix = 0.F;
    const auto has_preedit
        = m_impl->preedit_id and *m_impl->preedit_id == node.id and !m_impl->preedit_text.empty();
    if (has_preedit)
    {
        auto preedit_font = m_impl->get_font_covering(node.font, m_impl->preedit_text);
        if (!preedit_font) return std::nullopt;

        auto width = m_impl->measure_line(*preedit_font, m_impl->preedit_text);
        if (!width) return std::nullopt;
        preedit_width = *width;

        const auto caret_offset = widget::clamp_offset(m_impl->preedit_text, m_impl->preedit_caret);
        auto       prefix       = m_impl->measure_line(
            *preedit_font, std::string_view { m_impl->preedit_text }.substr(0, caret_offset));
        if (!prefix) return std::nullopt;
        preedit_prefix = *prefix;
    }

    auto alignment = widget::text_alignment_of(node);
    if (alignment == text_alignment::justify) alignment = text_alignment::left;

    if (node.multiline)
    {
        auto lines = m_impl->editor_lines(node.font, node.text, content.size.x, node.wrap);
        if (!lines) return std::nullopt;

        const auto line_height
            = static_cast<float>(std::max(1, TTF_GetFontHeight(*font))) / m_impl->pixel_scale;
        const auto scroll = [&]
        {
            const auto it = m_impl->text_scrolls.find(node.id);
            return it != m_impl->text_scrolls.end() ? it->second : 0.F;
        }();

        auto index   = std::size_t { 0 };
        auto caret_x = 0.F;

        if (!(*lines)->empty())
        {
            auto position = m_impl->caret_in_lines(node, **lines, selection.caret);
            if (!position) return std::nullopt;
            index   = position->line;
            caret_x = position->x;
        }

        const auto line_width = (*lines)->empty() ? 0.F : (**lines)[index].width;
        const auto left = content.position.x
                        + widget::text_alignment_offset(alignment, content.size.x - line_width);

        if (has_preedit) caret_x += preedit_prefix;

        return math::rect {
            left + caret_x,
            content.position.y + (line_height * static_cast<float>(index)) - scroll + 2.F,
            2.F,
            std::max(0.F, line_height - 4.F),
        };
    }

    auto view = m_impl->text_input_caret(*font, node.text, content.size.x, selection, alignment,
                                         preedit_width);
    if (!view) return std::nullopt;

    auto caret_x = view->offset + view->caret_x - view->scroll;
    if (has_preedit) caret_x += preedit_prefix;

    return math::rect {
        content.position.x + caret_x,
        content.position.y + 2.F,
        2.F,
        std::max(0.F, content.size.y - 4.F),
    };
}
