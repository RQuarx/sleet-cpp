#include "layout_internal.hh"


using namespace sleet::widget::layout_detail;


namespace
{
    auto collect_rects(const node_data              &node,
                       const measured               &result,
                       sleet::widget::layout_result &out) -> kei::result<>
    {
        if (!node.visible) return {};

        if (!out.rects.try_emplace(node.id, rect { result.position, result.size }).second)
            return sleet::error { "Duplicate widget id \"{}\".", node.id.view() }.unexpected();

        if (node.floating and node.parent != nullptr)
            out.floating.push_back({ node.id, node.z_index });

        for (std::size_t i = 0; i < node.children.size(); i++)
            if (auto res = collect_rects(node.children[i], result.children[i], out); !res)
                return res;

        return {};
    }
}


auto sleet::widget::bar_divider_rect(const node_data &node, const layout_result &layout) noexcept
    -> std::optional<rect>
{
    if (!node.is_bar() or node.children.size() < 2) return std::nullopt;

    const auto thickness = bar_divider_size(node);
    if (thickness <= 0.F) return std::nullopt;

    const auto *pane    = layout.find(node.children[0].id);
    const auto *content = layout.find(node.children[1].id);
    if (pane == nullptr or content == nullptr) return std::nullopt;

    const auto vertical = node.bar_vertical;

    const auto pane_near    = vertical ? pane->bottom() : pane->right();
    const auto pane_far     = vertical ? pane->position.y : pane->position.x;
    const auto content_near = vertical ? content->bottom() : content->right();
    const auto content_far  = vertical ? content->position.y : content->position.x;

    auto near = 0.F;
    auto far  = 0.F;

    if (node.bar_pane_side == bar_side::start)
    {
        near = pane_near;
        far  = content_far;
    }
    else
    {
        near = content_near;
        far  = pane_far;
    }

    if (far <= near) return std::nullopt;

    const auto cross_begin = vertical ? std::min(pane->position.x, content->position.x)
                                      : std::min(pane->position.y, content->position.y);
    const auto cross_end   = vertical ? std::max(pane->right(), content->right())
                                      : std::max(pane->bottom(), content->bottom());

    if (cross_end <= cross_begin) return std::nullopt;

    if (vertical) return rect { cross_begin, near, cross_end - cross_begin, far - near };

    return rect { near, cross_begin, far - near, cross_end - cross_begin };
}


auto sleet::widget::calculate_layout(const node_data     &root,
                                     const text_measurer &measure,
                                     math::vec2           viewport) -> kei::result<layout_result>
{
    if (!measure) return sleet::error { "calculate_layout requires a text measurer." }.unexpected();

    auto measured_tree = build_measured(root);

    if (auto res = measure_intrinsic(root, measured_tree, measure); !res)
        return std::move(res.error()).unexpected();

    vec2 root_size = measured_tree.intrinsic;
    for (const auto a : { axis::width, axis::height })
    {
        if (root.size[static_cast<std::size_t>(a)].is_fixed())
            root_size[static_cast<std::size_t>(a)]
                = root.size[static_cast<std::size_t>(a)].get_fixed_size();
        else if (root.size[static_cast<std::size_t>(a)].is_grow()
                 or root.size[static_cast<std::size_t>(a)].is_fill())
            root_size[static_cast<std::size_t>(a)] = clamp0(viewport[static_cast<std::size_t>(a)]);
    }

    if (auto res = arrange(root, measured_tree, { 0.F, 0.F }, root_size, measure); !res)
        return std::move(res.error()).unexpected();

    layout_result out;
    out.root = { measured_tree.position, measured_tree.size };
    out.rects.reserve(root.children_amount() + 1);

    if (auto res = collect_rects(root, measured_tree, out); !res)
        return std::move(res.error()).unexpected();

    std::stable_sort(out.floating.begin(), out.floating.end(),
                     [](const floating_entry &first, const floating_entry &second)
                     { return first.z_index < second.z_index; });

    return out;
}


auto sleet::widget::calculate_layout(const node_data           &root,
                                     const basic_text_measurer &measure_text,
                                     math::vec2 viewport) -> kei::result<layout_result>
{
    if (!measure_text)
        return sleet::error { "calculate_layout requires a text measurer." }.unexpected();

    text_measurer adapted = [measure_text](std::string_view text, const font_spec &font,
                                           std::optional<float>          width_limit,
                                           sleet::widget::text_wrap_mode wrap) -> kei::result<vec2>
    {
        if (wrap == sleet::widget::text_wrap_mode::no_wrap) width_limit.reset();
        return measure_text(text, font, width_limit);
    };

    return calculate_layout(root, adapted, viewport);
}
