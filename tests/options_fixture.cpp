// Metadata-only fixture. The inventory probe must never initialize emulation.
#include <libretro.h>
#include <cstdlib>
#include <cstring>

extern "C" {
unsigned retro_api_version() { return RETRO_API_VERSION; }
void retro_get_system_info(retro_system_info* info) {
    *info = {"Lilt options fixture", "1", "test", false, false};
}
void retro_init() { std::abort(); }
void retro_set_environment(retro_environment_t environment) {
    const char* mode = std::getenv("LILT_OPTIONS_FIXTURE");
    if (!mode) mode = "v2";
    if (std::strcmp(mode, "empty") == 0) return;
    static retro_core_option_definition v1[]{
        {"fixture_choice", "Choice | title", "Description\nsecond line", {{"one", "First"}, {"two", "Second"}}, "two"},
        {"fixture_fallback", nullptr, nullptr, {{"one", nullptr}, {"two", nullptr}}, nullptr},
        {},
    };
    static retro_core_option_v2_category categories[]{{"fixture", "Fixture category", "Category description"}, {}};
    static retro_core_option_v2_definition v2[]{
        {"fixture_choice", "Choice | title", "Choice", "Description\nsecond line", nullptr, "fixture",
            {{"one", "First"}, {"two", "Second"}}, "two"},
        {"fixture_fallback", nullptr, nullptr, nullptr, nullptr, nullptr,
            {{"one", nullptr}, {"two", nullptr}}, nullptr},
        {},
    };
    static retro_core_options_v2 definitions{categories, v2};
    if (std::strcmp(mode, "v1") == 0) {
        environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, v1);
    } else if (std::strcmp(mode, "v1-intl") == 0) {
        retro_core_options_intl definitions{v1, nullptr};
        environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, &definitions);
    } else if (std::strcmp(mode, "v2-intl") == 0) {
        retro_core_options_v2_intl intl{&definitions, nullptr};
        environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL, &intl);
    } else {
        environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &definitions);
    }
    retro_variable variable{"fixture_choice", nullptr};
    if (!environment(RETRO_ENVIRONMENT_GET_VARIABLE, &variable) ||
        !variable.value || std::strcmp(variable.value, "two") != 0) std::abort();
    retro_core_option_display hidden{"fixture_fallback", false};
    environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &hidden);
}
}
