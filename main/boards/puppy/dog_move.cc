#include "dog_move.h"

#include <atomic>

namespace {

struct Plan {
    float vx;
    float vyaw;
    int64_t expire_at;
    bool timed;
    uint32_t epoch;
};

std::atomic_flag gate = ATOMIC_FLAG_INIT;
Plan plan{};

class Gate {
public:
    Gate() {
        while (gate.test_and_set(std::memory_order_acquire)) {
        }
    }
    ~Gate() { gate.clear(std::memory_order_release); }
};

DogMoveSample SampleOf(const Plan& current, bool write_stop) {
    DogMoveSample sample;
    sample.vx = current.vx;
    sample.vyaw = current.vyaw;
    sample.write_stop = write_stop;
    sample.epoch = current.epoch;
    return sample;
}

}  // namespace

DogMoveSample DogMoveCommand(int64_t now_ms, float vx, float vyaw, int time_ms) {
    Gate lock;
    plan.epoch += 1;
    if (vx == 0.0f && vyaw == 0.0f) {
        plan.vx = 0.0f;
        plan.vyaw = 0.0f;
        plan.expire_at = 0;
        plan.timed = false;
        return SampleOf(plan, false);
    }
    plan.vx = vx;
    plan.vyaw = vyaw;
    if (time_ms > 0) {
        plan.timed = true;
        plan.expire_at = now_ms + static_cast<int64_t>(time_ms);
    } else {
        plan.timed = false;
        plan.expire_at = 0;
    }
    return SampleOf(plan, false);
}

void DogMoveCancel() {
    Gate lock;
    plan.epoch += 1;
    plan.vx = 0.0f;
    plan.vyaw = 0.0f;
    plan.expire_at = 0;
    plan.timed = false;
}

DogMoveSample DogMoveTick(int64_t now_ms) {
    Gate lock;
    if (plan.timed && now_ms >= plan.expire_at) {
        plan.epoch += 1;
        plan.vx = 0.0f;
        plan.vyaw = 0.0f;
        plan.expire_at = 0;
        plan.timed = false;
        return SampleOf(plan, true);
    }
    return SampleOf(plan, false);
}

bool DogMoveWriteStopIfCurrent(uint32_t epoch, float* vx, float* vyaw) {
    Gate lock;
    if (plan.epoch != epoch || plan.timed || plan.vx != 0.0f || plan.vyaw != 0.0f) {
        return false;
    }
    *vx = 0.0f;
    *vyaw = 0.0f;
    return true;
}
