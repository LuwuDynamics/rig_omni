#include "rig_module.h"

#include "dog_move.h"
#include "rig_host.h"
#include "rig_py.h"
#include "rig_safety.h"

#include <atomic>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {

const char* kBusy = "Script de RIG-Blocks en ejecuci\xc3\xb3n";

enum {
    kWave = 0x01,
    kNaughty = 0x02,
    kLookup = 0x03,
    kSwing = 0x04,
    kRolling = 0x05,
    kAngry = 0x06,
    kSwimming = 0x07,
    kPee = 0x08,
    kStretch = 0x09,
    kBouncing = 0x0A,
    kShaking = 0x0B,
    kSit = 0x0C,
    kScratch = 0x0D,
    kHug = 0x0E,
    kKeepSit = 0x0F
};

enum class Op {
    Unsup,
    Stand,
    Relax,
    Reset,
    Stop,
    Forward,
    Back,
    Left,
    Right,
    Move,
    Action,
    Keep,
    Show,
    Angles,
    Legs,
    ServoPos,
    ServoAll,
    ServoEn,
    ServoRead,
    Imu,
    Pitch,
    Roll,
    Eyes,
    Sound,
    Volume,
    LaserOn,
    LaserOff,
    LaserToggle,
    Blink,
    Take,
    ShowPhoto,
    Preview,
    Connected,
    Accel,
    TypeName
};

struct Spec {
    const char* name;
    const char* type;
    const char* method;
    RigCallStatus status;
    const char* reason;
    Op op;
    int aux;
    bool attr;
};

const char* kNoStatus = "no hay una funcion de estado; el nombre no dice que campos devolver";
const char* kNoPower = "no hay una funcion que apague el robot; reiniciar no es apagarlo";
const char* kNoShake = "el firmware solo publica el IMU crudo, sin detector de sacudida";
const char* kNoPose = "no hay clasificador de postura ni umbral de caida";
const char* kNoTilt = "no hay una etiqueta de direccion de inclinacion";
const char* kNoText = "SetChatMessage y ShowNotification no ponen texto en x, y, color y tamano";
const char* kNoClear = "no hay una llamada que borre la pantalla";
const char* kNoStopSound = "no hay una llamada que pare solo el sonido sin apagar el audio";
const char* kNoBeep = "no hay un sonido llamado beep";
const char* kButton = "durante un script el boton es parada de emergencia, no una API del script";
const char* kPad = "el mando queda suspendido mientras corre un script y no hay API de botones";
const char* kSpeed = "no hay un escalon de velocidad de marcha distinto del argumento de movimiento";

