#include "app/ui/pin_unlock_ui.h"
#include "app/ui/dashboard_ui.h"

#include <Arduino.h>
#include <lvgl.h>
#include <VescUart.h>

extern "C" {
#include "lv_port.h"
#include "display.h"
#include "esp_bsp.h"
}

namespace app {

const char PIN_CODE[] = "3008";
constexpr int PIN_LENGTH = 4;

struct PinUnlockState {
    char entered_pin[PIN_LENGTH + 1] = {0};
    int pin_index = 0;
    lv_obj_t *pin_display = nullptr;
    lv_obj_t *error_label = nullptr;
    lv_obj_t *overlay = nullptr;
    PinSuccessCallback on_success = nullptr;
    PinCancelCallback on_cancel = nullptr;
};

static PinUnlockState g_pin_state;
static VescUart *g_uart_ref = nullptr;
static HardwareSerial *g_serial_ref = nullptr;

static void update_pin_display() {
    char display_text[PIN_LENGTH + 1] = {0};
    for (int i = 0; i < g_pin_state.pin_index; i++) {
        display_text[i] = '*';
    }
    lv_label_set_text(g_pin_state.pin_display, display_text);
}

static void check_pin() {
    g_pin_state.entered_pin[g_pin_state.pin_index] = '\0';
    
    if (strcmp(g_pin_state.entered_pin, PIN_CODE) == 0) {
        // Correct PIN
        bsp_display_lock(0);
        if (g_pin_state.on_success) {
            if (g_pin_state.overlay) {
                lv_obj_del(g_pin_state.overlay);
                g_pin_state.overlay = nullptr;
            }
            g_pin_state.on_success();
        } else {
            lv_obj_clean(lv_scr_act());
            create_dashboard_ui(*g_uart_ref, *g_serial_ref);
        }
        bsp_display_unlock();
    } else {
        // Wrong PIN - show error and reset
        lv_label_set_text(g_pin_state.error_label, "Wrong PIN!");
        lv_obj_set_style_text_color(g_pin_state.error_label, lv_palette_main(LV_PALETTE_RED), 0);
        
        g_pin_state.pin_index = 0;
        memset(g_pin_state.entered_pin, 0, sizeof(g_pin_state.entered_pin));
        update_pin_display();
    }
}

static void button_callback(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED) {
        lv_obj_t *btn = lv_event_get_target(e);
        lv_obj_t *label_obj = lv_obj_get_child(btn, 0);
        if (!label_obj) return;
        const char *text = lv_label_get_text(label_obj);
        
        if (strcmp(text, "DEL") == 0) {
            // Delete last digit
            if (g_pin_state.pin_index > 0) {
                g_pin_state.pin_index--;
                g_pin_state.entered_pin[g_pin_state.pin_index] = '\0';
                update_pin_display();
                lv_label_set_text(g_pin_state.error_label, "");
            }
        } else if (strcmp(text, "OK") == 0) {
            // Check PIN
            if (g_pin_state.pin_index == PIN_LENGTH) {
                check_pin();
            } else {
                lv_label_set_text(g_pin_state.error_label, "Enter 4 digits!");
                lv_obj_set_style_text_color(g_pin_state.error_label, lv_palette_main(LV_PALETTE_ORANGE), 0);
            }
        } else if (text[0] >= '0' && text[0] <= '9') {
            // Number button
            if (g_pin_state.pin_index < PIN_LENGTH) {
                g_pin_state.entered_pin[g_pin_state.pin_index] = text[0];
                g_pin_state.pin_index++;
                update_pin_display();
                lv_label_set_text(g_pin_state.error_label, "");
            }
        }
    }
}

static void cancel_callback(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (g_pin_state.on_cancel) {
            bsp_display_lock(0);
            if (g_pin_state.overlay) {
                lv_obj_del(g_pin_state.overlay);
                g_pin_state.overlay = nullptr;
            }
            bsp_display_unlock();
            g_pin_state.on_cancel();
        }
    }
}

