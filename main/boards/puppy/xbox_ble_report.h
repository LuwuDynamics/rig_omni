#pragma once

#include <stddef.h>
#include <stdint.h>

struct XboxBleMemory {
    uint16_t buttons;
};

struct XboxBleEffect {
    bool ignored;
    int dog_vx;
    int dog_vyaw;
    bool wave;
    bool sit;
    bool hug;
    bool stretch;
    bool shaking;
    bool reset;
    bool stop;
    int laser;
};

XboxBleEffect XboxBleReport(XboxBleMemory* memory, const uint8_t* report, size_t len);
void XboxBleScale(int dog_vx, int dog_vyaw, int* vx, int* vyaw);
