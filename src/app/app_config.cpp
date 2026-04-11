#include "app/app_config.h"

#include <Preferences.h>

namespace app {
namespace {

Preferences g_preferences;
bool g_vesc_tool_ble_mode = false;

}  // namespace

void init_app_config() {
    g_preferences.begin("app_prefs", false);
    g_vesc_tool_ble_mode = g_preferences.getBool("ble_vesc_mod", false);
}

bool is_vesc_tool_ble_mode() {
    return g_vesc_tool_ble_mode;
}

void set_vesc_tool_ble_mode(bool enabled) {
    g_vesc_tool_ble_mode = enabled;
    g_preferences.putBool("ble_vesc_mod", g_vesc_tool_ble_mode);
}

}  // namespace app
