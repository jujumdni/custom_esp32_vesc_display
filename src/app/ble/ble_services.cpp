#include "app/ble/ble_services.h"

#include <Arduino.h>
#include <string>

#include "app/app_config.h"
#include "app/ui/dashboard_ui.h"

#ifdef USE_NIMBLE
#include <NimBLEDevice.h>

extern "C" {
#include <esp_mac.h>
}
#endif

namespace app {

#ifdef USE_NIMBLE
namespace {

NimBLECharacteristic *g_uart_tx_characteristic = nullptr;
int g_mtu_size = 128;
int g_packet_size = g_mtu_size - 3;
bool g_device_connected = false;
std::string g_vesc_buffer;

String remove_french_accents(String str) {
    str.replace("à", "a");
    str.replace("â", "a");
    str.replace("ä", "a");
    str.replace("é", "e");
    str.replace("è", "e");
    str.replace("ê", "e");
    str.replace("ë", "e");
    str.replace("î", "i");
    str.replace("ï", "i");
    str.replace("ô", "o");
    str.replace("ö", "o");
    str.replace("ù", "u");
    str.replace("û", "u");
    str.replace("ü", "u");
    str.replace("ç", "c");
    str.replace("À", "A");
    str.replace("Â", "A");
    str.replace("Ä", "A");
    str.replace("É", "E");
    str.replace("È", "E");
    str.replace("Ê", "E");
    str.replace("Ë", "E");
    str.replace("Î", "I");
    str.replace("Ï", "I");
    str.replace("Ô", "O");
    str.replace("Ö", "O");
    str.replace("Ù", "U");
    str.replace("Û", "U");
    str.replace("Ü", "U");
    str.replace("Ç", "C");
    return str;
}

String get_kv_value(const String &input, const String &key) {
    int start = input.indexOf(key + "=");
    if (start == -1) {
        return "";
    }
    start += key.length() + 1;
    int end = input.indexOf('\n', start);
    if (end == -1) {
        end = input.length();
    }
    if (start > end || start >= input.length()) {
        return "";
    }
    String result = input.substring(start, end);
    result.trim();
    return remove_french_accents(result);
}

class VescServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer *p_server, ble_gap_conn_desc *desc) override {
        Serial.println("VESC BLE connected");
        g_device_connected = true;
        p_server->updateConnParams(desc->conn_handle, 24, 48, 0, 60);
    }

    void onDisconnect(NimBLEServer *p_server) override {
        Serial.println("VESC BLE disconnected, restarting advertising");
        g_device_connected = false;
        NimBLEDevice::getAdvertising()->start();
    }

    void onMTUChange(uint16_t mtu, ble_gap_conn_desc *desc) override {
        (void)desc;
        Serial.printf("MTU changed to %d\n", mtu);
        g_mtu_size = mtu;
        g_packet_size = g_mtu_size - 3;
    }
};

class VescUartCallbacks : public NimBLECharacteristicCallbacks {
public:
    explicit VescUartCallbacks(HardwareSerial &serial) : serial_(serial) {}

    void onWrite(NimBLECharacteristic *p_characteristic) override {
        if (!is_vesc_tool_ble_mode()) {
            return;
        }
        std::string rx_value = p_characteristic->getValue();
        if (!rx_value.empty()) {
            serial_.write(reinterpret_cast<const uint8_t *>(rx_value.data()), rx_value.length());
        }
    }

private:
    HardwareSerial &serial_;
};

class NavCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *p_characteristic) override {
        std::string value = p_characteristic->getValue();
        NimBLEUUID uuid = p_characteristic->getUUID();

        if (value.empty()) {
            return;
        }

        String data = String(value.c_str());
        Serial.print("--- BLE DATA [");
        Serial.print(uuid.toString().c_str());
        Serial.println("] ---");
        Serial.println(data);

        if (uuid.equals(NimBLEUUID("0b11deef-1563-447f-aece-d3dfeb1c1f20"))) {
            String num_dist = get_kv_value(data, "distToNext");
            String total_dist = get_kv_value(data, "totalDist");
            if (num_dist.length() == 0 && total_dist.length() > 0) {
                num_dist = total_dist;
            }

            String rd_desc = get_kv_value(data, "nextRd");
            String rd_desc_params = get_kv_value(data, "nextRdDesc");
            if (rd_desc_params.length() > 0) {
                rd_desc += " " + rd_desc_params;
            }
            String eta = get_kv_value(data, "eta");
            String ete = get_kv_value(data, "ete");
            update_nav_route_data(num_dist.c_str(), rd_desc.c_str(), eta.c_str(), ete.c_str());
        } else if (uuid.equals(NimBLEUUID("d4d8fcca-16b2-4b8e-8ed5-90137c44a8ad"))) {
            int sep = value.find(';');
            if (sep != std::string::npos && sep < static_cast<int>(value.length() - 1)) {
                std::string bytes = value.substr(sep + 1);
                update_nav_icon_data(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.length());
            }
        }
    }
};

}  // namespace
#endif

