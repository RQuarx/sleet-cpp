#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <span>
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


namespace sleet::render_detail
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

    constexpr auto inspector_row_indent = 13.F;

    constexpr auto inspector_disclosure_width = 14.F;

    constexpr auto inspector_panel_id = "sleet.inspector.panel";

    constexpr auto inspector_tree_id = "sleet.inspector.tree";

    constexpr auto inspector_detail_label_width = 64.F;

    constexpr auto inspector_type_width = 68.F;

    constexpr auto inspector_detail_value_size = 11.5F;

    /// A row's parts, rendered as native inspector columns instead of
    /// markup-like text.
    struct node_row_text
    {
        std::string type;
        std::string id;
        std::string summary;
        std::string state;
        std::string meta;
    };

    struct font_key
    {
        std::string        path;
        int                index = 0;
        int                size  = 16;
        TTF_FontStyleFlags flags = TTF_STYLE_NORMAL;

        [[nodiscard]] friend auto operator==(const font_key &, const font_key &) noexcept -> bool
            = default;
    };

    [[nodiscard]]
    inline auto hash_mix(std::size_t seed, std::size_t value) noexcept -> std::size_t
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

        [[nodiscard]] friend auto operator==(const family_key &, const family_key &) noexcept
            -> bool = default;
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

        [[nodiscard]] friend auto operator==(const fallback_key &, const fallback_key &) noexcept
            -> bool = default;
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
    auto to_sdl_rect(const rect &value) noexcept -> SDL_Rect;

    [[nodiscard]]
    auto to_frect(const rect &value) noexcept -> SDL_FRect;

    [[nodiscard]]
    auto intersect(const SDL_Rect &lhs, const SDL_Rect &rhs) noexcept -> SDL_Rect;

    [[nodiscard]]
    auto control_type_name(sleet::widget::control_kind kind) noexcept -> std::string_view;

    [[nodiscard]]
    auto node_type_name(const node_data &node) noexcept -> std::string_view;

    [[nodiscard]]
    auto ellipsize(std::string_view text, std::size_t max_bytes) -> std::string;

    [[nodiscard]]
    auto file_stem(std::string_view path) noexcept -> std::string_view;

    [[nodiscard]]
    auto node_source(const node_data &node) -> std::optional<std::string>;

    [[nodiscard]]
    auto node_id_is_generated(std::string_view id) noexcept -> bool;

    [[nodiscard]]
    auto node_short_label(const node_data &node) -> std::string;

    [[nodiscard]]
    auto node_row_label(const node_data &node, const rect *bounds) -> node_row_text;

    [[nodiscard]]
    auto align_offset(sleet::widget::align alignment, float free_space) noexcept -> float;

    [[nodiscard]]
    inline auto vertex(SDL_FPoint point, color value) noexcept -> SDL_Vertex
    {
        return {
            .position = point,
            .color = { static_cast<float>(value.r) / 255.F, static_cast<float>(value.g) / 255.F,
                      static_cast<float>(value.b) / 255.F, static_cast<float>(value.a) / 255.F },
            .tex_coord = { 0.F, 0.F },
        };
    }


    /// Fixed-capacity scratch storage for one shape. Rounded corners have a
    /// compile-time maximum, so frame draws do not allocate a vector for every
    /// surface, track, or border.
    template <typename T, std::size_t Capacity>
    struct scratch_buffer
    {
        std::array<T, Capacity> storage {};
        std::size_t             count = 0;


        void push_back(const T &value) noexcept
        {
            assert(count < Capacity);
            storage[count++] = value;
        }

        [[nodiscard]] auto operator[](std::size_t index) noexcept -> T & { return storage[index]; }
        [[nodiscard]] auto operator[](std::size_t index) const noexcept -> const T &
        { return storage[index]; }

        [[nodiscard]] auto data() noexcept -> T * { return storage.data(); }
        [[nodiscard]] auto data() const noexcept -> const T * { return storage.data(); }
        [[nodiscard]] auto size() const noexcept -> std::size_t { return count; }
        [[nodiscard]] auto begin() noexcept { return storage.begin(); }
        [[nodiscard]]
        auto end() noexcept
        { return storage.begin() + static_cast<std::ptrdiff_t>(count); }
        [[nodiscard]] auto begin() const noexcept { return storage.begin(); }
        [[nodiscard]]
        auto end() const noexcept
        { return storage.begin() + static_cast<std::ptrdiff_t>(count); }
    };


    [[nodiscard]]
    auto render_geometry(SDL_Renderer *renderer, std::span<const SDL_Vertex> vertices)
        -> kei::result<>;

    template <typename Buffer>
    void emit_triangle(
        Buffer &vertices, SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, color ca, color cb, color cc)
    {
        vertices.push_back(vertex(a, ca));
        vertices.push_back(vertex(b, cb));
        vertices.push_back(vertex(c, cc));
    }

    [[nodiscard]]
    auto fill_raw(SDL_Renderer *renderer, const rect &bounds, color fill) -> kei::result<>;

    [[nodiscard]]
    auto fill_rounded(SDL_Renderer *renderer, const rect &bounds, float radius, color fill)
        -> kei::result<>;

    [[nodiscard]]
    auto border_rounded(
        SDL_Renderer *renderer, const rect &bounds, float radius, color border, float width)
        -> kei::result<>;

    [[nodiscard]]
    auto draw_line_aa(SDL_Renderer *renderer, vec2 from, vec2 to, float thickness, color stroke)
        -> kei::result<>;
}