const Spec kSpecs[] = {
    {"robot.status", "Robot", "status", RigCallStatus::Unsupported, kNoStatus, Op::Unsup, 0, false},
    {"robot.stand", "Robot", "stand", RigCallStatus::Supported, "Clear_State(2)", Op::Stand, 0, false},
    {"robot.relax", "Robot", "relax", RigCallStatus::Supported, "EnableAllMotor(0)", Op::Relax, 0, false},
    {"robot.reset", "Robot", "reset", RigCallStatus::Supported, "DogMoveCancel y Clear_State(2)", Op::Reset, 0, false},
    {"robot.shutdown", "Robot", "shutdown", RigCallStatus::Unsupported, kNoPower, Op::Unsup, 0, false},
    {"robot.forward", "Robot", "forward", RigCallStatus::Supported, "SetDogSpeed escala 2.2", Op::Forward, 0, false},
    {"robot.backward", "Robot", "backward", RigCallStatus::Supported, "SetDogSpeed escala 2.2 en negativo", Op::Back, 0, false},
    {"robot.turn_left", "Robot", "turn_left", RigCallStatus::Supported, "SetDogSpeed escala -2.8", Op::Left, 0, false},
    {"robot.turn_right", "Robot", "turn_right", RigCallStatus::Supported, "SetDogSpeed escala -2.8 con vyaw negativo", Op::Right, 0, false},
    {"robot.move", "Robot", "move", RigCallStatus::Supported, "SetDogSpeed", Op::Move, 0, false},
    {"robot.stop", "Robot", "stop", RigCallStatus::Supported, "DogMoveCancel", Op::Stop, 0, false},
    {"robot.wave", "Robot", "wave", RigCallStatus::Supported, "Wave_ID y ACTION_DONE", Op::Action, kWave, false},
    {"robot.naughty", "Robot", "naughty", RigCallStatus::Supported, "Naughty_ID y ACTION_DONE", Op::Action, kNaughty, false},
    {"robot.lookup", "Robot", "lookup", RigCallStatus::Supported, "Lookup_ID y ACTION_DONE", Op::Action, kLookup, false},
    {"robot.swing", "Robot", "swing", RigCallStatus::Supported, "Swing_ID y ACTION_DONE", Op::Action, kSwing, false},
    {"robot.rolling", "Robot", "rolling", RigCallStatus::Supported, "Rolling_ID y ACTION_DONE", Op::Action, kRolling, false},
    {"robot.angry", "Robot", "angry", RigCallStatus::Supported, "Angry_ID y ACTION_DONE", Op::Action, kAngry, false},
    {"robot.swimming", "Robot", "swimming", RigCallStatus::Supported, "Swimming_ID y ACTION_DONE", Op::Action, kSwimming, false},
    {"robot.pee", "Robot", "pee", RigCallStatus::Supported, "Pee_ID y ACTION_DONE", Op::Action, kPee, false},
    {"robot.stretch", "Robot", "stretch", RigCallStatus::Supported, "Stretch_ID y ACTION_DONE", Op::Action, kStretch, false},
    {"robot.bouncing", "Robot", "bouncing", RigCallStatus::Supported, "Bouncing_ID y ACTION_DONE", Op::Action, kBouncing, false},
    {"robot.shaking", "Robot", "shaking", RigCallStatus::Supported, "Shaking_ID y ACTION_DONE", Op::Action, kShaking, false},
    {"robot.sit", "Robot", "sit", RigCallStatus::Supported, "Sit_ID y ACTION_DONE", Op::Action, kSit, false},
    {"robot.scratch", "Robot", "scratch", RigCallStatus::Supported, "Scratch_ID y ACTION_DONE", Op::Action, kScratch, false},
    {"robot.hug", "Robot", "hug", RigCallStatus::Supported, "Hug_ID y ACTION_DONE", Op::Action, kHug, false},
    {"robot.keep_sit", "Robot", "keep_sit", RigCallStatus::Supported, "Keep_Sit_ID", Op::Keep, kKeepSit, false},
    {"robot.start_show", "Robot", "start_show", RigCallStatus::Supported, "set_action_loop_flag(1)", Op::Show, 1, false},
    {"robot.stop_show", "Robot", "stop_show", RigCallStatus::Supported, "set_action_loop_flag(0)", Op::Show, 0, false},
    {"robot.set_leg_positions", "Robot", "set_leg_positions", RigCallStatus::Supported, "set_motor_pos", Op::Legs, 0, false},
    {"robot.set_angles", "Robot", "set_angles", RigCallStatus::Supported, "set_motor_angle", Op::Angles, 0, false},
    {"robot.servo.set_pos", "Servo", "set_pos", RigCallStatus::Supported, "set_motor_pos de un eje", Op::ServoPos, 0, false},
    {"robot.servo.set_all", "Servo", "set_all", RigCallStatus::Supported, "set_motor_pos", Op::ServoAll, 0, false},
    {"robot.servo.enable", "Servo", "enable", RigCallStatus::Supported, "EnableMotor", Op::ServoEn, 0, false},
    {"robot.servo.read_state", "Servo", "read_state", RigCallStatus::Supported, "ReadMotorState", Op::ServoRead, 0, false},
    {"robot.get_imu_data", "Robot", "get_imu_data", RigCallStatus::Supported, "roll pitch yaw accel", Op::Imu, 0, false},
    {"robot.get_pitch", "Robot", "get_pitch", RigCallStatus::Supported, "pitch", Op::Pitch, 0, false},
    {"robot.get_roll", "Robot", "get_roll", RigCallStatus::Supported, "roll", Op::Roll, 0, false},
    {"robot.is_shaking", "Robot", "is_shaking", RigCallStatus::Unsupported, kNoShake, Op::Unsup, 0, false},
    {"robot.is_upside_down", "Robot", "is_upside_down", RigCallStatus::Unsupported, kNoPose, Op::Unsup, 0, false},
    {"robot.get_pose", "Robot", "get_pose", RigCallStatus::Unsupported, kNoPose, Op::Unsup, 0, false},
    {"robot.on_pose", "Robot", "on_pose", RigCallStatus::Unsupported, kNoPose, Op::Unsup, 0, false},
    {"robot.set_pose_threshold", "Robot", "set_pose_threshold", RigCallStatus::Unsupported, kNoPose, Op::Unsup, 0, false},
    {"robot.set_fall_threshold", "Robot", "set_fall_threshold", RigCallStatus::Unsupported, kNoPose, Op::Unsup, 0, false},
    {"robot.imu.accel_x", "Imu", "accel_x", RigCallStatus::Supported, "accel_x", Op::Accel, 3, true},
    {"robot.imu.accel_y", "Imu", "accel_y", RigCallStatus::Supported, "accel_y", Op::Accel, 4, true},
    {"robot.imu.accel_z", "Imu", "accel_z", RigCallStatus::Supported, "accel_z", Op::Accel, 5, true},
    {"robot.imu.get_tilt_direction", "Imu", "get_tilt_direction", RigCallStatus::Unsupported, kNoTilt, Op::Unsup, 0, false},
    {"robot.show_eyes", "Robot", "show_eyes", RigCallStatus::Supported, "SetEmotion", Op::Eyes, 0, false},
    {"robot.show_text", "Robot", "show_text", RigCallStatus::Unsupported, kNoText, Op::Unsup, 0, false},
    {"robot.clear_screen", "Robot", "clear_screen", RigCallStatus::Unsupported, kNoClear, Op::Unsup, 0, false},
    {"robot.play_sound", "Robot", "play_sound", RigCallStatus::Supported, "PlaySound", Op::Sound, 0, false},
    {"robot.stop_sound", "Robot", "stop_sound", RigCallStatus::Unsupported, kNoStopSound, Op::Unsup, 0, false},
    {"robot.set_volume", "Robot", "set_volume", RigCallStatus::Supported, "SetOutputVolume", Op::Volume, 0, false},
    {"robot.beep", "Robot", "beep", RigCallStatus::Unsupported, kNoBeep, Op::Unsup, 0, false},
    {"robot.laser_on", "Robot", "laser_on", RigCallStatus::Supported, "ControlLaser On", Op::LaserOn, 0, false},
    {"robot.laser_off", "Robot", "laser_off", RigCallStatus::Supported, "ControlLaser Off", Op::LaserOff, 0, false},
    {"robot.laser_toggle", "Robot", "laser_toggle", RigCallStatus::Supported, "ControlLaser", Op::LaserToggle, 0, false},
    {"robot.laser_blink", "Robot", "laser_blink", RigCallStatus::Supported, "ControlLaser en secuencia", Op::Blink, 0, false},
    {"robot.take_photo", "Robot", "take_photo", RigCallStatus::Supported, "copia RGB565 en RAM", Op::Take, 0, false},
    {"robot.show_photo", "Robot", "show_photo", RigCallStatus::Supported, "SetPreviewRgb565", Op::ShowPhoto, 0, false},
    {"robot.preview", "Robot", "preview", RigCallStatus::Supported, "Capture en la pantalla", Op::Preview, 0, false},
    {"robot.button.wait_click", "Button", "wait_click", RigCallStatus::Unsupported, kButton, Op::Unsup, 0, false},
    {"robot.button.is_pressed", "Button", "is_pressed", RigCallStatus::Unsupported, kButton, Op::Unsup, 0, true},
    {"robot.connect_gamepad", "Robot", "connect_gamepad", RigCallStatus::Unsupported, kPad, Op::Unsup, 0, false},
    {"robot.gamepad.connected", "Gamepad", "connected", RigCallStatus::Supported, "false si el mando esta suspendido", Op::Connected, 0, true},
    {"robot.gamepad.button_pressed", "Gamepad", "button_pressed", RigCallStatus::Unsupported, kPad, Op::Unsup, 0, false},
    {"robot.set_gamepad_button_action", "Robot", "set_gamepad_button_action", RigCallStatus::Unsupported, kPad, Op::Unsup, 0, false},
    {"robot.speed_up", "Robot", "speed_up", RigCallStatus::Unsupported, kSpeed, Op::Unsup, 0, false},
    {"robot.speed_down", "Robot", "speed_down", RigCallStatus::Unsupported, kSpeed, Op::Unsup, 0, false},
    {"robot.robot_type", "Robot", "robot_type", RigCallStatus::Supported, "puppy", Op::TypeName, 0, true},
};

