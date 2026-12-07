#include "dog_move.h"
#include "rig_host.h"
#include "rig_module.h"
#include "rig_py.h"
#include "rig_safety.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

float vx = 0;
float vyaw = 0;
int control_mode = 0;
uint16_t motor_speed = 0;
uint8_t Action_ID = 0;

int clear_calls = 0;

void Clear_State(uint8_t mode) {
    if (mode == 2) {
        clear_calls += 1;
    }
}

void set_action_loop_flag(uint8_t) {}

namespace {

int failures = 0;
std::string out;
std::vector<std::string> logs;
int64_t clock_ms = 0;
int64_t click_at = -1;
bool clicked = false;
bool flag_during = false;
bool running_during = false;
int stop_calls = 0;
int cancel_calls = 0;
int laser_off_calls = 0;
int chat_toggles = 0;
float vx_at_stop = 1;
float vyaw_at_stop = 1;
RigStopTimes stop_times{};

struct Sample {
    int64_t t;
    float x;
    float y;
};

std::vector<Sample> samples;

struct Fake : RigHost {
    int move_calls = 0;
    float moved_vx = 0;
    float moved_yaw = 0;
    int laser = 0;
    bool done = false;

    void Move(float x, float y) override {
        move_calls += 1;
        moved_vx = x;
        moved_yaw = y;
        float out_x = 0;
        float out_y = 0;
        RigSafetyCommandMove(clock_ms, x, y, &out_x, &out_y);
        vx = out_x;
        vyaw = out_y;
    }
    void CancelMove() override {
        DogMoveCancel();
        vx = 0;
        vyaw = 0;
    }
    void Settle() override {
        CancelMove();
        laser = 0;
    }
    void Stand() override {}
    void Relax() override {}
    void Reset() override {}
    void StartAction(int) override { done = false; }
    bool ActionDone() override { return done; }
    void ShowLoop(bool) override {}
    void SetAngles(float, float, float, float, float) override {}
    void SetLegs(int, int, int, int, int) override {}
    void ServoSet(int, int) override {}
    void ServoEnable(int, bool) override {}
    void ServoRead(int, int* des, int* fb, int* zero) override {
        *des = 0;
        *fb = 0;
        *zero = 0;
    }
    void Imu(float out_imu[8]) override {
        for (int n = 0; n < 8; ++n) {
            out_imu[n] = 0;
        }
    }
    void SetEmotion(const char*) override {}
    void Play(const char*) override {}
    void SetVolume(int) override {}
    void SetLaser(int on) override { laser = on; }
    int LaserLevel() override { return laser; }
    bool CameraOk() override { return false; }
    bool Grab(int, int*, int*) override { return false; }
    bool HasPhoto(int) override { return false; }
    void ShowPhoto(int) override {}
    void PreviewFrame() override {}
    void PreviewEnd() override {}
    bool GamepadConnected() override { return false; }
};

Fake fake;

float ScaledVx(double dog) { return static_cast<float>(static_cast<int>(2.2 * dog)); }

float ScaledYaw(double dog) { return static_cast<float>(static_cast<int>(-2.8 * dog)); }

void WriteOut(const char* data, size_t len, void*) { out.append(data, len); }

void WriteLog(const char* line, void*) {
    if (line != nullptr) {
        logs.emplace_back(line);
    }
}

int64_t NowMs(void*) { return clock_ms; }

void DoInterrupt(void*) { RigPyInterrupt(); }

void DoZero(float x, float y, void*) {
    vx = x;
    vyaw = y;
    vx_at_stop = x;
    vyaw_at_stop = y;
}

void DoCancel(void*) {
    cancel_calls += 1;
    DogMoveCancel();
}

void DoClear(void*) { Clear_State(2); }

void DoLaser(void*) {
    laser_off_calls += 1;
    fake.laser = 0;
}

void OnBootClick() {
    if (RigSafetyBootClick(rig_script_running()) == RigBootClick::EmergencyStop) {
        RigStopOps ops;
        ops.now_ms = NowMs;
        ops.interrupt = DoInterrupt;
        ops.set_velocity = DoZero;
        ops.cancel_move = DoCancel;
        ops.clear_state = DoClear;
        ops.laser_off = DoLaser;
        ops.user = nullptr;
        stop_times = RigSafetyEmergencyStop(&ops);
        stop_calls += 1;
        return;
    }
    chat_toggles += 1;
}

void Delay(int64_t ms, void*) {
    if (ms > 0 && !clicked && click_at >= 0 && clock_ms >= click_at && rig_script_running()) {
        clicked = true;
        running_during = rig_script_running();
        OnBootClick();
        flag_during = RigPyInterrupted();
    }
    clock_ms += ms;
    float x = vx;
    float y = vyaw;
    if (RigSafetyPollStop(clock_ms, &x, &y)) {
        vx = x;
        vyaw = y;
    }
    samples.push_back(Sample{clock_ms, vx, vyaw});
}

void OnBegin(void*) { rig_script_begin(); }

void OnEnd(void*) { rig_script_end(); }

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures += 1;
}