using namespace sleet::render_detail;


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
    /// walk. Views into node ids avoid copying a string per node per frame;
    /// the map is cleared before every frame, while the tree is still alive.
    mutable std::unordered_map<std::string_view, interaction_progress> amounts_cache;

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


    struct text_input_view
    {
        float scroll  = 0.F;
        float caret_x = 0.F;
        float offset  = 0.F;
    };

    struct line_caret
    {
        std::size_t line = 0;
        float       x    = 0.F;
    };

    struct slider_palette
    {
        color track        = {};
        color fill         = {};
        color thumb        = {};
        color border       = {};
        color thumb_border = {};
    };

    struct text_input_preedit
    {
        TTF_Font   *font   = nullptr;
        text_entry *entry  = nullptr;
        float       width  = 0.F;
        float       prefix = 0.F;
    };

    struct text_line_metrics
    {
        const rect                           &content;
        float                                 line_height;
        float                                 scroll_y;
        text_alignment                        alignment;
        float                                 empty_line_width;
        const std::vector<txt::wrapped_line> &wrapped;

        [[nodiscard]]
        auto width(std::size_t index) const noexcept -> float
        {
            if (wrapped.empty()) return empty_line_width;
            return wrapped[index].width;
        }

        [[nodiscard]]
        auto left(std::size_t index) const noexcept -> float
        {
            return content.position.x
                 + widget::text_alignment_offset(alignment, content.size.x - width(index));
        }

        [[nodiscard]]
        auto top(std::size_t index) const noexcept -> float
        { return content.position.y + (line_height * static_cast<float>(index)) - scroll_y; }
    };

    struct inspector_style
    {
        float line_width = 1.F;
        float row_line_h = 14.F;

        color hover           = {};
        color selected        = {};
        color foreground      = {};
        color muted           = {};
        color row_hover_bg    = {};
        color row_selected_bg = {};
        color guide           = {};

        color type_primitive = {};
        color type_control   = {};
        color node_id        = {};
        color summary        = {};
        color state          = {};
        color meta           = {};

        std::array<color, 5> palette = {};
    };

    enum class inspector_detail_tone : std::uint8_t
    {
        normal,
        muted,
        accent,
    };

    struct inspector_detail_line
    {
        std::string           label;
        std::string           value;
        inspector_detail_tone tone = inspector_detail_tone::normal;
    };

    struct inspector_details
    {
        std::string                        status;
        std::vector<inspector_detail_line> lines;
    };


    impl(SDL_Renderer *sdl_renderer, widget::theme initial_theme);
    ~impl();


    void clear_text_cache() noexcept;

    void clear_wrap_cache() noexcept;

    void trim_wrap_cache();

    void clear_fonts() noexcept;

    [[nodiscard]]
    auto to_physical(const rect &logical) const noexcept -> rect;

    [[nodiscard]]
    auto to_physical(vec2 logical) const noexcept -> vec2;

    void set_pixel_scale(float scale);

    [[nodiscard]]
    auto apply_viewport_clip() -> kei::result<>;

    [[nodiscard]]
    auto state_matches(const node_data                        &node,
                       const std::optional<widget::widget_id> &id) const noexcept -> bool;

    [[nodiscard]]
    auto is_hovered(const node_data &node) const noexcept -> bool;

    [[nodiscard]]
    auto is_pressed(const node_data &node) const noexcept -> bool;

    void build_inspector_hierarchy(const node_data &node, int depth);

    void refresh_inspector_visible();

    auto inspector_key_move(std::uint32_t key) -> bool;

    auto inspector_key_collapse(std::uint32_t key) -> bool;

    [[nodiscard]]
    auto inspector_row_rect(std::size_t index) const noexcept -> rect;

    [[nodiscard]]
    auto inspector_row_at(float x, float y) const noexcept -> std::optional<std::size_t>;

    [[nodiscard]]
    auto inspector_max_scroll() const noexcept -> float;

    [[nodiscard]]
    auto inspector_snap_scroll(float value) const noexcept -> float;

    [[nodiscard]]
    auto inspector_first_visible() const noexcept -> std::size_t;

    [[nodiscard]]
    auto inspector_selected_position() const noexcept -> std::optional<std::size_t>;

    void ensure_inspector_visible(std::size_t index) noexcept;

    void toggle_inspector_collapse(const widget::widget_id &id);

    void select_inspector_row(std::size_t index) noexcept;

    [[nodiscard]]
    auto amounts_for(const node_data &node) const noexcept -> interaction_progress;

    [[nodiscard]]
    static auto fade(color value, float amount) noexcept -> color;

    [[nodiscard]]
    static auto blend_colors(const colors &over, const colors &under, float amount) noexcept
        -> colors;

    [[nodiscard]]
    auto is_disabled(const node_data &node) const noexcept -> bool;

    [[nodiscard]]
    auto radius_for(const node_data &node) const noexcept -> float;

    [[nodiscard]]
    auto theme_color(widget::tone value) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto active_colors(const node_data &node) const noexcept -> colors;

    [[nodiscard]]
    auto face_at(const font_spec &spec, int index) const noexcept -> const widget::font_face *;

    [[nodiscard]]
    auto role_size(const font_spec &spec) const noexcept -> float;

    [[nodiscard]]
    auto resolve_family(const std::string &family, int weight, bool italic)
        -> std::optional<sleet::font_backend::match>;

    [[nodiscard]]
    auto resolve_face(
        const font_spec &spec, const widget::font_face &face, bool primary, int weight, bool italic)
        -> std::optional<sleet::font_backend::match>;

    [[nodiscard]]
    auto open_font(const sleet::font_backend::match &match, const font_spec &spec, float size)
        -> kei::result<TTF_Font *>;

    [[nodiscard]]
    auto get_font(const font_spec &spec, int face_index = 0) -> kei::result<TTF_Font *>;

    [[nodiscard]]
    static auto covers_text(TTF_Font *font, std::string_view text) -> bool;

    [[nodiscard]]
    static auto missing_code_points(TTF_Font *font, std::string_view text)
        -> std::vector<std::uint32_t>;

    [[nodiscard]]
    auto get_font_covering(const font_spec &spec, std::string_view text) -> kei::result<TTF_Font *>;

    [[nodiscard]]
    auto measure_line(TTF_Font *font, std::string_view line) -> kei::result<float>;

    [[nodiscard]]
    auto wrapped_lines(const font_spec     &spec,
                       std::string_view     text,
                       std::optional<float> width_limit,
                       text_wrap_mode       wrap,
                       bool                 trailing_line = false)
        -> kei::result<const std::vector<sleet::txt::wrapped_line> *>;

    [[nodiscard]]
    auto editor_lines(const font_spec     &spec,
                      std::string_view     text,
                      std::optional<float> width_limit,
                      text_wrap_mode wrap) -> kei::result<const std::vector<txt::wrapped_line> *>;

    [[nodiscard]]
    auto get_text_texture(std::string_view text, TTF_Font *font, color fg)
        -> kei::result<text_entry *>;

    [[nodiscard]]
    auto fill_logical(const rect &logical, color fill) -> kei::result<>;

    [[nodiscard]]
    auto draw_border(const rect &physical, float radius, color border, float width)
        -> kei::result<>;

    [[nodiscard]]
    auto inherited_node_foreground(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto inherited_foreground(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto foreground_for(const node_data &node, const colors &active) const noexcept -> color;

    [[nodiscard]]
    auto variant_background(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto control_background(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto enabled_background(const node_data &node, const colors &active) const noexcept
        -> std::optional<color>;

    [[nodiscard]]
    auto background_for(const node_data &node, const colors &active) const noexcept
        -> std::optional<color>;

    [[nodiscard]]
    auto enabled_border(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto border_for(const node_data &node) const noexcept -> std::optional<color>;

    [[nodiscard]]
    auto border_width_for(const node_data &node) const noexcept -> float;

    [[nodiscard]]
    auto draw_text_frame(const node_data &node, const rect &bounds, const colors &active)
        -> kei::result<>;

    [[nodiscard]]
    auto enter_text_clip(const rect &content) -> kei::result<std::optional<text_clip>>;

    [[nodiscard]]
    auto leave_text_clip(const text_clip &state) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_run(
        std::string_view text, TTF_Font *font, color fg, float x, float top, float line_height)
        -> kei::result<float>;

    [[nodiscard]]
    auto draw_justified_line(std::string_view text,
                             TTF_Font        *font,
                             color            fg,
                             const rect      &content,
                             float            line_width,
                             float            top,
                             float            line_height) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_line(const rect              &content,
                        const font_spec         &spec,
                        color                    fg,
                        const txt::wrapped_line &line,
                        std::size_t              index,
                        float                    line_height,
                        float                    y_offset,
                        text_alignment           alignment) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_lines(const node_data                      &node,
                         const rect                           &content,
                         const font_spec                      &spec,
                         TTF_Font                             *font,
                         color                                 fg,
                         const std::vector<txt::wrapped_line> &lines,
                         text_alignment                        alignment) -> kei::result<>;

    [[nodiscard]]
    auto text_input_caret(TTF_Font                     *font,
                          std::string_view              text,
                          float                         available_width,
                          const widget::text_selection &sel,
                          text_alignment                alignment,
                          float trailing_width = 0.F) -> kei::result<text_input_view>;

    [[nodiscard]]
    auto
    text_selection_span(TTF_Font *font, std::string_view text, const widget::text_selection &sel)
        -> kei::result<std::pair<float, float>>;

    [[nodiscard]]
    auto draw_text_selection(const rect                   &content,
                             TTF_Font                     *font,
                             std::string_view              text,
                             const widget::text_selection &sel,
                             float                         offset,
                             float                         scroll) -> kei::result<>;

    [[nodiscard]]
    static auto line_at(const std::vector<sleet::txt::wrapped_line> &lines,
                        std::size_t offset) noexcept -> std::size_t;

    [[nodiscard]]
    auto caret_x_in_line(const node_data                &node,
                         const sleet::txt::wrapped_line &line,
                         std::size_t                     offset) -> kei::result<float>;

    [[nodiscard]]
    auto offset_in_line(const node_data &node, const sleet::txt::wrapped_line &line, float x)
        -> kei::result<std::size_t>;

    [[nodiscard]]
    auto caret_in_lines(const node_data                             &node,
                        const std::vector<sleet::txt::wrapped_line> &lines,
                        std::size_t offset) -> kei::result<line_caret>;

    [[nodiscard]]
    auto draw_text_area(const node_data &node, const rect &bounds, color fg) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_area_selection(const node_data         &node,
                                  TTF_Font                *font,
                                  const text_line_metrics &metrics) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_area_lines(const node_data         &node,
                              const text_line_metrics &metrics,
                              std::string_view         display,
                              color                    text_color) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_area_preedit(const node_data         &node,
                                const text_line_metrics &metrics,
                                std::size_t              caret_line,
                                float                    caret_x,
                                bool                     has_preedit,
                                color                    fg) -> kei::result<float>;

    [[nodiscard]]
    auto prepare_text_input_preedit(const font_spec &spec, color fg)
        -> kei::result<text_input_preedit>;

    [[nodiscard]]
    auto draw_text_input_display(const rect            &content,
                                 const text_input_view &view,
                                 std::string_view       display,
                                 TTF_Font              *font,
                                 color                  text_color) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_input_preedit(const rect               &content,
                                 const text_input_view    &view,
                                 float                     caret_x,
                                 const text_input_preedit &preedit,
                                 color                     fg) -> kei::result<float>;

    [[nodiscard]]
    auto
    draw_text_input_caret(const rect &content, const text_input_view &view, float caret_x, color fg)
        -> kei::result<>;

    [[nodiscard]]
    auto draw_text_area_caret(const text_line_metrics &metrics,
                              std::size_t              caret_line,
                              float                    caret_x,
                              color                    fg) -> kei::result<>;

    [[nodiscard]]
    auto draw_text_input(const node_data &node, const rect &bounds, color fg) -> kei::result<>;

    [[nodiscard]]
    auto draw_text(const node_data &node, const rect &bounds) -> kei::result<>;

    [[nodiscard]]
    auto draw_check(const rect &physical, color stroke) -> kei::result<>;

    [[nodiscard]]
    auto draw_indicator(const node_data &node, const rect &physical_bounds) -> kei::result<>;

    [[nodiscard]]
    auto draw_combo_chevron(const node_data &node, const rect &bounds) -> kei::result<>;

    [[nodiscard]]
    auto draw_tree_chevron(const node_data &node, const rect &bounds) -> kei::result<>;

    [[nodiscard]]
    auto slider_palette_for(const node_data &node) const -> slider_palette;

    [[nodiscard]]
    auto draw_slider_track(const node_data      &node,
                           const rect           &physical,
                           const slider_palette &palette,
                           float                 scale) -> kei::result<>;

    [[nodiscard]]
    auto draw_slider_thumb(const node_data            &node,
                           const rect                 &physical,
                           const slider_palette       &palette,
                           float                       scale,
                           const interaction_progress &amounts) -> kei::result<>;

    [[nodiscard]]
    auto draw_slider(const node_data &node, const rect &bounds) -> kei::result<>;

    [[nodiscard]]
    auto draw_scrollbars(const node_data &node, const rect &bounds) -> kei::result<>;

    [[nodiscard]]
    auto draw_tooltip() -> kei::result<>;

    [[nodiscard]]
    auto draw_toasts() -> kei::result<>;

    [[nodiscard]]
    auto
    draw_inspector_text(float tx, float ty, std::string_view text, const font_spec &spec, color fg)
        -> kei::result<>;

    [[nodiscard]]
    auto inspector_text_width(std::string_view text, const font_spec &spec) -> float;

    [[nodiscard]]
    auto draw_inspector_triangle(float cx, float cy, bool expanded, color fill) -> kei::result<>;

    [[nodiscard]]
    auto draw_inspector_chip(const node_data             &page_root,
                             const widget::layout_result &layout,
                             const inspector_style       &style) -> kei::result<>;

    [[nodiscard]]
    auto draw_inspector_outlines(const node_data             &root,
                                 const widget::layout_result &layout,
                                 const node_data             *selected,
                                 const node_data             *hovered_node,
                                 const inspector_style       &style,
                                 std::optional<rect>         &selected_bounds,
                                 std::optional<rect>         &hovered_bounds) -> kei::result<>;

    [[nodiscard]]
    auto build_inspector_row(const inspector_node_entry  &entry,
                             bool                         is_selected,
                             bool                         is_hovered,
                             const inspector_style       &style,
                             const widget::layout_result *previous_layout) -> node_data;

    [[nodiscard]]
    auto build_inspector_rows(const widget::layout_result *previous_layout,
                              std::size_t                  visible_rows,
                              const inspector_style       &style) -> std::vector<node_data>;

    [[nodiscard]]
    auto build_inspector_scrollbar(float tree_h) -> std::optional<node_data>;

    [[nodiscard]]
    auto build_inspector_header(float header_h, const inspector_style &style) -> node_data;

    [[nodiscard]]
    auto build_inspector_details_widget(const inspector_details &details,
                                        const inspector_style   &style) -> node_data;

    [[nodiscard]]
    auto build_inspector_details(const node_data             &root,
                                 const widget::layout_result *layout,
                                 const node_data             *detail_node,
                                 float                        panel_width) -> inspector_details;

    [[nodiscard]]
    auto inspector_style_for_theme() -> inspector_style;

    [[nodiscard]]
    auto inspector_panel_width() const noexcept -> float;

    [[nodiscard]]
    auto build_inspector_panel(const node_data &root, const widget::layout_result *previous_layout)
        -> node_data;

    void reset_inspector_state() noexcept;

    [[nodiscard]]
    auto draw_inspector(const node_data &root, const widget::layout_result &layout)
        -> kei::result<>;

    [[nodiscard]]
    auto draw_bar_divider(const node_data &node, const widget::layout_result &layout)
        -> kei::result<>;

    [[nodiscard]]
    auto draw_node_control(const node_data &node, const rect &bounds, const rect &physical)
        -> kei::result<>;

    [[nodiscard]]
    auto draw_node(const node_data &node, const widget::layout_result &layout) -> kei::result<>;

    [[nodiscard]]
    auto enter_ancestor_clips(const node_data &node, const widget::layout_result &layout)
        -> kei::result<std::optional<std::vector<text_clip>>>;

    [[nodiscard]]
    auto draw_floating(const node_data &node, const widget::layout_result &layout) -> kei::result<>;
};
