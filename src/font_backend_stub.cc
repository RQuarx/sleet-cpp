#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_backend.hh"
#if !defined(SLEET_HAVE_FONTCONFIG) && !defined(__APPLE__) && !defined(_WIN32)

namespace sleet::font_backend
{
    auto available() noexcept -> bool { return false; }


    auto resolve(const query &) -> std::optional<match> { return std::nullopt; }


    auto resolve_for_text(const query &, std::span<const std::uint32_t>) -> std::optional<match>
    { return std::nullopt; }
}
#endif