bool Has(const std::string& needle) { return out.find(needle) != std::string::npos; }

bool At(int64_t t, float* x) {
    bool found = false;
    for (const Sample& sample : samples) {
        if (sample.t == t) {
            *x = sample.x;
            found = true;
        }
    }
    return found;
}

int ClipLines() {
    int count = 0;
    for (const std::string& line : logs) {
        if (line.rfind("clips ", 0) == 0) {
            count += 1;
        }
    }
    return count;
}

bool LogsAreCountsAndStates(const std::string& script) {
    for (const std::string& line : logs) {
        if (script.find(line) != std::string::npos && line.size() > 12) {
            return false;
        }
        if (line.find("robot.") != std::string::npos || line.find("time.sleep") != std::string::npos ||
            line.find("print") != std::string::npos || line.find("from rig") != std::string::npos) {
            return false;
        }
        bool clips = line.rfind("clips ", 0) == 0;
        bool stop = line == "boot stop";
        bool error = line.rfind("error=", 0) == 0;
        if (!clips && !stop && !error) {
            return false;
        }
    }
    return true;
}

void Exec(const std::string& src) {
    out.clear();
    samples.clear();
    clicked = false;
    flag_during = false;
    running_during = false;
    stop_calls = 0;
    cancel_calls = 0;
    laser_off_calls = 0;
    clear_calls = 0;
    vx_at_stop = 1;
    vyaw_at_stop = 1;
    stop_times = {};
    clock_ms = 0;
    vx = 0;
    vyaw = 0;
    fake.move_calls = 0;
    fake.moved_vx = 0;
    fake.moved_yaw = 0;
    fake.laser = 0;
    fake.done = false;
    DogMoveCancel();
    RigPySetClock(nullptr, Delay, nullptr);
    bool ok = RigPySubmit(src.data(), src.size());
    Expect(ok, "submit");
}

const char* kBoot =
    "from rig import Robot\nimport time\nrobot = Robot()\nrobot.laser_on()\nrobot.forward(40)\ntime.sleep(10)\nprint('after')\n";

const char* kWave =
    "from rig import Robot\nrobot = Robot()\nrobot.laser_on()\nrobot.forward(40)\nrobot.wave()\nprint('after')\n";

}  // namespace

