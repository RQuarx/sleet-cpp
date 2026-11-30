#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <boost/ut.hpp>

#include "sleet/widget/layout.hh"
#include "sleet/widget/modifier.hh"
#include "sleet/widgets.hh"


namespace
{
    using sleet::math::vec2;
    using sleet::widget::font_spec;
    using sleet::widget::layout_result;
    using sleet::widget::node_data;

    constexpr auto char_width  = 10.F;
    constexpr auto line_height = 20.F;


    /// A deterministic measurer. Every byte is 10 px wide and every line is
    /// 20 px tall.
    auto measure(std::string_view text,
                 const font_spec &,
                 std::optional<float>          width_limit,
                 sleet::widget::text_wrap_mode wrap) -> kei::result<vec2>
    {
        if (text.empty()) return vec2 { 0.F, 0.F };
        if (wrap == sleet::widget::text_wrap_mode::no_wrap) width_limit.reset();

        float       line_width = 0.F;
        float       max_width  = 0.F;
        std::size_t lines      = 1;

        for (const auto byte : text)
        {
            if (byte == '\n')
            {
                max_width  = std::max(max_width, line_width);
                line_width = 0.F;
                lines++;
                continue;
            }

            if (width_limit and line_width + char_width > *width_limit and line_width > 0.F)
            {
                max_width  = std::max(max_width, line_width);
                line_width = 0.F;
                lines++;
            }

            line_width += char_width;
        }

        max_width = std::max(max_width, line_width);
        return vec2 { max_width, line_height * static_cast<float>(lines) };
    }


    template <typename W>
    auto layout_of(W &&widget, vec2 viewport = { 200.F, 100.F }) -> layout_result
    {
        auto root = sleet::widget::to_data(std::forward<W>(widget));

        const auto finalized = root.finalize();
        if (!finalized) throw std::runtime_error { finalized.error().what() };

        auto result = sleet::widget::calculate_layout(root, measure, viewport);
        if (!result) throw std::runtime_error { result.error().what() };
        return std::move(*result);
    }
}