const char* kEmotions[] = {
    "angry", "calibration", "confident", "confused", "cool", "crying", "delicious", "embarrassed",
    "happy", "icon_speaker_zzz", "kiss", "laughing", "launch", "listen", "loving", "neutral",
    "nvs_reset", "relaxed", "remote_mode", "sad", "scanning", "shocked", "silly", "sleepy",
    "surprised", "thinking", "wificonfig_domestic", "wificonfig_overseas", "winking",
};

const char* kSounds[] = {
    "activation", "activation_error", "calibration_enter", "calibration_exit", "close_aec", "connect_error",
    "connecting", "enter_remote", "exclamation", "exit_remote", "hi", "low_battery", "message_send",
    "open_aec", "over", "pain", "popup", "success", "upgrade", "vibration", "welcome", "wifi_success",
    "wificonfig", "woof",
};

RigHost* g_host = nullptr;
std::atomic<int> g_running{0};
void (*g_hook)(bool, void*) = nullptr;
void* g_hook_user = nullptr;
bool g_registered = false;
char g_tag_robot;
char g_tag_servo;
char g_tag_imu;
char g_tag_button;
char g_tag_pad;

std::string Norm(const char* call) {
    if (call == nullptr) {
        return std::string();
    }
    std::string s(call);
    if (s.size() >= 2 && s[s.size() - 2] == '(' && s[s.size() - 1] == ')') {
        s.resize(s.size() - 2);
    }
    return s;
}