int main() {
    std::cout << std::unitbuf;
    RigPyInit();
    RigPySetOutput(WriteOut, nullptr);
    RigPySetLog(WriteLog, nullptr);
    RigSafetySetLog(WriteLog, nullptr);
    RigModuleBind(&fake);
    RigModuleRegister();
    RigPySetScriptHooks(OnBegin, OnEnd, nullptr);

    chat_toggles = 0;
    stop_calls = 0;
    OnBootClick();
    Expect(!rig_script_running(), "idle");
    Expect(chat_toggles == 1, "click toggles chat");
    Expect(stop_calls == 0, "idle click does not stop");
    Expect(!RigPyInterrupted(), "idle click does not raise ctrl-c");

    std::ifstream board_file("main/boards/puppy/puppy_board.cc");
    std::string board((std::istreambuf_iterator<char>(board_file)), std::istreambuf_iterator<char>());
    Expect(board.find("static constexpr int kLongPressResetMs = 3000;") != std::string::npos, "reset threshold");
    Expect(board.find("press_duration >= kLongPressResetMs") != std::string::npos, "reset compare");
    Expect(board.find("nvs_flash_erase()") != std::string::npos, "nvs erase stays");
    Expect(board.find("RigSafetyBootClick") != std::string::npos, "click uses safety");
    Expect(board.find("RigSafetyEmergencyStop") != std::string::npos, "stop uses safety");
    Expect(board.find("RigSafetyCommandMove") != std::string::npos, "move uses safety");

    logs.clear();
    click_at = -1;
    Exec("from rig import Robot\nrobot = Robot()\nrobot.forward(100)\n");
    RigCommandSpeed last = RigSafetyLastCommand();
    Expect(last.vx == 60 && last.vyaw == 0, "forward 100 arrives as 60");
    Expect(fake.moved_vx == ScaledVx(60), "forward 100 scaled from 60");
    Expect(fake.moved_vx != ScaledVx(100), "forward 100 does not reach vx");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.move(100, 0)\n");
    last = RigSafetyLastCommand();
    Expect(last.vx == 60 && last.vyaw == 0, "move 100 arrives as 60");
    Expect(fake.moved_vx == ScaledVx(60) && fake.moved_yaw == ScaledYaw(0), "move scaled from 60");
    Expect(fake.moved_vx != ScaledVx(100), "move 100 does not reach vx");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.turn_left(100)\n");
    last = RigSafetyLastCommand();
    Expect(last.vx == 0 && last.vyaw == 60, "turn_left 100 arrives as 60");
    Expect(fake.moved_yaw == ScaledYaw(60), "turn scaled from 60");
    Expect(fake.moved_yaw != ScaledYaw(100), "turn 100 does not reach vyaw");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.forward(40)\n");
    last = RigSafetyLastCommand();
    Expect(last.vx == 40 && last.vyaw == 0, "forward 40 stays 40");
    Expect(fake.moved_vx == ScaledVx(40), "forward 40 scale");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.backward(100)\n");
    last = RigSafetyLastCommand();
    Expect(last.vx == -60 && last.vyaw == 0, "backward 100 arrives as -60");
    Expect(fake.moved_vx == ScaledVx(-60), "backward scaled from -60");
    Expect(fake.moved_vx != ScaledVx(-100), "backward 100 does not reach vx");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.move(100, -80)\n");
    last = RigSafetyLastCommand();
    Expect(last.vx == 60 && last.vyaw == -60, "both axes clip");
    Expect(fake.moved_vx == ScaledVx(60) && fake.moved_yaw == ScaledYaw(-60), "both axes scaled");

    logs.clear();
    const char* many =
        "from rig import Robot\nrobot = Robot()\nrobot.forward(100)\nrobot.forward(90)\nrobot.backward(80)\n";
    Exec(many);
    Expect(ClipLines() == 1, "one clip log per script");
    Expect(!logs.empty() && logs[0] == "clips 3", "clip log is the count");
    Expect(LogsAreCountsAndStates(many), "clip log has no script");
    Exec("from rig import Robot\nrobot = Robot()\nrobot.forward(100)\n");
    Expect(ClipLines() == 2, "next script logs its own count");
    Expect(logs.back() == "clips 1", "count resets each script");

    logs.clear();
    const char* under = "from rig import Robot\nrobot = Robot()\nrobot.forward(60)\nrobot.backward(60)\n";
    Exec(under);
    Expect(ClipLines() == 0, "60 is not a clip");
    Expect(LogsAreCountsAndStates(under), "under cap log");

    logs.clear();
    const char* read_cap = "from rig import Robot\nrobot = Robot()\nrobot.speed_cap\n";
    Exec(read_cap);
    Expect(Has("AttributeError"), "script cannot read the cap");
    Expect(LogsAreCountsAndStates(read_cap), "read log has no script");
    const char* write_cap = "from rig import Robot\nrobot = Robot()\nrobot.speed_cap = 100\n";
    Exec(write_cap);
    Expect(Has("SyntaxError"), "script cannot set the cap");

    click_at = -1;
    logs.clear();
    Exec("from rig import Robot\nimport time\nrobot = Robot()\nrobot.forward(40)\ntime.sleep(10)\n");
    float speed = 1;
    Expect(At(9950, &speed) && speed == ScaledVx(40), "still moving at 9.95s");
    Expect(At(10000, &speed) && speed == 0, "stops at 10s");
    Expect(ClipLines() == 0, "40 does not clip");

    Exec("from rig import Robot\nimport time\nrobot = Robot()\nrobot.forward(40)\ntime.sleep(9)\nrobot.forward(40)\ntime.sleep(11)\n");
    Expect(At(10000, &speed) && speed == ScaledVx(40), "renewed still moves at 10s");
    Expect(At(18950, &speed) && speed == ScaledVx(40), "renewed still moves before the new limit");
    Expect(At(19000, &speed) && speed == 0, "renewed stops 10s after the new command");
    Expect(At(20000, &speed) && speed == 0, "stays stopped while the script continues");

    click_at = 500;
    logs.clear();
    chat_toggles = 0;
    Exec(kBoot);
    Expect(running_during, "click while the script runs");
    Expect(flag_during, "ctrl-c flag during sleep");
    Expect(stop_times.flag_ms >= stop_times.event_ms, "flag time ordered");
    Expect(stop_times.flag_ms - stop_times.event_ms <= 200, "flag within 200ms");
    Expect(stop_times.within_budget, "budget");
    Expect(vx_at_stop == 0 && vyaw_at_stop == 0, "velocity zero at the click");
    Expect(cancel_calls == 1, "click cancels the move");
    Expect(clear_calls == 1, "click clears state");
    Expect(laser_off_calls == 1 && fake.laser == 0, "click turns the laser off");
    Expect(chat_toggles == 0, "click does not toggle chat");
    Expect(Has("KeyboardInterrupt"), "sleep ends with KeyboardInterrupt");
    Expect(!Has("after"), "sleep does not continue");
    Expect(At(450, &speed) && speed == ScaledVx(40), "moving before the click");
    Expect(LogsAreCountsAndStates(kBoot), "stop log has no script");
    bool saw_stop = false;
    for (const std::string& line : logs) {
        if (line == "boot stop") {
            saw_stop = true;
        }
    }
    Expect(saw_stop, "stop is logged");

    click_at = 0;
    chat_toggles = 0;
    logs.clear();
    Exec(kWave);
    Expect(running_during, "click during wave");
    Expect(flag_during, "ctrl-c flag during wave");
    Expect(stop_times.flag_ms - stop_times.event_ms <= 200, "wave flag within 200ms");
    Expect(vx_at_stop == 0 && vyaw_at_stop == 0, "wave click zeros velocity");
    Expect(cancel_calls == 1, "wave click cancels");
    Expect(clear_calls == 1, "wave click clears state");
    Expect(laser_off_calls == 1 && fake.laser == 0, "wave click turns the laser off");
    Expect(chat_toggles == 0, "wave click does not toggle chat");
    Expect(Has("KeyboardInterrupt"), "wave ends with KeyboardInterrupt");
    Expect(!Has("after"), "wave does not continue");
    Expect(LogsAreCountsAndStates(kWave), "wave log has no script");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
