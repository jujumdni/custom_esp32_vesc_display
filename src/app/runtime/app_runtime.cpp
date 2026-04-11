#include "app/runtime/app_runtime.h"

#include <Arduino.h>
#include <VescUart.h>
#include <Wire.h>
#include <Adafruit_ADS1X15.h>

#include "FS.h"
#include "SD_MMC.h"

#include "app/app_config.h"
#include "app/ble/ble_services.h"
#include "app/media_control.h"
#include "app/storage_assets.h"
#include "app/ui/dashboard_ui.h"

extern "C" {
#include "display.h"
#include "esp_bsp.h"
#include "lv_port.h"
}

#define LVGL_PORT_ROTATION_DEGREE (270)

namespace app {
namespace {

HardwareSerial g_vesc_serial(1);
VescUart g_uart;
Adafruit_ADS1015 ads;

}  // namespace

void app_setup() {
    init_app_config();

    const String title = "LVGL porting example";

    Serial.begin(115200);
    g_vesc_serial.begin(115200, SERIAL_8N1, 44, 43);
    g_uart.setSerialPort(&g_vesc_serial);
    
    Wire1.begin(18, 17); // SDA, SCL
    if (!ads.begin(0x48, &Wire1)) {
        Serial.println("Failed to initialize ADS1015.");
    } else {
        Serial.println("ADS1015 initialized successfully.");
    }

    Serial.println(title + " start");

    SD_MMC.setPins(12, 11, 13);
    bool sd_mounted = SD_MMC.begin("/sdmmc", true, false, 20000);
    if (!sd_mounted) {
        Serial.println("SD Card Mount Failed");
    } else {
        Serial.println("SD Card mounted successfully");
    }

    Serial.println("Initialize panel device");

    bsp_display_cfg_t cfg = {
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size = EXAMPLE_LCD_QSPI_H_RES * EXAMPLE_LCD_QSPI_V_RES,
#if LVGL_PORT_ROTATION_DEGREE == 90
        .rotate = LV_DISP_ROT_90,
#elif LVGL_PORT_ROTATION_DEGREE == 270
        .rotate = LV_DISP_ROT_270,
#elif LVGL_PORT_ROTATION_DEGREE == 180
        .rotate = LV_DISP_ROT_180,
#elif LVGL_PORT_ROTATION_DEGREE == 0
        .rotate = LV_DISP_ROT_NONE,
#endif
    };

    bsp_display_start_with_config(&cfg);

    if (sd_mounted) {
        init_sd_fs();
    }

    Serial.println("Show Boot Image");
    bsp_display_lock(0);
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_black(), 0);

    if (!sd_mounted) {
        lv_obj_t *label = lv_label_create(lv_scr_act());
        lv_label_set_text(label, "SD Card Mount Failed!");
        lv_obj_center(label);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
    } else {
        lv_img_dsc_t *boot_dsc = preload_image_to_psram("/boot.bin");
        if (!boot_dsc) {
            lv_obj_t *label = lv_label_create(lv_scr_act());
            lv_label_set_text(label, "File '/boot.bin' not found!");
            lv_obj_center(label);
            lv_obj_set_style_text_color(label, lv_color_white(), 0);
        } else {
            lv_obj_t *boot_img = lv_img_create(lv_scr_act());
            lv_img_set_src(boot_img, boot_dsc);
            lv_obj_center(boot_img);
        }
    }

    bsp_display_unlock();

    delay(300);
    bsp_display_backlight_on();

    Serial.println("Holding boot image & Waiting for VESC UART data (up to 3s)...");

    unsigned long start_wait = millis();
    while (millis() - start_wait < 3000) {
        delay(10);
    }

    while (!g_vesc_serial.available() && (millis() - start_wait < 8000)) {
        g_uart.getVescValues();
        delay(50);
    }

    Serial.println("Proceeding to initialize Dashboard");
    bsp_display_lock(0);
    lv_obj_clean(lv_scr_act());

    if (sd_mounted) {
        lv_img_dsc_t *bg_dsc = preload_image_to_psram("/bg.bin");
        if (!bg_dsc) {
            lv_obj_t *label = lv_label_create(lv_scr_act());
            lv_label_set_text(label, "File '/bg.bin' not found!");
            lv_obj_center(label);
            lv_obj_set_style_text_color(label, lv_color_white(), 0);
        } else {
            lv_obj_t *bg_img = lv_img_create(lv_scr_act());
            lv_img_set_src(bg_img, bg_dsc);
            lv_obj_center(bg_img);
        }
    }

    create_dashboard_ui(g_uart, g_vesc_serial);
    bsp_display_unlock();

    setup_ble_services(g_vesc_serial);

    if (!is_vesc_tool_ble_mode()) {
        media_begin();
        ble_append_nav_service_to_advertising();
    }

    Serial.println(title + " end");
}

void app_loop() {
    static uint32_t last_run = 0;
    if (millis() - last_run >= 50) {
        last_run = millis();
        
        int16_t adc3 = ads.readADC_SingleEnded(3);
        
        static uint32_t last_print = 0;
        if (millis() - last_print > 500) {
            last_print = millis();
            Serial.printf("ADS1015 Data: A3=%d\n", adc3);
        }
        
        if (adc3 < 300 || adc3 > 1450) {
            g_uart.setCurrent(0.0);
        } else if (adc3 < 400) {
            g_uart.setCurrent(0.0);
        } else if (adc3 > 1350) {
            g_uart.setCurrent(3.0);
        } else {
            float amps = (adc3 - 400.0) * 3.0 / (1350.0 - 400.0);
            g_uart.setCurrent(amps);
        }
    }

    if (ble_handle_vesc_uart_bridge(g_vesc_serial)) {
        return;
    }

    static bool was_connected = false;
    bool is_connected = media_is_connected();

    if (is_connected && !was_connected) {
#ifdef USE_NIMBLE
        ble_restart_advertising();
#endif
        Serial.println("BLE Connected! (Advertising restarted for Maps)");
    } else if (!is_connected && was_connected) {
        Serial.println("BLE Disconnected!");
    }
    was_connected = is_connected;

    delay(10);
}

}  // namespace app