const Spec* Find(const std::string& name) {
    for (size_t n = 0; n < sizeof(kSpecs) / sizeof(kSpecs[0]); ++n) {
        if (name == kSpecs[n].name) {
            return &kSpecs[n];
        }
    }
    return nullptr;
}

bool Listed(const char* value, const char** table, size_t count) {
    if (value == nullptr) {
        return false;
    }
    for (size_t n = 0; n < count; ++n) {
        if (std::strcmp(value, table[n]) == 0) {
            return true;
        }
    }
    return false;
}

int CountPos() {
    int n = 0;
    for (int i = 0; i < RigPyArgc(); ++i) {
        const char* key = RigPyArgKey(i);
        if (key == nullptr || key[0] == '\0') {
            n++;
        }
    }
    return n;
}

bool KnownKeys(std::initializer_list<const char*> names) {
    for (int i = 0; i < RigPyArgc(); ++i) {
        const char* key = RigPyArgKey(i);
        if (key == nullptr || key[0] == '\0') {
            continue;
        }
        bool found = false;
        for (const char* name : names) {
            if (std::strcmp(key, name) == 0) {
                found = true;
            }
        }
        if (!found) {
            RigPyRaise("TypeError", "unexpected keyword");
            return false;
        }
    }
    return true;
}

bool ReadNum(int pos, const char* key, bool has_default, double fallback, double* out) {
    int pos_idx = -1;
    int key_idx = -1;
    int seen = 0;
    for (int i = 0; i < RigPyArgc(); ++i) {
        const char* arg_key = RigPyArgKey(i);
        if (arg_key != nullptr && arg_key[0] != '\0') {
            if (key != nullptr && std::strcmp(arg_key, key) == 0) {
                key_idx = i;
            }
        } else {
            if (seen == pos) {
                pos_idx = i;
            }
            seen++;
        }
    }
    if (pos_idx >= 0 && key_idx >= 0) {
        RigPyRaise("TypeError", "multiple values");
        return false;
    }
    int idx = key_idx >= 0 ? key_idx : pos_idx;
    if (idx < 0) {
        if (!has_default) {
            RigPyRaise("TypeError", "missing argument");
            return false;
        }
        *out = fallback;
        return true;
    }
    int kind = RigPyArgKind(idx);
    if (kind == kRigPyBool) {
        *out = RigPyArgBool(idx) ? 1.0 : 0.0;
        return true;
    }
    if (kind != kRigPyInt && kind != kRigPyFloat) {
        RigPyRaise("TypeError", "number expected");
        return false;
    }
    *out = RigPyArgFloat(idx);
    return true;
}

bool ReadStr(int pos, const char* key, const char** out, size_t* len) {
    int pos_idx = -1;
    int key_idx = -1;
    int seen = 0;
    for (int i = 0; i < RigPyArgc(); ++i) {
        const char* arg_key = RigPyArgKey(i);
        if (arg_key != nullptr && arg_key[0] != '\0') {
            if (key != nullptr && std::strcmp(arg_key, key) == 0) {
                key_idx = i;
            }
        } else if (seen++ == pos) {
            pos_idx = i;
        }
    }
    if (pos_idx >= 0 && key_idx >= 0) {
        RigPyRaise("TypeError", "multiple values");
        return false;
    }
    int idx = key_idx >= 0 ? key_idx : pos_idx;
    if (idx < 0) {
        RigPyRaise("TypeError", "missing argument");
        return false;
    }
    if (RigPyArgKind(idx) != kRigPyStr) {
        RigPyRaise("TypeError", "str expected");
        return false;
    }
    *out = RigPyArgStr(idx, len);
    return true;
}

