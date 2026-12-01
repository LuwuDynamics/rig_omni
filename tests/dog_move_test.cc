#include "dog_move.h"

#include <iostream>

namespace {

int failures = 0;

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

bool Moving(const DogMoveSample& sample, float vx, float vyaw) {
    return sample.vx == vx && sample.vyaw == vyaw && !sample.write_stop;
}

bool Stopped(const DogMoveSample& sample, bool write_stop) {
    return sample.vx == 0.0f && sample.vyaw == 0.0f && sample.write_stop == write_stop;
}

void TestTimedMoveStopsAtDeadline() {
    DogMoveCancel();
    DogMoveCommand(0, 22.0f, -28.0f, 300);
    Expect(Moving(DogMoveTick(0), 22.0f, -28.0f), "time 300 is moving at t=0");
    Expect(Moving(DogMoveTick(299), 22.0f, -28.0f), "time 300 is still moving at t=299");
    Expect(Stopped(DogMoveTick(300), true), "time 300 stops at t=300");
    Expect(Stopped(DogMoveTick(500), false), "a later tick does not stop again");
}

void TestZeroTimeHolds() {
    DogMoveCancel();
    DogMoveCommand(0, 22.0f, -14.0f, 0);
    Expect(Moving(DogMoveTick(10000), 22.0f, -14.0f), "time 0 with speed is still moving at t=10000");
}

void TestZeroSpeedStopsNow() {
    DogMoveCancel();
    DogMoveCommand(0, 22.0f, -14.0f, 0);
    DogMoveCommand(10, 0.0f, 0.0f, 0);
    Expect(Stopped(DogMoveTick(10), false), "time 0 and 0/0 stops immediately");
    Expect(Stopped(DogMoveTick(10000), false), "a 0/0 stop is still stopped at t=10000");

    DogMoveCommand(0, 22.0f, 0.0f, 8000);
    DogMoveCommand(20, 0.0f, 0.0f, 4000);
    Expect(Stopped(DogMoveTick(20), false), "0/0 with a nonzero time stops immediately");
    Expect(Stopped(DogMoveTick(4020), false), "the stop time does not fire later");
}

void TestReplaceCancelsPreviousDeadline() {
    DogMoveCancel();
    DogMoveCommand(0, 10.0f, 0.0f, 5000);
    DogMoveCommand(100, 20.0f, 4.0f, 1000);
    Expect(Moving(DogMoveTick(1099), 20.0f, 4.0f), "move B is still moving before its own deadline");
    Expect(Stopped(DogMoveTick(1100), true), "move B stops on its own deadline");

    DogMoveCommand(0, 10.0f, 1.0f, 8000);
    DogMoveCommand(50, 0.0f, 0.0f, 0);
    Expect(Stopped(DogMoveTick(50), false), "a stop replaces move A");
    Expect(Stopped(DogMoveTick(8000), false), "move A does not resume after a stop");

    DogMoveCommand(0, 10.0f, 1.0f, 8000);
    DogMoveCancel();
    Expect(Stopped(DogMoveTick(100), false), "reset clears the current speed");
    Expect(Stopped(DogMoveTick(8000), false), "move A does not resume after reset");

    DogMoveCommand(0, 10.0f, 0.0f, 8000);
    DogMoveCommand(100, 7.0f, 3.0f, 0);
    Expect(Moving(DogMoveTick(8000), 7.0f, 3.0f), "move A does not cut a later hold");
}

}  // namespace

int main() {
    TestTimedMoveStopsAtDeadline();
    TestZeroTimeHolds();
    TestZeroSpeedStopsNow();
    TestReplaceCancelsPreviousDeadline();

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "dog_move_test passed\n";
    return 0;
}
