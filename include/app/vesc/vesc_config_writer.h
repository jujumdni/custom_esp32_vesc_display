#pragma once

#include <HardwareSerial.h>

namespace app {

// Sends a VESC Lisp command to update field weakening current (in amps).
// If persist_to_flash is true, conf-store is also sent.
bool apply_field_weakening_setting(HardwareSerial &serial, float amps, bool persist_to_flash = false);

// Reads the active VESC field weakening current (in amps) via Lisp REPL.
// Returns true and writes amps_out when a numeric value is received.
bool read_field_weakening_setting(HardwareSerial &serial, float &amps_out);

// Returns true while a config write transaction is running.
bool is_vesc_config_write_busy();

// Applies ERPM limits for restricted modes.
bool apply_erpm_limit(HardwareSerial &serial, float erpm_max, bool persist_to_flash = false);

}  // namespace app