bool HostOk() {
    if (g_host == nullptr) {
        RigPyRaise("OSError", "robot no disponible");
        return false;
    }
    return true;
}

bool SpeedOk(double value) {
    if (value < -100.0 || value > 100.0) {
        RigPyRaise("ValueError", "fuera de rango");
        return false;
    }
    return true;
}

float ScaleVx(double dog) {
    return static_cast<float>(static_cast<int>(2.2 * dog));
}

float ScaleYaw(double dog) {
    return static_cast<float>(static_cast<int>(-2.8 * dog));
}

void WaitDone() {
    while (g_host != nullptr && !g_host->ActionDone()) {
        RigPyWaitMs(20);
        if (RigPyInterrupted()) {
            return;
        }
    }
}

bool SlotOf(double raw, int* slot) {
    if (raw != static_cast<int>(raw) || raw < 1.0 || raw > 3.0) {
        RigPyRaise("ValueError", "ranura");
        return false;
    }
    *slot = static_cast<int>(raw);
    return true;
}

bool CameraOrRaise() {
    if (!g_host->CameraOk()) {
        RigPyRaise("OSError", "camera no disponible");
        return false;
    }
    return true;
}

void Dispatch(void* user) {
    const Spec* spec = static_cast<const Spec*>(user);
    if (spec->status == RigCallStatus::Unsupported) {
        RigPyRaise("NotImplementedError", spec->name);
        return;
    }
    if (!HostOk()) {
        return;
    }
    if (spec->op == Op::Stand) {
        g_host->Stand();
        return;
    }
    if (spec->op == Op::Relax) {
        g_host->Relax();
        return;
    }
    if (spec->op == Op::Reset) {
        g_host->Reset();
        return;
    }
    if (spec->op == Op::Stop) {
        g_host->CancelMove();
        return;
    }
    if (spec->op == Op::Forward || spec->op == Op::Back || spec->op == Op::Left || spec->op == Op::Right) {
        if (CountPos() > 1 || !KnownKeys({"speed"})) {
            return;
        }
        double speed = 100;
        if (!ReadNum(0, "speed", true, 100, &speed) || !SpeedOk(speed)) {
            return;
        }
        speed = RigSafetyClipAxis(speed);
        if (spec->op == Op::Forward) {
            RigSafetyNoteCommand(speed, 0);
            g_host->Move(ScaleVx(speed), 0);
        } else if (spec->op == Op::Back) {
            RigSafetyNoteCommand(-speed, 0);
            g_host->Move(ScaleVx(-speed), 0);
        } else if (spec->op == Op::Left) {
            RigSafetyNoteCommand(0, speed);
            g_host->Move(0, ScaleYaw(speed));
        } else {
            RigSafetyNoteCommand(0, -speed);
            g_host->Move(0, ScaleYaw(-speed));
        }
        return;
    }
    if (spec->op == Op::Move) {
        if (CountPos() > 2 || !KnownKeys({"vx", "vyaw"})) {
            return;
        }
        double vx = 0;
        double vyaw = 0;
        if (!ReadNum(0, "vx", true, 0, &vx) || !ReadNum(1, "vyaw", true, 0, &vyaw)) {
            return;
        }
        if (!SpeedOk(vx) || !SpeedOk(vyaw)) {
            return;
        }
        vx = RigSafetyClipAxis(vx);
        vyaw = RigSafetyClipAxis(vyaw);
        RigSafetyNoteCommand(vx, vyaw);
        g_host->Move(ScaleVx(vx), ScaleYaw(vyaw));
        return;
    }
    if (spec->op == Op::Action || spec->op == Op::Keep) {
        bool wait = spec->op == Op::Action;
        if (spec->op == Op::Action) {
            if (CountPos() > 1 || !KnownKeys({"wait"})) {
                return;
            }
            double flag = 1;
            if (!ReadNum(0, "wait", true, 1, &flag)) {
                return;
            }
            wait = flag != 0;
        } else if (CountPos() > 0 || !KnownKeys({})) {
            return;
        }
        g_host->StartAction(spec->aux);
        if (wait) {
            WaitDone();
        }
        return;
    }
    if (spec->op == Op::Show) {
        g_host->ShowLoop(spec->aux != 0);
        return;
    }
    if (spec->op == Op::Angles) {
        if (CountPos() > 5 || !KnownKeys({"a1", "a2", "a3", "a4", "a5"})) {
            return;
        }
        double a[5];
        const char* keys[] = {"a1", "a2", "a3", "a4", "a5"};
        for (int n = 0; n < 5; ++n) {
            if (!ReadNum(n, keys[n], false, 0, &a[n])) {
                return;
            }
        }
        double limit = 135;
        for (int n = 0; n < 5; ++n) {
            if (n == 4) {
                limit = 30;
            }
            if (a[n] < -limit || a[n] > limit) {
                RigPyRaise("ValueError", "fuera de rango");
                return;
            }
        }
        g_host->SetAngles(static_cast<float>(a[0]), static_cast<float>(a[1]), static_cast<float>(a[2]),
                          static_cast<float>(a[3]), static_cast<float>(a[4]));
        return;
    }
    if (spec->op == Op::Legs) {
        if (CountPos() > 5 || !KnownKeys({"p1", "p2", "p3", "p4", "p5"})) {
            return;
        }
        double p[5];
        const char* keys[] = {"p1", "p2", "p3", "p4", "p5"};
        for (int n = 0; n < 5; ++n) {
            if (!ReadNum(n, keys[n], false, 0, &p[n])) {
                return;
            }
        }
        g_host->SetLegs(static_cast<int>(p[0]), static_cast<int>(p[1]), static_cast<int>(p[2]),
                        static_cast<int>(p[3]), static_cast<int>(p[4]));
        return;
    }
    if (spec->op == Op::ServoPos || spec->op == Op::ServoEn) {
        if (CountPos() > 2 || !KnownKeys(spec->op == Op::ServoPos ? std::initializer_list<const char*>{"id", "pos"}
                                                                    : std::initializer_list<const char*>{"id", "on"})) {
            return;
        }
        double id = 0;
        double second = 0;
        const char* second_key = spec->op == Op::ServoPos ? "pos" : "on";
        if (!ReadNum(0, "id", false, 0, &id) || !ReadNum(1, second_key, false, 0, &second)) {
            return;
        }
        int servo = static_cast<int>(id);
        if (id != servo || servo < 1 || servo > 5) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        if (spec->op == Op::ServoPos) {
            g_host->ServoSet(servo, static_cast<int>(second));
        } else {
            g_host->ServoEnable(servo, second != 0);
        }
        return;
    }
    if (spec->op == Op::ServoAll) {
        if (CountPos() != 1 || !KnownKeys({})) {
            return;
        }
        if (RigPyArgKind(0) != kRigPyList || RigPyArgListLen(0) != 5) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        int p[5];
        for (int n = 0; n < 5; ++n) {
            p[n] = static_cast<int>(RigPyArgListInt(0, n));
        }
        g_host->SetLegs(p[0], p[1], p[2], p[3], p[4]);
        return;
    }
    if (spec->op == Op::ServoRead) {
        double id = 0;
        if (CountPos() > 1 || !KnownKeys({"id"}) || !ReadNum(0, "id", false, 0, &id)) {
            return;
        }
        int servo = static_cast<int>(id);
        if (id != servo || servo < 1 || servo > 5) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        int des = 0;
        int fb = 0;
        int zero = 0;
        g_host->ServoRead(servo, &des, &fb, &zero);
        RigPyReturnDict();
        RigPyDictSetInt("des", des);
        RigPyDictSetInt("fb", fb);
        RigPyDictSetInt("zero", zero);
        return;
    }
    if (spec->op == Op::Imu || spec->op == Op::Pitch || spec->op == Op::Roll || spec->op == Op::Accel) {
        float imu[8] = {};
        g_host->Imu(imu);
        if (spec->op == Op::Pitch) {
            RigPyReturnFloat(imu[1]);
        } else if (spec->op == Op::Roll) {
            RigPyReturnFloat(imu[0]);
        } else if (spec->op == Op::Accel) {
            RigPyReturnFloat(imu[spec->aux]);
        } else {
            const char* keys[] = {"roll", "pitch", "yaw", "accel_x", "accel_y", "accel_z", "pit_gyro", "dq"};
            RigPyReturnDict();
            for (int n = 0; n < 8; ++n) {
                RigPyDictSetFloat(keys[n], imu[n]);
            }
        }
        return;
    }
    if (spec->op == Op::Eyes) {
        if (CountPos() > 1 || !KnownKeys({"emotion"})) {
            return;
        }
        const char* name = "neutral";
        size_t len = 7;
        if (CountPos() == 1 || RigPyArgc() > 0) {
            if (!ReadStr(0, "emotion", &name, &len)) {
                return;
            }
        }
        if (!Listed(name, kEmotions, sizeof(kEmotions) / sizeof(kEmotions[0]))) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        g_host->SetEmotion(name);
        return;
    }
    if (spec->op == Op::Sound) {
        if (CountPos() > 2 || !KnownKeys({"name", "wait"})) {
            return;
        }
        const char* name = nullptr;
        size_t len = 0;
        if (!ReadStr(0, "name", &name, &len)) {
            return;
        }
        double wait = 0;
        if (!ReadNum(1, "wait", true, 0, &wait)) {
            return;
        }
        if (name == nullptr || std::strchr(name, '/') != nullptr || std::strchr(name, '\\') != nullptr ||
            std::strchr(name, '.') != nullptr || !Listed(name, kSounds, sizeof(kSounds) / sizeof(kSounds[0]))) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        g_host->Play(name);
        (void)wait;
        return;
    }
    if (spec->op == Op::Volume) {
        double vol = 0;
        if (CountPos() > 1 || !KnownKeys({"vol"}) || !ReadNum(0, "vol", false, 0, &vol)) {
            return;
        }
        if (vol != static_cast<int>(vol) || vol < 0 || vol > 100) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        g_host->SetVolume(static_cast<int>(vol));
        return;
    }
    if (spec->op == Op::LaserOn) {
        g_host->SetLaser(1);
        return;
    }
    if (spec->op == Op::LaserOff) {
        g_host->SetLaser(0);
        return;
    }
    if (spec->op == Op::LaserToggle) {
        g_host->SetLaser(g_host->LaserLevel() ? 0 : 1);
        return;
    }
    if (spec->op == Op::Blink) {
        if (CountPos() > 3 || !KnownKeys({"times", "on_ms", "off_ms"})) {
            return;
        }
        double times = 3;
        double on_ms = 200;
        double off_ms = 200;
        if (!ReadNum(0, "times", true, 3, &times) || !ReadNum(1, "on_ms", true, 200, &on_ms) ||
            !ReadNum(2, "off_ms", true, 200, &off_ms)) {
            return;
        }
        if (times < 0 || on_ms < 0 || off_ms < 0) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        int n = static_cast<int>(times);
        for (int i = 0; i < n; ++i) {
            g_host->SetLaser(1);
            RigPyWaitMs(static_cast<int64_t>(on_ms));
            if (RigPyInterrupted()) {
                return;
            }
            g_host->SetLaser(0);
            RigPyWaitMs(static_cast<int64_t>(off_ms));
            if (RigPyInterrupted()) {
                return;
            }
        }
        g_host->SetLaser(0);
        return;
    }
    if (spec->op == Op::Take || spec->op == Op::ShowPhoto) {
        if (!CameraOrRaise()) {
            return;
        }
        const char* key = "slot";
        if (CountPos() > 1 || !KnownKeys({key})) {
            return;
        }
        double slot_raw = 1;
        if (!ReadNum(0, "slot", true, 1, &slot_raw)) {
            return;
        }
        int slot = 0;
        if (!SlotOf(slot_raw, &slot)) {
            return;
        }
        if (spec->op == Op::Take) {
            int width = 0;
            int height = 0;
            if (!g_host->Grab(slot, &width, &height)) {
                RigPyRaise("OSError", "camera no disponible");
            }
            return;
        }
        if (!g_host->HasPhoto(slot)) {
            RigPyRaise("ValueError", "ranura");
            return;
        }
        g_host->ShowPhoto(slot);
        return;
    }
    if (spec->op == Op::Preview) {
        if (!CameraOrRaise()) {
            return;
        }
        if (CountPos() > 2 || !KnownKeys({"duration_s", "fps"})) {
            return;
        }
        double duration = 5;
        double fps = 10;
        if (!ReadNum(0, "duration_s", true, 5, &duration) || !ReadNum(1, "fps", true, 10, &fps)) {
            return;
        }
        if (duration < 0 || fps < 1) {
            RigPyRaise("ValueError", "fuera de rango");
            return;
        }
        if (duration > 30) {
            duration = 30;
        }
        int frames = static_cast<int>(duration * fps);
        int step = static_cast<int>(1000.0 / fps);
        if (step < 1) {
            step = 1;
        }
        for (int i = 0; i < frames; ++i) {
            g_host->PreviewFrame();
            RigPyWaitMs(step);
            if (RigPyInterrupted()) {
                g_host->PreviewEnd();
                return;
            }
        }
        g_host->PreviewEnd();
        return;
    }
    if (spec->op == Op::Connected) {
        RigPyReturnBool(g_host->GamepadConnected());
        return;
    }
    if (spec->op == Op::TypeName) {
        RigPyReturnStr("puppy", 5);
    }
}