void create_pin_unlock_ui(VescUart &uart, HardwareSerial &vesc_serial, PinSuccessCallback on_success, PinCancelCallback on_cancel) {
    g_uart_ref = &uart;
    g_serial_ref = &vesc_serial;
    g_pin_state.on_success = on_success;
    g_pin_state.on_cancel = on_cancel;
    g_pin_state.pin_index = 0;
    memset(g_pin_state.entered_pin, 0, sizeof(g_pin_state.entered_pin));
    
    bsp_display_lock(0);
    
    lv_obj_t *scr = lv_scr_act();
    lv_obj_t *parent = scr;
    
    if (on_success != nullptr) {
        g_pin_state.overlay = lv_obj_create(scr);
        lv_obj_set_size(g_pin_state.overlay, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(g_pin_state.overlay, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(g_pin_state.overlay, LV_OPA_90, 0);
        lv_obj_set_style_border_width(g_pin_state.overlay, 0, 0);
        lv_obj_set_style_radius(g_pin_state.overlay, 0, 0);
        lv_obj_set_style_pad_all(g_pin_state.overlay, 0, 0);
        lv_obj_clear_flag(g_pin_state.overlay, LV_OBJ_FLAG_SCROLLABLE);
        parent = g_pin_state.overlay;
    } else {
        lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    }
    
    lv_obj_t *title = lv_label_create(parent);
    lv_label_set_text(title, "Enter PIN");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    
    g_pin_state.pin_display = lv_label_create(parent);
    lv_label_set_text(g_pin_state.pin_display, "");
    lv_obj_align(g_pin_state.pin_display, LV_ALIGN_TOP_MID, 0, 45);
    lv_obj_set_style_text_color(g_pin_state.pin_display, lv_color_white(), 0);
    lv_obj_set_style_text_font(g_pin_state.pin_display, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_letter_space(g_pin_state.pin_display, 20, 0);
    
    g_pin_state.error_label = lv_label_create(parent);
    lv_label_set_text(g_pin_state.error_label, "");
    lv_obj_align(g_pin_state.error_label, LV_ALIGN_TOP_MID, 0, 95);
    lv_obj_set_style_text_color(g_pin_state.error_label, lv_color_white(), 0);
    
    lv_obj_t *pad_cont = lv_obj_create(parent);
    lv_obj_set_size(pad_cont, 210, 220);
    lv_obj_align(pad_cont, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_set_style_bg_color(pad_cont, lv_color_black(), 0);
    lv_obj_set_style_border_color(pad_cont, lv_color_hex(0x444444), 0);
    lv_obj_set_style_border_width(pad_cont, 2, 0);
    lv_obj_set_flex_flow(pad_cont, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(pad_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(pad_cont, 5, 0);
    lv_obj_set_style_pad_gap(pad_cont, 5, 0);
    
    const char *pad_labels[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "0", "OK"};
    
    for (int i = 0; i < 12; i++) {
        lv_obj_t *btn = lv_btn_create(pad_cont);
        lv_obj_set_size(btn, 55, 45);
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1a1a1a), 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(0x666666), 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_radius(btn, 8, 0);
        lv_obj_add_event_cb(btn, button_callback, LV_EVENT_ALL, nullptr);
        
        lv_obj_t *label = lv_label_create(btn);
        lv_label_set_text(label, pad_labels[i]);
        lv_obj_center(label);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    }
    
    if (on_cancel != nullptr) {
        lv_obj_t *btn_close = lv_btn_create(parent);
        lv_obj_set_size(btn_close, 40, 40);
        lv_obj_set_style_bg_opa(btn_close, LV_OPA_TRANSP, 0);
        lv_obj_align(btn_close, LV_ALIGN_TOP_RIGHT, -10, 10);
        lv_obj_add_event_cb(btn_close, cancel_callback, LV_EVENT_CLICKED, nullptr);

        lv_obj_t *lbl_close = lv_label_create(btn_close);
        lv_label_set_text(lbl_close, LV_SYMBOL_CLOSE);
        lv_obj_set_style_text_color(lbl_close, lv_color_white(), 0);
        lv_obj_center(lbl_close);
    }
    
    bsp_display_unlock();
}

}  // namespace app