const boost::ut::suite layout_tests = []
{
    using namespace boost::ut;
    using namespace sleet::widget;

    "fixed children, padding, and gap"_test = []
    {
        auto tree = row()[box() | id("a") | width(50.F) | height(20.F),
                          box() | id("b") | width(30.F) | height(10.F)]
                  | padding(10.F) | gap(5.F) | size(200.F, 100.F);

        const auto result = layout_of(tree);

        expect(eq(result.root.position.x, 0.F));
        expect(eq(result.root.size.x, 200.F));
        expect(eq(result.root.size.y, 100.F));

        const auto *a = result.find("a");
        const auto *b = result.find("b");
        expect(a != nullptr);
        expect(b != nullptr);
        expect(eq(a->position.x, 10.F));
        expect(eq(a->position.y, 10.F));
        expect(eq(a->size.x, 50.F));
        expect(eq(a->size.y, 20.F));
        expect(eq(b->position.x, 65.F));
        expect(eq(b->position.y, 10.F));
        expect(eq(b->size.x, 30.F));
        expect(eq(b->size.y, 10.F));
    };

    "a bar docks its pane on the start or end edge"_test = []
    {
        auto start = bar({ .side         = bar_side::start,
                           .pane_size    = 60.F,
                           .divider_size = 4.F })[box() | id("pane"), box() | id("content")]
                   | size(200.F, 100.F);

        const auto  start_layout  = layout_of(start);
        const auto *start_pane    = start_layout.find("pane");
        const auto *start_content = start_layout.find("content");
        expect(start_pane != nullptr);
        expect(start_content != nullptr);
        if (start_pane != nullptr and start_content != nullptr)
        {
            expect(eq(start_pane->position.x, 0.F));
            expect(eq(start_pane->size.x, 60.F));
            expect(eq(start_content->position.x, 64.F));
            expect(eq(start_content->size.x, 136.F));
            expect(eq(start_content->size.y, 100.F));
        }

        auto end = bar({ .side         = bar_side::end,
                         .pane_size    = 60.F,
                         .divider_size = 4.F })[box() | id("pane"), box() | id("content")]
                 | size(200.F, 100.F);

        const auto  end_layout  = layout_of(end);
        const auto *end_pane    = end_layout.find("pane");
        const auto *end_content = end_layout.find("content");
        expect(end_pane != nullptr);
        expect(end_content != nullptr);
        if (end_pane != nullptr and end_content != nullptr)
        {
            expect(eq(end_content->position.x, 0.F));
            expect(eq(end_content->size.x, 136.F));
            expect(eq(end_pane->position.x, 140.F));
            expect(eq(end_pane->size.x, 60.F));
        }
    };


    "a vertical bar stacks its pane above or below the content"_test = []
    {
        auto tree = bar({ .orientation  = bar_orientation::vertical,
                          .side         = bar_side::end,
                          .pane_size    = 40.F,
                          .divider_size = 4.F })[box() | id("pane"), box() | id("content")]
                  | size(200.F, 100.F);

        const auto  result  = layout_of(tree);
        const auto *content = result.find("content");
        const auto *pane    = result.find("pane");
        expect(content != nullptr);
        expect(pane != nullptr);
        if (content != nullptr and pane != nullptr)
        {
            expect(eq(content->position.y, 0.F));
            expect(eq(content->size.y, 56.F));
            expect(eq(pane->position.y, 60.F));
            expect(eq(pane->size.y, 40.F));
            expect(eq(content->size.x, 200.F));
            expect(eq(pane->size.x, 200.F));
        }
    };


    "a collapsed bar keeps only the divider at its edge"_test = []
    {
        auto tree = bar({ .side         = bar_side::end,
                          .pane_size    = 60.F,
                          .divider_size = 4.F,
                          .collapsed    = true })[box() | id("pane"), box() | id("content")]
                  | size(200.F, 100.F);

        const auto  result  = layout_of(tree);
        const auto *content = result.find("content");
        const auto *pane    = result.find("pane");
        expect(content != nullptr);
        expect(pane != nullptr);
        if (content != nullptr and pane != nullptr)
        {
            expect(eq(content->position.x, 0.F));
            expect(eq(content->size.x, 196.F));
            expect(eq(pane->position.x, 200.F));
            expect(eq(pane->size.x, 0.F));
        }
    };


    "a fit bar spans its pane, divider, and content"_test = []
    {
        auto tree
            = bar({ .side         = bar_side::end,
                    .pane_size    = 60.F,
                    .divider_size = 4.F })[box() | id("pane"), box() | id("content") | width(70.F)]
            | width(sizing::fit());

        const auto  result  = layout_of(tree, { 200.F, 100.F });
        const auto *content = result.find("content");
        const auto *pane    = result.find("pane");
        expect(eq(result.root.size.x, 134.F));
        expect(content != nullptr);
        expect(pane != nullptr);
        if (content != nullptr and pane != nullptr)
        {
            expect(eq(content->size.x, 70.F));
            expect(eq(pane->position.x, 74.F));
            expect(eq(pane->size.x, 60.F));
        }
    };


    "bar dividers resolve to the gap between the panes"_test = []
    {
        auto tree = bar({ .side         = bar_side::end,
                          .pane_size    = 60.F,
                          .divider_size = 4.F })[box() | id("pane"), box() | id("content")]
                  | size(200.F, 100.F);
        expect(static_cast<bool>(tree.finalize()));

        auto result = calculate_layout(tree.data_view(), measure, { 200.F, 100.F });
        expect(static_cast<bool>(result));
        if (!result) return;

        const auto divider = bar_divider_rect(tree.data_view(), *result);
        expect(divider.has_value());
        if (divider)
        {
            expect(eq(divider->position.x, 136.F));
            expect(eq(divider->position.y, 0.F));
            expect(eq(divider->size.x, 4.F));
            expect(eq(divider->size.y, 100.F));
        }

        auto collapsed = bar({ .side         = bar_side::end,
                               .pane_size    = 60.F,
                               .divider_size = 4.F,
                               .collapsed    = true })[box() | id("pane"), box() | id("content")]
                       | size(200.F, 100.F);
        expect(static_cast<bool>(collapsed.finalize()));

        auto collapsed_layout = calculate_layout(collapsed.data_view(), measure, { 200.F, 100.F });
        expect(static_cast<bool>(collapsed_layout));
        if (!collapsed_layout) return;

        const auto collapsed_divider = bar_divider_rect(collapsed.data_view(), *collapsed_layout);
        expect(collapsed_divider.has_value());
        if (collapsed_divider) expect(eq(collapsed_divider->position.x, 196.F));
    };


    "grow children share the remaining main-axis space"_test = []
    {
        auto tree = row()[box() | id("fixed") | width(50.F) | height(20.F),
                          box() | id("grow") | height(20.F) | width(sizing::grow())]
                  | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *grow   = result.find("grow");
        expect(grow != nullptr);
        expect(eq(grow->position.x, 50.F));
        expect(eq(grow->size.x, 150.F));
    };

    "flex weights distribute main-axis space"_test = []
    {
        auto tree = row()[box() | id("a") | height(10.F) | width(sizing::grow()) | flex(1.F),
                          box() | id("b") | height(10.F) | width(sizing::grow()) | flex(3.F)]
                  | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *a      = result.find("a");
        const auto *b      = result.find("b");
        expect(a != nullptr);
        expect(b != nullptr);
        expect(eq(a->size.x, 50.F));
        expect(eq(a->position.x, 0.F));
        expect(eq(b->size.x, 150.F));
        expect(eq(b->position.x, 50.F));
    };

    "zero flex basis keeps weighted columns aligned"_test = []
    {
        const auto cell = [](std::string text, float weight, std::string key_name)
        {
            return box()[label(std::move(text))] | width(sizing::grow()) | flex(weight)
                 | flex_basis(0.F) | id(std::move(key_name));
        };

        auto table = column()[row()[cell("a", 2.F, "short-name"), cell("1", 1.F, "short-value")]
                                  | width(sizing::fill()) | height(30.F),
                              row()[cell("a very long name", 2.F, "long-name"),
                                    cell("2", 1.F, "long-value")]
                                  | width(sizing::fill()) | height(30.F)]
                   | size(300.F, 100.F);

        const auto  result      = layout_of(table);
        const auto *short_name  = result.find("short-name");
        const auto *short_value = result.find("short-value");
        const auto *long_name   = result.find("long-name");
        const auto *long_value  = result.find("long-value");
        expect(short_name != nullptr);
        expect(short_value != nullptr);
        expect(long_name != nullptr);
        expect(long_value != nullptr);
        if (short_name == nullptr or short_value == nullptr or long_name == nullptr
            or long_value == nullptr)
            return;

        // Both rows divide the full width by weight instead of starting from
        // their own text width, so the second column starts at the same x.
        expect(eq(short_name->size.x, 200.F));
        expect(eq(long_name->size.x, 200.F));
        expect(eq(short_value->position.x, 200.F));
        expect(eq(long_value->position.x, 200.F));
        expect(eq(short_value->size.x, 100.F));
        expect(eq(long_value->size.x, 100.F));
    };

    "depth modifier aligns tree labels by column"_test = []
    {
        auto root_content  = label("Root") | id("root-label");
        auto child_content = label("Child") | id("child-label");

        auto tree = tree_view() | size(300.F, 200.F);
        tree      = std::move(
            tree)[tree_item(to_data(std::move(root_content)), "root") | id("root"),
                       tree_item(to_data(std::move(child_content)), "child") | id("child") | depth(1)];

        const auto  result      = layout_of(tree);
        const auto *root_label  = result.find("root-label");
        const auto *child_label = result.find("child-label");
        expect(root_label != nullptr);
        expect(child_label != nullptr);
        if (root_label != nullptr and child_label != nullptr)
            expect(eq(child_label->position.x - root_label->position.x, tree_indent_width));
    };

    "expand modifiers stretch on the cross axis"_test = []
    {
        auto tree = row()[box() | id("child") | width(20.F) | vexpand()] | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *child  = result.find("child");
        expect(child != nullptr);
        expect(eq(child->position.y, 0.F));
        expect(eq(child->size.y, 100.F));
    };

    "grow keeps the cross axis at its intrinsic size"_test = []
    {
        auto tree = row()[box()[box() | size(20.F)] | id("child") | height(sizing::grow())]
                  | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *child  = result.find("child");
        expect(child != nullptr);
        expect(eq(child->size.y, 20.F));
    };

    "a lone fill child stretches to the parent"_test = []
    {
        auto tree
            = row()[box() | id("fill") | height(20.F) | width(sizing::fill())] | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *fill   = result.find("fill");
        expect(fill != nullptr);
        expect(eq(fill->size.x, 200.F));
    };

    "fill children stretch inside a fill-width column"_test = []
    {
        auto tree = box()[column()[box() | id("field") | height(20.F) | width(sizing::fill())]
                          | width(sizing::fill())]
                  | padding(10.F) | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *field  = result.find("field");

        expect(field != nullptr);
        if (field != nullptr)
        {
            expect(eq(field->position.x, 10.F));
            expect(eq(field->size.x, 180.F));
        }
    };

    "box alignment centers children"_test = []
    {
        auto tree = box()[box() | id("child") | size(20.F)] | size(100.F) | halign(align::center)
                  | valign(align::center);

        const auto  result = layout_of(tree);
        const auto *child  = result.find("child");
        expect(child != nullptr);
        expect(eq(child->position.x, 40.F));
        expect(eq(child->position.y, 40.F));
    };

    "fill sizing uses the viewport"_test = []
    {
        auto       tree   = column()[label("hi")] | size(sizing::fill());
        const auto result = layout_of(tree, { 300.F, 200.F });

        expect(eq(result.root.size.x, 300.F));
        expect(eq(result.root.size.y, 200.F));
    };

    "hidden children are skipped by gaps and cursors"_test = []
    {
        auto tree = row()[box() | id("a") | width(20.F) | height(20.F),
                          box() | id("hidden") | width(100.F) | height(20.F) | visible(false),
                          box() | id("b") | width(30.F) | height(20.F)]
                  | gap(5.F) | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *b      = result.find("b");
        expect(b != nullptr);
        expect(eq(b->position.x, 25.F));
        expect(result.find("hidden") == nullptr);
    };

    "hidden subtrees are not measured"_test = []
    {
        auto tree = to_data(column()[label("hidden") | visible(false)] | size(100.F, 100.F));
        expect(static_cast<bool>(tree.finalize()));

        const auto failing = [](std::string_view, const font_spec &, std::optional<float>,
                                sleet::widget::text_wrap_mode) -> kei::result<vec2>
        { return sleet::error { "hidden text was measured" }.unexpected(); };

        const auto result = calculate_layout(tree, failing, { 100.F, 100.F });
        expect(static_cast<bool>(result));
    };

    "margins and justify-between are applied"_test = []
    {
        auto tree = row()[box() | id("a") | width(20.F) | height(20.F) | margin(7.F, 4.F),
                          box() | id("b") | width(30.F) | height(20.F)]
                  | justify_content(justify::between) | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *a      = result.find("a");
        const auto *b      = result.find("b");
        expect(a != nullptr);
        expect(b != nullptr);
        expect(eq(a->position.x, 4.F));
        expect(eq(b->position.x, 200.F - 30.F));
    };

    "fill-width text is re-measured at the resolved width"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text") | width(sizing::fill())] | width(50.F)
                  | height(100.F);

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
    };

    "fit-height columns grow to fit wrapped text"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text") | width(sizing::fill())] | width(50.F);

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(result.root.size.x, 50.F));
        expect(eq(result.root.size.y, 40.F));
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
    };

    "fit-height containers use resolved child sizes"_test = []
    {
        auto tree = column()[column()[label("aaaa bbbb") | width(sizing::fill())] | id("inner")
                             | width(50.F)]
                  | width(50.F);

        const auto  result = layout_of(tree);
        const auto *inner  = result.find("inner");
        expect(inner != nullptr);
        expect(eq(inner->size.x, 50.F));
        expect(eq(inner->size.y, 40.F));
        expect(eq(result.root.size.y, 40.F));
    };

    "fit-height boxes grow to fit wrapped text"_test = []
    {
        auto tree = box()[label("aaaa bbbb") | width(sizing::fill())] | width(50.F);

        const auto result = layout_of(tree);
        expect(eq(result.root.size.x, 50.F));
        expect(eq(result.root.size.y, 40.F));
    };

    "a root text node wraps at a fill width"_test = []
    {
        auto tree = to_data(label("aaaa bbbb") | width(sizing::fill()));
        expect(static_cast<bool>(tree.finalize()));

        const auto result = calculate_layout(tree, measure, { 50.F, 100.F });
        expect(static_cast<bool>(result));
        expect(eq(result->root.size.x, 50.F));
        expect(eq(result->root.size.y, 40.F));
    };

    "no-wrap text keeps one line inside a fixed width"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text") | width(50.F)
                             | text_wrap(text_wrap_mode::no_wrap)];

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 20.F));
    };

    "wrap-anywhere text splits a word that is too wide"_test = []
    {
        auto tree = column()[label("abcdefghij") | id("text") | width(50.F)
                             | text_wrap(text_wrap_mode::wrap_anywhere)];

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
    };

    "text alignment does not change layout"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text") | width(50.F)
                             | text_align(text_alignment::right)];

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
    };

    "layout forwards the wrap mode to the measurer"_test = []
    {
        auto seen = std::optional<text_wrap_mode> {};

        const auto recording = [&seen](std::string_view, const font_spec &, std::optional<float>,
                                       text_wrap_mode mode) -> kei::result<vec2>
        {
            seen = mode;
            return vec2 { 10.F, 10.F };
        };

        auto tree = to_data(label("x") | width(sizing::fill())
                            | text_wrap(text_wrap_mode::wrap_anywhere));
        expect(static_cast<bool>(tree.finalize()));

        const auto result = calculate_layout(tree, recording, { 50.F, 50.F });
        expect(static_cast<bool>(result));
        expect(seen == text_wrap_mode::wrap_anywhere);
    };

    "fit-width text wraps inside a fixed-width column"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text")] | width(50.F);

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
        expect(eq(result.root.size.x, 50.F));
        expect(eq(result.root.size.y, 40.F));
    };

    "fit-width text wraps inside a fixed-width box"_test = []
    {
        auto tree = box()[label("aaaa bbbb") | id("text")] | width(50.F);

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 50.F));
        expect(eq(text->size.y, 40.F));
        expect(eq(result.root.size.x, 50.F));
        expect(eq(result.root.size.y, 40.F));
    };

    "fit-width text in a row keeps its intrinsic width"_test = []
    {
        auto tree = row()[label("aaaa bbbb") | id("text")] | width(50.F) | height(100.F);

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(text->size.x, 90.F));
        expect(eq(text->size.y, 20.F));
    };

    "fit-width columns grow to the unwrapped text width"_test = []
    {
        auto tree = column()[label("aaaa bbbb") | id("text")];

        const auto  result = layout_of(tree);
        const auto *text   = result.find("text");
        expect(text != nullptr);
        expect(eq(result.root.size.x, 90.F));
        expect(eq(result.root.size.y, 20.F));
        expect(eq(text->size.x, 90.F));
        expect(eq(text->size.y, 20.F));
    };

    "floating children are out of flow and painted above"_test = []
    {
        auto tree = column()[box() | id("header") | width(100.F) | height(30.F),
                             box() | id("low") | width(100.F) | height(20.F) | floating()
                                 | placement(0.F, 35.F) | z_index(5),
                             box() | id("high") | width(100.F) | height(20.F) | floating()
                                 | placement(10.F, 40.F) | z_index(10),
                             box() | id("after") | width(100.F) | height(10.F)]
                  | width(100.F);

        const auto  result = layout_of(tree);
        const auto *header = result.find("header");
        const auto *low    = result.find("low");
        const auto *high   = result.find("high");
        const auto *after  = result.find("after");

        expect(header != nullptr);
        expect(low != nullptr);
        expect(high != nullptr);
        expect(after != nullptr);

        // The floating nodes do not consume flow space.
        expect(eq(after->position.y, 30.F));
        expect(eq(result.root.size.y, 40.F));

        expect(eq(low->position.y, 35.F));
        expect(eq(high->position.x, 10.F));
        expect(eq(high->position.y, 40.F));

        // Paint order is ascending z-index.
        expect(eq(result.floating.size(), 2_u));
        expect(result.floating[0].id == widget_id { "low" });
        expect(result.floating[1].id == widget_id { "high" });
    };

    "floating anchors resolve against the parent content box"_test = []
    {
        auto tree = box()[box() | id("tl") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::top_left),
                          box() | id("tc") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::top_center),
                          box() | id("tr") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::top_right),
                          box() | id("cl") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::center_left),
                          box() | id("cc") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::center),
                          box() | id("cr") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::center_right),
                          box() | id("bl") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::bottom_left),
                          box() | id("bc") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::bottom_center),
                          box() | id("br") | size(20.F, 10.F) | floating()
                              | anchor_at(anchor_point::bottom_right)]
                  | size(200.F, 100.F);

        const auto result = layout_of(tree);

        const auto at = [&result](const char *id)
        {
            const auto *bounds = result.find(id);
            expect(bounds != nullptr);
            return bounds == nullptr ? vec2 {} : bounds->position;
        };

        expect(at("tl") == vec2 { 0.F, 0.F });
        expect(at("tc") == vec2 { 90.F, 0.F });
        expect(at("tr") == vec2 { 180.F, 0.F });
        expect(at("cl") == vec2 { 0.F, 45.F });
        expect(at("cc") == vec2 { 90.F, 45.F });
        expect(at("cr") == vec2 { 180.F, 45.F });
        expect(at("bl") == vec2 { 0.F, 90.F });
        expect(at("bc") == vec2 { 90.F, 90.F });
        expect(at("br") == vec2 { 180.F, 90.F });
    };

    "floating anchors use the parent content box"_test = []
    {
        auto tree = box()[box() | id("corner") | size(20.F, 10.F) | floating()
                          | anchor_at(anchor_point::bottom_right)]
                  | padding(5.F) | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *corner = result.find("corner");

        expect(corner != nullptr);
        if (corner != nullptr) expect(corner->position == vec2 { 175.F, 85.F });
    };

    "floating anchors combine margins and local placement"_test = []
    {
        auto tree
            = box()[box() | id("corner") | size(20.F, 10.F) | floating()
                    | anchor_at(anchor_point::bottom_right) | margin(4.F) | placement(2.F, 3.F)]
            | size(200.F, 100.F);

        const auto  result = layout_of(tree);
        const auto *corner = result.find("corner");

        expect(corner != nullptr);
        if (corner != nullptr) expect(corner->position == vec2 { 178.F, 89.F });
    };

    "a floating box can act as a layout root"_test = []
    {
        auto tree
            = floating_box(anchor_point::bottom_right, 7)[box() | size(20.F)] | size(100.F, 50.F);

        const auto result = layout_of(tree);

        expect(result.root.position == vec2 { 0.F, 0.F });
        expect(result.root.size == vec2 { 100.F, 50.F });
        expect(result.floating.empty());
    };

    "duplicate explicit ids fail before layout"_test = []
    {
        auto tree = box()[box() | id("same"), box() | id("same")];
        expect(!tree.finalize());
    };
};


auto main() -> int {}
