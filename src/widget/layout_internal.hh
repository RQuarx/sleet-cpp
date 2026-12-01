#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <utility>
#include <vector>

#include "sleet/widget/layout.hh"


namespace sleet::widget::layout_detail
{
    using sleet::math::edge_insets;
    using sleet::math::rect;
    using sleet::math::vec2;
    using sleet::widget::align;
    using sleet::widget::anchor_point;
    using sleet::widget::font_spec;
    using sleet::widget::justify;
    using sleet::widget::node_data;
    using sleet::widget::sizing;
    using sleet::widget::text_measurer;


    enum class axis : std::uint8_t
    {
        width  = 0,
        height = 1,
    };


    [[nodiscard]]
    inline auto clamp0(float value) noexcept -> float
    {
        if (!std::isfinite(value)) return 0.F;
        return value < 0.F ? 0.F : value;
    }

    [[nodiscard]]
    constexpr auto other(axis a) noexcept -> axis
    { return a == axis::width ? axis::height : axis::width; }

    [[nodiscard]]
    constexpr auto size_axis(vec2 value, axis a) noexcept -> float
    { return a == axis::width ? value.x : value.y; }


    constexpr void set_axis(vec2 &value, axis a, float amount) noexcept
    {
        if (a == axis::width)
            value.x = amount;
        else
            value.y = amount;
    }


    [[nodiscard]]
    constexpr auto margin_axis(const edge_insets &m, axis a) noexcept -> float
    { return a == axis::width ? m.horizontal() : m.vertical(); }

    [[nodiscard]]
    constexpr auto padding_axis(const edge_insets &p, axis a) noexcept -> float
    { return a == axis::width ? p.horizontal() : p.vertical(); }

    [[nodiscard]]
    constexpr auto leading_margin(const edge_insets &m, axis a) noexcept -> float
    { return a == axis::width ? m.left : m.top; }

    [[nodiscard]]
    constexpr auto trailing_margin(const edge_insets &m, axis a) noexcept -> float
    { return a == axis::width ? m.right : m.bottom; }

    [[nodiscard]]
    constexpr auto is_stacked(const node_data &node, axis a) noexcept -> bool
    { return (node.is_row() and a == axis::width) or (node.is_column() and a == axis::height); }


    /// Floating children are measured but do not participate in their parent's
    /// intrinsic size or flow.
    [[nodiscard]]
    constexpr auto in_flow(const node_data &node) noexcept -> bool
    { return node.visible and !node.floating; }


    /// The divider thickness of a bar, in logical pixels.
    [[nodiscard]]
    inline auto bar_divider_size(const node_data &node) noexcept -> float
    {
        if (!node.is_bar()) return 0.F;
        return std::max(0.F, node.bar_divider_size > 0.F ? node.bar_divider_size : node.gap);
    }


    /// The main-axis size a bar reserves for its fixed pane. A collapsed pane
    /// keeps a zero-size footprint so the divider stays at the docked edge.
    [[nodiscard]]
    inline auto bar_pane_size(const node_data &node) noexcept -> float
    {
        if (!node.is_bar() or node.bar_collapsed) return 0.F;
        return std::max(0.F, node.bar_pane_size);
    }


    [[nodiscard]]
    inline auto align_offset(align alignment, float free_space) noexcept -> float
    {
        const auto free = std::max(0.F, free_space);

        switch (alignment)
        {
        case align::start:  return 0.F;
        case align::center: return free / 2.F;
        case align::end:    return free;
        }

        return 0.F;
    }


    /// Resolves an anchor inside a content box. Margins inset the child from
    /// the anchored edge; centered axes ignore margins so the child stays
    /// centered even when it has asymmetric spacing.
    [[nodiscard]]
    inline auto anchor_position(anchor_point       anchor,
                                vec2               content_position,
                                vec2               content_size,
                                vec2               child_size,
                                const edge_insets &margin) noexcept -> vec2
    {
        const auto left     = content_position.x + margin.left;
        const auto center_x = content_position.x + ((content_size.x - child_size.x) / 2.F);
        const auto right    = content_position.x + content_size.x - child_size.x - margin.right;

        const auto top      = content_position.y + margin.top;
        const auto center_y = content_position.y + ((content_size.y - child_size.y) / 2.F);
        const auto bottom   = content_position.y + content_size.y - child_size.y - margin.bottom;

        switch (anchor)
        {
        case anchor_point::top_left:      return { left, top };
        case anchor_point::top_center:    return { center_x, top };
        case anchor_point::top_right:     return { right, top };
        case anchor_point::center_left:   return { left, center_y };
        case anchor_point::center:        return { center_x, center_y };
        case anchor_point::center_right:  return { right, center_y };
        case anchor_point::bottom_left:   return { left, bottom };
        case anchor_point::bottom_center: return { center_x, bottom };
        case anchor_point::bottom_right:  return { right, bottom };
        }

        return content_position;
    }

    struct measured
    {
        const node_data      *widget = nullptr;
        std::vector<measured> children;

        vec2 intrinsic { 0.F, 0.F };
        vec2 size { 0.F, 0.F };
        vec2 position { 0.F, 0.F };
    };


    /// Moves an arranged subtree without measuring it again.
    inline void translate(measured &node, vec2 delta) noexcept
    {
        node.position += delta;
        for (auto &child : node.children) translate(child, delta);
    }

    [[nodiscard]]
    auto build_measured(const node_data &widget) -> measured;

    [[nodiscard]]
    auto measure_intrinsic(const node_data &node, measured &result, const text_measurer &measure)
        -> kei::result<>;

    [[nodiscard]]
    auto remeasure_text(const node_data     &node,
                        vec2                &size,
                        const text_measurer &measure,
                        std::optional<float> available_width) -> kei::result<>;

    [[nodiscard]]
    auto arrange(const node_data     &node,
                 measured            &result,
                 vec2                 position,
                 vec2                 size,
                 const text_measurer &measure) -> kei::result<>;
}
