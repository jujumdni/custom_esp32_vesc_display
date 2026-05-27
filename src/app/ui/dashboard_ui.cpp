#include "app/ui/dashboard_ui.h"

#include <Arduino.h>
#include <BleKeyboard.h>
#include <lvgl.h>
#include <VescUart.h>

extern "C" {
#include "display.h"
#include "esp_bsp.h"
#include "lv_port.h"
}

#include "app/app_config.h"
#include "app/media_control.h"
#include "app/vesc/vesc_config_writer.h"
#include "app/vesc/vesc_telemetry.h"
#include "app/ble/jbd_bms_handler.h"
#include "app/ui/pin_unlock_ui.h"
#include "app/runtime/app_runtime.h"

#include <cmath>

#define LVGL_PORT_ROTATION_DEGREE (270)

LV_FONT_DECLARE(lv_font_montserrat_100);

LV_IMG_DECLARE(img_headlight_high);
LV_IMG_DECLARE(img_headlight_low);
LV_IMG_DECLARE(img_headlight_off);
LV_IMG_DECLARE(img_temp_high);
LV_IMG_DECLARE(img_temp_medium);
LV_IMG_DECLARE(img_temp_low);
LV_IMG_DECLARE(img_battery_green);
LV_IMG_DECLARE(img_battery_orange);
LV_IMG_DECLARE(img_battery_red);
LV_IMG_DECLARE(img_bulb_off);
LV_IMG_DECLARE(img_bulb_on);

namespace app {


constexpr int kRotationCount = 2;
constexpr int kLedModeCount = 3;
constexpr int kLedColorCount = 10;

enum HeadlightMode {
    HEADLIGHT_OFF = 0,
    HEADLIGHT_LOW = 1,
    HEADLIGHT_HIGH = 2,
};

struct DashboardUi {
    lv_obj_t *label_wh = nullptr;
    lv_obj_t *label_time = nullptr;
    lv_obj_t *label_speed = nullptr;
    lv_obj_t *label_batt_pct = nullptr;
    lv_obj_t *label_batt_volt = nullptr;
    lv_obj_t *label_power_w = nullptr;
    lv_obj_t *label_power_a = nullptr;
    lv_obj_t *label_temp_top = nullptr;
    lv_obj_t *label_temp_bot = nullptr;
    lv_obj_t *img_temp_icon = nullptr;
    lv_obj_t *img_batt_icon = nullptr;
    lv_obj_t *bar_batt_fill = nullptr;
    lv_obj_t *img_headlight = nullptr;
    lv_obj_t *label_headlight = nullptr;
    lv_obj_t *img_bulb_btn = nullptr;
    
    // Navigation
    lv_obj_t *img_nav_icon = nullptr;
    lv_obj_t *label_nav_dist = nullptr;
    lv_obj_t *label_nav_desc = nullptr;
    lv_obj_t *label_nav_eta = nullptr;
};

struct SettingsUi {
    lv_obj_t *window = nullptr;
    lv_obj_t *lbl_power_curve_value = nullptr;
    lv_obj_t *btn_batt_standard = nullptr;
    lv_obj_t *btn_batt_extended = nullptr;
    lv_obj_t *fw_btns[kFieldWeakeningCount] = {nullptr};
    lv_obj_t *rotate_btns[kRotationCount] = {nullptr};
    lv_obj_t *led_mode_btns[kLedModeCount] = {nullptr};
    lv_obj_t *led_color_section = nullptr;
    lv_obj_t *led_color_btns[kLedColorCount] = {nullptr};
    
