#include "ble_remote_control.h"
#include "rig_host.h"
#include "rig_module.h"
#include "rig_py.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

float vx = 0;
float vyaw = 0;
int control_mode = 0;
uint16_t motor_speed = 0;
uint8_t Action_ID = 0;

void Clear_State(uint8_t mode) {
    if (mode == 2) {
        Action_ID = 0;
    }
}

void set_action_loop_flag(uint8_t) {}

extern "C" void ble_remote_send(const uint8_t*, size_t) {}

namespace {

int failures = 0;
std::string out;
int64_t clock_ms = 0;
bool allow_done = false;
bool arm_interrupt = false;
bool in_end = false;
bool suspend_on_script = true;

struct Fake : RigHost {
    int move_calls = 0;
    float moved_vx = 0;
    float moved_yaw = 0;
    int cancel_during = 0;
    float live_vx = 0;
    float live_yaw = 0;
    int laser = 0;
    std::vector<int> laser_at;
    std::vector<int64_t> laser_t;
    int action_calls = 0;
    int action_id = 0;
    bool done = false;
    int angle_calls = 0;
    float angles[5] = {};
    std::vector<std::string> emotions;
    std::vector<std::string> sounds;
    int volume_calls = 0;
    int volume = -1;
    bool camera = true;
    bool photos[3] = {};
    int grabs = 0;
    int shows = 0;
    int previews = 0;
    int net = 0;
    int ble = 0;
    int flash = 0;
    bool suspended = false;
    bool linked = false;
    int waits = 0;

    void Move(float x, float y) override {
        move_calls++;
        moved_vx = x;
        moved_yaw = y;
        live_vx = x;
        live_yaw = y;
    }
    void CancelMove() override {
        if (!in_end) {
            cancel_during++;
        }
        live_vx = 0;
        live_yaw = 0;
    }
    void Settle() override {
        live_vx = 0;
        live_yaw = 0;
        laser = 0;
        emotions.push_back("neutral");
    }
    void Stand() override {}
    void Relax() override {}
    void Reset() override { live_vx = 0; live_yaw = 0; }
    void StartAction(int id) override {
        action_calls++;
        action_id = id;
        done = false;
    }
    bool ActionDone() override { return done; }
    void ShowLoop(bool) override {}
    void SetAngles(float a1, float a2, float a3, float a4, float a5) override {
        angle_calls++;
        angles[0] = a1;
        angles[1] = a2;
        angles[2] = a3;
        angles[3] = a4;
        angles[4] = a5;
    }
    void SetLegs(int, int, int, int, int) override {}
    void ServoSet(int, int) override {}
    void ServoEnable(int, bool) override {}
    void ServoRead(int, int* des, int* fb, int* zero) override {
        *des = 1;
        *fb = 2;
        *zero = 3;
    }
    void Imu(float out_imu[8]) override {
        out_imu[0] = 1;
        out_imu[1] = 2;
        out_imu[2] = 3;
        out_imu[3] = 4;
        out_imu[4] = 5;
        out_imu[5] = 6;
        out_imu[6] = 7;
        out_imu[7] = 8;
    }
    void SetEmotion(const char* name) override { emotions.push_back(name == nullptr ? "" : name); }
    void Play(const char* name) override { sounds.push_back(name == nullptr ? "" : name); }
    void SetVolume(int value) override {
        volume_calls++;
        volume = value;
    }
    void SetLaser(int on) override {
        laser = on;
        laser_at.push_back(on);
        laser_t.push_back(clock_ms);
    }
    int LaserLevel() override { return laser; }
    bool CameraOk() override { return camera; }
    bool Grab(int slot, int*, int*) override {
        grabs++;
        if (slot < 1 || slot > 3) {
            return false;
        }
        photos[slot - 1] = true;
        return true;
    }
    bool HasPhoto(int slot) override { return slot >= 1 && slot <= 3 && photos[slot - 1]; }
    void ShowPhoto(int) override { shows++; }
    void PreviewFrame() override { previews++; }
    void PreviewEnd() override {}
    bool GamepadConnected() override { return !suspended && linked; }
    void Net() override { net++; }
    void Ble() override { ble++; }
    void Flash() override { flash++; }

