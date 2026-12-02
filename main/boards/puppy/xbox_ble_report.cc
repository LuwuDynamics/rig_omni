#include "xbox_ble_report.h"

namespace {

constexpr int kReportBytes = 16;
constexpr int kCenter = 32768;
constexpr int kDead = (kCenter * 12) / 100;
constexpr uint16_t kButtonA = 1u << 0;
constexpr uint16_t kButtonB = 1u << 1;
constexpr uint16_t kButtonX = 1u << 3;
constexpr uint16_t kButtonY = 1u << 4;
constexpr uint16_t kButtonLb = 1u << 6;
constexpr uint16_t kButtonRb = 1u << 7;
constexpr uint16_t kButtonMenu = 1u << 11;
constexpr int kTriggerHalf = 511;

uint16_t ReadU16(const uint8_t* report, int offset) {
    return (uint16_t)report[offset] | ((uint16_t)report[offset + 1] << 8);
}

int Axis(uint16_t raw) {
    int delta = (int)raw - kCenter;
    if (delta <= kDead && delta >= -kDead) {
        return 0;
    }
    int axis = delta * 100 / 32767;
    if (axis > 100) {
        return 100;
    }
    if (axis < -100) {
        return -100;
    }
    return axis;
}

bool Rose(uint16_t buttons, uint16_t previous, uint16_t bit) {
    return (buttons & bit) != 0 && (previous & bit) == 0;
}

const uint8_t* Payload(const uint8_t* report, size_t len, size_t* out_len) {
    if (report == nullptr) {
        return nullptr;
    }
    if (len == (size_t)kReportBytes) {
        *out_len = (size_t)kReportBytes;
        return report;
    }
    if (len >= (size_t)kReportBytes + 1 && report[0] == 0x01) {
        *out_len = (size_t)kReportBytes;
        return report + 1;
    }
    return nullptr;
}

}  // namespace

XboxBleEffect XboxBleReport(XboxBleMemory* memory, const uint8_t* report, size_t len) {
    XboxBleEffect effect{};
    effect.ignored = true;
    if (memory == nullptr) {
        return effect;
    }
    size_t payload_len = 0;
    const uint8_t* payload = Payload(report, len, &payload_len);
    if (payload == nullptr || payload_len < (size_t)kReportBytes) {
        return effect;
    }

    uint16_t buttons = ReadU16(payload, 13);
    uint16_t previous = memory->buttons;
    int trigger = (int)(ReadU16(payload, 10) & 0x03ff);
    effect.ignored = false;
    effect.laser = trigger > kTriggerHalf ? 1 : 0;
    effect.dog_vx = -Axis(ReadU16(payload, 2));
    effect.dog_vyaw = -Axis(ReadU16(payload, 0));

    uint16_t remembered = buttons;
    bool took = false;
    auto consider = [&](uint16_t bit, bool* flag) {
        if (!Rose(buttons, previous, bit)) {
            return;
        }
        if (took) {
            remembered = (uint16_t)(remembered & ~bit);
            return;
        }
        *flag = true;
        took = true;
    };
    consider(kButtonMenu, &effect.stop);
    consider(kButtonA, &effect.wave);
    consider(kButtonB, &effect.sit);
    consider(kButtonX, &effect.hug);
    consider(kButtonY, &effect.stretch);
    consider(kButtonLb, &effect.shaking);
    consider(kButtonRb, &effect.reset);
    if (effect.stop || effect.wave || effect.sit || effect.hug || effect.stretch ||
        effect.shaking || effect.reset) {
        effect.dog_vx = 0;
        effect.dog_vyaw = 0;
    }
    memory->buttons = remembered;
    return effect;
}

void XboxBleScale(int dog_vx, int dog_vyaw, int* vx, int* vyaw) {
    if (vx != nullptr) {
        *vx = (int)(2.2 * dog_vx);
    }
    if (vyaw != nullptr) {
        *vyaw = (int)(-2.8 * dog_vyaw);
    }
}
