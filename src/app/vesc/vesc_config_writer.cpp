#include "app/vesc/vesc_config_writer.h"

#include <Arduino.h>
#include <datatypes.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace app {
namespace {

volatile bool g_vesc_cfg_busy = false;

class BusyGuard {
public:
    BusyGuard() { g_vesc_cfg_busy = true; }
    ~BusyGuard() { g_vesc_cfg_busy = false; }
};

uint16_t crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x8000) {
                crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

void drain_serial_rx(HardwareSerial &serial, uint32_t window_ms) {
    const uint32_t start = millis();
    while (millis() - start < window_ms) {
        while (serial.available()) {
            serial.read();
        }
        delay(1);
    }
}

bool send_payload(HardwareSerial &serial, const uint8_t *payload, uint16_t payload_len) {
    if (payload_len == 0 || payload_len > 255) {
        return false;
    }

    uint8_t packet[261] = {0};
    int idx = 0;
    packet[idx++] = 2;
    packet[idx++] = static_cast<uint8_t>(payload_len);

    memcpy(&packet[idx], payload, payload_len);
    idx += payload_len;

    const uint16_t crc = crc16_ccitt(payload, payload_len);
    packet[idx++] = static_cast<uint8_t>(crc >> 8);
    packet[idx++] = static_cast<uint8_t>(crc & 0xFF);
    packet[idx++] = 3;

    const size_t written = serial.write(packet, idx);
    serial.flush();
    return written == static_cast<size_t>(idx);
}

bool send_lisp_repl_cmd(HardwareSerial &serial, const char *expr) {
    if (!expr || expr[0] == '\0') {
        return false;
    }

    const size_t expr_len = strlen(expr);
    if (expr_len > 240) {
        return false;
    }

    uint8_t payload[256] = {0};
    payload[0] = COMM_LISP_REPL_CMD;
    memcpy(&payload[1], expr, expr_len);

    return send_payload(serial, payload, static_cast<uint16_t>(expr_len + 1));
}

bool read_packet(HardwareSerial &serial, uint8_t *payload, uint16_t payload_cap, uint16_t &payload_len, uint32_t timeout_ms) {
    payload_len = 0;
    if (!payload || payload_cap == 0) {
        return false;
    }

    enum ParseState {
        WAIT_START,
        READ_LEN_1,
        READ_LEN_2,
        READ_PAYLOAD,
        READ_CRC_HIGH,
        READ_CRC_LOW,
        READ_END
    };

    ParseState state = WAIT_START;
    bool long_frame = false;
    uint16_t expected_len = 0;
    uint16_t bytes_read = 0;
    uint8_t crc_high = 0;
    uint8_t crc_low = 0;
    const uint32_t start = millis();

    while (millis() - start < timeout_ms) {
        if (!serial.available()) {
            delay(1);
            continue;
        }

        const uint8_t b = static_cast<uint8_t>(serial.read());
        switch (state) {
            case WAIT_START:
                if (b == 2) {
                    long_frame = false;
                    state = READ_LEN_1;
                } else if (b == 3) {
                    long_frame = true;
                    state = READ_LEN_1;
                }
                break;

            case READ_LEN_1:
                if (long_frame) {
                    expected_len = static_cast<uint16_t>(b) << 8;
                    state = READ_LEN_2;
                    break;
                }

                expected_len = static_cast<uint16_t>(b);
                if (expected_len == 0 || expected_len > payload_cap) {
                    state = WAIT_START;
                    break;
                }
                bytes_read = 0;
                state = READ_PAYLOAD;
                break;

            case READ_LEN_2:
                expected_len |= static_cast<uint16_t>(b);
                if (expected_len == 0 || expected_len > payload_cap) {
                    state = WAIT_START;
                    break;
                }
                bytes_read = 0;
                state = READ_PAYLOAD;
                break;

            case READ_PAYLOAD:
                payload[bytes_read++] = b;
                if (bytes_read >= expected_len) {
                    state = READ_CRC_HIGH;
                }
                break;

            case READ_CRC_HIGH:
                crc_high = b;
                state = READ_CRC_LOW;
                break;

            case READ_CRC_LOW:
                crc_low = b;
                state = READ_END;
                break;

            case READ_END:
                if (b == 3) {
                    const uint16_t packet_crc = static_cast<uint16_t>((static_cast<uint16_t>(crc_high) << 8) | crc_low);
                    const uint16_t calc_crc = crc16_ccitt(payload, expected_len);
                    if (packet_crc == calc_crc) {
                        payload_len = expected_len;
                        return true;
                    }
                }
                state = WAIT_START;
                break;
        }
    }

    return false;
}

bool extract_last_float(const uint8_t *data, size_t len, float &value_out) {
    if (!data || len == 0) {
        return false;
    }

    char text[256] = {0};
    const size_t n = len < (sizeof(text) - 1) ? len : (sizeof(text) - 1);
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = data[i];
        text[i] = std::isprint(c) ? static_cast<char>(c) : ' ';
    }
    text[n] = '\0';

    const char *p = text;
    bool found = false;
    double last = 0.0;

    while (*p) {
        char *end = nullptr;
        const double parsed = std::strtod(p, &end);
        if (end != p) {
            found = true;
            last = parsed;
            p = end;
        } else {
            ++p;
        }
    }

    if (!found) {
        return false;
    }

    value_out = static_cast<float>(last);
    return true;
}

