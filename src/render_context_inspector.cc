#include "render_context_internal.hh"


void sleet::render_context::impl::build_inspector_hierarchy(const node_data &node, int depth)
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

void sleet::render_context::impl::refresh_inspector_visible()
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
auto sleet::render_context::impl::inspector_row_rect(std::size_t index) const noexcept -> rect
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
auto sleet::render_context::impl::inspector_row_at(float x, float y) const noexcept
    -> std::optional<std::size_t>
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
auto sleet::render_context::impl::inspector_max_scroll() const noexcept -> float
{
    if (!inspector_tree) return 0.F;
    return std::max(0.F, inspector_content_height - inspector_tree->size.y);
}

[[nodiscard]]
auto sleet::render_context::impl::inspector_snap_scroll(float value) const noexcept -> float
{
    if (inspector_row_height <= 0.F) return 0.F;

    const auto maximum = inspector_max_scroll();
    value              = std::clamp(std::isfinite(value) ? value : 0.F, 0.F, maximum);
    return std::floor(value / inspector_row_height) * inspector_row_height;
}

[[nodiscard]]
auto sleet::render_context::impl::inspector_first_visible() const noexcept -> std::size_t
{
    if (inspector_row_height <= 0.F) return 0;

    const auto index = static_cast<std::size_t>(
        std::floor(std::max(0.F, inspector_scroll) / inspector_row_height));
    return std::min(index, inspector_visible.size());
}

[[nodiscard]]
auto sleet::render_context::impl::inspector_selected_position() const noexcept
    -> std::optional<std::size_t>
{
    if (!inspector_selected) return std::nullopt;

    for (std::size_t i = 0; i < inspector_visible.size(); i++)
        if (inspector_hierarchy[inspector_visible[i]].id == *inspector_selected) return i;

    return std::nullopt;
}

void sleet::render_context::impl::ensure_inspector_visible(std::size_t index) noexcept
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

void sleet::render_context::impl::toggle_inspector_collapse(const widget::widget_id &id)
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

void sleet::render_context::impl::select_inspector_row(std::size_t index) noexcept
{
    if (index >= inspector_visible.size()) return;
    inspector_selected = inspector_hierarchy[inspector_visible[index]].id;
    ensure_inspector_visible(index);
}

auto sleet::render_context::impl::inspector_key_move(std::uint32_t key) -> bool
{
    if (key != SDLK_DOWN and key != SDLK_UP and key != SDLK_HOME and key != SDLK_END
        and key != SDLK_PAGEUP and key != SDLK_PAGEDOWN)
        return false;

    const auto count   = inspector_visible.size();
    const auto current = inspector_selected_position();
    const auto select  = [this](std::size_t index) { select_inspector_row(index); };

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

    if (count == 0) return true;

    auto page = std::size_t { 1 };
    if (inspector_tree and inspector_row_height > 0.F)
        page = std::max<std::size_t>(
            1, static_cast<std::size_t>(inspector_tree->size.y / inspector_row_height) - 1);

    if (!current)
        select(key == SDLK_PAGEUP ? 0 : count - 1);
    else if (key == SDLK_PAGEUP)
        select(*current > page ? *current - page : 0);
    else
        select(std::min(*current + page, count - 1));

    return true;
}

