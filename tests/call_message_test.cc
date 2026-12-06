#include "call_message.h"
#include "session_policy.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>

#include <windows.h>

namespace {

int failures = 0;

void Expect(BridgeControl actual, BridgeControl expected, const char* name) {
    if (actual == expected) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

std::string ReadOpened(std::ifstream& in) {
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string ReadRepoFile(const char* path) {
    std::ifstream direct(path);
    if (direct) {
        return ReadOpened(direct);
    }
    char exe[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return {};
    }
    std::string dir(exe, n);
    const auto slash = dir.find_last_of("\\/");
    if (slash == std::string::npos) {
        return {};
    }
    dir.resize(slash);
    std::ifstream from_exe(dir + "\\..\\..\\" + path);
    if (!from_exe) {
        return {};
    }
    return ReadOpened(from_exe);
}

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

}  // namespace

int main() {
    Expect(ClassifyBridgeControl("call", "start"), BridgeControl::kCallStart, "call state start");
    Expect(ClassifyBridgeControl("call", "stop"), BridgeControl::kCallStop, "call state stop");
    Expect(ClassifyBridgeControl("call", "pause"), BridgeControl::kIgnore, "call state invalid");
    Expect(ClassifyBridgeControl("call", nullptr), BridgeControl::kIgnore, "call without state");
    Expect(ClassifyBridgeControl("keepalive", nullptr), BridgeControl::kKeepalive, "keepalive");

    IdleOpenInput due;
    due.enabled = true;
    due.state = kDeviceStateIdle;
    Expect(PlanIdleOpen(due) == IdleOpenPlace::kOffMainLoop, "idle retry opens off the main loop");
    IdleOpenInput inflight = due;
    inflight.open_in_flight = true;
    Expect(PlanIdleOpen(inflight) == IdleOpenPlace::kSkip, "an open already running is not started again");
    IdleOpenInput open_channel = due;
    open_channel.channel_open = true;
    Expect(PlanIdleOpen(open_channel) == IdleOpenPlace::kTrackOpen, "an open channel is tracked");
    IdleOpenInput was_open = due;
    was_open.session_was_open = true;
    Expect(PlanIdleOpen(was_open) == IdleOpenPlace::kRearm, "a dropped session rearms the retry");
    IdleOpenInput waiting = due;
    waiting.retry_wait = 5;
    Expect(PlanIdleOpen(waiting) == IdleOpenPlace::kWait, "a retry wait above one tick waits");
    IdleOpenInput last_wait = due;
    last_wait.retry_wait = 1;
    Expect(PlanIdleOpen(last_wait) == IdleOpenPlace::kOffMainLoop, "the last retry tick opens off the main loop");
    IdleOpenInput listening = due;
    listening.state = kDeviceStateListening;
    Expect(PlanIdleOpen(listening) == IdleOpenPlace::kRearm, "listening without a channel rearms");
    IdleOpenInput connecting = due;
    connecting.state = kDeviceStateConnecting;
    Expect(PlanIdleOpen(connecting) == IdleOpenPlace::kSkip, "connecting does not start an idle open");
    Expect(TouchWhileOpeningIdle(true) == ChannelTouch::kLeave, "chat leaves while idle open holds the channel");
    Expect(TouchWhileOpeningIdle(false) == ChannelTouch::kProceed, "chat proceeds when no idle open is running");
    Expect(!CallStopLeaves(false), "call stop leaves a local conversation alone");
    Expect(CallStopLeaves(true), "call stop leaves a remote call");
    Expect(WakeContinuesOnOpenIdle(kDeviceStateIdle, true), "wake word continues when idle already has a channel");
    Expect(!WakeContinuesOnOpenIdle(kDeviceStateListening, true), "listening does not use the idle channel path");

    auto published = PublishIdleChannel(reinterpret_cast<Application*>(static_cast<uintptr_t>(1)),
                                        reinterpret_cast<Protocol*>(static_cast<uintptr_t>(2)));
    Expect(published.app == reinterpret_cast<Application*>(static_cast<uintptr_t>(1)) &&
               published.channel == reinterpret_cast<Protocol*>(static_cast<uintptr_t>(2)),
           "idle open publishes the channel captured on the main loop");
    auto absent = PublishIdleChannel(published.app, nullptr);
    Expect(absent.channel == nullptr, "idle open without a protocol publishes an empty channel");

    struct IdleOwnerProbe {
        int* alive = nullptr;
        explicit IdleOwnerProbe(int* alive) : alive(alive) { *alive += 1; }
        ~IdleOwnerProbe() { *alive -= 1; }
    };
    int alive = 0;
    {
        auto owned = std::make_shared<IdleOwnerProbe>(&alive);
        auto held = PublishIdleChannel(published.app, reinterpret_cast<Protocol*>(owned.get()));
        (void)held;
        owned.reset();
        Expect(alive > 0, "the idle open keeps the protocol after its owner drops it");
    }

    const std::string application = ReadRepoFile("main/application.cc");
    const auto task = application.find("void Application::IdleOpenTask");
    const auto schedule = application.find("Schedule(", task == std::string::npos ? 0 : task);
    const std::string prefix = task == std::string::npos || schedule == std::string::npos
                                   ? std::string()
                                   : application.substr(task, schedule - task);
    Expect(!application.empty() && prefix.find("OpenAudioChannel") != std::string::npos &&
               prefix.find("protocol_") == std::string::npos,
           "IdleOpenTask opens the published channel and does not read protocol_");
    Expect(!application.empty() && application.find("PublishIdleChannel(") != std::string::npos,
           "MaintainIdleSession publishes the channel before the idle open task");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