void RobotCtor(void*) {
    if (CountPos() > 1 || !KnownKeys({"auto_start"})) {
        return;
    }
    double auto_start = 1;
    if (!ReadNum(0, "auto_start", true, 1, &auto_start)) {
        return;
    }
    (void)auto_start;
    RigPyReturnObject(&g_tag_robot, "Robot");
}

void AttrServo(void*) {
    RigPyReturnObject(&g_tag_servo, "Servo");
}

void AttrImu(void*) {
    RigPyReturnObject(&g_tag_imu, "Imu");
}

void AttrButton(void*) {
    RigPyReturnObject(&g_tag_button, "Button");
}

void AttrPad(void*) {
    RigPyReturnObject(&g_tag_pad, "Gamepad");
}

const char* Gate(int* applied) {
    if (g_running.load() != 0) {
        return kBusy;
    }
    if (applied != nullptr) {
        *applied = 1;
    }
    return nullptr;
}

}  // namespace

void RigModuleBind(RigHost* host) {
    g_host = host;
}

void RigModuleSetRunningHook(void (*fn)(bool running, void* user), void* user) {
    g_hook = fn;
    g_hook_user = user;
}

bool rig_script_running() {
    return g_running.load() != 0;
}

void rig_script_begin() {
    if (g_running.load() != 0) {
        return;
    }
    RigSafetyOnScriptBegin();
    g_running.store(1);
    if (g_hook != nullptr) {
        g_hook(true, g_hook_user);
    }
}

