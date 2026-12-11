#include "call_message.h"

#include <functional>
#include <iostream>
#include <memory>
#include <type_traits>
#include <utility>

class Protocol {
public:
    explicit Protocol(int* alive) : alive_(alive) { *alive_ += 1; }
    ~Protocol() { *alive_ -= 1; }

private:
    int* alive_;
};

#include "session_policy.h"

template <class T>
struct CanPublish {
    template <class U, class = decltype(PublishIdleChannel(static_cast<Application*>(nullptr),
                                                           std::declval<const std::shared_ptr<U>&>()))>
    static std::true_type test(int);
    template <class>
    static std::false_type test(...);
    static constexpr bool value = decltype(test<T>(0))::value;
};

struct OtherChannel {};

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

    auto app = reinterpret_cast<Application*>(static_cast<uintptr_t>(1));
    int alive = 0;
    {
        auto owned = std::make_shared<Protocol>(&alive);
        Protocol* raw = owned.get();
        auto published = PublishIdleChannel(app, owned);
        auto scheduled = published;
        Expect(published.app == app && published.channel == raw,
               "idle open publishes the channel captured on the main loop");
        owned.reset();
        Expect(alive > 0 && published.channel == raw,
               "the idle open keeps the protocol after its owner drops it");
        published = {};
        Expect(alive > 0 && scheduled.channel == raw,
               "clearing the published channel leaves the scheduled copy alive");
        std::function<void()> queued;
        int alive_at_schedule = -1;
        DeliverIdleOpenOnMain(
            std::move(scheduled),
            [&](auto callback) {
                alive_at_schedule = alive;
                queued = std::move(callback);
            },
            [&](PublishedIdleChannel held) {
                Expect(held.channel == raw && alive > 0, "the schedule callback receives the live protocol");
            });
        Expect(!scheduled.owner && alive_at_schedule > 0 && alive > 0,
               "the task leaves the protocol inside the callback schedule stores");
        queued();
        Expect(alive == 0, "the schedule callback releases the protocol when it finishes");
    }
    {
        auto owned = std::make_shared<Protocol>(&alive);
        Protocol* raw = owned.get();
        auto published = PublishIdleChannel(app, owned);
        owned.reset();
        std::function<void()> queued;
        int open_calls = 0;
        bool opened_seen = false;
        OpenIdleChannelOffMain(
            published,
            [&](Protocol* channel) {
                open_calls++;
                Expect(channel == raw, "idle open calls open on the published protocol");
                return true;
            },
            [&](auto callback) { queued = std::move(callback); },
            [&](bool opened, PublishedIdleChannel held) {
                opened_seen = opened;
                Expect(held.app == app && held.owner && held.owner.get() == raw && alive > 0,
                       "idle open hands the published owner to the main callback");
            });
        Expect(open_calls == 1 && published.owner && published.owner.get() == raw,
               "idle open keeps the caller's copy and opens the published protocol once");
        published = {};
        Expect(alive > 0, "the queued callback keeps the protocol after the caller drops it");
        queued();
        Expect(opened_seen, "idle open reports the open result on main");
        Expect(alive == 0, "the idle-open callback releases the protocol when it finishes");
    }
    {
        int open_calls = 0;
        std::function<void()> queued;
        OpenIdleChannelOffMain(
            PublishIdleChannel(app, std::shared_ptr<Protocol>{}),
            [&](Protocol*) {
                open_calls++;
                return true;
            },
            [&](auto callback) { queued = std::move(callback); },
            [&](bool opened, PublishedIdleChannel held) {
                Expect(!opened && held.channel == nullptr && !held.owner,
                       "idle open with no protocol delivers an empty channel");
            });
        Expect(open_calls == 0, "idle open does not call open without a protocol");
        queued();
    }
    std::shared_ptr<Protocol> none;
    auto absent = PublishIdleChannel(app, none);
    Expect(absent.channel == nullptr, "idle open without a protocol publishes an empty channel");
    Expect(CanPublish<Protocol>::value && !CanPublish<OtherChannel>::value,
           "publish accepts a protocol and rejects another type");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
