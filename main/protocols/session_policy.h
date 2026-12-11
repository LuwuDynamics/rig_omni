#pragma once

#include "device_state.h"

#include <memory>
#include <type_traits>
#include <utility>

class Protocol;

enum class IdleOpenPlace {
    kSkip,
    kOnMainLoop,
    kOffMainLoop,
    kTrackOpen,
    kRearm,
    kWait,
};

enum class ChannelTouch {
    kLeave,
    kProceed,
};

struct IdleOpenInput {
    bool enabled = false;
    bool channel_open = false;
    bool open_in_flight = false;
    DeviceState state = kDeviceStateUnknown;
    bool session_was_open = false;
    int retry_wait = 0;
};

inline IdleOpenPlace PlanIdleOpen(const IdleOpenInput& in) {
    if (!in.enabled || in.open_in_flight) {
        return IdleOpenPlace::kSkip;
    }
    if (in.state != kDeviceStateIdle && in.state != kDeviceStateListening && in.state != kDeviceStateSpeaking) {
        return IdleOpenPlace::kSkip;
    }
    if (in.channel_open) {
        return IdleOpenPlace::kTrackOpen;
    }
    if (in.session_was_open || in.state != kDeviceStateIdle) {
        return IdleOpenPlace::kRearm;
    }
    if (in.retry_wait > 1) {
        return IdleOpenPlace::kWait;
    }
    return IdleOpenPlace::kOffMainLoop;
}

inline ChannelTouch TouchWhileOpeningIdle(bool opening_idle) {
    if (opening_idle) {
        return ChannelTouch::kLeave;
    }
    return ChannelTouch::kProceed;
}

inline bool CallStopLeaves(bool remote_call) {
    return remote_call;
}

inline bool WakeContinuesOnOpenIdle(DeviceState state, bool channel_open) {
    return state == kDeviceStateIdle && channel_open;
}

class Application;

struct PublishedIdleChannel {
    Application* app = nullptr;
    std::shared_ptr<Protocol> owner;
    Protocol* channel = nullptr;
};

template <class T>
inline typename std::enable_if<std::is_same<T, Protocol>::value, PublishedIdleChannel>::type
PublishIdleChannel(Application* app, const std::shared_ptr<T>& channel) {
    PublishedIdleChannel published;
    published.app = app;
    if (channel) {
        published.owner = channel;
        published.channel = channel.get();
    }
    return published;
}

template <class Schedule, class OnMain>
void DeliverIdleOpenOnMain(PublishedIdleChannel published, Schedule schedule, OnMain on_main) {
    schedule([on_main, held = std::move(published)]() mutable { on_main(std::move(held)); });
}

template <class OpenChannel, class Schedule, class OnMain>
void OpenIdleChannelOffMain(PublishedIdleChannel published, OpenChannel open_channel, Schedule schedule,
                            OnMain on_main) {
    Protocol* channel = published.channel;
    bool opened = false;
    if (channel != nullptr) {
        opened = open_channel(channel);
    }
    DeliverIdleOpenOnMain(std::move(published), std::move(schedule), [on_main, opened](PublishedIdleChannel held) {
        on_main(opened, std::move(held));
    });
}
