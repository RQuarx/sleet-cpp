#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>


namespace sleet::font_backend
{
    /// A family and style request handed to the platform font database.
    struct query
    {
        /// A family name or a generic family. Empty selects the platform UI
        /// font.
        std::string family;

        /// A CSS/OpenType weight in the range 100 to 900.
        int weight = 400;

        bool italic = false;
    };


    /// A concrete face chosen by the platform.
    struct match
    {
        std::string path;
        int         index = 0;

        /// True when the platform could not find a real bold or italic face
        /// and the renderer should ask SDL_ttf to synthesize it.
        bool synthetic_bold   = false;
        bool synthetic_italic = false;
    };


    /// Reports whether a platform font database is compiled in and usable.
    [[nodiscard]]
    auto available() noexcept -> bool;

    /// Resolves a family and style to a font file.
    [[nodiscard]]
    auto resolve(const query &value) -> std::optional<match>;

    /// Finds a face that covers \p code_points. Used as the last fallback when
    /// the primary face and the theme's explicit fallbacks lack a glyph.
    [[nodiscard]]
    auto resolve_for_text(const query &value, std::span<const std::uint32_t> code_points)
        -> std::optional<match>;
}
