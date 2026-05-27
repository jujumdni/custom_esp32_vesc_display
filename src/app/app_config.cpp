#include "app/app_config.h"

#include <Preferences.h>

namespace app {
namespace {

Preferences g_preferences;
BluetoothMode g_bluetooth_mode = BluetoothMode::VESC_TOOL;
float g_max_throttle_amps = kDefaultMaxThrottleAmps;
float g_max_brake_amps    = kDefaultMaxBrakeAmps;
bool g_speed_limit_enabled = true;

}  // namespace

void init_app_config() {
    g_preferences.begin("app_prefs", false);
    
    uint8_t mode_value = g_preferences.getUChar("ble_mode", static_cast<uint8_t>(BluetoothMode::VESC_TOOL));
    g_bluetooth_mode = static_cast<BluetoothMode>(mode_value);

    g_max_throttle_amps = g_preferences.getFloat("max_thr_a", kDefaultMaxThrottleAmps);
    g_max_brake_amps    = g_preferences.getFloat("max_brk_a", kDefaultMaxBrakeAmps);
    g_speed_limit_enabled = g_preferences.getBool("speed_lim", true);
}

BluetoothMode get_bluetooth_mode() {
    return g_bluetooth_mode;
}

void set_bluetooth_mode(BluetoothMode mode) {
    g_bluetooth_mode = mode;
    g_preferences.putUChar("ble_mode", static_cast<uint8_t>(g_bluetooth_mode));
}

float get_max_throttle_amps() { return g_max_throttle_amps; }
void set_max_throttle_amps(float amps) {
    g_max_throttle_amps = amps;
    g_preferences.putFloat("max_thr_a", amps);
}

float get_max_brake_amps() { return g_max_brake_amps; }
void set_max_brake_amps(float amps) {
    g_max_brake_amps = amps;
    g_preferences.putFloat("max_brk_a", amps);
}

bool is_speed_limit_enabled() { return g_speed_limit_enabled; }
void set_speed_limit_enabled(bool enabled) {
    g_speed_limit_enabled = enabled;
    g_preferences.putBool("speed_lim", enabled);
}

}  // namespace app