bool extract_first_float(const char *text, float &value_out) {
    if (!text || text[0] == '\0') {
        return false;
    }

    const char *p = text;
    while (*p) {
        char *end = nullptr;
        const double parsed = std::strtod(p, &end);
        if (end != p) {
            value_out = static_cast<float>(parsed);
            return true;
        }
        ++p;
    }

    return false;
}

bool extract_fw_value_from_text(const uint8_t *data, size_t len, float &value_out) {
    if (!data || len == 0) {
        return false;
    }

    char text[512] = {0};
    const size_t n = len < (sizeof(text) - 1) ? len : (sizeof(text) - 1);
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = data[i];
        text[i] = std::isprint(c) ? static_cast<char>(c) : ' ';
    }
    text[n] = '\0';

    const char *keys[] = {
        "foc-fw-current-max",
        "foc_fw_current_max",
    };

    for (const char *key : keys) {
        const char *pos = strstr(text, key);
        if (!pos) {
            continue;
        }

        if (extract_first_float(pos + strlen(key), value_out)) {
            return true;
        }
    }

    return extract_first_float(text, value_out);
}

bool extract_fw_from_packet(const uint8_t *payload, uint16_t payload_len, float &amps_out) {
    if (!payload || payload_len == 0) {
        return false;
    }

    if (payload_len >= 2) {
        const uint8_t cmd = payload[0];
        if (cmd == COMM_LISP_REPL_CMD || cmd == COMM_PRINT || cmd == COMM_TERMINAL_CMD || cmd == COMM_TERMINAL_CMD_SYNC) {
            if (extract_fw_value_from_text(&payload[1], payload_len - 1, amps_out)) {
                return true;
            }
        }
    }

    return extract_fw_value_from_text(payload, payload_len, amps_out);
}

bool query_field_weakening_setting(HardwareSerial &serial, const char *expr, float &amps_out) {
    if (!send_lisp_repl_cmd(serial, expr)) {
        return false;
    }

    const uint32_t deadline = millis() + 500;
    uint8_t payload[512] = {0};
    uint16_t payload_len = 0;

    while (millis() < deadline) {
        if (!read_packet(serial, payload, static_cast<uint16_t>(sizeof(payload)), payload_len, 60)) {
            continue;
        }

        if (extract_fw_from_packet(payload, payload_len, amps_out)) {
            return true;
        }
    }

    return false;
}

}  // namespace

bool apply_field_weakening_setting(HardwareSerial &serial, float amps, bool persist_to_flash) {
    if (is_vesc_config_write_busy() || amps < 0.0f) {
        return false;
    }

    BusyGuard guard;

    // Drop stale bytes before issuing a config command on the shared UART link.
    drain_serial_rx(serial, 15);

    char set_cmd[96] = {0};
    snprintf(set_cmd, sizeof(set_cmd), "(conf-set 'foc-fw-current-max %.1f)", static_cast<double>(amps));
    if (!send_lisp_repl_cmd(serial, set_cmd)) {
        return false;
    }

    if (persist_to_flash) {
        delay(20);
        if (!send_lisp_repl_cmd(serial, "(conf-store)")) {
            return false;
        }
    }

    // Allow command responses to clear before telemetry polling resumes.
    drain_serial_rx(serial, 50);
    return true;
}

bool read_field_weakening_setting(HardwareSerial &serial, float &amps_out) {
    if (is_vesc_config_write_busy()) {
        return false;
    }

    BusyGuard guard;

    // Flush old telemetry replies to avoid parsing stale numeric text.
    drain_serial_rx(serial, 60);

    if (query_field_weakening_setting(serial, "(print (conf-get 'foc-fw-current-max))", amps_out)) {
        drain_serial_rx(serial, 20);
        return true;
    }

    drain_serial_rx(serial, 20);
    return false;
}

bool is_vesc_config_write_busy() {
    return g_vesc_cfg_busy;
}

bool apply_erpm_limit(HardwareSerial &serial, float erpm_max, bool persist_to_flash) {
    if (is_vesc_config_write_busy()) {
        return false;
    }

    BusyGuard guard;
    drain_serial_rx(serial, 15);

    char set_cmd[96] = {0};
    snprintf(set_cmd, sizeof(set_cmd), "(conf-set 'l-erpm-max %.1f)", static_cast<double>(erpm_max));
    if (!send_lisp_repl_cmd(serial, set_cmd)) {
        return false;
    }
    
    delay(20);
    float erpm_start = erpm_max * 0.9f;
    snprintf(set_cmd, sizeof(set_cmd), "(conf-set 'l-erpm-start %.1f)", static_cast<double>(erpm_start));
    send_lisp_repl_cmd(serial, set_cmd);

    if (persist_to_flash) {
        delay(20);
        send_lisp_repl_cmd(serial, "(conf-store)");
    }

    drain_serial_rx(serial, 50);
    return true;
}

}  // namespace app