auto sleet::render_context::impl::inspector_key_collapse(std::uint32_t key) -> bool
{
    if (key != SDLK_LEFT and key != SDLK_RIGHT and key != SDLK_RETURN and key != SDLK_KP_ENTER
        and key != SDLK_SPACE)
        return false;

    const auto count   = inspector_visible.size();
    const auto current = inspector_selected_position();
    const auto select  = [this](std::size_t index) { select_inspector_row(index); };

    if (key == SDLK_LEFT)
    {
        if (!current) return true;

        const auto &entry = inspector_hierarchy[inspector_visible[*current]];

        if (entry.has_children and !inspector_collapsed.contains(entry.id))
        {
            toggle_inspector_collapse(entry.id);
            if (const auto position = inspector_selected_position())
                ensure_inspector_visible(*position);
        }
        else if (!entry.parent.empty())
        {
            for (std::size_t i = *current; i > 0; i--)
            {
                const auto &candidate = inspector_hierarchy[inspector_visible[i - 1]];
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

        const auto &entry = inspector_hierarchy[inspector_visible[*current]];

        if (entry.has_children and inspector_collapsed.contains(entry.id))
            toggle_inspector_collapse(entry.id);
        else if (entry.has_children and *current + 1 < count)
        {
            const auto &child = inspector_hierarchy[inspector_visible[*current + 1]];
            if (child.depth == entry.depth + 1) select(*current + 1);
        }

        return true;
    }

    if (current)
    {
        const auto &entry = inspector_hierarchy[inspector_visible[*current]];
        if (entry.has_children) toggle_inspector_collapse(entry.id);
    }

    return true;
}

[[nodiscard]]
auto sleet::render_context::impl::draw_inspector_text(
    float tx, float ty, std::string_view text, const font_spec &spec, color fg) -> kei::result<>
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
auto sleet::render_context::impl::inspector_text_width(std::string_view text, const font_spec &spec)
    -> float
{
    auto font = get_font_covering(spec, text);
    if (!font) return 0.F;

    int width  = 0;
    int height = 0;
    if (!TTF_GetStringSize(*font, text.data(), text.size(), &width, &height)) return 0.F;
    return static_cast<float>(width) / pixel_scale;
}

[[nodiscard]]
auto
sleet::render_context::impl::draw_inspector_triangle(float cx, float cy, bool expanded, color fill)
    -> kei::result<>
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

[[nodiscard]]
auto sleet::render_context::impl::draw_inspector_outlines(const node_data             &root,
                                                          const widget::layout_result &layout,
                                                          const node_data             *selected,
                                                          const node_data             *hovered_node,
                                                          const inspector_style       &style,
                                                          std::optional<rect> &selected_bounds,
                                                          std::optional<rect> &hovered_bounds)
    -> kei::result<>
{
    auto draw_outlines = [&](auto &&self, const node_data &node, int depth) -> kei::result<>
    {
        if (!node.visible) return {};

        const auto *bounds = layout.find(node.id);
        if (bounds == nullptr) return {};

        const bool is_selected = selected == &node;
        const bool is_hovered  = !is_selected and hovered_node == &node;
        const auto tint        = is_selected ? style.selected
                               : is_hovered
                                   ? style.hover
                                   : style.palette[static_cast<std::size_t>(depth) % style.palette.size()];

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
        if (auto res
            = draw_border(to_physical(*hovered_bounds), 0.F, style.hover, style.line_width * 2.F);
            !res)
            return res;
    }

    if (selected_bounds)
    {
        if (auto res = fill_raw(renderer, to_physical(*selected_bounds),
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
auto sleet::render_context::impl::build_inspector_details(const node_data             &root,
                                                          const widget::layout_result *layout,
                                                          const node_data             *detail_node,
                                                          float panel_width) -> inspector_details
{
    const auto detail_font
        = font_spec { .role = font_role::code, .size = inspector_detail_value_size };
    const auto detail_char_width = std::max(1.F, inspector_text_width("M", detail_font));
    const auto value_width
        = std::max(16.F, panel_width - 24.F - inspector_detail_label_width - 8.F);
    const auto max_value_bytes
        = static_cast<std::size_t>(std::max(12.F, value_width / detail_char_width));
    const auto note_width = std::max(16.F, panel_width - 24.F);
    const auto max_note_bytes
        = static_cast<std::size_t>(std::max(12.F, note_width / detail_char_width));

    auto details = inspector_details {};

    const auto add_note
        = [&details, max_note_bytes](std::string_view text, inspector_detail_tone tone)
    { details.lines.push_back({ {}, ellipsize(text, max_note_bytes), tone }); };
    const auto add_field
        = [&details, max_value_bytes](std::string_view name, std::string_view value,
                                      inspector_detail_tone tone = inspector_detail_tone::normal)
    { details.lines.push_back({ std::string { name }, ellipsize(value, max_value_bytes), tone }); };

    if (detail_node != nullptr)
    {
        details.status = [this, detail_node]() -> std::string
        {
            if (inspector_selected and detail_node->id == *inspector_selected) return "PINNED";
            if (inspector_row_hovered and detail_node->id == *inspector_row_hovered) return "ROW";
            if (inspector_hovered and detail_node->id == *inspector_hovered) return "HOVER";
            return "ROOT";
        }();

        add_field("kind", widget::node_kind_to_string(detail_node->kind));
        if (detail_node->control != widget::control_kind::none)
            add_field("control", control_type_name(detail_node->control));

        add_field("id", detail_node->id.view(), inspector_detail_tone::accent);

        if (const auto *bounds = layout != nullptr ? layout->find(detail_node->id) : nullptr)
            add_field("rect", std::format("{:.0f}, {:.0f}  ·  {:.0f} × {:.0f}", bounds->position.x,
                                          bounds->position.y, bounds->size.x, bounds->size.y));
        else
            add_field("rect", "not laid out", inspector_detail_tone::muted);

        add_field("parent",
                  detail_node->parent != nullptr ? node_short_label(*detail_node->parent)
                                                 : std::string { "none" },
                  detail_node->parent != nullptr ? inspector_detail_tone::normal
                                                 : inspector_detail_tone::muted);

        auto depth = 0;
        for (auto *parent = detail_node->parent; parent != nullptr; parent = parent->parent)
            depth++;
        add_field("depth", std::format("{}", depth));

        auto       flags    = std::string {};
        const auto add_flag = [&flags](std::string_view name)
        {
            if (!flags.empty()) flags += " · ";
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
        if (detail_node->multi_select) add_flag("multi");
        if (!detail_node->visible) add_flag("hidden");
        add_field("state", flags.empty() ? "none" : flags,
                  flags.empty() ? inspector_detail_tone::muted : inspector_detail_tone::normal);

        if (!detail_node->action.empty()) add_field("action", detail_node->action);
        if (!detail_node->text.empty())
            add_field("text", sleet::widget::sanitize_single_line(
                                  ellipsize(detail_node->text, max_value_bytes)));
        if (!detail_node->placeholder.empty())
            add_field("placeholder", sleet::widget::sanitize_single_line(
                                         ellipsize(detail_node->placeholder, max_value_bytes)));
        if (!detail_node->tooltip_text.empty())
            add_field("tooltip", sleet::widget::sanitize_single_line(
                                     ellipsize(detail_node->tooltip_text, max_value_bytes)));
        if (detail_node->origin.file_name() != nullptr)
            add_field("source",
                      std::format("{}:{}", file_stem(detail_node->origin.file_name()),
                                  detail_node->origin.line()),
                      inspector_detail_tone::muted);
    }
    else
    {
        details.status = "ROOT";
        add_field("kind", widget::node_kind_to_string(root.kind));
        if (root.control != widget::control_kind::none)
            add_field("control", control_type_name(root.control));
        add_field("id", root.id.view(), inspector_detail_tone::accent);
        add_field("rect", std::format("{:.0f}, {:.0f}  ·  {:.0f} × {:.0f}",
                                      layout != nullptr ? layout->root.position.x : 0.F,
                                      layout != nullptr ? layout->root.position.y : 0.F,
                                      layout != nullptr ? layout->root.size.x : 0.F,
                                      layout != nullptr ? layout->root.size.y : 0.F));
        add_field("nodes", std::format("{}", inspector_hierarchy.size()));
        add_note("Select a node in the tree to inspect its layout and state.",
                 inspector_detail_tone::muted);
    }

    return details;
}

[[nodiscard]]
auto sleet::render_context::impl::inspector_style_for_theme() -> inspector_style
{
    const auto scale      = pixel_scale;
    const auto line_width = std::max(1.F, scale);
    const auto hover_color
        = theme.focus.value_or(theme.accent.value_or(color { 90, 170, 255, 230 }));
    const auto selected_color = color { 255, 205, 120, 245 };

    const auto row_font   = font_spec { .role = font_role::code, .size = 12.F };
    auto       row_line_h = 14.F;
    if (auto font = get_font(row_font))
        row_line_h = std::max(12.F, static_cast<float>(TTF_GetFontHeight(*font)) / scale);

    return {
        .line_width = line_width,
        .row_line_h = row_line_h,
        .hover      = hover_color,
        .selected   = selected_color,
        .foreground = color { 232, 235, 240, 255 },
        .muted      = color { 148, 157, 170, 255 },
        .row_hover_bg    = color { 33, 39, 47, 255 },
        .row_selected_bg = color { 34, 54, 76, 255 },
        .guide           = color { 52, 60, 72, 150 },
        .type_primitive  = color { 124, 172, 222, 255 },
        .type_control    = color { 103, 208, 185, 255 },
        .node_id         = color { 229, 199, 132, 255 },
        .summary         = color { 158, 168, 182, 255 },
        .state           = color { 201, 153, 230, 255 },
        .meta            = color { 122, 132, 146, 255 },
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
auto sleet::render_context::impl::inspector_panel_width() const noexcept -> float
{
    if (viewport.x < 300.F or viewport.y < 180.F) return 0.F;

    const auto width = std::min(std::clamp(viewport.x * 0.46F, 360.F, 620.F), viewport.x - 24.F);
    return width >= 260.F ? width : 0.F;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_row(const inspector_node_entry  &entry,
                                                      bool                         is_selected,
                                                      bool                         is_hovered,
                                                      const inspector_style       &style,
                                                      const widget::layout_result *previous_layout)
    -> node_data
{
    using namespace sleet::widget;

    const bool expanded = !inspector_collapsed.contains(entry.id);
    const bool visible  = entry.node->visible;

    const auto row_bg = is_selected ? style.row_selected_bg
                      : is_hovered  ? style.row_hover_bg
                                    : color { 0, 0, 0, 0 };

    const auto row_text = node_row_label(
        *entry.node, previous_layout != nullptr ? previous_layout->find(entry.id) : nullptr);

    const auto row_color = [&style, visible, is_selected](color base) -> color
    {
        if (!visible and !is_selected) return style.muted;
        if (is_selected) return mix(base, color { 255, 255, 255, 255 }, 0.22F);
        return base;
    };

    const auto type_color = row_color(
        entry.node->control != control_kind::none ? style.type_control : style.type_primitive);
    const auto id_color      = row_color(style.node_id);
    const auto text_color    = row_color(style.summary);
    const auto state_color   = row_color(style.state);
    const auto meta_color    = row_color(style.meta);
    const auto chevron_color = is_selected ? color { 255, 255, 255, 255 }
                             : visible     ? style.muted
                                           : color { 104, 111, 121, 255 };

    auto cells = std::vector<node_data> {};
    cells.reserve(4);

    // A slim rail marks the pinned row without painting a heavy border over
    // the surrounding tree. Non-selected rows keep the space so text aligns.
    auto rail = widget::to_data(box() | width(2.F) | height(inspector_row_height) | radius(1.F));
    if (is_selected) background(style.selected).apply(rail);
    cells.push_back(std::move(rail));
    cells.push_back(widget::to_data(box() | width(4.F)));

    if (entry.depth > 0)
    {
        auto indent
            = widget::to_data(row() | width(static_cast<float>(entry.depth) * inspector_row_indent)
                              | height(sizing::fill()));

        for (auto level = 0; level < entry.depth; level++)
        {
            indent.children.push_back(widget::to_data(box() | width(7.F)));
            indent.children.push_back(widget::to_data(box() | width(1.F) | height(sizing::fill())
                                                      | background(style.guide)));
            indent.children.push_back(widget::to_data(box() | width(5.F)));
        }

        cells.push_back(std::move(indent));
    }

    auto content = widget::to_data(widget::row() | hexpand() | height(sizing::fill()) | gap(6.F)
                                   | valign(widget::align::center));

    const auto chevron = !entry.has_children ? std::string {}
                       : expanded            ? std::string { "▾" }
                                             : std::string { "▸" };
    content.children.push_back(
        widget::to_data(label(chevron) | width(inspector_disclosure_width)
                        | text_role(font_role::code) | text_size(11.F) | foreground(chevron_color)
                        | text_align(text_alignment::center) | text_wrap(text_wrap_mode::no_wrap)));

    content.children.push_back(widget::to_data(
        label(row_text.type) | width(inspector_type_width) | text_role(font_role::caption)
        | text_size(10.F) | text_weight(font_weight::semibold) | foreground(type_color)
        | text_wrap(text_wrap_mode::no_wrap)));

    if (!row_text.id.empty())
        content.children.push_back(
            widget::to_data(label(row_text.id) | text_role(font_role::code) | text_size(12.F)
                            | text_weight(font_weight::medium) | foreground(id_color)
                            | text_wrap(text_wrap_mode::no_wrap)));

    if (!row_text.summary.empty())
        content.children.push_back(
            widget::to_data(label(row_text.summary) | text_role(font_role::body) | text_size(11.F)
                            | foreground(text_color) | text_wrap(text_wrap_mode::no_wrap)));

    if (!row_text.state.empty())
        content.children.push_back(
            widget::to_data(label(row_text.state) | text_role(font_role::caption) | text_size(10.F)
                            | foreground(state_color) | text_wrap(text_wrap_mode::no_wrap)));

    content.children.push_back(widget::to_data(box() | hexpand()));

    if (!row_text.meta.empty())
        content.children.push_back(widget::to_data(label(row_text.meta) | text_role(font_role::code)
                                                   | text_size(10.F) | foreground(meta_color)
                                                   | text_wrap(text_wrap_mode::no_wrap)));

    cells.push_back(std::move(content));

    auto row
        = widget::to_data(widget::row() | id(std::format("sleet.inspector.row/{}", entry.id.view()))
                          | width(sizing::fill()) | height(inspector_row_height)
                          | padding(math::edge_insets { 0.F, 8.F, 0.F, 0.F }) | background(row_bg)
                          | valign(widget::align::center) | clip());

    // Hovering a row highlights the corresponding page widget through the
    // outline pass; the row itself needs a border so the active tree entry
    // stays readable against the tree background.
    if (is_hovered) widget::border(style.hover).apply(row);

    row.children = std::move(cells);
    return row;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_scrollbar(float tree_h)
    -> std::optional<node_data>
{
    using namespace sleet::widget;

    if (inspector_content_height <= tree_h or tree_h <= 0.F) return std::nullopt;

    const auto track_bg   = color { 39, 45, 54, 255 };
    const auto thumb_bg   = color { 100, 111, 127, 255 };
    const auto max_scroll = std::max(1.F, inspector_content_height - tree_h);
    const auto thumb_h    = std::max(18.F, tree_h * tree_h / inspector_content_height);
    const auto travel     = std::max(1.F, tree_h - thumb_h);
    const auto thumb_y    = std::clamp(inspector_scroll / max_scroll, 0.F, 1.F) * travel;

    auto track = widget::to_data(widget::column() | width(6.F) | height(sizing::fill())
                                 | background(track_bg) | radius(3.F));
    track.children.push_back(
        widget::to_data(widget::box() | width(sizing::fill()) | height(thumb_y)));
    track.children.push_back(widget::to_data(widget::box() | width(sizing::fill()) | height(thumb_h)
                                             | background(thumb_bg) | radius(3.F)));
    track.children.push_back(widget::to_data(widget::spacer()));
    return track;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_header(float                  header_h,
                                                         const inspector_style &style) -> node_data
{
    using namespace sleet::widget;

    auto header = widget::to_data(widget::row() | width(sizing::fill()) | height(header_h)
                                  | gap(8.F) | valign(widget::align::center));
    header.children.push_back(widget::to_data(box() | width(3.F) | height(header_h * 0.55F)
                                              | radius(1.5F) | background(style.hover)));
    header.children.push_back(
        widget::to_data(widget::label("Inspector") | text_role(font_role::caption) | text_size(11.F)
                        | text_weight(font_weight::semibold) | foreground(style.foreground)));
    header.children.push_back(widget::to_data(widget::spacer()));
    header.children.push_back(widget::to_data(
        widget::label(std::format("{} nodes", inspector_hierarchy.size()))
        | text_role(font_role::caption) | text_size(10.F) | foreground(style.muted)));
    return header;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_details_widget(const inspector_details &details,
                                                                 const inspector_style   &style)
    -> node_data
{
    using namespace sleet::widget;

    const auto value_color = [&style](inspector_detail_tone tone) -> color
    {
        switch (tone)
        {
        case inspector_detail_tone::muted:  return style.muted;
        case inspector_detail_tone::accent: return style.node_id;
        case inspector_detail_tone::normal: return style.foreground;
        }

        return style.foreground;
    };

    const auto status_color = [&style](std::string_view status) -> color
    {
        if (status == "PINNED") return style.selected;
        if (status == "HOVER" or status == "ROW") return style.hover;
        return style.muted;
    };

    auto panel = widget::to_data(widget::column() | width(sizing::fill()) | gap(3.F));

    auto title = widget::to_data(widget::row() | width(sizing::fill()) | gap(8.F)
                                 | valign(widget::align::center));
    title.children.push_back(
        widget::to_data(widget::label("DETAILS") | text_role(font_role::caption) | text_size(10.F)
                        | text_weight(font_weight::semibold) | foreground(style.muted)));
    title.children.push_back(widget::to_data(widget::spacer()));

    if (!details.status.empty())
    {
        const auto color = status_color(details.status);
        auto       pill  = widget::to_data(
            box() | padding(1.F, 6.F) | radius(4.F)
            | background(details.status == "PINNED" ? style.row_selected_bg : style.row_hover_bg));
        pill.children.push_back(widget::to_data(
            widget::label(details.status) | text_role(font_role::caption) | text_size(9.F)
            | text_weight(font_weight::semibold) | foreground(color)));
        title.children.push_back(std::move(pill));
    }

    panel.children.push_back(std::move(title));

    for (const auto &line : details.lines)
    {
        if (line.label.empty())
        {
            panel.children.push_back(widget::to_data(
                label(line.value) | text_role(font_role::body) | text_size(10.F)
                | foreground(value_color(line.tone)) | text_wrap(text_wrap_mode::no_wrap)));
            continue;
        }

        auto row = widget::to_data(widget::row() | width(sizing::fill()) | gap(8.F)
                                   | valign(widget::align::center));
        row.children.push_back(widget::to_data(
            label(line.label) | width(inspector_detail_label_width) | text_role(font_role::caption)
            | text_size(10.F) | text_weight(font_weight::semibold) | foreground(style.meta)
            | text_wrap(text_wrap_mode::no_wrap)));
        row.children.push_back(widget::to_data(
            label(line.value) | text_role(font_role::code) | text_size(inspector_detail_value_size)
            | foreground(value_color(line.tone)) | text_wrap(text_wrap_mode::no_wrap)));
        panel.children.push_back(std::move(row));
    }

    return panel;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_rows(const widget::layout_result *previous_layout,
                                                       std::size_t                  visible_rows,
                                                       const inspector_style       &style)
    -> std::vector<node_data>
{
    auto       rows = std::vector<node_data> {};
    const auto last = std::min(inspector_visible.size(), inspector_first_row + visible_rows);
    rows.reserve(last > inspector_first_row ? last - inspector_first_row : 0);

    for (auto i = inspector_first_row; i < last; i++)
    {
        const auto &entry          = inspector_hierarchy[inspector_visible[i]];
        const bool  is_selected    = inspector_selected and *inspector_selected == entry.id;
        const bool  is_row_hovered = inspector_row_hovered and *inspector_row_hovered == entry.id;
        const bool  is_page_hovered
            = !is_row_hovered and inspector_hovered and *inspector_hovered == entry.id;
        const bool is_hovered = !is_selected and (is_row_hovered or is_page_hovered);

        rows.push_back(build_inspector_row(entry, is_selected, is_hovered, style, previous_layout));
    }

    return rows;
}

[[nodiscard]]
auto sleet::render_context::impl::build_inspector_panel(
    const node_data &root, const widget::layout_result *previous_layout) -> node_data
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
    const auto row_h       = std::max(22.F, style.row_line_h + 8.F);

    inspector_row_height     = row_h;
    inspector_content_height = static_cast<float>(inspector_visible.size() + 1) * row_h;
    inspector_scroll         = inspector_snap_scroll(inspector_scroll);
    inspector_first_row      = inspector_first_visible();

    const auto panel_bg     = color { 17, 19, 24, 255 };
    const auto panel_border = color { 52, 60, 72, 255 };
    const auto tree_bg      = color { 12, 14, 18, 255 };
    const auto divider      = color { 44, 50, 60, 255 };

    const auto  detail_id   = inspector_selected ? inspector_selected
                            : inspector_hovered  ? inspector_hovered
                                                 : inspector_row_hovered;
    const auto *detail_node = detail_id ? root.find(*detail_id) : nullptr;

    auto details = build_inspector_details(root, previous_layout, detail_node, panel_width);

    const auto header_h        = std::max(row_h, 24.F);
    const auto details_title_h = std::max(18.F, style.row_line_h + 4.F);
    const auto details_line_h  = std::max(16.F, style.row_line_h + 2.F);
    const auto details_h
        = details_title_h + (static_cast<float>(details.lines.size()) * (details_line_h + 3.F));
    const auto hint_h       = std::max(14.F, style.row_line_h);
    const auto panel_gap    = 8.F;
    const auto fixed_h      = header_h + 1.F + 1.F + details_h + hint_h + (panel_gap * 5.F);
    const auto tree_h       = std::max(row_h * 3.F, viewport.y - 24.F - fixed_h);
    const auto visible_rows = static_cast<std::size_t>(std::ceil(tree_h / row_h)) + 2;

    auto rows = build_inspector_rows(previous_layout, visible_rows, style);

    auto tree
        = widget::to_data(widget::column() | id(inspector_tree_id) | width(sizing::fill())
                          | height(sizing::fill()) | background(tree_bg) | radius(6.F) | clip());
    tree.children = std::move(rows);

    auto tree_area = widget::to_data(widget::row() | width(sizing::fill()) | height(sizing::fill())
                                     | gap(6.F));
    tree_area.children.push_back(std::move(tree));

    if (auto scrollbar = build_inspector_scrollbar(tree_h))
        tree_area.children.push_back(std::move(*scrollbar));

    auto rule         = widget::to_data(widget::box() | width(sizing::fill()) | height(1.F)
                                        | background(divider));
    auto details_rule = widget::to_data(widget::box() | width(sizing::fill()) | height(1.F)
                                        | background(divider));

    auto details_widget = build_inspector_details_widget(details, style);

    const auto hint_font  = font_spec { .role = font_role::caption, .size = 10.F };
    const auto hint_text  = std::string { "Click to pin · Arrows navigate · Esc release" };
    const auto hint_limit = std::max(16.F, panel_width - 24.F);
    const auto hint_width = inspector_text_width(hint_text, hint_font);

    auto hint_label = hint_text;
    if (hint_width > hint_limit)
    {
        const auto char_width = std::max(1.F, hint_width / static_cast<float>(hint_text.size()));
        hint_label = ellipsize(hint_text,
                               static_cast<std::size_t>(std::max(12.F, hint_limit / char_width)));
    }

    auto hint = widget::to_data(widget::label(hint_label) | text_role(font_role::caption)
                                | text_size(10.F) | foreground(style.muted)
                                | text_wrap(text_wrap_mode::no_wrap));

    auto panel = widget::to_data(widget::column() | id(inspector_panel_id) | width(sizing::fill())
                                 | height(sizing::fill()) | padding(12.F) | gap(panel_gap)
                                 | background(panel_bg) | border(panel_border) | clip());
    panel.children.push_back(build_inspector_header(header_h, style));
    panel.children.push_back(std::move(rule));
    panel.children.push_back(std::move(tree_area));
    panel.children.push_back(std::move(details_rule));
    panel.children.push_back(std::move(details_widget));
    panel.children.push_back(std::move(hint));

    return panel;
}

void sleet::render_context::impl::reset_inspector_state() noexcept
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

[[nodiscard]]
auto sleet::render_context::impl::draw_inspector_chip(const node_data             &page_root,
                                                      const widget::layout_result &layout,
                                                      const inspector_style &style) -> kei::result<>
{
    // A small chip above the page widget names it without requiring the
    // pointer to travel to the tree.
    if (inspector_hovered)
    {
        const auto *chip_node   = page_root.find(*inspector_hovered);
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
                if (auto res = draw_border(to_physical(chip_rect), 4.F * pixel_scale, style.hover,
                                           style.line_width);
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
auto sleet::render_context::impl::draw_inspector(const node_data             &root,
                                                 const widget::layout_result &layout)
    -> kei::result<>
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

    if (inspector_hovered)
        if (auto res = draw_inspector_chip(*page_root, layout, style); !res) return res;

    return {};
}

