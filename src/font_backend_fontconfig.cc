#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_backend.hh"
#if defined(SLEET_HAVE_FONTCONFIG)
#    include <fontconfig/fontconfig.h>

namespace sleet::font_backend
{
    namespace
    {
        auto initialize() noexcept -> bool
        {
            static const auto initialized = [] { return FcInit() != FcFalse; }();
            return initialized;
        }


        [[nodiscard]]
        auto fc_weight(int weight) noexcept -> int
        {
            if (weight <= 150) return FC_WEIGHT_THIN;
            if (weight <= 250) return FC_WEIGHT_EXTRALIGHT;
            if (weight <= 350) return FC_WEIGHT_LIGHT;
            if (weight <= 450) return FC_WEIGHT_REGULAR;
            if (weight <= 550) return FC_WEIGHT_MEDIUM;
            if (weight <= 650) return FC_WEIGHT_SEMIBOLD;
            if (weight <= 750) return FC_WEIGHT_BOLD;
            if (weight <= 850) return FC_WEIGHT_EXTRABOLD;
            return FC_WEIGHT_BLACK;
        }


        [[nodiscard]]
        auto fc_family(const std::string &family) -> std::string
        {
            if (family.empty() or family == "system-ui" or family == "ui-sans-serif"
                or family == "sans-serif")
                return "sans-serif";
            if (family == "monospace" or family == "ui-monospace") return "monospace";
            if (family == "serif") return "serif";
            return family;
        }


        [[nodiscard]]
        auto create_pattern(const query &value, std::span<const std::uint32_t> code_points)
            -> FcPattern *
        {
            auto *pattern = FcPatternCreate();
            if (pattern == nullptr) return nullptr;

            if (code_points.empty())
            {
                const auto family = fc_family(value.family);
                FcPatternAddString(pattern, FC_FAMILY,
                                   reinterpret_cast<const FcChar8 *>(family.c_str()));
            }
            else
            {
                auto *charset = FcCharSetCreate();
                if (charset == nullptr)
                {
                    FcPatternDestroy(pattern);
                    return nullptr;
                }

                for (const auto code_point : code_points)
                    if (code_point <= 0x10FFFFU) FcCharSetAddChar(charset, code_point);

                FcPatternAddCharSet(pattern, FC_CHARSET, charset);
                FcCharSetDestroy(charset);
            }

            FcPatternAddInteger(pattern, FC_WEIGHT, fc_weight(value.weight));
            FcPatternAddInteger(pattern, FC_SLANT, value.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
            FcPatternAddBool(pattern, FC_OUTLINE, FcTrue);
            FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
            FcDefaultSubstitute(pattern);
            return pattern;
        }


        [[nodiscard]]
        auto match_pattern(FcPattern *pattern, const query &value) -> std::optional<match>
        {
            auto  result  = FcResultNoMatch;
            auto *matched = FcFontMatch(nullptr, pattern, &result);
            if (matched == nullptr) return std::nullopt;

            struct guard
            {
                FcPattern *pattern;
                ~guard() { FcPatternDestroy(pattern); }
            } const cleanup { matched };

            FcChar8 *file = nullptr;
            if (FcPatternGetString(matched, FC_FILE, 0, &file) != FcResultMatch or file == nullptr)
                return std::nullopt;

            auto index         = 0;
            auto actual_weight = static_cast<int>(FC_WEIGHT_REGULAR);
            auto actual_slant  = static_cast<int>(FC_SLANT_ROMAN);
            FcPatternGetInteger(matched, FC_INDEX, 0, &index);
            FcPatternGetInteger(matched, FC_WEIGHT, 0, &actual_weight);
            FcPatternGetInteger(matched, FC_SLANT, 0, &actual_slant);

            const auto requested_weight = fc_weight(value.weight);

            return match {
                .path             = reinterpret_cast<const char *>(file),
                .index            = index,
                .synthetic_bold   = value.weight >= 600 and actual_weight + 30 < requested_weight,
                .synthetic_italic = value.italic and actual_slant == FC_SLANT_ROMAN,
            };
        }
    }


    auto available() noexcept -> bool { return initialize(); }


    auto resolve(const query &value) -> std::optional<match>
    {
        if (!initialize()) return std::nullopt;

        auto *pattern = create_pattern(value, {});
        if (pattern == nullptr) return std::nullopt;

        auto result = match_pattern(pattern, value);
        FcPatternDestroy(pattern);
        return result;
    }


    auto resolve_for_text(const query &value, std::span<const std::uint32_t> code_points)
        -> std::optional<match>
    {
        if (!initialize() or code_points.empty()) return std::nullopt;

        auto *pattern = create_pattern(value, code_points);
        if (pattern == nullptr) return std::nullopt;

        auto result = match_pattern(pattern, value);
        FcPatternDestroy(pattern);
        return result;
    }
}
#endif