    void ResetTrace() {
        move_calls = 0;
        moved_vx = 0;
        moved_yaw = 0;
        cancel_during = 0;
        laser = 0;
        laser_at.clear();
        laser_t.clear();
        action_calls = 0;
        action_id = 0;
        done = false;
        angle_calls = 0;
        emotions.clear();
        sounds.clear();
        volume_calls = 0;
        grabs = 0;
        shows = 0;
        previews = 0;
        net = 0;
        ble = 0;
        flash = 0;
        waits = 0;
    }
};

Fake fake;

void WriteOut(const char* data, size_t len, void*) { out.append(data, len); }

void Delay(int64_t ms, void*) {
    clock_ms += ms;
    if (ms <= 0) {
        return;
    }
    fake.waits++;
    if (fake.waits > 500) {
        RigPyInterrupt();
    }
    if (allow_done) {
        fake.done = true;
    }
    if (arm_interrupt) {
        RigPyInterrupt();
    }
}

void OnBegin(void*) { rig_script_begin(); }

void OnEnd(void*) {
    in_end = true;
    rig_script_end();
    in_end = false;
}

void OnRunning(bool running, void*) {
    if (suspend_on_script) {
        fake.suspended = running;
    }
}

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    if (!out.empty()) {
        std::cout << out << "\n";
    }
    failures++;
}

void Exec(const std::string& src, bool done = false, bool interrupt = false) {
    out.clear();
    clock_ms = 0;
    allow_done = done;
    arm_interrupt = interrupt;
    RigPySetClock(nullptr, Delay, nullptr);
    bool ok = RigPySubmit(src.data(), src.size());
    Expect(ok, "submit");
}

bool Has(const std::string& needle) { return out.find(needle) != std::string::npos; }

const char* kCalls[] = {
    "robot.status", "robot.stand", "robot.relax", "robot.reset", "robot.shutdown", "robot.forward",
    "robot.backward", "robot.turn_left", "robot.turn_right", "robot.move", "robot.stop", "robot.wave",
    "robot.naughty", "robot.lookup", "robot.swing", "robot.rolling", "robot.angry", "robot.swimming",
    "robot.pee", "robot.stretch", "robot.bouncing", "robot.shaking", "robot.sit", "robot.scratch",
    "robot.hug", "robot.keep_sit", "robot.start_show", "robot.stop_show", "robot.set_leg_positions",
    "robot.set_angles", "robot.servo.set_pos", "robot.servo.set_all", "robot.servo.enable",
    "robot.servo.read_state", "robot.get_imu_data", "robot.get_pitch", "robot.get_roll", "robot.is_shaking",
    "robot.is_upside_down", "robot.get_pose", "robot.on_pose", "robot.set_pose_threshold",
    "robot.set_fall_threshold", "robot.imu.accel_x", "robot.imu.accel_y", "robot.imu.accel_z",
    "robot.imu.get_tilt_direction", "robot.show_eyes", "robot.show_text", "robot.clear_screen",
    "robot.play_sound", "robot.stop_sound", "robot.set_volume", "robot.beep", "robot.laser_on",
    "robot.laser_off", "robot.laser_toggle", "robot.laser_blink", "robot.take_photo", "robot.show_photo",
    "robot.preview", "robot.button.wait_click", "robot.button.is_pressed", "robot.connect_gamepad",
    "robot.gamepad.connected", "robot.gamepad.button_pressed", "robot.set_gamepad_button_action",
    "robot.speed_up", "robot.speed_down", "robot.robot_type",
};

const char* kBusy = "Script de RIG-Blocks en ejecuci\xc3\xb3n";

}  // namespace

