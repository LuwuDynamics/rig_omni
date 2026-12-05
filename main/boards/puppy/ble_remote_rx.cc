#include "ble_remote_control.h"
#include "rig_module.h"

#include <cstring>
#include <stdint.h>

#if defined(ESP_PLATFORM)
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
static const char* TAG = "BleRemote";
#else
#define ESP_LOGI(...)
#define ESP_LOGW(...)
static uint32_t ble_rx_tick_ms = 0;
#define xTaskGetTickCount() (ble_rx_tick_ms)
#define portTICK_PERIOD_MS 1
#endif

extern float vx;
extern float vyaw;
extern int control_mode;
extern uint16_t motor_speed;
extern uint8_t Action_ID;

void Clear_State(uint8_t mode);
void set_action_loop_flag(uint8_t flag);

namespace {

constexpr uint8_t kActionNumber = 0x11;
constexpr uint8_t kSwing = 0x04;
constexpr uint8_t kBouncing = 0x0A;
constexpr uint8_t kNaughty = 0x02;
constexpr uint8_t kRolling = 0x05;
constexpr uint8_t kShaking = 0x0B;
constexpr uint8_t kSwimming = 0x07;

int from_order_range(uint8_t value, int min_val, int max_val) {
    return min_val + (max_val - min_val) * value / 255;
}

bool MotionAddr(uint8_t addr) {
    return addr == 0x30 || addr == 0x32 || addr == 0x3E || addr == 0x03;
}

}  // namespace

extern "C" void ble_remote_on_rx(const uint8_t* data, size_t len) {
    if (!data || len < 7) {
        return;
    }

    size_t i = 0;
    while (i + 1 < len && !(data[i] == 0x55 && data[i + 1] == 0x00)) {
        ++i;
    }
    if (i + 1 >= len) {
        return;
    }

    const uint8_t* frame = &data[i];
    size_t remaining = len - i;
    if (remaining < 7) {
        return;
    }

    uint8_t length = frame[2];
    if (length > remaining) {
        return;
    }

    uint8_t order = frame[3];
    const uint8_t* payload = &frame[4];
    size_t payload_len = length - 7;
    if (4 + payload_len + 3 > remaining) {
        return;
    }

    uint8_t checksum = frame[4 + payload_len];
    uint8_t tail0 = frame[4 + payload_len + 1];
    uint8_t tail1 = frame[4 + payload_len + 2];
    if (tail0 != 0x00 || tail1 != 0xAA) {
        return;
    }

    uint32_t sum = length + order;
    for (size_t j = 0; j < payload_len; ++j) {
        sum += payload[j];
    }
    sum &= 0xFF;
    if (checksum != static_cast<uint8_t>(0xFF - sum)) {
        return;
    }

    if (order == 0x02) {
        if (payload_len < 1) {
            return;
        }
        uint8_t addr = payload[0];
        ESP_LOGI(TAG, "Read command: addr=0x%02X", addr);
        uint8_t resp[32];
        size_t resp_len = 0;
        if (addr == 0x07) {
            const char* version = "P-1.0.0";
            size_t ver_len = strlen(version);
            resp[0] = 0x55;
            resp[1] = 0x00;
            resp[2] = static_cast<uint8_t>(8 + ver_len);
            resp[3] = 0x12;
            resp[4] = addr;
            memcpy(&resp[5], version, ver_len);
            uint32_t s = resp[2] + resp[3] + resp[4];
            for (size_t j = 0; j < ver_len; j++) {
                s += resp[5 + j];
            }
            resp[5 + ver_len] = static_cast<uint8_t>(0xFF - (s & 0xFF));
            resp[6 + ver_len] = 0x00;
            resp[7 + ver_len] = 0xAA;
            resp_len = 8 + ver_len;
        } else if (addr == 0x01) {
            resp[0] = 0x55;
            resp[1] = 0x00;
            resp[2] = 8;
            resp[3] = 0x12;
            resp[4] = addr;
            resp[5] = 100;
            uint32_t s = resp[2] + resp[3] + resp[4] + resp[5];
            resp[6] = static_cast<uint8_t>(0xFF - (s & 0xFF));
            resp[7] = 0x00;
            resp[8] = 0xAA;
            resp_len = 9;
        } else if (addr == 0x02) {
            resp[0] = 0x55;
            resp[1] = 0x00;
            resp[2] = 8;
            resp[3] = 0x12;
            resp[4] = addr;
            resp[5] = 0x01;
            uint32_t s = resp[2] + resp[3] + resp[4] + resp[5];
            resp[6] = static_cast<uint8_t>(0xFF - (s & 0xFF));
            resp[7] = 0x00;
            resp[8] = 0xAA;
            resp_len = 9;
        } else {
            resp[0] = 0x55;
            resp[1] = 0x00;
            resp[2] = 8;
            resp[3] = 0x12;
            resp[4] = addr;
            resp[5] = 0x00;
            uint32_t s = resp[2] + resp[3] + resp[4] + resp[5];
            resp[6] = static_cast<uint8_t>(0xFF - (s & 0xFF));
            resp[7] = 0x00;
            resp[8] = 0xAA;
            resp_len = 9;
        }
        if (resp_len > 0) {
            ble_remote_send(resp, resp_len);
        }
        return;
    }

    if (order != 0x00 && order != 0x01) {
        return;
    }
    if (payload_len < 2) {
        return;
    }

    uint8_t addr = payload[0];
    uint8_t value = payload[1];
    if (rig_script_running() && MotionAddr(addr)) {
        return;
    }

    ESP_LOGI(TAG, "Write command: addr=0x%02X, value=0x%02X", addr, value);

    static uint32_t vyaw_last_ms = 0;
    uint32_t now_ms = static_cast<uint32_t>(xTaskGetTickCount() * portTICK_PERIOD_MS);
    if (addr != 0x32 && vyaw_last_ms != 0 && (now_ms - vyaw_last_ms) > 300) {
        vyaw = 0.0f;
        vyaw_last_ms = 0;
    }
    if (addr == 0x32) {
        vyaw_last_ms = now_ms;
    }

    switch (addr) {
        case 0x30: {
            int v = from_order_range(value, -100, 100);
            vx = static_cast<float>(v * 2.2);
            control_mode = 0;
            motor_speed = 0;
            Action_ID = 0;
            ESP_LOGI(TAG, "Set vx=%d", v);
            break;
        }
        case 0x32: {
            int w = from_order_range(value, -100, 100);
            vyaw = static_cast<float>(w * 2.8);
            control_mode = 0;
            motor_speed = 0;
            Action_ID = 0;
            ESP_LOGI(TAG, "Set vyaw=%d", w);
            break;
        }
        case 0x35:
            break;
        case 0x3E: {
            uint8_t act = value;
            ESP_LOGI(TAG, "Action command: %d", act);
            if (act == 0x00 || act == 0xFF) {
                Clear_State(2);
            } else if (act <= kActionNumber) {
                static const uint8_t action_map[] = {0, kSwing, kBouncing, kNaughty, kRolling, kShaking, kSwimming};
                uint8_t mapped_action = (act < sizeof(action_map)) ? action_map[act] : act;
                Action_ID = mapped_action;
                vx = 0.0f;
                vyaw = 0.0f;
                control_mode = 0;
            }
            break;
        }
        case 0x03:
            set_action_loop_flag(value == 0x01 ? 1 : 0);
            break;
        case 0x04:
            break;
        default:
            ESP_LOGW(TAG, "Unknown address: 0x%02X", addr);
            break;
    }
}
