#pragma once

#include <stdint.h>

namespace app {

void media_begin();
bool media_is_connected();
void media_write(const uint8_t *keycode);

}  // namespace app
