#pragma once

#include <stdint.h>

namespace app {

// ============================================================================
// ██╗   ██╗███████╗███████╗██████╗      ███████╗███████╗████████╗████████╗
// ██║   ██║██╔════╝██╔════╝██╔══██╗     ██╔════╝██╔════╝╚══██╔══╝╚══██╔══╝
// ██║   ██║███████╗█████╗  ██████╔╝     ███████╗█████╗     ██║      ██║
// ██║   ██║╚════██║██╔══╝  ██╔══██╗     ╚════██║██╔══╝     ██║      ██║
// ╚██████╔╝███████║███████╗██║  ██║     ███████║███████╗   ██║      ██║
//  ╚═════╝ ╚══════╝╚══════╝╚═╝  ╚═╝     ╚══════╝╚══════╝   ╚═╝      ╚═╝
// ============================================================================
//  All user-tunable values live here. Edit this file to configure the
//  board for your specific build. No other source files need to change.
// ============================================================================

// ----------------------------------------------------------------------------
// [1] MOTOR / DRIVETRAIN
// ----------------------------------------------------------------------------

// Number of motor poles (electrical, not pole-pairs).
// For a 14-pole-pair motor this is 28; for 35-pole this is 35.
constexpr int kMotorPoles = 36;

// Gear ratio between motor shaft and wheel (1.0 = direct drive).
constexpr float kGearRatio = 1.0f;

// Outer diameter of the drive wheel, in millimetres.
constexpr float kWheelDiameterMm = 238.0f;  // 254 mm = ~10 inch

// Street legal restricted mode speed limit (km/h)
constexpr float kSpeedLimitKmh = 25.0f;

// ----------------------------------------------------------------------------
// [2] THROTTLE & BRAKE ADC (ADS1015 via I²C)
// ----------------------------------------------------------------------------

// ADS1015 analog channel assignments (0–3).
constexpr int kThrottleAdcChannel = 0;
constexpr int kBrakeAdcChannel    = 1;

// Active range: values between Min and Max are mapped linearly to 0–MaxAmps.
constexpr float kAdcMin = 400.0f;   // ADC count at start of travel
constexpr float kAdcMax = 1450.0f;  // ADC count at full travel

// Failsafe range: readings outside this window are treated as a wiring fault
// and immediately cut motor current to zero.
constexpr float kAdcFailsafeMin = 250.0f;   // Below → open circuit / disconnected
constexpr float kAdcFailsafeMax = 1500.0f;  // Above → short circuit

// Default motor-current limits loaded from NVS on first boot (Amperes).
// These values can be changed at runtime from the Settings → VESC screen.
constexpr float kDefaultMaxThrottleAmps = 40.0f;
constexpr float kDefaultMaxBrakeAmps    = 40.0f;

// Slider range shown in the Settings → VESC tab (Amperes).
constexpr int kSliderAmpsMin = 20;
constexpr int kSliderAmpsMax = 150;

// ----------------------------------------------------------------------------
// [3] FIELD WEAKENING PRESETS
// ----------------------------------------------------------------------------

// Number of field-weakening preset buttons shown in Settings → VESC.
constexpr int kFieldWeakeningCount = 5;

// Amperage for each preset (index 0 = OFF, ascending).
constexpr float kFieldWeakeningAmps[kFieldWeakeningCount] = {
    0.0f, 5.0f, 10.0f, 15.0f, 20.0f
};

// ----------------------------------------------------------------------------
// [4] BATTERY
// ----------------------------------------------------------------------------

// Pack voltage at 100 % and 0 % SoC (Volts).
// Example below: 20S Li-ion (4.15 V × 20 = 83 V full, 3.2 V × 20 = 64 V empty)
constexpr float kBatteryVoltageMax = 83.0f;  // Volts — full charge
constexpr float kBatteryVoltageMin = 64.0f;  // Volts — cut-off

// ----------------------------------------------------------------------------
// [5] TEMPERATURE WARNING THRESHOLDS (°C)
// ----------------------------------------------------------------------------

// "High" alert — icon turns red above these values.
constexpr int kTempMotorHigh      = 105;  // Motor °C
constexpr int kTempControllerHigh =  70;  // MOSFET controller °C

// "Medium" alert — icon turns orange above these values.
constexpr int kTempMotorMedium      =  80;  // Motor °C
constexpr int kTempControllerMedium =  55;  // MOSFET controller °C

// ----------------------------------------------------------------------------
// [6] BLUETOOTH
// ----------------------------------------------------------------------------

// BLE advertising names seen by VESC Tool / navigation app.
constexpr char kBleNameVesc[] = "Dash VESC";
constexpr char kBleNameNav[]  = "Dash Nav";

// JBD BMS Bluetooth MAC address (uppercase, colon-separated).
// Check your BMS label or a BLE scanner app for the correct value.
constexpr char kBmsMacAddress[] = "A5:C2:39:11:4F:56";

// ----------------------------------------------------------------------------
// [7] HARDWARE PINS & BUS ADDRESSES
// ----------------------------------------------------------------------------

// VESC UART serial port.
constexpr int kVescUartBaud = 115200;
constexpr int kVescUartRxPin = 44;
constexpr int kVescUartTxPin = 43;

// I²C bus for ADS1015 (Wire1).
constexpr int kI2cSdaPin = 18;
constexpr int kI2cSclPin = 17;
constexpr uint8_t kAds1015I2cAddress = 0x48;

// ============================================================================
//  END OF USER SETTINGS — do not edit below this line
// ============================================================================

enum class BluetoothMode : uint8_t {
    VESC_TOOL = 0,
    BMS_AND_MEDIA = 1
};

void init_app_config();
BluetoothMode get_bluetooth_mode();
void set_bluetooth_mode(BluetoothMode mode);

inline bool is_vesc_tool_ble_mode() {
    return get_bluetooth_mode() == BluetoothMode::VESC_TOOL;
}
inline bool is_bms_ble_mode() {
    return get_bluetooth_mode() == BluetoothMode::BMS_AND_MEDIA;
}
inline bool is_music_maps_ble_mode() {
    return get_bluetooth_mode() == BluetoothMode::BMS_AND_MEDIA;
}

float get_max_throttle_amps();
void set_max_throttle_amps(float amps);

float get_max_brake_amps();
void set_max_brake_amps(float amps);

bool is_speed_limit_enabled();
void set_speed_limit_enabled(bool enabled);

}  // namespace app
