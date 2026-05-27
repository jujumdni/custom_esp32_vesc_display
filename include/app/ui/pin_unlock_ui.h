#pragma once

#include <stddef.h>
#include <stdint.h>

class VescUart;
class HardwareSerial;

namespace app {

typedef void (*PinSuccessCallback)();
typedef void (*PinCancelCallback)();

void create_pin_unlock_ui(VescUart &uart, HardwareSerial &vesc_serial, PinSuccessCallback on_success = nullptr, PinCancelCallback on_cancel = nullptr);

}  // namespace app