void rig_script_end() {
    if (g_running.load() == 0) {
        return;
    }
    if (g_host != nullptr) {
        g_host->Settle();
    }
    RigSafetyOnScriptEnd();
    g_running.store(0);
    if (g_hook != nullptr) {
        g_hook(false, g_hook_user);
    }
}

RigCallStatus rig_call_status(const char* call) {
    const Spec* spec = Find(Norm(call));
    if (spec == nullptr) {
        return RigCallStatus::Unknown;
    }
    return spec->status;
}

const char* rig_call_reason(const char* call) {
    const Spec* spec = Find(Norm(call));
    if (spec == nullptr) {
        return "llamada desconocida";
    }
    return spec->reason;
}

const char* rig_blocks_message() {
    return g_running.load() != 0 ? kBusy : nullptr;
}

const char* rig_tool_dog_move(int dog_vx, int dog_vyaw, int time_ms, int64_t now_ms, float* vx, float* vyaw,
                              int* control_mode, uint16_t* motor_speed) {
    if (g_running.load() != 0) {
        return kBusy;
    }
    if (control_mode != nullptr) {
        *control_mode = 0;
    }
    if (motor_speed != nullptr) {
        *motor_speed = 0;
    }
    DogMoveSample sample = DogMoveCommand(now_ms, static_cast<float>(static_cast<int>(2.2 * dog_vx)),
                                          static_cast<float>(static_cast<int>(-2.8 * dog_vyaw)), time_ms);
    if (vx != nullptr) {
        *vx = sample.vx;
    }
    if (vyaw != nullptr) {
        *vyaw = sample.vyaw;
    }
    return nullptr;
}

