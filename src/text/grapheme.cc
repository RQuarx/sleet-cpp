#include "sleet/text/grapheme.hh"


namespace
{
    using sleet::txt::decoded_code_point;


    [[nodiscard]]
    auto is_continuation(std::string_view text, std::size_t offset) noexcept -> bool
    {
        if (offset >= text.size()) return false;
        return (static_cast<unsigned char>(text[offset]) & 0xC0U) == 0x80U;
    }


    [[nodiscard]]
    auto decode_before(std::string_view text, std::size_t offset) noexcept -> decoded_code_point
    {
        if (offset == 0) return {};

        auto start = offset - 1;
        while (start > 0 and is_continuation(text, start)) start--;
        return sleet::txt::decode_at(text, start);
    }


    /// True for code points that extend the preceding grapheme cluster.
    [[nodiscard]]
    constexpr auto is_extend(char32_t value) noexcept -> bool
    {
        return (value >= 0x0300U and value <= 0x036FU) // combining diacritics
            or (value >= 0x0483U and value <= 0x0489U) // Cyrillic marks
            or (value >= 0x0591U and value <= 0x05BDU) // Hebrew points
            or (value >= 0x0610U and value <= 0x061AU) // Arabic marks
            or (value >= 0x064BU and value <= 0x065FU)
            or (value >= 0x0900U and value <= 0x0903U) // Indic vowel signs
            or (value >= 0x093AU and value <= 0x094FU) or (value >= 0x1AB0U and value <= 0x1AFFU)
            or (value >= 0x1DC0U and value <= 0x1DFFU) or (value >= 0x20D0U and value <= 0x20FFU)
            or (value >= 0xFE00U and value <= 0xFE0FU) // variation selectors
            or (value >= 0xFE20U and value <= 0xFE2FU)
            or (value >= 0x1F3FBU and value <= 0x1F3FFU) // emoji skin tones
            or (value >= 0xE0020U and value <= 0xE007FU) // emoji tag characters
            or (value >= 0xE0100U and value <= 0xE01EFU) or value == 0x200DU; // zero-width joiner
    }


    [[nodiscard]]
    constexpr auto is_regional_indicator(char32_t value) noexcept -> bool
    { return value >= 0x1F1E6U and value <= 0x1F1FFU; }


    [[nodiscard]]
    constexpr auto is_hangul_l(char32_t value) noexcept -> bool
    { return (value >= 0x1100U and value <= 0x115FU) or (value >= 0xA960U and value <= 0xA97CU); }


    [[nodiscard]]
    constexpr auto is_hangul_v(char32_t value) noexcept -> bool
    { return (value >= 0x1160U and value <= 0x11A7U) or (value >= 0xD7B0U and value <= 0xD7C6U); }


    [[nodiscard]]
    constexpr auto is_hangul_t(char32_t value) noexcept -> bool
    { return (value >= 0x11A8U and value <= 0x11FFU) or (value >= 0xD7CBU and value <= 0xD7FBU); }


    [[nodiscard]]
    constexpr auto is_hangul_lv(char32_t value) noexcept -> bool
    { return value >= 0xAC00U and value <= 0xD7A3U and (value - 0xAC00U) % 28U == 0U; }


    [[nodiscard]]
    constexpr auto is_hangul_lvt(char32_t value) noexcept -> bool
    { return value >= 0xAC00U and value <= 0xD7A3U and (value - 0xAC00U) % 28U != 0U; }


    /// Counts contiguous regional indicators immediately before \p offset.
    /// Flags pair from the start of a run, so a run of three indicators is
    /// one flag plus a lone indicator rather than one lone indicator plus a
    /// flag.
    [[nodiscard]]
    auto preceding_regional_indicators(std::string_view text, std::size_t offset) noexcept
        -> std::size_t
    {
        auto count    = std::size_t { 0 };
        auto position = offset;

        while (position > 0)
        {
            const auto previous = decode_before(text, position);
            if (!is_regional_indicator(previous.value)) break;

            ++count;
            position -= previous.length;
        }

        return count;
    }


    /// Whether a grapheme cluster boundary falls immediately before
    /// \p offset. next_offset() applies the same rules in the forward
    /// direction, so the two helpers always agree on where clusters end.
    [[nodiscard]]
    auto is_cluster_boundary(std::string_view text, std::size_t offset) noexcept -> bool
    {
        if (offset == 0 or offset >= text.size()) return true;

        const auto right = sleet::txt::decode_at(text, offset);
        if (is_extend(right.value)) return false;

        const auto left = decode_before(text, offset);
        if (left.value == 0x200DU) return false;

        if (left.value == U'\r' and right.value == U'\n') return false;

        if (is_regional_indicator(left.value) and is_regional_indicator(right.value))
            return preceding_regional_indicators(text, offset) % 2 == 0;

        if (is_hangul_l(left.value)
            and (is_hangul_l(right.value) or is_hangul_v(right.value) or is_hangul_lv(right.value)
                 or is_hangul_lvt(right.value)))
            return false;

        if ((is_hangul_lv(left.value) or is_hangul_v(left.value))
            and (is_hangul_v(right.value) or is_hangul_t(right.value)))
            return false;

        if ((is_hangul_lvt(left.value) or is_hangul_t(left.value)) and is_hangul_t(right.value))
            return false;

        return true;
    }
}