    // Bluetooth
    lv_obj_t *lbl_bt_status = nullptr;
    lv_obj_t *bt_mode_btns[3] = {nullptr};
    lv_obj_t *lbl_apply_status = nullptr;
};

struct RuntimeState {
    int headlight_mode = HEADLIGHT_OFF;
    int bulb_enabled = 0;
    int fw_setting_index = 0;
    int temp_throttle_amps = 0;
    int temp_brake_amps = 0;
};


struct LedColor {
    uint32_t color_hex;
    const char *name;
};

static const LedColor kLedColors[kLedColorCount] = {
    {0xFF0000, "Red"},    {0xFFA500, "Orange"}, {0xFFFF00, "Yellow"},
    {0x008000, "Green"},  {0x00FFFF, "Cyan"},   {0x0000FF, "Blue"},
    {0x800080, "Purple"}, {0xFF00FF, "Magenta"},{0xFFC0CB, "Pink"},
    {0xFFFFFF, "White"},
};

DashboardUi g_dashboard;
SettingsUi g_settings;
RuntimeState g_state;
VescUart *g_vesc_uart = nullptr;
HardwareSerial *g_vesc_serial = nullptr;

static uint8_t img_nav_icon_data_buf[1984] = {0};

static lv_img_dsc_t img_nav_icon_dsc = {
  .header = {
    .cf = LV_IMG_CF_ALPHA_1BIT,
    .always_zero = 0,
    .reserved = 0,
    .w = 128,
    .h = 124,
  },
  .data_size = 1984,
  .data = img_nav_icon_data_buf,
};

void upscale_icon_2x(const uint8_t* src, uint8_t* dst) {
    memset(dst, 0, 1984);
    for (int y = 0; y < 62; y++) {
        for (int x = 0; x < 64; x++) {
            int src_byte = (y * 64 + x) / 8;
            int src_bit = 7 - (x % 8);
            if ((src[src_byte] >> src_bit) & 0x01) {
                for (int dy = 0; dy < 2; dy++) {
                    for (int dx = 0; dx < 2; dx++) {
                        int dst_y = y * 2 + dy;
                        int dst_x = x * 2 + dx;
                        int dst_byte = (dst_y * 128 + dst_x) / 8;
                        int dst_bit = 7 - (dst_x % 8);
                        dst[dst_byte] |= (1 << dst_bit);
                    }
                }
            }
        }
    }
}

static void reset_settings_ui_state() {
    g_settings.window = nullptr;
    g_settings.lbl_power_curve_value = nullptr;
    g_settings.btn_batt_standard = nullptr;
    g_settings.btn_batt_extended = nullptr;

    for (int i = 0; i < kFieldWeakeningCount; ++i) {
        g_settings.fw_btns[i] = nullptr;
    }
    for (int i = 0; i < kRotationCount; ++i) {
        g_settings.rotate_btns[i] = nullptr;
    }
    for (int i = 0; i < kLedModeCount; ++i) {
        g_settings.led_mode_btns[i] = nullptr;
    }

    g_settings.led_color_section = nullptr;
    for (int i = 0; i < kLedColorCount; ++i) {
        g_settings.led_color_btns[i] = nullptr;
    }

    g_settings.lbl_bt_status = nullptr;
    for (int i = 0; i < 3; ++i) {
        g_settings.bt_mode_btns[i] = nullptr;
    }
    g_settings.lbl_apply_status = nullptr;
}

static void show_apply_status(const char *text, lv_color_t color) {
    if (!g_settings.lbl_apply_status) {
        return;
    }

    lv_label_set_text(g_settings.lbl_apply_status, text);
    lv_obj_set_style_text_color(g_settings.lbl_apply_status, color, 0);
    lv_obj_clear_flag(g_settings.lbl_apply_status, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *create_section_title(lv_obj_t *parent, const char *text, int pad_top = 0) {
    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, text);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    if (pad_top > 0) {
        lv_obj_set_style_pad_top(title, pad_top, 0);
    }
    return title;
}

static void set_button_active_style(lv_obj_t *btn, bool active) {
    if (active) {
        lv_obj_set_style_bg_color(btn, lv_palette_main(LV_PALETTE_BLUE), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(btn, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }

    lv_obj_t *label = lv_obj_get_child(btn, 0);
    if (label) {
        lv_obj_set_style_text_color(label, active ? lv_color_white() : lv_palette_main(LV_PALETTE_GREY), 0);
    }
}

static void set_segment_button_active_style(lv_obj_t *btn, bool active) {
    if (active) {
        lv_obj_set_style_bg_color(btn, lv_palette_main(LV_PALETTE_BLUE), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
    }

    lv_obj_t *label = lv_obj_get_child(btn, 0);
    if (label) {
        lv_obj_set_style_text_color(label, active ? lv_color_white() : lv_palette_main(LV_PALETTE_GREY), 0);
    }
}

static void update_headlight_ui() {
    if (!g_dashboard.img_headlight || !g_dashboard.label_headlight) {
        return;
    }

    if (g_state.headlight_mode == HEADLIGHT_OFF) {
        lv_img_set_src(g_dashboard.img_headlight, &img_headlight_off);
        lv_label_set_text(g_dashboard.label_headlight, "OFF");
    } else if (g_state.headlight_mode == HEADLIGHT_LOW) {
        lv_img_set_src(g_dashboard.img_headlight, &img_headlight_low);
        lv_label_set_text(g_dashboard.label_headlight, "LOW");
    } else {
        lv_img_set_src(g_dashboard.img_headlight, &img_headlight_high);
        lv_label_set_text(g_dashboard.label_headlight, "HIGH");
    }
}

static void bulb_event_cb(lv_event_t *e) {
    (void)e;
    if (!g_dashboard.img_bulb_btn) {
        return;
    }

    g_state.bulb_enabled = !g_state.bulb_enabled;
    lv_img_set_src(g_dashboard.img_bulb_btn, g_state.bulb_enabled ? &img_bulb_on : &img_bulb_off);
}

static void headlight_event_cb(lv_event_t *e) {
    (void)e;
    g_state.headlight_mode = (g_state.headlight_mode + 1) % 3;
    update_headlight_ui();
}

static void settings_close_event_cb(lv_event_t *e) {
    lv_obj_t *win = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    if (!win) {
        return;
    }

    if (g_settings.window == win) {
        reset_settings_ui_state();
    }
    lv_obj_del_async(win);
}

static void slider_throttle_event_cb(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    int val = static_cast<int>(lv_slider_get_value(slider));
    lv_obj_t *label = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    if (label) {
        lv_label_set_text_fmt(label, "%dA", val);
    }
    g_state.temp_throttle_amps = val;
}

static void slider_brake_event_cb(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    int val = static_cast<int>(lv_slider_get_value(slider));
    lv_obj_t *label = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    if (label) {
        lv_label_set_text_fmt(label, "%dA", val);
    }
    g_state.temp_brake_amps = val;
}

static void batt_config_event_cb(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target(e);
    bool standard = (btn == g_settings.btn_batt_standard);
    set_button_active_style(g_settings.btn_batt_standard, standard);
    set_button_active_style(g_settings.btn_batt_extended, !standard);
}

static void fw_config_event_cb(lv_event_t *e) {
    lv_obj_t *selected = lv_event_get_target(e);
    for (int i = 0; i < kFieldWeakeningCount; ++i) {
        set_segment_button_active_style(g_settings.fw_btns[i], g_settings.fw_btns[i] == selected);
        if (g_settings.fw_btns[i] == selected) {
            g_state.fw_setting_index = i;
        }
    }
}

static void settings_apply_event_cb(lv_event_t *e) {
    lv_obj_t *win = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    if (!win || g_settings.window != win) {
        return;
    }

    if (is_vesc_tool_ble_mode()) {
        show_apply_status("Disable VESC Tool BLE mode first", lv_palette_main(LV_PALETTE_RED));
        return;
    }

    if (!g_vesc_serial) {
        show_apply_status("VESC UART unavailable", lv_palette_main(LV_PALETTE_RED));
        return;
    }

    const int fw_index = g_state.fw_setting_index;
    if (fw_index < 0 || fw_index >= kFieldWeakeningCount) {
        show_apply_status("Invalid field weakening selection", lv_palette_main(LV_PALETTE_RED));
        return;
    }

    const bool ok = apply_field_weakening_setting(*g_vesc_serial, kFieldWeakeningAmps[fw_index], false);
    if (!ok) {
        show_apply_status("Field weakening write failed", lv_palette_main(LV_PALETTE_RED));
        return;
    }

    app::set_max_throttle_amps((float)g_state.temp_throttle_amps);
    app::set_max_brake_amps((float)g_state.temp_brake_amps);

    if (g_settings.window == win) {
        reset_settings_ui_state();
    }
    lv_obj_del_async(win);
}

static void slider_brightness_event_cb(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    lv_obj_t *label = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    int val = static_cast<int>(lv_slider_get_value(slider));
    if (label) {
        lv_label_set_text_fmt(label, "%d%%", val);
    }
    bsp_display_brightness_set(val);
}

static void rotation_config_event_cb(lv_event_t *e) {
    lv_obj_t *selected = lv_event_get_target(e);
    lv_disp_t *disp = lv_disp_get_default();

    for (int i = 0; i < kRotationCount; ++i) {
        bool active = g_settings.rotate_btns[i] == selected;
        set_button_active_style(g_settings.rotate_btns[i], active);

        if (active) {
            if (i == 0) {
                lvgl_port_set_rotation(disp, LV_DISP_ROT_270);
            } else {
                lvgl_port_set_rotation(disp, LV_DISP_ROT_90);
            }
        }
    }
}

static void led_mode_event_cb(lv_event_t *e) {
    lv_obj_t *selected = lv_event_get_target(e);

    for (int i = 0; i < kLedModeCount; ++i) {
        bool active = g_settings.led_mode_btns[i] == selected;
        set_button_active_style(g_settings.led_mode_btns[i], active);

        if (active && g_settings.led_color_section) {
            if (i == 2) {
                lv_obj_clear_flag(g_settings.led_color_section, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_settings.led_color_section, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

static void led_color_event_cb(lv_event_t *e) {
    lv_obj_t *selected = lv_event_get_target(e);

    for (int i = 0; i < kLedColorCount; ++i) {
        bool active = g_settings.led_color_btns[i] == selected;
        lv_obj_set_style_border_width(g_settings.led_color_btns[i], active ? 2 : 0, 0);
        if (active) {
            lv_obj_set_style_border_color(g_settings.led_color_btns[i], lv_palette_main(LV_PALETTE_GREY), 0);
        }
    }
}

static void led_brightness_event_cb(lv_event_t *e) {
    lv_obj_t *slider = lv_event_get_target(e);
    lv_obj_t *label = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
    int val = static_cast<int>(lv_slider_get_value(slider));
    if (label) {
        lv_label_set_text_fmt(label, "%d%%", val);
    }
}

static int nearest_fw_setting_index(float amps) {
    int best_index = 0;
    float best_diff = fabsf(amps - kFieldWeakeningAmps[0]);

    for (int i = 1; i < kFieldWeakeningCount; ++i) {
        const float diff = fabsf(amps - kFieldWeakeningAmps[i]);
        if (diff < best_diff) {
            best_diff = diff;
            best_index = i;
        }
    }

    return best_index;
}

static void refresh_fw_setting_from_vesc() {
    if (is_vesc_tool_ble_mode() || !g_vesc_serial) {
        return;
    }

    float fw_amps = 0.0f;
    if (!read_field_weakening_setting(*g_vesc_serial, fw_amps)) {
        return;
    }

    if (fw_amps < 0.0f) {
        fw_amps = 0.0f;
    }

    g_state.fw_setting_index = nearest_fw_setting_index(fw_amps);
}

static void create_vesc_tab(lv_obj_t *tabview) {
    lv_obj_t *tab = lv_tabview_add_tab(tabview, "VESC");
    lv_obj_set_style_bg_color(tab, lv_color_black(), 0);
    lv_obj_set_style_pad_all(tab, 10, 0);
    lv_obj_set_layout(tab, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(tab, 15, 0);

    create_section_title(tab, "Throttle & Brake");

    // Throttle Slider
    lv_obj_t *throttle_row = lv_obj_create(tab);
    lv_obj_remove_style_all(throttle_row);
    lv_obj_set_size(throttle_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(throttle_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(throttle_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(throttle_row, 15, 0);
    lv_obj_set_style_pad_hor(throttle_row, 10, 0);
    lv_obj_set_style_pad_ver(throttle_row, 10, 0);

    lv_obj_t *throttle_label = lv_label_create(throttle_row);
    lv_label_set_text(throttle_label, "Throttle:");
    lv_obj_set_style_text_color(throttle_label, lv_color_white(), 0);
    lv_obj_set_width(throttle_label, 80);

    lv_obj_t *throttle_slider = lv_slider_create(throttle_row);
    lv_obj_set_width(throttle_slider, 0);
    lv_obj_set_height(throttle_slider, 8);
    lv_obj_set_flex_grow(throttle_slider, 1);
    lv_slider_set_range(throttle_slider, app::kSliderAmpsMin, app::kSliderAmpsMax);
    lv_slider_set_value(throttle_slider, g_state.temp_throttle_amps, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(throttle_slider, 15);
    lv_obj_set_style_bg_color(throttle_slider, lv_palette_main(LV_PALETTE_BLUE), LV_PART_KNOB);
    lv_obj_set_style_bg_color(throttle_slider, lv_palette_darken(LV_PALETTE_GREY, 2), LV_PART_MAIN);

    lv_obj_t *lbl_throttle_val = lv_label_create(throttle_row);
    lv_label_set_text_fmt(lbl_throttle_val, "%dA", g_state.temp_throttle_amps);
    lv_obj_set_style_text_font(lbl_throttle_val, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(lbl_throttle_val, lv_color_white(), 0);
    lv_obj_set_width(lbl_throttle_val, 60);
    lv_obj_set_style_text_align(lbl_throttle_val, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_add_event_cb(throttle_slider, slider_throttle_event_cb, LV_EVENT_VALUE_CHANGED, lbl_throttle_val);

    // Brake Slider
    lv_obj_t *brake_row = lv_obj_create(tab);
    lv_obj_remove_style_all(brake_row);
    lv_obj_set_size(brake_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(brake_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brake_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(brake_row, 15, 0);
    lv_obj_set_style_pad_hor(brake_row, 10, 0);
    lv_obj_set_style_pad_ver(brake_row, 10, 0);

    lv_obj_t *brake_label = lv_label_create(brake_row);
    lv_label_set_text(brake_label, "Brake:");
    lv_obj_set_style_text_color(brake_label, lv_color_white(), 0);
    lv_obj_set_width(brake_label, 80);

    lv_obj_t *brake_slider = lv_slider_create(brake_row);
    lv_obj_set_width(brake_slider, 0);
    lv_obj_set_height(brake_slider, 8);
    lv_obj_set_flex_grow(brake_slider, 1);
    lv_slider_set_range(brake_slider, app::kSliderAmpsMin, app::kSliderAmpsMax);
    lv_slider_set_value(brake_slider, g_state.temp_brake_amps, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(brake_slider, 15);
    lv_obj_set_style_bg_color(brake_slider, lv_palette_main(LV_PALETTE_RED), LV_PART_KNOB);
    lv_obj_set_style_bg_color(brake_slider, lv_palette_darken(LV_PALETTE_GREY, 2), LV_PART_MAIN);

    lv_obj_t *lbl_brake_val = lv_label_create(brake_row);
    lv_label_set_text_fmt(lbl_brake_val, "%dA", g_state.temp_brake_amps);
    lv_obj_set_style_text_font(lbl_brake_val, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(lbl_brake_val, lv_color_white(), 0);
    lv_obj_set_width(lbl_brake_val, 60);
    lv_obj_set_style_text_align(lbl_brake_val, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_add_event_cb(brake_slider, slider_brake_event_cb, LV_EVENT_VALUE_CHANGED, lbl_brake_val);

    create_section_title(tab, "Battery Configuration", 10);

    lv_obj_t *batt_row = lv_obj_create(tab);
    lv_obj_remove_style_all(batt_row);
    lv_obj_set_size(batt_row, LV_PCT(100), 60);
    lv_obj_set_flex_flow(batt_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(batt_row, 20, 0);

    g_settings.btn_batt_standard = lv_btn_create(batt_row);
    lv_obj_set_height(g_settings.btn_batt_standard, LV_PCT(100));
    lv_obj_set_flex_grow(g_settings.btn_batt_standard, 1);
    lv_obj_add_event_cb(g_settings.btn_batt_standard, batt_config_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *std_label = lv_label_create(g_settings.btn_batt_standard);
    lv_label_set_text(std_label, "Standard");
    lv_obj_center(std_label);

    g_settings.btn_batt_extended = lv_btn_create(batt_row);
    lv_obj_set_height(g_settings.btn_batt_extended, LV_PCT(100));
    lv_obj_set_flex_grow(g_settings.btn_batt_extended, 1);
    lv_obj_add_event_cb(g_settings.btn_batt_extended, batt_config_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *ext_label = lv_label_create(g_settings.btn_batt_extended);
    lv_label_set_text(ext_label, "Extended");
    lv_obj_center(ext_label);

    set_button_active_style(g_settings.btn_batt_standard, true);
    set_button_active_style(g_settings.btn_batt_extended, false);

    create_section_title(tab, "Field Weakening", 10);

    lv_obj_t *fw_cont = lv_obj_create(tab);
    lv_obj_remove_style_all(fw_cont);
    lv_obj_set_size(fw_cont, LV_PCT(100), 50);
    lv_obj_set_style_bg_color(fw_cont, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_style_radius(fw_cont, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_layout(fw_cont, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(fw_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(fw_cont, 3, 0);

    const char *fw_opts[kFieldWeakeningCount] = {"OFF", "5A", "10A", "15A", "20A"};
    for (int i = 0; i < kFieldWeakeningCount; ++i) {
        g_settings.fw_btns[i] = lv_btn_create(fw_cont);
        lv_obj_set_height(g_settings.fw_btns[i], LV_PCT(100));
        lv_obj_set_flex_grow(g_settings.fw_btns[i], 1);
        lv_obj_set_style_radius(g_settings.fw_btns[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_shadow_width(g_settings.fw_btns[i], 0, 0);
        lv_obj_add_event_cb(g_settings.fw_btns[i], fw_config_event_cb, LV_EVENT_CLICKED, nullptr);

        lv_obj_t *label = lv_label_create(g_settings.fw_btns[i]);
        lv_label_set_text(label, fw_opts[i]);
        lv_obj_center(label);
        set_segment_button_active_style(g_settings.fw_btns[i], i == g_state.fw_setting_index);
    }
}

static void create_display_tab(lv_obj_t *tabview) {
    lv_obj_t *tab = lv_tabview_add_tab(tabview, "Display");
    lv_obj_set_style_bg_color(tab, lv_color_black(), 0);
    lv_obj_set_style_pad_all(tab, 10, 0);
    lv_obj_set_layout(tab, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(tab, 15, 0);

    create_section_title(tab, "Brightness");

    lv_obj_t *slider_cont = lv_obj_create(tab);
    lv_obj_remove_style_all(slider_cont);
    lv_obj_set_size(slider_cont, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(slider_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(slider_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(slider_cont, 15, 0);
    lv_obj_set_style_pad_hor(slider_cont, 10, 0);
    lv_obj_set_style_pad_ver(slider_cont, 10, 0);

    lv_obj_t *slider = lv_slider_create(slider_cont);
    lv_obj_set_width(slider, 0);
    lv_obj_set_height(slider, 8);
    lv_obj_set_flex_grow(slider, 1);
    lv_slider_set_range(slider, 5, 100);
    lv_slider_set_value(slider, 100, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(slider, 15);
    lv_obj_set_style_bg_color(slider, lv_palette_main(LV_PALETTE_BLUE), LV_PART_KNOB);
    lv_obj_set_style_bg_color(slider, lv_palette_darken(LV_PALETTE_GREY, 2), LV_PART_MAIN);

    lv_obj_t *value = lv_label_create(slider_cont);
    lv_label_set_text(value, "100%");
    lv_obj_set_style_text_font(value, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(value, lv_color_white(), 0);
    lv_obj_add_event_cb(slider, slider_brightness_event_cb, LV_EVENT_VALUE_CHANGED, value);

    create_section_title(tab, "Rotation", 10);

    lv_obj_t *rot_row = lv_obj_create(tab);
    lv_obj_remove_style_all(rot_row);
    lv_obj_set_size(rot_row, LV_PCT(100), 60);
    lv_obj_set_flex_flow(rot_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(rot_row, 20, 0);

    const char *rot_opts[kRotationCount] = {"Standard", "Flipped"};
    for (int i = 0; i < kRotationCount; ++i) {
        g_settings.rotate_btns[i] = lv_btn_create(rot_row);
        lv_obj_set_height(g_settings.rotate_btns[i], LV_PCT(100));
        lv_obj_set_flex_grow(g_settings.rotate_btns[i], 1);
        lv_obj_add_event_cb(g_settings.rotate_btns[i], rotation_config_event_cb, LV_EVENT_CLICKED, nullptr);

        lv_obj_t *label = lv_label_create(g_settings.rotate_btns[i]);
        lv_label_set_text(label, rot_opts[i]);
        lv_obj_center(label);
        set_button_active_style(g_settings.rotate_btns[i], i == 0);
    }
}

static void create_led_tab(lv_obj_t *tabview) {
    lv_obj_t *tab = lv_tabview_add_tab(tabview, "LED");
    lv_obj_set_style_bg_color(tab, lv_color_black(), 0);
    lv_obj_set_style_pad_all(tab, 10, 0);
    lv_obj_set_layout(tab, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(tab, 15, 0);

    create_section_title(tab, "LED Mode");

    lv_obj_t *mode_row = lv_obj_create(tab);
    lv_obj_remove_style_all(mode_row);
    lv_obj_set_size(mode_row, LV_PCT(100), 60);
    lv_obj_set_flex_flow(mode_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(mode_row, 15, 0);

    const char *mode_names[kLedModeCount] = {"Off", "Rainbow", "Chase"};
    for (int i = 0; i < kLedModeCount; ++i) {
        g_settings.led_mode_btns[i] = lv_btn_create(mode_row);
        lv_obj_set_height(g_settings.led_mode_btns[i], LV_PCT(100));
        lv_obj_set_flex_grow(g_settings.led_mode_btns[i], 1);
        lv_obj_add_event_cb(g_settings.led_mode_btns[i], led_mode_event_cb, LV_EVENT_CLICKED, nullptr);

        lv_obj_t *label = lv_label_create(g_settings.led_mode_btns[i]);
        lv_label_set_text(label, mode_names[i]);
        lv_obj_center(label);
        set_button_active_style(g_settings.led_mode_btns[i], i == 0);
    }

    create_section_title(tab, "LED Brightness", 10);

    lv_obj_t *led_br_wrapper = lv_obj_create(tab);
    lv_obj_remove_style_all(led_br_wrapper);
    lv_obj_set_size(led_br_wrapper, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(led_br_wrapper, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(led_br_wrapper, 0, 0);

    lv_obj_t *slider_cont = lv_obj_create(led_br_wrapper);
    lv_obj_remove_style_all(slider_cont);
    lv_obj_set_size(slider_cont, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(slider_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(slider_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(slider_cont, 15, 0);
    lv_obj_set_style_pad_hor(slider_cont, 10, 0);
    lv_obj_set_style_pad_ver(slider_cont, 10, 0);

    lv_obj_t *slider = lv_slider_create(slider_cont);
    lv_obj_set_width(slider, 0);
    lv_obj_set_height(slider, 8);
    lv_obj_set_flex_grow(slider, 1);
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, 100, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(slider, 15);
    lv_obj_set_style_bg_color(slider, lv_palette_main(LV_PALETTE_BLUE), LV_PART_KNOB);
    lv_obj_set_style_bg_color(slider, lv_palette_darken(LV_PALETTE_GREY, 2), LV_PART_MAIN);

    lv_obj_t *value = lv_label_create(slider_cont);
    lv_label_set_text(value, "100%");
    lv_obj_set_style_text_font(value, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(value, lv_color_white(), 0);
    lv_obj_set_width(value, 60);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_add_event_cb(slider, led_brightness_event_cb, LV_EVENT_VALUE_CHANGED, value);

    lv_obj_t *legend_row = lv_obj_create(led_br_wrapper);
    lv_obj_remove_style_all(legend_row);
    lv_obj_set_size(legend_row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(legend_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(legend_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(legend_row, 10, 0);
    lv_obj_set_style_pad_right(legend_row, 85, 0);

    lv_obj_t *lbl_off = lv_label_create(legend_row);
    lv_label_set_text(lbl_off, "Off");
    lv_obj_set_style_text_color(lbl_off, lv_palette_main(LV_PALETTE_GREY), 0);

    lv_obj_t *lbl_max = lv_label_create(legend_row);
    lv_label_set_text(lbl_max, "Max");
    lv_obj_set_style_text_color(lbl_max, lv_palette_main(LV_PALETTE_GREY), 0);

    g_settings.led_color_section = lv_obj_create(tab);
    lv_obj_remove_style_all(g_settings.led_color_section);
    lv_obj_set_size(g_settings.led_color_section, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g_settings.led_color_section, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(g_settings.led_color_section, 10, 0);
    lv_obj_add_flag(g_settings.led_color_section, LV_OBJ_FLAG_HIDDEN);

    create_section_title(g_settings.led_color_section, "LED Color", 10);

    lv_obj_t *grid = lv_obj_create(g_settings.led_color_section);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(grid, 10, 0);

    for (int i = 0; i < kLedColorCount; ++i) {
        g_settings.led_color_btns[i] = lv_btn_create(grid);
        lv_obj_set_size(g_settings.led_color_btns[i], 70, 80);
        lv_obj_set_style_bg_opa(g_settings.led_color_btns[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(g_settings.led_color_btns[i], 0, 0);
        lv_obj_set_style_radius(g_settings.led_color_btns[i], 5, 0);
        lv_obj_set_style_border_side(g_settings.led_color_btns[i], LV_BORDER_SIDE_FULL, 0);
        lv_obj_add_event_cb(g_settings.led_color_btns[i], led_color_event_cb, LV_EVENT_CLICKED, nullptr);

        lv_obj_set_style_border_width(g_settings.led_color_btns[i], (i == 0) ? 2 : 0, 0);
        if (i == 0) {
            lv_obj_set_style_border_color(g_settings.led_color_btns[i], lv_palette_main(LV_PALETTE_GREY), 0);
        }

        lv_obj_set_layout(g_settings.led_color_btns[i], LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(g_settings.led_color_btns[i], LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(g_settings.led_color_btns[i], LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_gap(g_settings.led_color_btns[i], 5, 0);
        lv_obj_set_style_pad_all(g_settings.led_color_btns[i], 0, 0);

        lv_obj_t *circle = lv_obj_create(g_settings.led_color_btns[i]);
        lv_obj_set_size(circle, 40, 40);
        lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(circle, lv_color_hex(kLedColors[i].color_hex), 0);
        lv_obj_set_style_border_width(circle, 0, 0);
        lv_obj_clear_flag(circle, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(circle, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *name = lv_label_create(g_settings.led_color_btns[i]);
        lv_label_set_text(name, kLedColors[i].name);
        lv_obj_set_style_text_color(name, lv_palette_main(LV_PALETTE_GREY), 0);
        lv_obj_set_style_text_font(name, &lv_font_montserrat_14, 0);
    }
}

static void bt_switch_event_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    bool is_on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    
    if (is_on) {
        if (!media_is_connected()) {
             // In real use, starting/stopping bleKeyboard dynamically requires careful handling,
             // for now we just show it's enabled visually but started in setup.
             if (g_settings.lbl_bt_status) {
                 lv_label_set_text(g_settings.lbl_bt_status, "Status: Waiting to pair...");
             }
        }
    } else {
        if (g_settings.lbl_bt_status) {
            lv_label_set_text(g_settings.lbl_bt_status, "Status: Disabled");
        }
    }
}

static void bt_mode_event_cb(lv_event_t *e) {
    lv_obj_t *selected = lv_event_get_target(e);
    int mode_index = -1;

    constexpr int kBtModeCount = 2;
    for (int i = 0; i < kBtModeCount; ++i) {
        if (g_settings.bt_mode_btns[i] == selected) {
            mode_index = i;
            break;
        }
    }

    if (mode_index >= 0) {
        BluetoothMode new_mode = static_cast<BluetoothMode>(mode_index);
        
        if (get_bluetooth_mode() != new_mode) {
            for (int i = 0; i < kBtModeCount; ++i) {
                bool active = i == mode_index;
                set_button_active_style(g_settings.bt_mode_btns[i], active);
            }
            
            set_bluetooth_mode(new_mode);
            delay(300);
            ESP.restart();
        }
    }
}

static void create_bluetooth_tab(lv_obj_t *tabview) {
    lv_obj_t *tab = lv_tabview_add_tab(tabview, "Bluetooth");
    lv_obj_set_style_bg_color(tab, lv_color_black(), 0);
    lv_obj_set_style_pad_all(tab, 10, 0);
    lv_obj_set_layout(tab, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(tab, 15, 0);

    create_section_title(tab, "Bluetooth Mode");

    // --- Bluetooth Mode Buttons ---
    lv_obj_t *mode_row = lv_obj_create(tab);
    lv_obj_remove_style_all(mode_row);
    lv_obj_set_size(mode_row, LV_PCT(100), 40);
    lv_obj_set_flex_flow(mode_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(mode_row, 10, 0);

    constexpr int kBtModeCount = 2;
    const char *mode_names[kBtModeCount] = {"VESC Tool", "BMS & Media"};
    BluetoothMode current_mode = get_bluetooth_mode();
    
    for (int i = 0; i < kBtModeCount; ++i) {
        g_settings.bt_mode_btns[i] = lv_btn_create(mode_row);
        lv_obj_set_height(g_settings.bt_mode_btns[i], LV_PCT(100));
        lv_obj_set_flex_grow(g_settings.bt_mode_btns[i], 1);
        lv_obj_add_event_cb(g_settings.bt_mode_btns[i], bt_mode_event_cb, LV_EVENT_CLICKED, nullptr);

        lv_obj_t *label = lv_label_create(g_settings.bt_mode_btns[i]);
        lv_label_set_text(label, mode_names[i]);
        lv_obj_center(label);
        
        bool is_active = current_mode == static_cast<BluetoothMode>(i);
        set_button_active_style(g_settings.bt_mode_btns[i], is_active);
    }
    // ---------------------------------

    g_settings.lbl_bt_status = lv_label_create(tab);
    if (is_vesc_tool_ble_mode()) {
        lv_label_set_text(g_settings.lbl_bt_status, "Status: VESC BLE Active");
        lv_obj_set_style_text_color(g_settings.lbl_bt_status, lv_palette_main(LV_PALETTE_ORANGE), 0);
    } else if (is_bms_ble_mode()) {
        if (media_is_connected()) {
            lv_label_set_text(g_settings.lbl_bt_status, "Status: BMS + Media Connected");
            lv_obj_set_style_text_color(g_settings.lbl_bt_status, lv_palette_main(LV_PALETTE_GREEN), 0);
        } else {
            lv_label_set_text(g_settings.lbl_bt_status, "Status: BMS Active (Waiting Media)");
            lv_obj_set_style_text_color(g_settings.lbl_bt_status, lv_palette_main(LV_PALETTE_ORANGE), 0);
        }
    } else if (media_is_connected()) {
        lv_label_set_text(g_settings.lbl_bt_status, "Status: Connected");
        lv_obj_set_style_text_color(g_settings.lbl_bt_status, lv_palette_main(LV_PALETTE_GREEN), 0);
    } else {
        lv_label_set_text(g_settings.lbl_bt_status, "Status: Waiting to pair...");
        lv_obj_set_style_text_color(g_settings.lbl_bt_status, lv_palette_main(LV_PALETTE_GREY), 0);
    }
}

static void create_settings_screen() {
    if (g_settings.window && lv_obj_is_valid(g_settings.window)) {
        lv_obj_move_foreground(g_settings.window);
        return;
    }

    reset_settings_ui_state();
    refresh_fw_setting_from_vesc();

    g_state.temp_throttle_amps = (int)app::get_max_throttle_amps();
    g_state.temp_brake_amps = (int)app::get_max_brake_amps();

    lv_obj_t *screen = lv_scr_act();
    lv_obj_t *window = lv_obj_create(screen);
    g_settings.window = window;
    lv_obj_set_size(window, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(window, lv_color_black(), 0);
    lv_obj_set_style_border_width(window, 0, 0);
    lv_obj_set_style_radius(window, 0, 0);
    lv_obj_set_style_pad_all(window, 0, 0);
    lv_obj_clear_flag(window, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(window, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(window, 0, 0);

    lv_obj_t *header = lv_obj_create(window);
    lv_obj_set_size(header, LV_PCT(100), 50);
    lv_obj_set_style_bg_color(header, lv_color_black(), 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 5, 0);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(header);
    lv_label_set_text(title, "SETTINGS");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_center(title);

    lv_obj_t *btn_close = lv_btn_create(header);
    lv_obj_set_size(btn_close, 40, 40);
    lv_obj_set_style_bg_opa(btn_close, LV_OPA_TRANSP, 0);
    lv_obj_align(btn_close, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_event_cb(btn_close, settings_close_event_cb, LV_EVENT_CLICKED, window);

    lv_obj_t *lbl_close = lv_label_create(btn_close);
    lv_label_set_text(lbl_close, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_color(lbl_close, lv_color_white(), 0);

    lv_obj_t *btn_ok = lv_btn_create(header);
    lv_obj_set_size(btn_ok, 40, 40);
    lv_obj_set_style_bg_color(btn_ok, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_obj_align(btn_ok, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_event_cb(btn_ok, settings_apply_event_cb, LV_EVENT_CLICKED, window);

    lv_obj_t *lbl_ok = lv_label_create(btn_ok);
    lv_label_set_text(lbl_ok, LV_SYMBOL_OK);
    lv_obj_set_style_text_color(lbl_ok, lv_color_white(), 0);

    lv_obj_t *tabview = lv_tabview_create(window, LV_DIR_TOP, 50);
    lv_obj_set_size(tabview, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(tabview, 1);
    lv_obj_set_style_bg_color(tabview, lv_color_black(), 0);
    lv_obj_set_style_pad_all(tabview, 0, 0);

    lv_obj_t *tab_btns = lv_tabview_get_tab_btns(tabview);
    lv_obj_set_style_bg_color(tab_btns, lv_color_black(), 0);
    lv_obj_set_style_text_color(tab_btns, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_text_color(tab_btns, lv_color_white(), (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED);
    lv_obj_set_style_border_width(tab_btns, 2, (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED);
    lv_obj_set_style_border_side(tab_btns, LV_BORDER_SIDE_BOTTOM, (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED);
    lv_obj_set_style_border_color(tab_btns, lv_palette_main(LV_PALETTE_BLUE), (lv_style_selector_t)LV_PART_ITEMS | (lv_style_selector_t)LV_STATE_CHECKED);
    lv_obj_set_style_pad_left(tab_btns, 0, 0);

    create_vesc_tab(tabview);
    create_display_tab(tabview);
    create_led_tab(tabview);
    create_bluetooth_tab(tabview);

    g_settings.lbl_apply_status = lv_label_create(window);
    lv_label_set_text(g_settings.lbl_apply_status, " ");
    lv_obj_set_style_text_font(g_settings.lbl_apply_status, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(g_settings.lbl_apply_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(g_settings.lbl_apply_status, LV_PCT(100));
    lv_obj_set_style_pad_bottom(g_settings.lbl_apply_status, 8, 0);
    lv_obj_add_flag(g_settings.lbl_apply_status, LV_OBJ_FLAG_HIDDEN);
}

static void settings_event_cb(lv_event_t *e) {
    (void)e;
    create_settings_screen();
}

static void create_stat_item(lv_obj_t *parent, const char *icon_sym, lv_color_t color, lv_obj_t **label_top, lv_obj_t **label_bot) {
    lv_obj_t *cont = lv_obj_create(parent);
    lv_obj_remove_style_all(cont);
    lv_obj_set_size(cont, LV_PCT(25), LV_PCT(100));
    lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(cont, 2, 0);

    lv_obj_t *icon = lv_label_create(cont);
    lv_label_set_text(icon, icon_sym);
    lv_obj_set_style_text_color(icon, color, 0);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_28, 0);

    *label_top = lv_label_create(cont);
    lv_label_set_text(*label_top, "0");
    lv_obj_set_style_text_color(*label_top, lv_color_white(), 0);
    lv_obj_set_style_text_font(*label_top, &lv_font_montserrat_20, 0);

    *label_bot = lv_label_create(cont);
    lv_label_set_text(*label_bot, "0");
    lv_obj_set_style_text_color(*label_bot, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_text_font(*label_bot, &lv_font_montserrat_14, 0);
}

static uint32_t last_voldn_time = 0;
static void music_voldn_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_LONG_PRESSED_REPEAT) {
        if (code == LV_EVENT_LONG_PRESSED_REPEAT) {
            uint32_t now = lv_tick_get();
            if (now - last_voldn_time < 200) return;
            last_voldn_time = now;
        }
        if (media_is_connected()) {
            media_write(KEY_MEDIA_VOLUME_DOWN);
        }
    }
}

static void music_prev_event_cb(lv_event_t *e) {
    (void)e;
    if (media_is_connected()) {
        media_write(KEY_MEDIA_PREVIOUS_TRACK);
    }
}

static void music_next_event_cb(lv_event_t *e) {
    (void)e;
    if (media_is_connected()) {
        media_write(KEY_MEDIA_NEXT_TRACK);
    }
}

static uint32_t last_volup_time = 0;
static void music_volup_event_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_LONG_PRESSED_REPEAT) {
        if (code == LV_EVENT_LONG_PRESSED_REPEAT) {
            uint32_t now = lv_tick_get();
            if (now - last_volup_time < 200) return;
            last_volup_time = now;
        }
        if (media_is_connected()) {
            media_write(KEY_MEDIA_VOLUME_UP);
        }
    }
}

static void music_play_event_cb(lv_event_t *e) {
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_t *lbl = lv_obj_get_child(btn, 0);
    if (lbl) {
        const char* txt = lv_label_get_text(lbl);
        if (strcmp(txt, LV_SYMBOL_PLAY) == 0) {
            lv_label_set_text(lbl, LV_SYMBOL_PAUSE);
        } else {
            lv_label_set_text(lbl, LV_SYMBOL_PLAY);
        }
    }
    if (media_is_connected()) {
        media_write(KEY_MEDIA_PLAY_PAUSE);
    }
}

static void speed_limit_unlocked_cb() {
    // PIN was successful, disable speed limit
    app::set_speed_limit_enabled(false);
    app::apply_erpm_limit(*g_vesc_serial, 100000.0, true);
    Serial.println("25km/h mode DISABLED via PIN!");
}

static void speedo_tap_event_cb(lv_event_t *e) {
    static uint32_t last_tap_time = 0;
    static int tap_count = 0;

    uint32_t now = lv_tick_get();
    if (now - last_tap_time > 1500) {
        tap_count = 1;
    } else {
        tap_count++;
    }
    last_tap_time = now;

    if (tap_count >= 3) {
        tap_count = 0;
        if (app::is_speed_limit_enabled()) {
            app::create_pin_unlock_ui(*g_vesc_uart, *g_vesc_serial, speed_limit_unlocked_cb, [](){
                // On Cancel, do nothing
            });
        }
    }
}

void create_dashboard_ui(VescUart &uart, HardwareSerial &vesc_serial) {
    g_vesc_uart = &uart;
    g_vesc_serial = &vesc_serial;

    lv_obj_t *scr = lv_scr_act();
    // Solid dark background — gradient was replaced to reduce per-frame
    // compositing cost (every dirty rect had to be blended over the gradient).
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x1a1a1a), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, lv_color_white(), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *top_cont = lv_obj_create(scr);
    lv_obj_remove_style_all(top_cont);
    lv_obj_set_style_bg_opa(top_cont, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(top_cont, lv_color_black(), 0);
    lv_obj_set_size(top_cont, LV_PCT(100), 36);
    lv_obj_set_flex_flow(top_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_cont, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(top_cont, 10, 0);
    lv_obj_set_style_pad_top(top_cont, 4, 0);

    g_dashboard.label_wh = lv_label_create(top_cont);
    if (is_vesc_tool_ble_mode()) {
        lv_label_set_text(g_dashboard.label_wh, "0 Wh");
    } else {
        lv_label_set_text(g_dashboard.label_wh, "0 Wh");
    }
    lv_obj_set_style_text_font(g_dashboard.label_wh, &lv_font_montserrat_20, 0);

    g_dashboard.label_time = lv_label_create(top_cont);
    lv_label_set_text(g_dashboard.label_time, "07:16 AM");
    lv_obj_set_style_text_font(g_dashboard.label_time, &lv_font_montserrat_20, 0);

    lv_obj_t *div_top = lv_obj_create(scr);
    lv_obj_remove_style_all(div_top);
    lv_obj_set_size(div_top, LV_PCT(100), 2);
    lv_obj_set_style_bg_color(div_top, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_bg_opa(div_top, LV_OPA_30, 0);
    lv_obj_align_to(div_top, top_cont, LV_ALIGN_OUT_BOTTOM_MID, 0, 0);

    lv_obj_t *tv = lv_tileview_create(scr);
    lv_obj_set_style_bg_opa(tv, 0, 0);
    lv_obj_set_size(tv, LV_PCT(100), 200);
    lv_obj_align(tv, LV_ALIGN_CENTER, 0, -20);
    lv_obj_set_scrollbar_mode(tv, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *tile_nav = lv_tileview_add_tile(tv, 0, 0, LV_DIR_LEFT | LV_DIR_RIGHT);
    lv_obj_t *tile_speed = lv_tileview_add_tile(tv, 1, 0, LV_DIR_LEFT | LV_DIR_RIGHT);
    lv_obj_t *tile_music = lv_tileview_add_tile(tv, 2, 0, LV_DIR_LEFT | LV_DIR_RIGHT);
    lv_obj_set_tile_id(tv, 1, 0, LV_ANIM_OFF);

    lv_obj_t *btn_light = lv_btn_create(scr);
    lv_obj_set_size(btn_light, 50, 50);
    lv_obj_align(btn_light, LV_ALIGN_TOP_LEFT, 20, 50);
    lv_obj_set_style_radius(btn_light, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_light, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_ext_click_area(btn_light, 30);
    lv_obj_add_event_cb(btn_light, bulb_event_cb, LV_EVENT_CLICKED, nullptr);

    g_dashboard.img_bulb_btn = lv_img_create(btn_light);
    lv_img_set_src(g_dashboard.img_bulb_btn, &img_bulb_off);
    lv_img_set_zoom(g_dashboard.img_bulb_btn, 180);
    lv_obj_center(g_dashboard.img_bulb_btn);

    lv_obj_t *btn_sett = lv_btn_create(scr);
    lv_obj_set_size(btn_sett, 50, 50);
    lv_obj_align(btn_sett, LV_ALIGN_TOP_RIGHT, -20, 50);
    lv_obj_set_style_radius(btn_sett, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn_sett, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_ext_click_area(btn_sett, 30);
    lv_obj_add_event_cb(btn_sett, settings_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *lbl_sett_icon = lv_label_create(btn_sett);
    lv_label_set_text(lbl_sett_icon, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(lbl_sett_icon, &lv_font_montserrat_30, 0);
    lv_obj_center(lbl_sett_icon);

    lv_obj_t *center_cont = lv_obj_create(tile_speed);
    lv_obj_remove_style_all(center_cont);
    lv_obj_set_size(center_cont, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_add_flag(center_cont, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_center(center_cont);
    lv_obj_set_flex_flow(center_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(center_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(center_cont, 8, 0);

    lv_obj_t *vesc_mode_label = lv_label_create(center_cont);
    lv_label_set_text(vesc_mode_label, "VESC Tool BLE mode active");
    lv_obj_set_style_text_color(vesc_mode_label, lv_color_hex(0xFF0000), 0);
    lv_obj_set_style_text_font(vesc_mode_label, &lv_font_montserrat_16, 0);
    if (!is_vesc_tool_ble_mode()) {
        lv_obj_add_flag(vesc_mode_label, LV_OBJ_FLAG_HIDDEN);
    }

    g_dashboard.label_speed = lv_label_create(center_cont);
    if (is_vesc_tool_ble_mode()) {
        lv_label_set_text(g_dashboard.label_speed, "0");
    } else {
        lv_label_set_text(g_dashboard.label_speed, "0");
    }
    lv_obj_set_style_text_color(g_dashboard.label_speed, lv_color_white(), 0);
    lv_obj_set_style_text_font(g_dashboard.label_speed, &lv_font_montserrat_100, 0);
    lv_obj_set_style_text_align(g_dashboard.label_speed, LV_TEXT_ALIGN_CENTER, 0);
    
    // Make speedo clickable for the 3-tap action
    lv_obj_add_flag(g_dashboard.label_speed, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_dashboard.label_speed, speedo_tap_event_cb, LV_EVENT_CLICKED, nullptr);

    lv_obj_t *unit = lv_label_create(center_cont);
    lv_label_set_text(unit, "KM/H");
    lv_obj_set_style_text_font(unit, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(unit, lv_palette_main(LV_PALETTE_GREY), 0);

    lv_obj_t *music_cont = lv_obj_create(tile_music);
    lv_obj_remove_style_all(music_cont);
    lv_obj_set_size(music_cont, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(music_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(music_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(music_cont, 15, 0);

    lv_obj_t *btn_voldn = lv_btn_create(music_cont);
    lv_obj_set_size(btn_voldn, 50, 50);
    lv_obj_set_style_bg_color(btn_voldn, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_style_radius(btn_voldn, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_voldn, music_voldn_event_cb, LV_EVENT_ALL, nullptr);
    lv_obj_t *lbl_voldn = lv_label_create(btn_voldn);
    lv_label_set_text(lbl_voldn, LV_SYMBOL_VOLUME_MID);
    lv_obj_set_style_text_font(lbl_voldn, &lv_font_montserrat_20, 0);
    lv_obj_center(lbl_voldn);

    lv_obj_t *spacer1 = lv_obj_create(music_cont);
    lv_obj_remove_style_all(spacer1);
    lv_obj_set_size(spacer1, 15, 1);

    lv_obj_t *btn_prev = lv_btn_create(music_cont);
    lv_obj_set_size(btn_prev, 60, 60);
    lv_obj_set_style_bg_color(btn_prev, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_style_radius(btn_prev, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_prev, music_prev_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *lbl_prev = lv_label_create(btn_prev);
    lv_label_set_text(lbl_prev, LV_SYMBOL_PREV);
    lv_obj_set_style_text_font(lbl_prev, &lv_font_montserrat_20, 0);
    lv_obj_center(lbl_prev);

    lv_obj_t *btn_play = lv_btn_create(music_cont);
    lv_obj_set_size(btn_play, 75, 75);
    lv_obj_set_style_bg_color(btn_play, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_obj_set_style_radius(btn_play, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_play, music_play_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *lbl_play = lv_label_create(btn_play);
    lv_label_set_text(lbl_play, LV_SYMBOL_PLAY);
    lv_obj_set_style_text_font(lbl_play, &lv_font_montserrat_28, 0);
    lv_obj_center(lbl_play);

    lv_obj_t *btn_next = lv_btn_create(music_cont);
    lv_obj_set_size(btn_next, 60, 60);
    lv_obj_set_style_bg_color(btn_next, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_style_radius(btn_next, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_next, music_next_event_cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *lbl_next = lv_label_create(btn_next);
    lv_label_set_text(lbl_next, LV_SYMBOL_NEXT);
    lv_obj_set_style_text_font(lbl_next, &lv_font_montserrat_20, 0);
    lv_obj_center(lbl_next);

    lv_obj_t *spacer2 = lv_obj_create(music_cont);
    lv_obj_remove_style_all(spacer2);
    lv_obj_set_size(spacer2, 15, 1);

    lv_obj_t *btn_volup = lv_btn_create(music_cont);
    lv_obj_set_size(btn_volup, 50, 50);
    lv_obj_set_style_bg_color(btn_volup, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_style_radius(btn_volup, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(btn_volup, music_volup_event_cb, LV_EVENT_ALL, nullptr);
    lv_obj_t *lbl_volup = lv_label_create(btn_volup);
    lv_label_set_text(lbl_volup, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_font(lbl_volup, &lv_font_montserrat_20, 0);
    lv_obj_center(lbl_volup);

    // --- NAVIGATION TILE ---
    lv_obj_t *nav_cont = lv_obj_create(tile_nav);
    lv_obj_remove_style_all(nav_cont);
    lv_obj_set_size(nav_cont, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(nav_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(nav_cont, 25, 0);

    g_dashboard.img_nav_icon = lv_img_create(nav_cont);
    lv_obj_set_style_img_recolor_opa(g_dashboard.img_nav_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(g_dashboard.img_nav_icon, lv_color_white(), 0);

    lv_obj_t *nav_text_cont = lv_obj_create(nav_cont);
    lv_obj_remove_style_all(nav_text_cont);
    lv_obj_set_size(nav_text_cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(nav_text_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(nav_text_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(nav_text_cont, 10, 0);

    g_dashboard.label_nav_dist = lv_label_create(nav_text_cont);
    lv_label_set_text(g_dashboard.label_nav_dist, "Waiting for Maps...");
    lv_obj_set_style_text_font(g_dashboard.label_nav_dist, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_dashboard.label_nav_dist, lv_color_white(), 0);

    g_dashboard.label_nav_desc = lv_label_create(nav_text_cont);
    lv_label_set_text(g_dashboard.label_nav_desc, "Connect Android app");
    lv_obj_set_style_text_font(g_dashboard.label_nav_desc, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(g_dashboard.label_nav_desc, lv_palette_main(LV_PALETTE_BLUE), 0);
    lv_label_set_long_mode(g_dashboard.label_nav_desc, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(g_dashboard.label_nav_desc, 220, 0);
    lv_obj_set_width(g_dashboard.label_nav_desc, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(g_dashboard.label_nav_desc, LV_TEXT_ALIGN_LEFT, 0);

    g_dashboard.label_nav_eta = lv_label_create(nav_text_cont);
    lv_label_set_text(g_dashboard.label_nav_eta, "--");
    lv_obj_set_style_text_font(g_dashboard.label_nav_eta, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(g_dashboard.label_nav_eta, lv_palette_main(LV_PALETTE_GREY), 0);
    // -----------------------

    lv_obj_t *bot_cont = lv_obj_create(scr);
    lv_obj_remove_style_all(bot_cont);
    lv_obj_set_size(bot_cont, LV_PCT(100), 100);
    lv_obj_align(bot_cont, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_flex_flow(bot_cont, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bot_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(bot_cont, lv_palette_darken(LV_PALETTE_GREY, 4), 0);
    lv_obj_set_style_bg_opa(bot_cont, 0, 0);

    lv_obj_t *div_bot = lv_obj_create(scr);
    lv_obj_remove_style_all(div_bot);
    lv_obj_set_size(div_bot, LV_PCT(100), 2);
    lv_obj_set_style_bg_color(div_bot, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_bg_opa(div_bot, LV_OPA_30, 0);
    lv_obj_align_to(div_bot, bot_cont, LV_ALIGN_OUT_TOP_MID, 0, 0);

    lv_obj_t *batt_cont = lv_obj_create(bot_cont);
    lv_obj_remove_style_all(batt_cont);
    lv_obj_set_size(batt_cont, LV_PCT(25), LV_PCT(100));
    lv_obj_set_flex_flow(batt_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(batt_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(batt_cont, 2, 0);

    lv_obj_t *batt_icon_cont = lv_obj_create(batt_cont);
    lv_obj_remove_style_all(batt_icon_cont);
    lv_obj_set_size(batt_icon_cont, 30, 20);
    lv_obj_clear_flag(batt_icon_cont, LV_OBJ_FLAG_SCROLLABLE);

    g_dashboard.bar_batt_fill = lv_obj_create(batt_icon_cont);
    lv_obj_remove_style_all(g_dashboard.bar_batt_fill);
    lv_obj_set_size(g_dashboard.bar_batt_fill, 28, 14);
    lv_obj_align(g_dashboard.bar_batt_fill, LV_ALIGN_LEFT_MID, 1, 1);
    lv_obj_set_style_bg_color(g_dashboard.bar_batt_fill, lv_color_hex(0x00FF90), 0);
    lv_obj_set_style_bg_opa(g_dashboard.bar_batt_fill, LV_OPA_COVER, 0);

    g_dashboard.img_batt_icon = lv_img_create(batt_icon_cont);
    lv_img_set_src(g_dashboard.img_batt_icon, &img_battery_green);
    lv_img_set_zoom(g_dashboard.img_batt_icon, 160);
    lv_img_set_size_mode(g_dashboard.img_batt_icon, LV_IMG_SIZE_MODE_REAL);
    lv_obj_center(g_dashboard.img_batt_icon);

    g_dashboard.label_batt_pct = lv_label_create(batt_cont);
    lv_label_set_text(g_dashboard.label_batt_pct, "0%");
    lv_obj_set_style_text_color(g_dashboard.label_batt_pct, lv_color_white(), 0);
    lv_obj_set_style_text_font(g_dashboard.label_batt_pct, &lv_font_montserrat_20, 0);

    g_dashboard.label_batt_volt = lv_label_create(batt_cont);
    lv_label_set_text(g_dashboard.label_batt_volt, "0.0V");
    lv_obj_set_style_text_color(g_dashboard.label_batt_volt, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_text_font(g_dashboard.label_batt_volt, &lv_font_montserrat_14, 0);

    create_stat_item(bot_cont, LV_SYMBOL_CHARGE, lv_palette_main(LV_PALETTE_YELLOW), &g_dashboard.label_power_w, &g_dashboard.label_power_a);
    if (is_vesc_tool_ble_mode()) {
        lv_label_set_text(g_dashboard.label_power_w, "0W");
        lv_label_set_text(g_dashboard.label_power_a, "0.0A");
    } else {
        lv_label_set_text(g_dashboard.label_power_w, "0W");
        lv_label_set_text(g_dashboard.label_power_a, "0.0A");
    }

    lv_obj_t *temp_cont = lv_obj_create(bot_cont);
    lv_obj_remove_style_all(temp_cont);
    lv_obj_set_size(temp_cont, LV_PCT(25), LV_PCT(100));
    lv_obj_set_flex_flow(temp_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(temp_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(temp_cont, 2, 0);

    g_dashboard.img_temp_icon = lv_img_create(temp_cont);
    lv_img_set_src(g_dashboard.img_temp_icon, &img_temp_low);
    lv_img_set_zoom(g_dashboard.img_temp_icon, 160);
    lv_img_set_size_mode(g_dashboard.img_temp_icon, LV_IMG_SIZE_MODE_REAL);

    g_dashboard.label_temp_top = lv_label_create(temp_cont);
    lv_label_set_text(g_dashboard.label_temp_top, "0°C");
    lv_obj_set_style_text_color(g_dashboard.label_temp_top, lv_color_white(), 0);
    lv_obj_set_style_text_font(g_dashboard.label_temp_top, &lv_font_montserrat_20, 0);

    g_dashboard.label_temp_bot = lv_label_create(temp_cont);
    lv_label_set_text(g_dashboard.label_temp_bot, "0°C");
    lv_obj_set_style_text_color(g_dashboard.label_temp_bot, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_set_style_text_font(g_dashboard.label_temp_bot, &lv_font_montserrat_14, 0);

    lv_obj_t *btn_cont = lv_obj_create(bot_cont);
    lv_obj_remove_style_all(btn_cont);
    lv_obj_set_size(btn_cont, LV_PCT(25), LV_PCT(100));

    lv_obj_t *btn_off = lv_btn_create(btn_cont);
    lv_obj_set_size(btn_off, 110, 80);
    lv_obj_align(btn_off, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(btn_off, lv_palette_darken(LV_PALETTE_GREY, 3), 0);
    lv_obj_set_flex_flow(btn_off, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(btn_off, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(btn_off, headlight_event_cb, LV_EVENT_CLICKED, nullptr);

    g_dashboard.img_headlight = lv_img_create(btn_off);
    lv_img_set_src(g_dashboard.img_headlight, &img_headlight_off);

    g_dashboard.label_headlight = lv_label_create(btn_off);
    lv_label_set_text(g_dashboard.label_headlight, "OFF");
    lv_obj_set_style_text_font(g_dashboard.label_headlight, &lv_font_montserrat_16, 0);

    lv_timer_create(
        [](lv_timer_t *timer) {
            (void)timer;
            static int minute = 16;
            static int hour = 7;
            static int tick = 0;

            const auto& bms_data = get_jbd_bms_data();
            int batt = bms_data.capacity_percent;
            if (batt > 100) batt = 100;
            if (batt < 0) batt = 0;

            lv_label_set_text_fmt(g_dashboard.label_batt_pct, "%d%%", batt);
            lv_obj_set_width(g_dashboard.bar_batt_fill, (batt * 28) / 100);

            if (batt > 50) {
                lv_obj_set_style_bg_color(g_dashboard.bar_batt_fill, lv_color_hex(0x00FF90), 0);
                lv_img_set_src(g_dashboard.img_batt_icon, &img_battery_green);
            } else if (batt > 20) {
                lv_obj_set_style_bg_color(g_dashboard.bar_batt_fill, lv_color_hex(0xFF7D00), 0);
                lv_img_set_src(g_dashboard.img_batt_icon, &img_battery_orange);
            } else {
                lv_obj_set_style_bg_color(g_dashboard.bar_batt_fill, lv_color_hex(0xFF0000), 0);
                lv_img_set_src(g_dashboard.img_batt_icon, &img_battery_red);
            }

            if (!is_vesc_tool_ble_mode() && !is_vesc_config_write_busy()) {
                // Read from the telemetry cache — non-blocking, updated at 10 Hz
                // by vesc_telemetry_task on core 0.
                const VescTelemetry telem = app::get_vesc_telemetry();
                if (telem.valid) {
                    float erpm = telem.erpm;

                    // Speed = ERPM / (Poles/2) / GearRatio * Circumference * 60 / 1000
                    float rpm = fabsf(erpm) / (app::kMotorPoles / 2.0f);
                    float wheel_rpm = rpm / app::kGearRatio;
                    float circumference_m = (app::kWheelDiameterMm * 3.14159f) / 1000.0f;
                    float speed_kmh = wheel_rpm * circumference_m * 60.0f / 1000.0f;

                    int speed = (int)speed_kmh;
                    if (speed < 0) speed = 0;
                    if (speed > 199) speed = 199;
                    lv_label_set_text_fmt(g_dashboard.label_speed, "%d", speed);

                    float volts = telem.inp_voltage;
                    float amps  = telem.avg_input_current;
                    int power = (int)(volts * amps);
                    if (power < 0) power = 0;

                    lv_label_set_text_fmt(g_dashboard.label_power_w, "%dW", power);
                    int amps_int = (int)amps;
                    int amps_dec = (int)(fabsf(amps) * 10) % 10;
                    lv_label_set_text_fmt(g_dashboard.label_power_a, "%d.%dA", amps_int, amps_dec);

                    int volts_int = (int)volts;
                    int volts_dec = (int)(volts * 10) % 10;
                    lv_label_set_text_fmt(g_dashboard.label_batt_volt, "%d.%dV", volts_int, volts_dec);

                    int motor_temp      = (int)telem.temp_motor;
                    int controller_temp = (int)telem.temp_mosfet;
                    lv_label_set_text_fmt(g_dashboard.label_temp_top, "%d" "\xc2\xb0" "C", motor_temp);
                    lv_label_set_text_fmt(g_dashboard.label_temp_bot, "%d" "\xc2\xb0" "C", controller_temp);

                    if (motor_temp > app::kTempMotorHigh || controller_temp > app::kTempControllerHigh) {
                        lv_img_set_src(g_dashboard.img_temp_icon, &img_temp_high);
                    } else if (motor_temp >= app::kTempMotorMedium || controller_temp >= app::kTempControllerMedium) {
                        lv_img_set_src(g_dashboard.img_temp_icon, &img_temp_medium);
                    } else {
                        lv_img_set_src(g_dashboard.img_temp_icon, &img_temp_low);
                    }

                    int wh = (int)telem.watt_hours;
                    lv_label_set_text_fmt(g_dashboard.label_wh, "%d Wh", wh);
                }
            }

            ++tick;
            if (tick > 100) {
                tick = 0;
                ++minute;
                if (minute >= 60) {
                    minute = 0;
                    ++hour;
                }
                if (hour > 12) hour = 1;
            }
            if (app::is_speed_limit_enabled()) {
                lv_label_set_text(g_dashboard.label_time, "04:20 PM");
            } else {
                lv_label_set_text_fmt(g_dashboard.label_time, "%02d:%02d AM", hour, minute);
            }
        },
        50,
        nullptr);
}

void update_nav_route_data(const char *distance_text, const char *description_text, const char *eta_text, const char *ete_text) {
    bsp_display_lock(0);
    if (g_dashboard.label_nav_dist) {
        if (distance_text && distance_text[0] != '\0') {
            lv_label_set_text(g_dashboard.label_nav_dist, distance_text);
        } else {
            lv_label_set_text(g_dashboard.label_nav_dist, " ");
        }
    }

    if (g_dashboard.label_nav_desc) {
        if (description_text && description_text[0] != '\0') {
            lv_label_set_text(g_dashboard.label_nav_desc, description_text);
        } else {
            lv_label_set_text(g_dashboard.label_nav_desc, " ");
        }
    }

    if (g_dashboard.label_nav_eta) {
        if (eta_text && eta_text[0] != '\0') {
            String bottom_text = String("ETA: ") + eta_text + " (" + (ete_text ? ete_text : "") + ")";
            lv_label_set_text(g_dashboard.label_nav_eta, bottom_text.c_str());
        } else {
            lv_label_set_text(g_dashboard.label_nav_eta, " ");
        }
    }
    bsp_display_unlock();
}

void update_nav_icon_data(const uint8_t *packed_1bpp_64x62, size_t length) {
    if (!packed_1bpp_64x62 || length > 496) {
        return;
    }

    upscale_icon_2x(packed_1bpp_64x62, img_nav_icon_data_buf);
    bsp_display_lock(0);
    if (g_dashboard.img_nav_icon) {
        lv_img_set_src(g_dashboard.img_nav_icon, &img_nav_icon_dsc);
        lv_obj_invalidate(g_dashboard.img_nav_icon);
    }
    bsp_display_unlock();
}

}  // namespace app