int main() {
    std::cout << std::unitbuf;
    RigPyInit();
    RigPySetOutput(WriteOut, nullptr);
    RigModuleBind(&fake);
    RigModuleRegister();
    RigPySetScriptHooks(OnBegin, OnEnd, nullptr);
    RigModuleSetRunningHook(OnRunning, nullptr);

    std::ifstream doc("docs/RIG-BLOCKS-MAPEO.md");
    std::string map((std::istreambuf_iterator<char>(doc)), std::istreambuf_iterator<char>());
    Expect(doc.good() || !map.empty(), "mapping doc opens");
    for (const char* call : kCalls) {
        RigCallStatus status = rig_call_status(call);
        Expect(status == RigCallStatus::Supported || status == RigCallStatus::Unsupported, call);
        Expect(rig_call_reason(call) != nullptr && rig_call_reason(call)[0] != '\0', "reason");
        Expect(map.find(call) != std::string::npos, "doc row");
    }
    Expect(rig_call_status("robot.inventada()") == RigCallStatus::Unknown, "unknown call");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.forward(80)\n");
    Expect(fake.move_calls == 1, "forward once");
    Expect(fake.moved_vx == static_cast<float>(static_cast<int>(2.2 * kRigScriptSpeedCap)), "forward scale");
    Expect(std::fabs(fake.moved_vx - kRigScriptSpeedCap * 2.2) < 1.0, "forward near cap*2.2");
    Expect(fake.live_vx == 0 && fake.live_yaw == 0 && fake.laser == 0, "script end stops");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.turn_left(50)\n");
    Expect(fake.move_calls == 1, "turn once");
    Expect(fake.moved_vx == 0, "turn vx");
    Expect(fake.moved_yaw == static_cast<float>(static_cast<int>(-2.8 * 50)), "turn sign");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.stop()\n");
    Expect(fake.cancel_during == 1, "stop cancels");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.wave()\n", true, false);
    Expect(fake.action_calls == 1 && fake.action_id == 0x01, "wave id");
    Expect(fake.waits >= 1, "wave waits");
    Expect(!Has("KeyboardInterrupt"), "wave finishes");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.wave(False)\n");
    Expect(fake.action_calls == 1 && fake.waits == 0, "wave no wait");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.wave()\nprint(\"no\")\n", false, true);
    Expect(Has("KeyboardInterrupt"), "wave ctrl-c");
    Expect(!Has("no\r\n"), "wave does not continue");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.set_angles(40, 40, 40, 40, 0)\n");
    Expect(fake.angle_calls == 1 && fake.angles[0] == 40 && fake.angles[4] == 0, "angles");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.set_angles(200, 0, 0, 0, 0)\n");
    Expect(Has("ValueError"), "angles range");
    Expect(fake.angle_calls == 0, "angles do not move");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.show_eyes('happy')\n");
    Expect(!fake.emotions.empty() && fake.emotions[0] == "happy", "eyes");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.show_eyes('no_existe')\n");
    Expect(Has("ValueError"), "eyes missing");
    Expect(fake.emotions.empty() || fake.emotions[0] != "no_existe", "eyes not applied");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.laser_on()\nrobot.laser_off()\nrobot.laser_blink(3, 200, 200)\n");
    Expect(fake.laser == 0, "laser ends off");
    Expect(fake.laser_at.size() >= 8, "laser steps");
    bool blink = false;
    for (size_t i = 0; i + 5 < fake.laser_at.size(); ++i) {
        if (fake.laser_at[i] == 1 && fake.laser_at[i + 1] == 0 && fake.laser_at[i + 2] == 1 &&
            fake.laser_at[i + 3] == 0 && fake.laser_at[i + 4] == 1 && fake.laser_at[i + 5] == 0 &&
            fake.laser_t[i + 1] - fake.laser_t[i] == 200 && fake.laser_t[i + 2] - fake.laser_t[i + 1] == 200) {
            blink = true;
        }
    }
    Expect(blink, "blink timing");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.play_sound('woof')\n");
    Expect(fake.sounds.size() == 1 && fake.sounds[0] == "woof", "woof");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.play_sound('/main.py')\n");
    Expect(Has("ValueError"), "sound path");
    Expect(fake.sounds.empty(), "sound not played");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.set_volume(101)\n");
    Expect(Has("ValueError"), "volume");
    Expect(fake.volume_calls == 0, "volume not set");

    fake.ResetTrace();
    fake.camera = true;
    Exec("from rig import Robot\nrobot = Robot()\nrobot.take_photo(1)\n");
    Expect(fake.photos[0] && fake.grabs == 1, "photo ram");
    Expect(fake.net == 0 && fake.ble == 0 && fake.flash == 0, "photo stays on robot");

    fake.ResetTrace();
    Exec("from rig import Robot\nrobot = Robot()\nrobot.take_photo(4)\n");
    Expect(Has("ValueError"), "photo slot");
    Expect(fake.grabs == 0, "bad slot does not grab");

    fake.ResetTrace();
    fake.camera = false;
    Exec("from rig import Robot\nrobot = Robot()\nrobot.take_photo(1)\nrobot.show_photo(1)\nrobot.preview()\n");
    Expect(Has("OSError: camera no disponible"), "camera missing");
    Expect(fake.grabs == 0 && fake.shows == 0 && fake.previews == 0, "camera calls skipped");
    Expect(fake.net == 0 && fake.ble == 0 && fake.flash == 0, "missing camera stays local");
    fake.camera = true;

    Exec("from rig import Robot\nrobot = Robot()\nrobot.button.wait_click()\n");
    Expect(Has("NotImplementedError: robot.button.wait_click"), "button");

    Exec("from rig import Robot\nrobot = Robot()\nrobot.gamepad.button_pressed('A')\n");
    Expect(Has("NotImplementedError: robot.gamepad.button_pressed"), "pad button");

    suspend_on_script = true;
    fake.linked = true;
    Exec("from rig import Robot\nrobot = Robot()\nprint(robot.gamepad.connected)\n");
    Expect(Has("False\r\n"), "pad suspended");

    suspend_on_script = false;
    fake.suspended = false;
    fake.linked = true;
    Exec("from rig import Robot\nrobot = Robot()\nprint(robot.gamepad.connected)\n");
    Expect(Has("True\r\n"), "pad linked");
    suspend_on_script = true;

    float saved_vx = 7;
    float saved_yaw = 8;
    int saved_mode = 3;
    uint16_t saved_speed = 9;
    rig_script_begin();
    const char* blocked = rig_tool_dog_move(80, 0, 0, 0, &saved_vx, &saved_yaw, &saved_mode, &saved_speed);
    Expect(blocked != nullptr && std::strcmp(blocked, kBusy) == 0, "move blocked text");
    Expect(saved_vx == 7 && saved_yaw == 8, "move blocked values");
    uint8_t saved_action = 4;
    blocked = rig_tool_action(&saved_action, 1);
    Expect(blocked != nullptr && saved_action == 4, "wave blocked");
    int applied = 1;
    blocked = rig_tool_laser(0, &applied);
    Expect(blocked != nullptr && applied == 1, "laser blocked");
    vx = 7;
    uint8_t packet[] = {0x55, 0x00, 0x09, 0x01, 0x30, 0xFF, 0xC6, 0x00, 0xAA};
    ble_remote_on_rx(packet, sizeof(packet));
    Expect(vx == 7, "remote ignored");
    rig_script_end();
    Expect(!rig_script_running(), "script stopped");
    saved_vx = 0;
    blocked = rig_tool_dog_move(80, 0, 0, 0, &saved_vx, &saved_yaw, &saved_mode, &saved_speed);
    Expect(blocked == nullptr, "move free");
    Expect(saved_vx == static_cast<float>(static_cast<int>(2.2 * 80)), "move free scale");
    vx = 0;
    ble_remote_on_rx(packet, sizeof(packet));
    Expect(vx != 0, "remote moves when idle");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
