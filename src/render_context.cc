#include "render_context_internal.hh"

using namespace sleet::render_detail;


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

    const auto &entry = m_impl->inspector_hierarchy[m_impl->inspector_visible[*row_index]];
    const auto  row   = m_impl->inspector_row_rect(*row_index);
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

    if (m_impl->inspector_key_move(key)) return true;
    if (m_impl->inspector_key_collapse(key)) return true;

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
