#pragma once

#include <stddef.h>
#include <stdint.h>

class VescUart;
class HardwareSerial;

namespace app {

void create_dashboard_ui(VescUart &uart, HardwareSerial &vesc_serial);
void update_nav_route_data(const char *distance_text, const char *description_text, const char *eta_text, const char *ete_text);
void update_nav_icon_data(const uint8_t *packed_1bpp_64x62, size_t length);

}  // namespace app