const char* rig_tool_action(uint8_t* action_id, uint8_t id) {
    if (g_running.load() != 0) {
        return kBusy;
    }
    if (action_id != nullptr) {
        *action_id = id;
    }
    return nullptr;
}

const char* rig_tool_laser(int mode, int* applied) {
    if (g_running.load() != 0) {
        return kBusy;
    }
    if (applied != nullptr) {
        *applied = mode;
    }
    return nullptr;
}

const char* rig_tool_gate(int* applied) {
    return Gate(applied);
}

void RigModuleRegister() {
    if (g_registered) {
        return;
    }
    g_registered = true;
    RigPyRegisterFn("rig", "Robot", RobotCtor, nullptr);
    RigPyRegisterAttr("Robot", "servo", AttrServo, nullptr);
    RigPyRegisterAttr("Robot", "imu", AttrImu, nullptr);
    RigPyRegisterAttr("Robot", "button", AttrButton, nullptr);
    RigPyRegisterAttr("Robot", "gamepad", AttrPad, nullptr);
    for (size_t n = 0; n < sizeof(kSpecs) / sizeof(kSpecs[0]); ++n) {
        const Spec* spec = &kSpecs[n];
        if (spec->attr) {
            RigPyRegisterAttr(spec->type, spec->method, Dispatch, const_cast<Spec*>(spec));
        } else {
            RigPyRegisterMethod(spec->type, spec->method, Dispatch, const_cast<Spec*>(spec));
        }
    }
}
