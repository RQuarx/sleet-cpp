#include "layout_internal.hh"


namespace sleet::widget::layout_detail
{
    auto build_measured(const node_data &widget) -> measured
    {
        measured result;
        result.widget = &widget;
        result.children.reserve(widget.children.size());

        for (const auto &child : widget.children)
            result.children.emplace_back(build_measured(child));

        return result;
    }


    [[nodiscard]]
    auto effective_width_limit(const node_data &node, std::optional<float> width_limit)
        -> std::optional<float>
    {
        if (node.wrap == sleet::widget::text_wrap_mode::no_wrap) return std::nullopt;
        return width_limit;
    }


    [[nodiscard]]
    auto measure_text_node(const node_data     &node,
                           const text_measurer &measure,
                           std::optional<float> width_limit) -> kei::result<vec2>
    {
        auto content
            = measure(node.text, node.font, effective_width_limit(node, width_limit), node.wrap);
        if (!content) return std::move(content.error()).unexpected();

        vec2 outer {
            content->x + node.padding.horizontal(),
            content->y + node.padding.vertical(),
        };

        if (node.size.x.is_fixed()) outer.x = node.size.x.get_fixed_size();
        if (node.size.y.is_fixed()) outer.y = node.size.y.get_fixed_size();

        return vec2 { clamp0(outer.x), clamp0(outer.y) };
    }


    namespace
    {
        [[nodiscard]]
        auto measure_text_intrinsic(const node_data &node, const text_measurer &measure)
            -> kei::result<vec2>
        {
            std::optional<float> limit;
            if (node.size.x.is_fixed())
                limit = clamp0(node.size.x.get_fixed_size() - node.padding.horizontal());

            return measure_text_node(node, measure, limit);
        }


        [[nodiscard]]
        auto measure_bar_intrinsic(const node_data &node, const measured &result) noexcept -> vec2
        {
            const auto main_axis  = node.bar_vertical ? axis::height : axis::width;
            const auto cross_axis = other(main_axis);

            const auto  pane_main = bar_pane_size(node);
            const auto  divider   = bar_divider_size(node);
            const auto &pane      = node.children[0];
            const auto &content   = node.children[1];

            float main = padding_axis(node.padding, main_axis);
            if (in_flow(pane)) main += pane_main + margin_axis(pane.margin, main_axis);
            if (in_flow(content))
                main += result.children[1].intrinsic[static_cast<std::size_t>(main_axis)]
                      + margin_axis(content.margin, main_axis);
            if (in_flow(pane) and in_flow(content)) main += divider;

            float cross = padding_axis(node.padding, cross_axis);
            if (in_flow(pane))
                cross = std::max(
                    cross, padding_axis(node.padding, cross_axis)
                               + result.children[0].intrinsic[static_cast<std::size_t>(cross_axis)]
                               + margin_axis(pane.margin, cross_axis));
            if (in_flow(content))
                cross = std::max(
                    cross, padding_axis(node.padding, cross_axis)
                               + result.children[1].intrinsic[static_cast<std::size_t>(cross_axis)]
                               + margin_axis(content.margin, cross_axis));

            vec2 intrinsic;
            intrinsic[static_cast<std::size_t>(main_axis)]  = clamp0(main);
            intrinsic[static_cast<std::size_t>(cross_axis)] = clamp0(cross);
            return intrinsic;
        }


        [[nodiscard]]
        auto measure_flow_intrinsic(const node_data &node, const measured &result) noexcept -> vec2
        {
            vec2 intrinsic;

            for (const auto a : { axis::width, axis::height })
            {
                float content = 0.F;

                std::size_t visible_count = 0;

                for (std::size_t i = 0; i < node.children.size(); i++)
                {
                    const auto &child = node.children[i];
                    if (!in_flow(child)) continue;
                    visible_count++;

                    if (is_stacked(node, a))
                        content += result.children[i].intrinsic[static_cast<std::size_t>(a)]
                                 + margin_axis(child.margin, a);
                    else
                        content = std::max(content,
                                           result.children[i].intrinsic[static_cast<std::size_t>(a)]
                                               + margin_axis(child.margin, a));
                }

                if (is_stacked(node, a) and visible_count > 1)
                    content += std::max(0.F, node.gap) * static_cast<float>(visible_count - 1);

                content += padding_axis(node.padding, a);

                if (node.size[static_cast<std::size_t>(a)].is_fixed())
                    content = node.size[static_cast<std::size_t>(a)].get_fixed_size();

                intrinsic[static_cast<std::size_t>(a)] = clamp0(content);
            }

            return intrinsic;
        }
    } // namespace


    [[nodiscard]]
    auto measure_intrinsic(const node_data &node, measured &result, const text_measurer &measure)
        -> kei::result<>
    {
        result.widget = &node;

        if (!node.visible)
        {
            result.children.clear();
            result.intrinsic = { 0.F, 0.F };
            return {};
        }

        result.children.resize(node.children.size());

        for (std::size_t i = 0; i < node.children.size(); i++)
            if (auto res = measure_intrinsic(node.children[i], result.children[i], measure); !res)
                return res;

        if (node.is_text())
        {
            auto size = measure_text_intrinsic(node, measure);
            if (!size) return std::move(size.error()).unexpected();

            result.intrinsic = *size;
            return {};
        }

        if (node.is_bar() and node.children.size() >= 2)
        {
            result.intrinsic = measure_bar_intrinsic(node, result);
            return {};
        }

        result.intrinsic = measure_flow_intrinsic(node, result);
        return {};
    }


    [[nodiscard]]
    auto remeasure_text(const node_data     &node,
                        vec2                &size,
                        const text_measurer &measure,
                        std::optional<float> available_width) -> kei::result<>
    {
        if (!node.is_text()) return {};

        const bool width_fit  = node.size.x.is_fit();
        const bool height_fit = node.size.y.is_fit();
        if (!width_fit and !height_fit) return {};

        std::optional<float> limit;
        if (!width_fit)
            limit = clamp0(size.x - node.padding.horizontal());
        else if (available_width)
            limit = clamp0(*available_width - node.padding.horizontal());

        auto measured_size
            = measure(node.text, node.font, effective_width_limit(node, limit), node.wrap);
        if (!measured_size) return std::move(measured_size.error()).unexpected();

        if (width_fit) size.x = clamp0(measured_size->x + node.padding.horizontal());
        if (height_fit) size.y = clamp0(measured_size->y + node.padding.vertical());

        return {};
    }


}