// Forward declaration of BMS service setup
void setup_bms_service();

void setup_ble_services(HardwareSerial &vesc_serial) {
#ifdef USE_NIMBLE
    BluetoothMode current_mode = get_bluetooth_mode();
    if (current_mode == BluetoothMode::VESC_TOOL) {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_BT);
        mac[5] ^= 0x01;
        esp_base_mac_addr_set(mac);
        NimBLEDevice::init(kBleNameVesc);
    } else if (current_mode == BluetoothMode::BMS_AND_MEDIA) {
        NimBLEDevice::init(kBleNameNav);
        NimBLEDevice::setMTU(517);
        NimBLEDevice::setPower(ESP_PWR_LVL_P9);
    }

    NimBLEServer *p_server = nullptr;
    p_server = NimBLEDevice::createServer();
    if (!p_server) {
        return;
    }

    switch (current_mode) {
        case BluetoothMode::VESC_TOOL: {
            p_server->setCallbacks(new VescServerCallbacks());
            auto *p_security = new NimBLESecurity();
            p_security->setAuthenticationMode(ESP_LE_AUTH_BOND);

            NimBLEService *p_uart_service = p_server->createService("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
            NimBLECharacteristic *p_uart_rx_char = p_uart_service->createCharacteristic(
                "6E400002-B5A3-F393-E0A9-E50E24DCCA9E",
                NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
            g_uart_tx_characteristic = p_uart_service->createCharacteristic(
                "6E400003-B5A3-F393-E0A9-E50E24DCCA9E",
                NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ);

            p_uart_rx_char->setCallbacks(new VescUartCallbacks(vesc_serial));
            p_uart_service->start();

            NimBLEAdvertising *p_advertising = NimBLEDevice::getAdvertising();
            p_advertising->addServiceUUID("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
            p_advertising->start();
            break;
        }
        case BluetoothMode::BMS_AND_MEDIA: {
            NimBLEService *p_nav_service = p_server->createService("ec91d7ab-e87c-48d5-adfa-cc4b2951298a");

            NavCallbacks *p_nav_cb = new NavCallbacks();
            NimBLECharacteristic *p_nav_set_char = p_nav_service->createCharacteristic(
                "9d37a346-63d3-4df6-8eee-f0242949f59f",
                NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
            p_nav_set_char->setCallbacks(p_nav_cb);

            NimBLECharacteristic *p_nav_char = p_nav_service->createCharacteristic(
                "0b11deef-1563-447f-aece-d3dfeb1c1f20",
                NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
            p_nav_char->setCallbacks(p_nav_cb);

            NimBLECharacteristic *p_nav_icon_char = p_nav_service->createCharacteristic(
                "d4d8fcca-16b2-4b8e-8ed5-90137c44a8ad",
                NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
            p_nav_icon_char->setCallbacks(p_nav_cb);

            NimBLECharacteristic *p_nav_speed_char = p_nav_service->createCharacteristic(
                "98b6073a-5cf3-4e73-b6d3-f8e05fa018a9",
                NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
            p_nav_speed_char->setCallbacks(p_nav_cb);

            p_nav_service->start();
            setup_bms_service();
            break;
        }
    }
#else
    (void)vesc_serial;
#endif
}

void ble_append_nav_service_to_advertising() {
#ifdef USE_NIMBLE
    NimBLEAdvertising *p_advertising = NimBLEDevice::getAdvertising();
    p_advertising->stop();
    p_advertising->addServiceUUID("ec91d7ab-e87c-48d5-adfa-cc4b2951298a");
    p_advertising->start();
#endif
}

void ble_restart_advertising() {
#ifdef USE_NIMBLE
    NimBLEDevice::getAdvertising()->start();
#endif
}

bool ble_handle_vesc_uart_bridge(HardwareSerial &vesc_serial) {
#ifdef USE_NIMBLE
    if (!is_vesc_tool_ble_mode()) {
        return false;
    }

    if (vesc_serial.available()) {
        while (vesc_serial.available()) {
            int one_byte = vesc_serial.read();
            g_vesc_buffer.push_back(one_byte);
        }

        if (g_device_connected && g_uart_tx_characteristic) {
            while (!g_vesc_buffer.empty()) {
                if (static_cast<int>(g_vesc_buffer.length()) > g_packet_size) {
                    g_uart_tx_characteristic->setValue(g_vesc_buffer.substr(0, g_packet_size));
                    g_vesc_buffer = g_vesc_buffer.substr(g_packet_size);
                } else {
                    g_uart_tx_characteristic->setValue(g_vesc_buffer);
                    g_vesc_buffer.clear();
                }
                g_uart_tx_characteristic->notify();
                delay(5);
            }
        } else {
            g_vesc_buffer.clear();
        }
    }

    delay(5);
    return true;
#else
    (void)vesc_serial;
    return false;
#endif
}

}  // namespace app
