#include "app/runtime/app_runtime.h"

#include <Arduino.h>
#include <VescUart.h>
#include <Wire.h>
#include <Adafruit_ADS1X15.h>

#include "FS.h"
#include "SD_MMC.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app/app_config.h"
#include "app/ble/ble_services.h"
#include "app/media_control.h"
#include "app/storage_assets.h"
#include "app/ui/dashboard_ui.h"
#include "app/ui/pin_unlock_ui.h"
#include "app/vesc/vesc_config_writer.h"
#include "app/vesc/vesc_telemetry.h"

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

// ---------------------------------------------------------------------------
// VESC telemetry cache — written by vesc_telemetry_task at 10 Hz (core 0),
// read by the LVGL timer without blocking the render pipeline.
// ---------------------------------------------------------------------------
static portMUX_TYPE g_telem_mux = portMUX_INITIALIZER_UNLOCKED;
static VescTelemetry g_telem_cache;

}  // namespace

// Public getter — copies under spinlock so callers always get consistent data.
VescTelemetry get_vesc_telemetry() {
    VescTelemetry copy;
    portENTER_CRITICAL(&g_telem_mux);
    copy = g_telem_cache;
    portEXIT_CRITICAL(&g_telem_mux);
    return copy;
}

float get_current_speed_kmh() {
    VescTelemetry telem = get_vesc_telemetry();
    if (!telem.valid) return 0.0f;
    float rpm = fabsf(telem.erpm) / (app::kMotorPoles / 2.0f);
    float wheel_rpm = rpm / app::kGearRatio;
    float circumference_m = (app::kWheelDiameterMm * 3.14159f) / 1000.0f;
    return wheel_rpm * circumference_m * 60.0f / 1000.0f;
}

namespace {

// Background task: polls VESC at 10 Hz on core 0 (same core as app_loop/BLE)
// so the LVGL task on core 1 is never blocked by UART waits.
static void vesc_telemetry_task(void *) {
    for (;;) {
        if (!is_vesc_tool_ble_mode() && !is_vesc_config_write_busy()) {
            if (g_uart.getVescValues()) {
                portENTER_CRITICAL(&g_telem_mux);
                g_telem_cache.erpm              = g_uart.data.rpm;
                g_telem_cache.inp_voltage       = g_uart.data.inpVoltage;
                g_telem_cache.avg_input_current = g_uart.data.avgInputCurrent;
                g_telem_cache.temp_motor        = g_uart.data.tempMotor;
                g_telem_cache.temp_mosfet       = g_uart.data.tempMosfet;
                g_telem_cache.watt_hours        = g_uart.data.wattHours;
                g_telem_cache.valid             = true;
                portEXIT_CRITICAL(&g_telem_mux);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100)); // 10 Hz
    }
}

}  // namespace (inner)

