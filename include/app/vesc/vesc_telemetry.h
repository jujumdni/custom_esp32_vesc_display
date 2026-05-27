#pragma once

#include <stdint.h>

namespace app {

/**
 * Cached VESC telemetry data, updated at 10 Hz by a background task on core 0.
 * Read from the LVGL timer without blocking the render pipeline.
 */
struct VescTelemetry {
    float   erpm          = 0.0f;
    float   inp_voltage   = 0.0f;
    float   avg_input_current = 0.0f;
    float   temp_motor    = 0.0f;
    float   temp_mosfet   = 0.0f;
    float   watt_hours    = 0.0f;
    bool    valid         = false; // true once first successful read
};

/**
 * Returns the latest cached telemetry. Safe to call from any task/context —
 * the copy is performed under a spinlock so reads are always consistent.
 */
VescTelemetry get_vesc_telemetry();

}  // namespace app
