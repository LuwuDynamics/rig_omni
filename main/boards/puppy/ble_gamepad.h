#pragma once

struct GamepadCall {
    bool ok;
    const char* error;
    char name[32];
};

GamepadCall gamepad_pair();
bool gamepad_forget();
void gamepad_remote_set(bool enabled);
bool gamepad_connected();
void gamepad_boot();
void gamepad_on_wifi();
