#include "app/ble/jbd_bms_handler.h"

#include <Arduino.h>
#include "app/app_config.h"

#ifdef USE_NIMBLE
#include <NimBLEDevice.h>
#endif

namespace app {
namespace {

JbdBmsData g_bms_data;

#ifdef USE_NIMBLE
const char* JBD_MAC_ADDRESS = app::kBmsMacAddress;

// JBD BMS Primary Service and RX/TX Characteristics
// According to JBD protocol, standard BT modules use:
static const NimBLEUUID SERVICE_UUID("0000ff00-0000-1000-8000-00805f9b34fb");
static const NimBLEUUID READ_CHAR_UUID("0000ff01-0000-1000-8000-00805f9b34fb");
static const NimBLEUUID WRITE_CHAR_UUID("0000ff02-0000-1000-8000-00805f9b34fb");

NimBLEClient* pClient = nullptr;
NimBLERemoteCharacteristic* pWriteChar = nullptr;
NimBLERemoteCharacteristic* pReadChar = nullptr;
NimBLEScan* pBLEScan = nullptr;

bool doConnect = false;
bool connected = false;
NimBLEAddress bmsAddress("");

// Used to request basic info (Voltage, Current, Capacity)
const uint8_t query_basic_info[] = {0xDD, 0xA5, 0x03, 0x00, 0xFF, 0xFD, 0x77};

void process_bms_data(const uint8_t* data, size_t length) {
    if (length < 24 || data[0] != 0xDD || data[1] != 0x03) {
        return; // Invalid packet
    }

    g_bms_data.capacity_percent = data[23];
}

class ClientCallbacks : public NimBLEClientCallbacks {
    void onConnect(NimBLEClient* pclient) override {
        Serial.println("[BMS BLE] Connected to JBD BMS");
    }

    void onDisconnect(NimBLEClient* pclient) override {
        Serial.println("[BMS BLE] Disconnected from JBD BMS");
        connected = false;
        
        // Restart scanning implicitly handled or specifically called if needed
        if (pBLEScan) {
            pBLEScan->start(0, false);
        }
    }
};

static uint8_t rx_buffer[128];
static size_t rx_length = 0;

void notifyCallback(NimBLERemoteCharacteristic* pRemoteCharacteristic, uint8_t* pData, size_t length, bool isNotify) {
    (void)pRemoteCharacteristic;
    (void)isNotify;
    
    // If we see a start byte, reset the buffer and start accumulating
    if (length > 0 && pData[0] == 0xDD) {
        rx_length = 0;
    }
    
    // Append the new chunk to our static buffer
    for (size_t i = 0; i < length && rx_length < sizeof(rx_buffer); i++) {
        rx_buffer[rx_length++] = pData[i];
    }

    // Check if we hit the stop byte
    if (rx_length > 0 && rx_buffer[rx_length - 1] == 0x77) {
        Serial.printf("[BMS BLE] Complete packet assembled: %u bytes\n", rx_length);
        
        Serial.print("[BMS BLE] Full raw data: ");
        for (size_t i = 0; i < rx_length; i++) {
            Serial.printf("%02X ", rx_buffer[i]);
        }
        Serial.println();

        process_bms_data(rx_buffer, rx_length);
        rx_length = 0; // Clear for next time
    }
}

bool connectToServer() {
    Serial.println("[BMS BLE] Forming connection to BMS...");
    if (!pClient) {
        pClient = NimBLEDevice::createClient();
        if (!pClient) {
            Serial.println("[BMS BLE] Failed to create client (max connections?)");
            return false;
        }
        pClient->setClientCallbacks(new ClientCallbacks(), false);
    }

    if (!pClient->connect(bmsAddress)) {
        Serial.println("[BMS BLE] Failed to connect to device");
        return false;
    }
    Serial.println("[BMS BLE] Connected device physical layer.");

    NimBLERemoteService* pRemoteService = pClient->getService(SERVICE_UUID);
    if (pRemoteService == nullptr) {
        Serial.println("[BMS BLE] Failed to find BMS service UUID");
        pClient->disconnect();
        return false;
    }

    pWriteChar = pRemoteService->getCharacteristic(WRITE_CHAR_UUID);
    if (pWriteChar == nullptr) {
        Serial.println("[BMS BLE] Failed to find write char UUID");
        pClient->disconnect();
        return false;
    }

    pReadChar = pRemoteService->getCharacteristic(READ_CHAR_UUID);
    if (pReadChar == nullptr) {
        Serial.println("[BMS BLE] Failed to find read char UUID");
        pClient->disconnect();
        return false;
    }

    if (pReadChar->canNotify()) {
        pReadChar->subscribe(true, notifyCallback);
        Serial.println("[BMS BLE] Subscribed to notifications");
    }

    connected = true;
    Serial.println("[BMS BLE] Connection established and ready");
    return true;
}

class AdvertisedDeviceCallbacks : public NimBLEAdvertisedDeviceCallbacks {
    void onResult(NimBLEAdvertisedDevice* advertisedDevice) override {
        if (advertisedDevice->getAddress().toString() == std::string(app::kBmsMacAddress) ||
            advertisedDevice->getAddress().toString() == "a5:c2:39:11:4f:56") {
            
            Serial.println("[BMS BLE] Target JBD BMS found! Stopping scan.");
            NimBLEDevice::getScan()->stop();
            bmsAddress = advertisedDevice->getAddress();
            doConnect = true;
        }
    }
};

// Task to handle connection logic and polling
void bmsTask(void* parameter) {
    // Delay to allow Media/Nav Server advertising to initialize completely
    // avoiding a race condition crash in the NimBLE controller
    vTaskDelay(pdMS_TO_TICKS(2000));

    while (true) {
        if (doConnect) {
            if (connectToServer()) {
                Serial.println("[BMS BLE] Ready to poll BMS data.");
            } else {
                Serial.println("[BMS BLE] Failed to connect.");
            }
            doConnect = false;
        }

        if (connected && pWriteChar) {
            // Poll basic info
            pWriteChar->writeValue((const uint8_t*)query_basic_info, sizeof(query_basic_info));
        } else if (!connected && !doConnect) {
            // Re-start scan if disconnected
            if(pBLEScan && !pBLEScan->isScanning()) {
                Serial.println("[BMS BLE] Restarting scan...");
                pBLEScan->start(0, false);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));  // Poll every second
    }
}

#endif  // USE_NIMBLE

}  // namespace

void setup_bms_service() {
#ifdef USE_NIMBLE
    pBLEScan = NimBLEDevice::getScan();
    pBLEScan->setAdvertisedDeviceCallbacks(new AdvertisedDeviceCallbacks());
    pBLEScan->setInterval(100);
    pBLEScan->setWindow(99);
    pBLEScan->setActiveScan(true);

    // Scan will be started inside the task after a short delay
    xTaskCreate(bmsTask, "bms_task", 4096, NULL, 1, NULL);
#endif
}

const JbdBmsData& get_jbd_bms_data() {
    return g_bms_data;
}

}  // namespace app