void app_setup() {
    init_app_config();

    const String title = "LVGL porting example";

    Serial.begin(115200);
    g_vesc_serial.begin(kVescUartBaud, SERIAL_8N1, kVescUartRxPin, kVescUartTxPin);
    g_uart.setSerialPort(&g_vesc_serial);
    memset(&g_uart.data, 0, sizeof(g_uart.data));
    
    Wire1.begin(kI2cSdaPin, kI2cSclPin); // SDA, SCL
    if (!ads.begin(kAds1015I2cAddress, &Wire1)) {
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

    // Start VESC telemetry background task on core 0 at low priority.
    // Core 0 also runs app_loop (ADC/throttle at 20 Hz) and BLE tasks.
    // The task is pinned here so core 1 (LVGL) is never stalled by UART.
    xTaskCreatePinnedToCore(
        vesc_telemetry_task,
        "vesc_telem",
        4096,   // stack: VescUart::getVescValues() needs ~2 KB
        nullptr,
        2,      // priority: above idle, below app_loop's 1
        nullptr,
        0       // core 0
    );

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

    Serial.println("Holding boot image for 0.5s...");
    delay(500);

    Serial.println("Proceeding to initialize Dashboard");
    bsp_display_lock(0);
    lv_obj_clean(lv_scr_act());

    app::create_pin_unlock_ui(g_uart, g_vesc_serial);
    bsp_display_unlock();

    setup_ble_services(g_vesc_serial);

    if (app::is_music_maps_ble_mode()) {
        media_begin();
        ble_append_nav_service_to_advertising();
    }

    Serial.println(title + " end");
}

void app_loop() {
    // Throttle & brake: 20 Hz (50 ms). UART commands stay here on core 0.
    static uint32_t last_run = 0;
    if (millis() - last_run >= 50) {
        last_run = millis();
        
        // Failsafe: Check if the ADS1015 module is responsive on the I2C bus
        Wire1.beginTransmission(kAds1015I2cAddress);
        int16_t throttle_adc = -1;
        int16_t brake_adc = -1;
        bool i2c_ok = (Wire1.endTransmission() == 0);
        
        if (i2c_ok) {
            throttle_adc = ads.readADC_SingleEnded(app::kThrottleAdcChannel);
            brake_adc = ads.readADC_SingleEnded(app::kBrakeAdcChannel);
        }
        
        if (!is_vesc_tool_ble_mode() && !is_vesc_config_write_busy()) {
            if (!i2c_ok) {
                g_uart.setCurrent(0.0);
                
                static uint32_t last_err_print = 0;
                if (millis() - last_err_print > 1000) {
                    last_err_print = millis();
                    Serial.println("Failsafe: ADS1015 I2C module disconnected!");
                }
            } else {
                static uint32_t last_print = 0;
                if (millis() - last_print > 500) {
                    last_print = millis();
                    Serial.printf("ADS1015 Throttle: %d | Brake: %d\n", throttle_adc, brake_adc);
                }
                
                // --- 25km/h Mode Combo Detection ---
                static uint32_t combo_timer = 0;
                bool is_combo_pressed = (throttle_adc > app::kAdcMin + 100) && (brake_adc > app::kAdcMin + 100);
                if (is_combo_pressed && get_current_speed_kmh() < 6.0f) {
                    combo_timer += 50; // loop runs every 50ms
                    if (combo_timer >= 1000) {
                        if (!app::is_speed_limit_enabled()) {
                            app::set_speed_limit_enabled(true);
                            // Calculate ERPM for 25km/h
                            float circumference_m = (app::kWheelDiameterMm * 3.14159f) / 1000.0f;
                            float wheel_rpm = (app::kSpeedLimitKmh * 1000.0f) / 60.0f / circumference_m;
                            float motor_rpm = wheel_rpm * app::kGearRatio;
                            float erpm_max = motor_rpm * (app::kMotorPoles / 2.0f);
                            
                            app::apply_erpm_limit(g_vesc_serial, erpm_max, true); // persist_to_flash
                            Serial.println("25km/h mode ENABLED!");
                        }
                        combo_timer = 0; // reset to avoid rapid re-firing
                    }
                } else {
                    combo_timer = 0;
                }

                // Prioritize checking if brake is engaged
                if (brake_adc < app::kAdcFailsafeMin || brake_adc > app::kAdcFailsafeMax) {
                    g_uart.setCurrent(0.0); // Brake fault -> cutoff everything
                } else if (brake_adc > app::kAdcMin) {
                    float max_amps = app::get_max_brake_amps();
                    float amps = (brake_adc - app::kAdcMin) * max_amps / (app::kAdcMax - app::kAdcMin);
                    if (amps > max_amps) amps = max_amps;
                    g_uart.setBrakeCurrent(amps); // Engage VESC Braking Mode
                } else {
                    // Check Throttle
                    if (throttle_adc < app::kAdcFailsafeMin || throttle_adc > app::kAdcFailsafeMax) {
                        g_uart.setCurrent(0.0); // Throttle fault -> cutoff everything
                    } else if (throttle_adc > app::kAdcMin) {
                        float max_amps = app::get_max_throttle_amps();
                        float amps = (throttle_adc - app::kAdcMin) * max_amps / (app::kAdcMax - app::kAdcMin);
                        if (amps > max_amps) amps = max_amps;
                        g_uart.setCurrent(amps); // Apply throttle
                    } else {
                        g_uart.setCurrent(0.0); // IDLE coasting
                    }
                }
            }
            g_uart.sendKeepalive();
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

    vTaskDelay(pdMS_TO_TICKS(1)); // yield to FreeRTOS scheduler instead of busy-waiting
}

}  // namespace app
