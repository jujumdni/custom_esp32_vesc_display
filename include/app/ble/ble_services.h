#pragma once

#include <HardwareSerial.h>

namespace app {

void setup_ble_services(HardwareSerial &vesc_serial);
void ble_append_nav_service_to_advertising();
void ble_restart_advertising();
bool ble_handle_vesc_uart_bridge(HardwareSerial &vesc_serial);

}  // namespace app
