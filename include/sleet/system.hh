#pragma once
#include <cstdint>
#include <string>
#include <string_view>


namespace sleet
{
    /// The platform's current light or dark appearance.
    enum class system_theme : std::uint8_t
    {
        unknown,
        light,
        dark,
    };


    [[nodiscard]]
    constexpr auto system_theme_to_string(system_theme value) noexcept -> std::string_view
    {
        switch (value)
        {
        case system_theme::unknown: return "unknown";
        case system_theme::light:   return "light";
        case system_theme::dark:    return "dark";
        }

        return "unknown";
    }


    /// Returns the platform's current light or dark preference.
    ///
    /// SDL reports an unknown theme when the platform does not expose one. The
    /// value can change while the application is running; the runtime reports
    /// those changes as \c event::kind::system_theme_changed.
    [[nodiscard]]
    auto query_system_theme() -> system_theme;


    /// Static information about the machine and graphics stack.
    struct system_information
    {
        /// The platform name, such as \c "Linux", \c "macOS", or \c "Windows".
        std::string platform;

        /// The active SDL video driver, such as \c "x11" or \c "wayland".
        std::string video_driver;

        /// The active SDL renderer, such as \c "opengl" or \c "software".
        /// The free function leaves this empty; the application fills it in.
        std::string renderer;

        /// The SDL version in \c major.minor.patch form.
        std::string sdl_version;

        /// The number of logical CPU cores reported by the platform.
        int cpu_count = 0;

        /// The installed system memory in mebibytes.
        int system_memory_mb = 0;

        /// The number of connected displays.
        int display_count = 0;

        /// The current platform appearance.
        system_theme appearance = system_theme::unknown;
    };


    /// Queries the platform, CPU, memory, display, and appearance information.
    ///
    /// The application should be initialized before calling this if video
    /// driver and display counts are needed. The function is safe to call at
    /// any time; unavailable fields stay empty or zero.
    [[nodiscard]]
    auto query_system_information() -> system_information;
}
