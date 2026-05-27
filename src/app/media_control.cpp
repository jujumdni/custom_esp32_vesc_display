#include "app/media_control.h"

#include <BleKeyboard.h>

namespace app {
namespace {

BleKeyboard g_ble_keyboard("Dash Nav", "Maker", 100);

}  // namespace

void media_begin() {
    g_ble_keyboard.begin();
}

bool media_is_connected() {
    return g_ble_keyboard.isConnected();
}

void media_write(const uint8_t *keycode) {
    if (g_ble_keyboard.isConnected()) {
        g_ble_keyboard.write(keycode);
    }
}

}  // namespace app
