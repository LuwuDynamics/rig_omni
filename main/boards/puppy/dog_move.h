#ifndef DOG_MOVE_H
#define DOG_MOVE_H

#include <stdint.h>

struct DogMoveSample {
    float vx;
    float vyaw;
    bool write_stop;
    uint32_t epoch;
};

DogMoveSample DogMoveCommand(int64_t now_ms, float vx, float vyaw, int time_ms);
void DogMoveCancel();
DogMoveSample DogMoveTick(int64_t now_ms);
bool DogMoveWriteStopIfCurrent(uint32_t epoch, float* vx, float* vyaw);

#endif
