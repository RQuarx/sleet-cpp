#include "render_context_internal.hh"


[[nodiscard]]
auto sleet::render_context::impl::face_at(const font_spec &spec, int index) const noexcept
    -> const widget::font_face *
{
    if (index <= 0) return &theme.fonts.face(spec.role);
    const auto fallback = static_cast<std::size_t>(index - 1);
    if (fallback >= theme.fonts.fallbacks.size()) return nullptr;
    return &theme.fonts.fallbacks[fallback];
}

[[nodiscard]]
auto sleet::render_context::impl::role_size(const font_spec &spec) const noexcept -> float
{
    const auto &role_face = theme.fonts.face(spec.role);
    const auto  requested = spec.size.value_or(role_face.size);
    return std::clamp(std::isfinite(requested) ? requested : 16.F, 1.F, 1024.F) * pixel_scale;
}

[[nodiscard]]
auto sleet::render_context::impl::resolve_family(const std::string &family, int weight, bool italic)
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
auto sleet::render_context::impl::resolve_face(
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
auto sleet::render_context::impl::open_font(const sleet::font_backend::match &match,
                                            const font_spec                  &spec,
                                            float size) -> kei::result<TTF_Font *>
{
    TTF_FontStyleFlags flags = TTF_STYLE_NORMAL;
    if (match.synthetic_bold) flags |= TTF_STYLE_BOLD;
    if (match.synthetic_italic) flags |= TTF_STYLE_ITALIC;
    if (spec.attribute.has(widget::text_attribute::underline)) flags |= TTF_STYLE_UNDERLINE;
    if (spec.attribute.has(widget::text_attribute::strikethrough)) flags |= TTF_STYLE_STRIKETHROUGH;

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
auto sleet::render_context::impl::get_font(const font_spec &spec, int face_index)
    -> kei::result<TTF_Font *>
{
    const auto *face = face_at(spec, face_index);
    if (face == nullptr)
        return sleet::error { "No font configured for the {} role.", static_cast<int>(spec.role) }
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
auto sleet::render_context::impl::covers_text(TTF_Font *font, std::string_view text) -> bool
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
auto sleet::render_context::impl::missing_code_points(TTF_Font *font, std::string_view text)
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

[[nodiscard]]
auto sleet::render_context::impl::get_font_covering(const font_spec &spec, std::string_view text)
    -> kei::result<TTF_Font *>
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
            const auto weight = static_cast<int>(spec.weight.value_or(widget::font_weight::normal));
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
auto sleet::render_context::impl::measure_line(TTF_Font *font, std::string_view line)
    -> kei::result<float>
{
    if (line.empty()) return 0.F;

    int width  = 0;
    int height = 0;
    if (!TTF_GetStringSize(font, line.data(), line.size(), &width, &height))
        return sleet::sdl_error { "Failed to measure text." }.unexpected();

    return static_cast<float>(width) / pixel_scale;
}

void sleet::render_context::impl::trim_wrap_cache()
{
    constexpr auto cache_limit = std::size_t { 1024 };
    if (wrap_cache.size() < cache_limit) return;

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

[[nodiscard]]
auto sleet::render_context::impl::wrapped_lines(const font_spec     &spec,
                                                std::string_view     text,
                                                std::optional<float> width_limit,
                                                text_wrap_mode       wrap,
                                                bool                 trailing_line)
    -> kei::result<const std::vector<sleet::txt::wrapped_line> *>
{
    auto primary = get_font(spec);
    if (!primary) return std::move(primary.error()).unexpected();

    // Only a real trailing newline needs the synthetic line. Normalizing
    // here also lets editors share the label cache for other text.
    trailing_line = trailing_line and !text.empty() and text.back() == '\n';

    auto limit = width_limit.transform([](float width) noexcept { return std::max(0.F, width); });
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

    trim_wrap_cache();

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

    auto lines
        = sleet::txt::wrap(it->first.text, limit, measure, wrap == text_wrap_mode::wrap_anywhere);
    if (!lines)
    {
        wrap_cache.erase(it);
        return std::move(lines.error()).unexpected();
    }

    it->second.lines     = std::move(*lines);
    it->second.last_used = ++cache_clock;

    if (trailing_line) it->second.lines.push_back({ std::string_view {}, 0.F, true, text.size() });

    return &it->second.lines;
}

[[nodiscard]]
auto sleet::render_context::impl::editor_lines(const font_spec     &spec,
                                               std::string_view     text,
                                               std::optional<float> width_limit,
                                               text_wrap_mode       wrap)
    -> kei::result<const std::vector<txt::wrapped_line> *>
{ return wrapped_lines(spec, text, width_limit, wrap, true); }

[[nodiscard]]
auto sleet::render_context::impl::get_text_texture(std::string_view text, TTF_Font *font, color fg)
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
auto sleet::render_context::impl::enter_text_clip(const rect &content)
    -> kei::result<std::optional<text_clip>>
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
auto sleet::render_context::impl::leave_text_clip(const text_clip &state) -> kei::result<>
{
    if (!SDL_SetRenderClipRect(renderer, state.had_clip ? &state.previous : nullptr))
        return sleet::sdl_error { "Failed to restore the text clip rectangle." }.unexpected();
    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_run(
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

[[nodiscard]]
auto sleet::render_context::impl::draw_justified_line(std::string_view text,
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
        const auto word  = text.substr(
            position, space == std::string_view::npos ? std::string_view::npos : space - position);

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
auto sleet::render_context::impl::draw_text_line(const rect              &content,
                                                 const font_spec         &spec,
                                                 color                    fg,
                                                 const txt::wrapped_line &line,
                                                 std::size_t              index,
                                                 float                    line_height,
                                                 float                    y_offset,
                                                 text_alignment alignment) -> kei::result<>
{
    if (line.text.empty()) return {};

    auto font = get_font_covering(spec, line.text);
    if (!font) return std::move(font.error()).unexpected();

    const auto top = content.position.y + y_offset + (line_height * static_cast<float>(index));

    if (alignment == text_alignment::justify and !line.hard_break and line.width < content.size.x
        and std::count(line.text.begin(), line.text.end(), ' ') > 0)
        return draw_justified_line(line.text, *font, fg, content, line.width, top, line_height);

    const auto x = content.position.x
                 + widget::text_alignment_offset(alignment, content.size.x - line.width);

    auto drawn = draw_text_run(line.text, *font, fg, x, top, line_height);
    if (!drawn) return std::move(drawn.error()).unexpected();
    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_lines(const node_data                      &node,
                                                  const rect                           &content,
                                                  const font_spec                      &spec,
                                                  TTF_Font                             *font,
                                                  color                                 fg,
                                                  const std::vector<txt::wrapped_line> &lines,
                                                  text_alignment alignment) -> kei::result<>
{
    const auto line_height = static_cast<float>(std::max(1, TTF_GetFontHeight(font))) / pixel_scale;
    const auto total_height = line_height * static_cast<float>(lines.size());
    const auto y_offset     = align_offset(node.alignment.y, content.size.y - total_height);

    for (std::size_t i = 0; i < lines.size(); i++)
        if (auto res
            = draw_text_line(content, spec, fg, lines[i], i, line_height, y_offset, alignment);
            !res)
            return res;

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::text_input_caret(TTF_Font                     *font,
                                                   std::string_view              text,
                                                   float                         available_width,
                                                   const widget::text_selection &sel,
                                                   text_alignment                alignment,
                                                   float                         trailing_width)
    -> kei::result<text_input_view>
{
    const auto offset = widget::clamp_offset(text, sel.caret);
    auto       width  = measure_line(font, text.substr(0, offset));
    if (!width) return std::move(width.error()).unexpected();

    auto total = measure_line(font, text);
    if (!total) return std::move(total.error()).unexpected();

    text_input_view view { .caret_x = *width };

    if (*total + trailing_width <= available_width)
        view.offset
            = widget::text_alignment_offset(alignment, available_width - *total - trailing_width);
    else
    {
        const auto overflow = view.offset + view.caret_x + trailing_width - available_width + 2.F;
        if (overflow > 0.F) view.scroll = overflow;
    }

    return view;
}

[[nodiscard]]
auto sleet::render_context::impl::text_selection_span(TTF_Font                     *font,
                                                      std::string_view              text,
                                                      const widget::text_selection &sel)
    -> kei::result<std::pair<float, float>>
{
    const auto first = widget::clamp_offset(text, sel.begin());
    const auto last  = widget::clamp_offset(text, sel.end());

    auto first_width = measure_line(font, text.substr(0, first));
    if (!first_width) return std::move(first_width.error()).unexpected();

    auto last_width = measure_line(font, text.substr(0, last));
    if (!last_width) return std::move(last_width.error()).unexpected();

    return std::pair { std::min(*first_width, *last_width), std::max(*first_width, *last_width) };
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_selection(const rect                   &content,
                                                      TTF_Font                     *font,
                                                      std::string_view              text,
                                                      const widget::text_selection &sel,
                                                      float                         offset,
                                                      float scroll) -> kei::result<>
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

[[nodiscard]]
auto sleet::render_context::impl::line_at(const std::vector<sleet::txt::wrapped_line> &lines,
                                          std::size_t offset) noexcept -> std::size_t
{
    for (std::size_t i = 0; i + 1 < lines.size(); i++)
        if (offset < lines[i + 1].begin) return i;

    return lines.size() - 1;
}

[[nodiscard]]
auto sleet::render_context::impl::caret_x_in_line(const node_data                &node,
                                                  const sleet::txt::wrapped_line &line,
                                                  std::size_t offset) -> kei::result<float>
{
    const auto end = line.begin + line.text.size();
    offset         = std::clamp(offset, line.begin, end);
    if (offset == line.begin) return 0.F;

    const auto prefix = std::string_view { node.text }.substr(line.begin, offset - line.begin);
    auto       font   = get_font_covering(node.font, prefix);
    if (!font) return std::move(font.error()).unexpected();
    return measure_line(*font, prefix);
}

[[nodiscard]]
auto sleet::render_context::impl::offset_in_line(const node_data                &node,
                                                 const sleet::txt::wrapped_line &line,
                                                 float x) -> kei::result<std::size_t>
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

[[nodiscard]]
auto sleet::render_context::impl::caret_in_lines(const node_data                             &node,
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
auto sleet::render_context::impl::draw_text_area(const node_data &node,
                                                 const rect      &bounds,
                                                 color            fg) -> kei::result<>
{
    const auto content = bounds.inset(node.padding);
    if (content.size.x <= 0.F or content.size.y <= 0.F) return {};

    const bool is_editing = editing and *editing == node.id;
    const bool has_preedit
        = is_editing and preedit_id and *preedit_id == node.id and !preedit_text.empty();
    const auto text = std::string_view { node.text };
    const auto display
        = text.empty() ? (has_preedit ? std::string_view {} : std::string_view { node.placeholder })
                       : text;
    const auto text_color = text.empty() ? (is_disabled(node) ? fg : theme.muted.value_or(fg)) : fg;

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

    const text_line_metrics metrics {
        .content          = content,
        .line_height      = line_height,
        .scroll_y         = scroll_y,
        .alignment        = alignment,
        .empty_line_width = empty_line_width,
        .wrapped          = wrapped,
    };

    if (is_editing and selection.has_selection() and !text.empty())
        if (auto res = draw_text_area_selection(node, *font, metrics); !res)
            return restore_after(std::move(res));

    if (!display.empty())
        if (auto res = draw_text_area_lines(node, metrics, display, text_color); !res)
            return restore_after(std::move(res));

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
        auto adjusted = draw_text_area_preedit(node, metrics, caret_line, caret_x, has_preedit, fg);
        if (!adjusted) return restore_after(std::move(adjusted.error()).unexpected());
        caret_x = *adjusted;
    }

    if (is_editing)
        if (auto res = draw_text_area_caret(metrics, caret_line, caret_x, fg); !res)
            return restore_after(std::move(res));

    return restore_after({});
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_area_selection(const node_data         &node,
                                                           TTF_Font                *font,
                                                           const text_line_metrics &metrics)
    -> kei::result<>
{
    const auto &wrapped = metrics.wrapped;
    const auto &text    = node.text;

    for (std::size_t i = 0; i < wrapped.size(); i++)
    {
        const auto &line  = wrapped[i];
        const auto  end   = line.begin + line.text.size();
        const auto  first = std::max(selection.begin(), line.begin);
        const auto  last  = std::min(selection.end(), end);
        const auto  top   = metrics.top(i);

        if (first < last)
        {
            auto x1 = caret_x_in_line(node, line, first);
            if (!x1) return std::move(x1.error()).unexpected();

            auto x2 = caret_x_in_line(node, line, last);
            if (!x2) return std::move(x2.error()).unexpected();

            const rect highlight {
                metrics.left(i) + std::min(*x1, *x2),
                top + 2.F,
                std::abs(*x2 - *x1),
                std::max(0.F, metrics.line_height - 4.F),
            };

            if (highlight.size.x > 0.F)
                if (auto res
                    = fill_logical(highlight, theme.selection.value_or(color { 47, 95, 168, 255 }));
                    !res)
                    return res;
        }

        // A selected newline gets a small marker after the line.
        if (end < text.size() and text[end] == '\n' and selection.begin() <= end
            and selection.end() > end)
        {
            auto space = measure_line(font, " ");
            if (!space) return std::move(space.error()).unexpected();

            const rect highlight {
                metrics.left(i) + line.width,
                top + 2.F,
                *space,
                std::max(0.F, metrics.line_height - 4.F),
            };

            if (auto res
                = fill_logical(highlight, theme.selection.value_or(color { 47, 95, 168, 255 }));
                !res)
                return res;
        }
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_area_lines(const node_data         &node,
                                                       const text_line_metrics &metrics,
                                                       std::string_view         display,
                                                       color text_color) -> kei::result<>
{
    const auto &wrapped = metrics.wrapped;
    const auto &content = metrics.content;

    if (wrapped.empty())
    {
        auto display_font = get_font_covering(node.font, display);
        if (!display_font) return std::move(display_font.error()).unexpected();

        if (auto res = draw_text_run(display, *display_font, text_color, metrics.left(0),
                                     content.position.y, metrics.line_height);
            !res)
            return std::move(res.error()).unexpected();
    }
    else
    {
        for (std::size_t i = 0; i < wrapped.size(); i++)
        {
            if (wrapped[i].text.empty()) continue;

            const auto top = metrics.top(i);
            if (top + metrics.line_height <= content.position.y
                or top >= content.position.y + content.size.y)
                continue;

            auto line_font = get_font_covering(node.font, wrapped[i].text);
            if (!line_font) return std::move(line_font.error()).unexpected();

            if (auto res = draw_text_run(wrapped[i].text, *line_font, text_color, metrics.left(i),
                                         top, metrics.line_height);
                !res)
                return std::move(res.error()).unexpected();
        }
    }

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_area_preedit(const node_data         &node,
                                                         const text_line_metrics &metrics,
                                                         std::size_t              caret_line,
                                                         float                    caret_x,
                                                         bool                     has_preedit,
                                                         color fg) -> kei::result<float>
{
    if (!has_preedit) return caret_x;

    auto preedit_font = get_font_covering(node.font, preedit_text);
    if (!preedit_font) return std::move(preedit_font.error()).unexpected();

    auto entry = get_text_texture(preedit_text, *preedit_font, fg);
    if (!entry) return std::move(entry.error()).unexpected();

    const auto top = metrics.top(caret_line);
    const auto x   = metrics.left(caret_line) + caret_x;

    const auto      logical_height = (*entry)->size.y / pixel_scale;
    const SDL_FRect destination {
        std::round(x * pixel_scale),
        std::round((top + ((metrics.line_height - logical_height) / 2.F)) * pixel_scale),
        (*entry)->size.x,
        (*entry)->size.y,
    };

    if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
        return sleet::sdl_error { "Failed to draw text." }.unexpected();

    auto width = measure_line(*preedit_font, preedit_text);
    if (!width) return std::move(width.error()).unexpected();

    const rect underline { x, top + metrics.line_height - 2.F, *width, 1.F };
    if (auto res = fill_logical(underline, theme.caret.value_or(fg)); !res)
        return std::move(res.error()).unexpected();

    const auto caret_offset = widget::clamp_offset(preedit_text, preedit_caret);
    auto       prefix
        = measure_line(*preedit_font, std::string_view { preedit_text }.substr(0, caret_offset));
    if (!prefix) return std::move(prefix.error()).unexpected();

    return caret_x + *prefix;
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_area_caret(const text_line_metrics &metrics,
                                                       std::size_t              caret_line,
                                                       float                    caret_x,
                                                       color                    fg) -> kei::result<>
{
    const auto &content = metrics.content;

    const auto top        = metrics.top(caret_line);
    const auto caret_left = std::clamp(metrics.left(caret_line) + caret_x, content.position.x,
                                       content.position.x + std::max(0.F, content.size.x - 2.F));

    const rect caret_rect {
        caret_left,
        top + 1.F,
        2.F,
        std::max(0.F, metrics.line_height - 2.F),
    };

    return fill_logical(caret_rect, theme.caret.value_or(fg));
}

[[nodiscard]]
auto sleet::render_context::impl::prepare_text_input_preedit(const font_spec &spec, color fg)
    -> kei::result<text_input_preedit>
{
    auto preedit = text_input_preedit {};

    auto resolved = get_font_covering(spec, preedit_text);
    if (!resolved) return std::move(resolved.error()).unexpected();
    preedit.font = *resolved;

    auto entry = get_text_texture(preedit_text, preedit.font, fg);
    if (!entry) return std::move(entry.error()).unexpected();
    preedit.entry = *entry;

    auto width = measure_line(preedit.font, preedit_text);
    if (!width) return std::move(width.error()).unexpected();
    preedit.width = *width;

    const auto caret_offset = widget::clamp_offset(preedit_text, preedit_caret);
    auto       prefix
        = measure_line(preedit.font, std::string_view { preedit_text }.substr(0, caret_offset));
    if (!prefix) return std::move(prefix.error()).unexpected();
    preedit.prefix = *prefix;

    return preedit;
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_input_display(const rect            &content,
                                                          const text_input_view &view,
                                                          std::string_view       display,
                                                          TTF_Font              *font,
                                                          color text_color) -> kei::result<>
{
    auto entry = get_text_texture(display, font, text_color);
    if (!entry) return std::move(entry.error()).unexpected();

    const auto      logical_height = (*entry)->size.y / pixel_scale;
    const SDL_FRect destination {
        std::round((content.position.x + view.offset - view.scroll) * pixel_scale),
        std::round((content.position.y + ((content.size.y - logical_height) / 2.F)) * pixel_scale),
        (*entry)->size.x,
        (*entry)->size.y,
    };

    if (!SDL_RenderTexture(renderer, (*entry)->texture, nullptr, &destination))
        return sleet::sdl_error { "Failed to draw text." }.unexpected();

    return {};
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_input_preedit(const rect               &content,
                                                          const text_input_view    &view,
                                                          float                     caret_x,
                                                          const text_input_preedit &preedit,
                                                          color fg) -> kei::result<float>
{
    const auto      logical_height = preedit.entry->size.y / pixel_scale;
    const SDL_FRect destination {
        std::round((content.position.x + view.offset + caret_x - view.scroll) * pixel_scale),
        std::round((content.position.y + ((content.size.y - logical_height) / 2.F)) * pixel_scale),
        preedit.entry->size.x,
        preedit.entry->size.y,
    };

    if (!SDL_RenderTexture(renderer, preedit.entry->texture, nullptr, &destination))
        return sleet::sdl_error { "Failed to draw text." }.unexpected();

    const rect underline {
        content.position.x + view.offset + caret_x - view.scroll,
        content.position.y + content.size.y - 2.F,
        preedit.width,
        1.F,
    };
    if (auto res = fill_logical(underline, theme.caret.value_or(fg)); !res)
        return std::move(res.error()).unexpected();

    return caret_x + preedit.prefix;
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_input_caret(const rect            &content,
                                                        const text_input_view &view,
                                                        float                  caret_x,
                                                        color                  fg) -> kei::result<>
{
    // A caret at the end of a full line would otherwise sit entirely
    // outside the text clip. Keep its left edge visible.
    const auto caret_left
        = std::clamp(content.position.x + view.offset + caret_x - view.scroll, content.position.x,
                     content.position.x + std::max(0.F, content.size.x - 2.F));

    const rect caret_rect {
        caret_left,
        content.position.y + 2.F,
        2.F,
        std::max(0.F, content.size.y - 4.F),
    };

    return fill_logical(caret_rect, theme.caret.value_or(fg));
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text_input(const node_data &node,
                                                  const rect      &bounds,
                                                  color            fg) -> kei::result<>
{
    const auto content = bounds.inset(node.padding);
    if (content.size.x <= 0.F or content.size.y <= 0.F) return {};

    const bool is_editing = editing and *editing == node.id;
    const bool has_preedit
        = is_editing and preedit_id and *preedit_id == node.id and !preedit_text.empty();
    const auto text = std::string_view { node.text };
    const auto display
        = text.empty() ? (has_preedit ? std::string_view {} : std::string_view { node.placeholder })
                       : text;
    const auto text_color = text.empty() ? (is_disabled(node) ? fg : theme.muted.value_or(fg)) : fg;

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

    auto preedit = text_input_preedit {};

    if (has_preedit)
    {
        auto prepared = prepare_text_input_preedit(node.font, fg);
        if (!prepared) return restore_after(std::move(prepared.error()).unexpected());
        preedit = *prepared;
    }

    auto view = text_input_view {};
    {
        auto computed = text_input_caret(*font, is_editing ? text : display, content.size.x,
                                         is_editing ? selection : widget::text_selection {},
                                         alignment, preedit.width);
        if (!computed) return restore_after(std::move(computed.error()).unexpected());
        view = *computed;
    }

    if (is_editing)
        if (auto res
            = draw_text_selection(content, *font, text, selection, view.offset, view.scroll);
            !res)
            return restore_after(std::move(res));

    if (!display.empty())
        if (auto res = draw_text_input_display(content, view, display, *font, text_color); !res)
            return restore_after(std::move(res));

    auto caret_x = view.caret_x;

    if (has_preedit)
    {
        auto adjusted = draw_text_input_preedit(content, view, caret_x, preedit, fg);
        if (!adjusted) return restore_after(std::move(adjusted.error()).unexpected());
        caret_x = *adjusted;
    }

    if (is_editing)
        if (auto res = draw_text_input_caret(content, view, caret_x, fg); !res)
            return restore_after(std::move(res));

    return restore_after({});
}

[[nodiscard]]
auto sleet::render_context::impl::draw_text(const node_data &node, const rect &bounds)
    -> kei::result<>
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

