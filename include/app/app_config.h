#pragma once

namespace app {

void init_app_config();
bool is_vesc_tool_ble_mode();
void set_vesc_tool_ble_mode(bool enabled);

}  // namespace app
