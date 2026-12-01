#include "dog_move.h"

static float g_vx = 0.0f;
static float g_vyaw = 0.0f;

DogMoveSample DogMoveCommand(int64_t now_ms, float vx, float vyaw, int time_ms) {
    (void)now_ms;
    (void)time_ms;
    g_vx = vx;
    g_vyaw = vyaw;
    DogMoveSample sample;
    sample.vx = vx;
    sample.vyaw = vyaw;
    sample.write_stop = false;
    return sample;
}

void DogMoveCancel() {}

DogMoveSample DogMoveTick(int64_t now_ms) {
    (void)now_ms;
    DogMoveSample sample;
    sample.vx = g_vx;
    sample.vyaw = g_vyaw;
    sample.write_stop = false;
    return sample;
}
