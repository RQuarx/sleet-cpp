#include <string>

#include <SDL3/SDL.h>
#include <boost/ut.hpp>

#include "sleet/system.hh"


const boost::ut::suite system_tests = []
{
    using namespace boost::ut;

    "system information is populated"_test = []
    {
        if (!SDL_Init(SDL_INIT_VIDEO)) return;

        const auto information = sleet::query_system_information();

        expect(!information.platform.empty());
        expect(gt(information.cpu_count, 0));
        expect(ge(information.system_memory_mb, 0));
        expect(ge(information.display_count, 0));
        expect(information.sdl_version.contains('.'));
        expect(information.appearance == sleet::system_theme::unknown
               or information.appearance == sleet::system_theme::light
               or information.appearance == sleet::system_theme::dark);

        SDL_Quit();
    };

    "system theme names are stable"_test = []
    {
        expect(eq(sleet::system_theme_to_string(sleet::system_theme::unknown),
                  std::string { "unknown" }));
        expect(
            eq(sleet::system_theme_to_string(sleet::system_theme::light), std::string { "light" }));
        expect(
            eq(sleet::system_theme_to_string(sleet::system_theme::dark), std::string { "dark" }));
    };
};


auto main() -> int {}
