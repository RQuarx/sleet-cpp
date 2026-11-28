#include <format>

#include <SDL3/SDL.h>

#include "sleet/system.hh"


auto sleet::query_system_theme() -> system_theme
{
    switch (SDL_GetSystemTheme())
    {
    case SDL_SYSTEM_THEME_LIGHT:   return system_theme::light;
    case SDL_SYSTEM_THEME_DARK:    return system_theme::dark;
    case SDL_SYSTEM_THEME_UNKNOWN:
    default:                       return system_theme::unknown;
    }
}


auto sleet::query_system_information() -> system_information
{
    auto result = system_information {};

    if (const char *platform = SDL_GetPlatform(); platform != nullptr) result.platform = platform;

    if (const char *driver = SDL_GetCurrentVideoDriver(); driver != nullptr)
        result.video_driver = driver;

    result.cpu_count        = SDL_GetNumLogicalCPUCores();
    result.system_memory_mb = SDL_GetSystemRAM();

    auto display_count = 0;
    if (auto *displays = SDL_GetDisplays(&display_count); displays != nullptr)
    {
        result.display_count = display_count;
        SDL_free(displays);
    }

    result.appearance = query_system_theme();

    const auto version = SDL_GetVersion();
    result.sdl_version = std::format("{}.{}.{}", SDL_VERSIONNUM_MAJOR(version),
                                     SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version));

    return result;
}
