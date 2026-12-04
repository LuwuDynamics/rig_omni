#include "gamepad_scan.h"
#include "xbox_ble_report.h"

#include <cstring>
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

void PutU16(uint8_t* report, int offset, uint16_t value) {
    report[offset] = (uint8_t)(value & 0xff);
    report[offset + 1] = (uint8_t)((value >> 8) & 0xff);
}

void Center(uint8_t* report) {
    std::memset(report, 0, 16);
    PutU16(report, 0, 32768);
    PutU16(report, 2, 32768);
    PutU16(report, 4, 32768);
    PutU16(report, 6, 32768);
}

struct Body {
    int dog_vx;
    int dog_vyaw;
    int wave;
    int sit;
    int hug;
    int stretch;
    int shaking;
    int reset;
    int stop;
    int laser;
};

void Apply(Body* body, const XboxBleEffect& effect) {
    if (effect.ignored) {
        return;
    }
    body->dog_vx = effect.dog_vx;
    body->dog_vyaw = effect.dog_vyaw;
    if (effect.wave) body->wave++;
    if (effect.sit) body->sit++;
    if (effect.hug) body->hug++;
    if (effect.stretch) body->stretch++;
    if (effect.shaking) body->shaking++;
    if (effect.reset) body->reset++;
    if (effect.stop) body->stop++;
    body->laser = effect.laser;
}

void TestCenter() {
    uint8_t report[16];
    Center(report);
    XboxBleMemory memory{};
    Body body{};
    body.dog_vx = 40;
    body.dog_vyaw = 40;
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.dog_vx == 0 && body.dog_vyaw == 0, "stick at center is 0/0");
}

void TestUpAndLeft() {
    uint8_t report[16];
    XboxBleMemory memory{};
    Center(report);
    PutU16(report, 2, 0);
    XboxBleEffect up = XboxBleReport(&memory, report, 16);
    Expect(up.dog_vx > 0 && up.dog_vyaw == 0, "stick up is positive dog_vx");
    Expect(up.dog_vx == 100, "stick full up is dog_vx 100");

    Center(report);
    PutU16(report, 0, 0);
    XboxBleEffect left = XboxBleReport(&memory, report, 16);
    Expect(left.dog_vyaw > 0 && left.dog_vx == 0, "stick left is positive dog_vyaw");
    Expect(left.dog_vyaw == 100, "stick full left is dog_vyaw 100");
}

void TestDeadzone() {
    uint8_t report[16];
    XboxBleMemory memory{};
    Center(report);
    PutU16(report, 0, (uint16_t)(32768 + 3932));
    PutU16(report, 2, (uint16_t)(32768 - 3932));
    XboxBleEffect inside = XboxBleReport(&memory, report, 16);
    Expect(!inside.ignored && inside.dog_vx == 0 && inside.dog_vyaw == 0,
           "inside the 12 percent deadzone is 0/0");
}

void Hold(const char* name, int offset, uint8_t value, int Body::*counter) {
    uint8_t report[16];
    XboxBleMemory memory{};
    Body body{};
    Center(report);
    report[offset] = value;
    Apply(&body, XboxBleReport(&memory, report, 16));
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.*counter == 1, name);
    Center(report);
    Apply(&body, XboxBleReport(&memory, report, 16));
    report[offset] = value;
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.*counter == 2, name);
}

void TestButtons() {
    Hold("A is Wave once while held", 13, 0x01, &Body::wave);
    Hold("B is Sit once while held", 13, 0x02, &Body::sit);
    Hold("X is Hug once while held", 13, 0x08, &Body::hug);
    Hold("Y is Stretch once while held", 13, 0x10, &Body::stretch);
    Hold("LB is Shaking once while held", 13, 0x40, &Body::shaking);
    Hold("RB is Reset once while held", 13, 0x80, &Body::reset);
}

void TestTriggerAndMenu() {
    uint8_t report[16];
    XboxBleMemory memory{};
    Body body{};
    body.laser = 7;
    Center(report);
    PutU16(report, 10, 512);
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.laser == 1, "RT above half turns the laser on");
    PutU16(report, 10, 511);
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.laser == 0, "RT below half turns the laser off");

    body.dog_vx = 80;
    body.dog_vyaw = 80;
    Center(report);
    PutU16(report, 0, 0);
    report[14] = 0x08;
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.stop == 1 && body.dog_vx == 0 && body.dog_vyaw == 0, "Menu is DETENER");
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.stop == 1, "Menu held does not stop again");
}

void TestShortReport() {
    uint8_t report[16];
    XboxBleMemory memory{};
    Body body{};
    Center(report);
    PutU16(report, 0, 0);
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.dog_vyaw == 100, "left stick is applied before a short report");
    uint8_t junk[4] = {0, 0, 0, 0};
    Apply(&body, XboxBleReport(&memory, junk, 4));
    Apply(&body, XboxBleReport(&memory, nullptr, 16));
    uint8_t bad_id[17];
    bad_id[0] = 0x05;
    std::memcpy(bad_id + 1, report, 16);
    Apply(&body, XboxBleReport(&memory, bad_id, 17));
    Expect(body.dog_vx == 0 && body.dog_vyaw == 100, "short or invalid report does not move");
}

void TestTwoEdges() {
    uint8_t report[16];
    XboxBleMemory memory{};
    Body body{};
    Center(report);
    report[13] = 0x03;
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.wave == 1 && body.sit == 0, "A and B together run Wave first");
    Apply(&body, XboxBleReport(&memory, report, 16));
    Expect(body.wave == 1 && body.sit == 1, "the second button edge is not dropped");
}

void TestScale() {
    int vx = 1;
    int vyaw = 1;
    XboxBleScale(100, 100, &vx, &vyaw);
    Expect(vx == 220 && vyaw == -280, "full stick uses the self.dog.move scale");
    XboxBleScale(0, 0, &vx, &vyaw);
    Expect(vx == 0 && vyaw == 0, "zero stick scales to 0/0");
}

}  // namespace

int main() {
    TestCenter();
    TestUpAndLeft();
    TestDeadzone();
    TestButtons();
    TestTriggerAndMenu();
    TestShortReport();
    TestTwoEdges();
    TestScale();
    Expect(PlanGamepadScan(true, false, false, false, true, true, true) == GamepadScan::kActive,
           "pair starts an active scan while a passive scan is running");
    Expect(PlanGamepadScan(true, false, false, false, false, false, true) == GamepadScan::kPassive,
           "a saved pad with no scan starts a passive scan");
    Expect(PlanGamepadScan(true, false, false, true, false, true, true) == GamepadScan::kNone,
           "a connected pad does not start a scan");
    Expect(EngageGait(true, true), "gait engages when movement starts");
    Expect(!EngageGait(true, false), "a centered stick does not engage gait");
    Expect(!EngageGait(false, true), "an ongoing move does not engage gait again");
    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "xbox_ble_report_test passed\n";
    return 0;
}