auto sleet::txt::decode_at(std::string_view text, std::size_t offset) noexcept -> decoded_code_point
{
    if (offset >= text.size()) return {};

    const auto lead = static_cast<unsigned char>(text[offset]);

    if (lead < 0x80U) return { static_cast<char32_t>(lead), 1 };

    const auto available = text.size() - offset;
    if ((lead & 0xE0U) == 0xC0U and available >= 2)
        return { static_cast<char32_t>(((lead & 0x1FU) << 6U)
                                       | (static_cast<unsigned char>(text[offset + 1]) & 0x3FU)),
                 2 };

    if ((lead & 0xF0U) == 0xE0U and available >= 3)
        return { static_cast<char32_t>(
                     ((lead & 0x0FU) << 12U)
                     | ((static_cast<unsigned char>(text[offset + 1]) & 0x3FU) << 6U)
                     | (static_cast<unsigned char>(text[offset + 2]) & 0x3FU)),
                 3 };

    if ((lead & 0xF8U) == 0xF0U and available >= 4)
        return { static_cast<char32_t>(
                     ((lead & 0x07U) << 18U)
                     | ((static_cast<unsigned char>(text[offset + 1]) & 0x3FU) << 12U)
                     | ((static_cast<unsigned char>(text[offset + 2]) & 0x3FU) << 6U)
                     | (static_cast<unsigned char>(text[offset + 3]) & 0x3FU)),
                 4 };

    return { static_cast<char32_t>(lead), 1 };
}


auto sleet::txt::clamp_offset(std::string_view text, std::size_t offset) noexcept -> std::size_t
{
    if (offset >= text.size()) return text.size();

    // An offset inside a multi-byte sequence snaps back to the lead byte.
    while (offset > 0 and is_continuation(text, offset)) offset--;
    return offset;
}


auto sleet::txt::previous_offset(std::string_view text, std::size_t offset) noexcept -> std::size_t
{
    offset = clamp_offset(text, offset);
    if (offset == 0) return 0;

    // Walk back to the nearest position that starts a new cluster. Using the
    // same boundary predicate as next_offset() keeps caret movement
    // round-tripping even for mixed ZWJ and regional-indicator sequences.
    auto start = offset;
    while (start > 0)
    {
        const auto before    = decode_before(text, start);
        const auto candidate = start - before.length;
        if (is_cluster_boundary(text, candidate)) return candidate;
        start = candidate;
    }

    return 0;
}


auto sleet::txt::next_offset(std::string_view text, std::size_t offset) noexcept -> std::size_t
{
    offset = clamp_offset(text, offset);
    if (offset >= text.size()) return text.size();

    const auto first   = decode_at(text, offset);
    auto       next    = offset + first.length;
    auto       current = first.value;

    if (first.value == U'\r' and next < text.size() and text[next] == '\n') return next + 1;

    // Track the position in a regional-indicator run. Flags pair from the
    // start of the run, so pairing depends on the count rather than mere
    // adjacency.
    auto indicators = is_regional_indicator(first.value)
                        ? preceding_regional_indicators(text, offset) + 1
                        : std::size_t { 0 };

    while (next < text.size())
    {
        const auto candidate = decode_at(text, next);

        // Combining marks, variation selectors, emoji modifiers, and joiners
        // extend the cluster built so far.
        if (is_extend(candidate.value))
        {
            next      += candidate.length;
            current    = candidate.value;
            indicators = 0;
            continue;
        }

        // A joiner also pulls in the code point that follows it.
        if (current == 0x200DU)
        {
            next      += candidate.length;
            current    = candidate.value;
            indicators = is_regional_indicator(candidate.value) ? 1 : 0;
            continue;
        }

        // Consume the second indicator only when this cluster starts a pair;
        // otherwise the indicator is the lone tail of a run.
        if (is_regional_indicator(current) and is_regional_indicator(candidate.value)
            and indicators % 2 == 1)
        {
            next   += candidate.length;
            current = candidate.value;
            ++indicators;
            continue;
        }

        // Hangul jamo and syllable clusters: L x (L|V|LV|LVT), (LV|V) x (V|T),
        // and (LVT|T) x T.
        if (is_hangul_l(current)
            and (is_hangul_l(candidate.value) or is_hangul_v(candidate.value)
                 or is_hangul_lv(candidate.value) or is_hangul_lvt(candidate.value)))
        {
            next      += candidate.length;
            current    = candidate.value;
            indicators = 0;
            continue;
        }

        if ((is_hangul_lv(current) or is_hangul_v(current))
            and (is_hangul_v(candidate.value) or is_hangul_t(candidate.value)))
        {
            next      += candidate.length;
            current    = candidate.value;
            indicators = 0;
            continue;
        }

        if ((is_hangul_lvt(current) or is_hangul_t(current)) and is_hangul_t(candidate.value))
        {
            next      += candidate.length;
            current    = candidate.value;
            indicators = 0;
            continue;
        }

        break;
    }

    return next;
}
