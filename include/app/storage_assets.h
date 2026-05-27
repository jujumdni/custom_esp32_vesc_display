#pragma once

#include <lvgl.h>

namespace app {

lv_img_dsc_t *preload_image_to_psram(const char *path);
void init_sd_fs();

}  // namespace app
