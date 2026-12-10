#include "application.h"
#include "board.h"
#include "display.h"
#include "system_info.h"
#include "audio_codec.h"
#include "mqtt_protocol.h"
#include "websocket_protocol.h"
#include "assets/lang_config.h"
#include "mcp_server.h"
#include "assets.h"
#include "settings.h"
#include "ota_policy.h"
#include "session_policy.h"
#include "speaker_palette.h"

#include <cstring>
#include <esp_log.h>
#include <cJSON.h>
#include <driver/gpio.h>
#include <arpa/inet.h>
#include <nvs_flash.h>
#include <font_awesome.h>

#define TAG "Application"

namespace {
PublishedIdleChannel idle_open_channel;
}

#if CONFIG_BOARD_TYPE_TARS
// TARS carries its own cloned voice pack.  Keep the common locale prompts for
// every other board, but never fall back to zh-CN prompts in a TARS build.
#define BOARD_SOUND(TARS_SUFFIX, DEFAULT_SUFFIX) Lang::Sounds::OGG_TARS_##TARS_SUFFIX()
#else
#define BOARD_SOUND(TARS_SUFFIX, DEFAULT_SUFFIX) Lang::Sounds::OGG_##DEFAULT_SUFFIX()
#endif


PowerSaveLevel Application::GetUserPowerSaveLevel() {
    Settings settings("wifi", false);
    std::string mode = settings.GetString("power_mode", "low_power");
    if (mode == "performance") {
        return PowerSaveLevel::PERFORMANCE;
    } else if (mode == "balanced") {
        return PowerSaveLevel::BALANCED;
    }
    return PowerSaveLevel::LOW_POWER;
}


Application::Application() {
    event_group_ = xEventGroupCreate();

    // AEC 模式：优先从 NVS 读取用户设置，否则使用编译时默认值
    {
        AecMode compile_default = kAecOff;
#if CONFIG_USE_DEVICE_AEC && CONFIG_USE_SERVER_AEC
#error "CONFIG_USE_DEVICE_AEC and CONFIG_USE_SERVER_AEC cannot be enabled at the same time"
#elif CONFIG_USE_DEVICE_AEC
        compile_default = kAecOnDeviceSide;
#elif CONFIG_USE_SERVER_AEC
        compile_default = kAecOnServerSide;
#endif
        Settings settings("audio", false);
        int saved_mode = settings.GetInt("aec_mode", -1);
        if (saved_mode >= kAecOff && saved_mode <= kAecOnServerSide) {
            aec_mode_ = static_cast<AecMode>(saved_mode);
        } else {
            aec_mode_ = compile_default;
        }
        ESP_LOGI(TAG, "AEC mode: %d (0=off, 1=device, 2=server)", aec_mode_);
    }

    esp_timer_create_args_t clock_timer_args = {
        .callback = [](void* arg) {
            Application* app = (Application*)arg;
            xEventGroupSetBits(app->event_group_, MAIN_EVENT_CLOCK_TICK);
        },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "clock_timer",
        .skip_unhandled_events = true
    };
    esp_timer_create(&clock_timer_args, &clock_timer_handle_);
}

Application::~Application() {
    if (clock_timer_handle_ != nullptr) {
        esp_timer_stop(clock_timer_handle_);
        esp_timer_delete(clock_timer_handle_);
    }
    vEventGroupDelete(event_group_);
}

bool Application::SetDeviceState(DeviceState state) {
    return state_machine_.TransitionTo(state);
}

void Application::Initialize() {
    auto& board = Board::GetInstance();
    SetDeviceState(kDeviceStateStarting);

    // Setup the display
    auto display = board.GetDisplay();
    display->SetupUI();
    
    // 提前加载 assets 资源，确保后续图片和语音显示正常
    auto& assets = Assets::GetInstance();
    if (assets.partition_valid()) {
        assets.Apply();
        ESP_LOGI(TAG, "Assets loaded during startup");
    }
    
    // Print board name/version info
    //display->SetChatMessage("system", SystemInfo::GetUserAgent().c_str());

    // Setup the audio service
    auto codec = board.GetAudioCodec();
    audio_service_.Initialize(codec);
    audio_service_.Start();
    
    // 调用板级启动回调（可执行开机动画和音效）
    board.OnStartup();

    // 检查舵机标定状态（在资源加载后、WiFi连接前）
    board.CheckCalibration(display, audio_service_);

    AudioServiceCallbacks callbacks;
    callbacks.on_send_queue_available = [this]() {
        xEventGroupSetBits(event_group_, MAIN_EVENT_SEND_AUDIO);
    };
    callbacks.on_wake_word_detected = [this](const std::string& wake_word) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_WAKE_WORD_DETECTED);
    };
    callbacks.on_vad_change = [this](bool speaking) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_VAD_CHANGE);
    };
    audio_service_.SetCallbacks(callbacks);

    // Add state change listeners
    state_machine_.AddStateChangeListener([this](DeviceState old_state, DeviceState new_state) {
        xEventGroupSetBits(event_group_, MAIN_EVENT_STATE_CHANGED);
    });

    // Start the clock timer to update the status bar
    esp_timer_start_periodic(clock_timer_handle_, 1000000);

    // Add MCP common tools (only once during initialization)
    auto& mcp_server = McpServer::GetInstance();
    mcp_server.AddCommonTools();
    mcp_server.AddUserOnlyTools();

    // Set network event callback for UI updates and network state handling
    board.SetNetworkEventCallback([this](NetworkEvent event, const std::string& data) {
        auto display = Board::GetInstance().GetDisplay();
        
        switch (event) {
            case NetworkEvent::Scanning:
                display->ShowNotification(Lang::Strings::SCANNING_WIFI(), 30000);
                xEventGroupSetBits(event_group_, MAIN_EVENT_NETWORK_DISCONNECTED);
                break;
            case NetworkEvent::Connecting: {
                if (data.empty()) {
                    // Cellular network - registering without carrier info yet
                    display->SetStatus(Lang::Strings::REGISTERING_NETWORK());
                } else {
                    // WiFi or cellular with carrier info
                    std::string msg = Lang::Strings::CONNECT_TO();
                    msg += data;
                    msg += "...";
                    display->ShowNotification(msg.c_str(), 30000);
                }
                break;
            }
            case NetworkEvent::Connected: {
                std::string msg = Lang::Strings::CONNECTED_TO();
                msg += data;
                display->ShowNotification(msg.c_str(), 30000);
                xEventGroupSetBits(event_group_, MAIN_EVENT_NETWORK_CONNECTED);
                break;
            }
            case NetworkEvent::Disconnected:
                xEventGroupSetBits(event_group_, MAIN_EVENT_NETWORK_DISCONNECTED);
                break;
            case NetworkEvent::WifiConfigModeEnter:
                // WiFi config mode enter is handled by WifiBoard internally
                break;
            case NetworkEvent::WifiConfigModeExit:
                // WiFi config mode exit is handled by WifiBoard internally
                break;
            // Cellular modem specific events
            case NetworkEvent::ModemDetecting:
                display->SetStatus(Lang::Strings::DETECTING_MODULE());
                break;
            case NetworkEvent::ModemErrorNoSim:
                Alert(Lang::Strings::ERROR(), Lang::Strings::PIN_ERROR(), "triangle_exclamation", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
                break;
            case NetworkEvent::ModemErrorRegDenied:
                Alert(Lang::Strings::ERROR(), Lang::Strings::REG_ERROR(), "triangle_exclamation", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
                break;
            case NetworkEvent::ModemErrorInitFailed:
                Alert(Lang::Strings::ERROR(), Lang::Strings::MODEM_INIT_ERROR(), "triangle_exclamation", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
                break;
            case NetworkEvent::ModemErrorTimeout:
                display->SetStatus(Lang::Strings::REGISTERING_NETWORK());
                break;
        }
    });

    // Start network asynchronously
    board.StartNetwork();

    // Update the status bar immediately to show the network state
    display->UpdateStatusBar(true);
}

void Application::Run() {
    // Set the priority of the main task to 10
    vTaskPrioritySet(nullptr, 10);

    const EventBits_t ALL_EVENTS = 
        MAIN_EVENT_SCHEDULE |
        MAIN_EVENT_SEND_AUDIO |
        MAIN_EVENT_WAKE_WORD_DETECTED |
        MAIN_EVENT_VAD_CHANGE |
        MAIN_EVENT_CLOCK_TICK |
        MAIN_EVENT_ERROR |
        MAIN_EVENT_NETWORK_CONNECTED |
        MAIN_EVENT_NETWORK_DISCONNECTED |
        MAIN_EVENT_TOGGLE_CHAT |
        MAIN_EVENT_START_LISTENING |
        MAIN_EVENT_STOP_LISTENING |
        MAIN_EVENT_ACTIVATION_DONE |
        MAIN_EVENT_STATE_CHANGED;

    while (true) {
        auto bits = xEventGroupWaitBits(event_group_, ALL_EVENTS, pdTRUE, pdFALSE, portMAX_DELAY);

        if (bits & MAIN_EVENT_ERROR) {
            remote_call_ = false;
            SetDeviceState(kDeviceStateIdle);
            Alert(Lang::Strings::ERROR(), last_error_message_.c_str(), "circle_xmark", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
        }

        if (bits & MAIN_EVENT_NETWORK_CONNECTED) {
            HandleNetworkConnectedEvent();
        }

        if (bits & MAIN_EVENT_NETWORK_DISCONNECTED) {
            HandleNetworkDisconnectedEvent();
        }

        if (bits & MAIN_EVENT_ACTIVATION_DONE) {
            HandleActivationDoneEvent();
        }

        if (bits & MAIN_EVENT_STATE_CHANGED) {
            HandleStateChangedEvent();
        }

        if (bits & MAIN_EVENT_TOGGLE_CHAT) {
            HandleToggleChatEvent();
        }

        if (bits & MAIN_EVENT_START_LISTENING) {
            HandleStartListeningEvent();
        }

        if (bits & MAIN_EVENT_STOP_LISTENING) {
            HandleStopListeningEvent();
        }

        if (bits & MAIN_EVENT_SEND_AUDIO) {
            while (auto packet = audio_service_.PopPacketFromSendQueue()) {
                if (protocol_ && !protocol_->SendAudio(std::move(packet))) {
                    break;
                }
            }
        }

        if (bits & MAIN_EVENT_WAKE_WORD_DETECTED) {
            HandleWakeWordDetectedEvent();
        }

        // VAD 声控激光剑已关闭，仅保留 MCP 手动控制
        // if (bits & MAIN_EVENT_VAD_CHANGE) {
        //     if (GetDeviceState() == kDeviceStateListening) {
        //         Board::GetInstance().SetLaser(audio_service_.IsVoiceDetected());
        //     }
        // }

        if (bits & MAIN_EVENT_SCHEDULE) {
            std::unique_lock<std::mutex> lock(mutex_);
            auto tasks = std::move(main_tasks_);
            lock.unlock();
            for (auto& task : tasks) {
                task();
            }
        }

        if (bits & MAIN_EVENT_CLOCK_TICK) {
            clock_ticks_++;
            auto display = Board::GetInstance().GetDisplay();
            display->UpdateStatusBar();
        
            // Print debug info every 10 seconds
            if (clock_ticks_ % 10 == 0) {
                SystemInfo::PrintHeapStats();
            }
            MaintainIdleSession();
        }
    }
}

void Application::HandleNetworkConnectedEvent() {
    ESP_LOGI(TAG, "Network connected");
    network_up_ = true;
    session_retry_wait_ = 0;
    auto state = GetDeviceState();

    if (state == kDeviceStateStarting || state == kDeviceStateWifiConfiguring) {
        // Network is ready, start activation
        SetDeviceState(kDeviceStateActivating);
        if (activation_task_handle_ != nullptr) {
            ESP_LOGW(TAG, "Activation task already running");
            return;
        }

        xTaskCreate([](void* arg) {
            Application* app = static_cast<Application*>(arg);
            app->ActivationTask();
            app->activation_task_handle_ = nullptr;
            vTaskDelete(NULL);
        }, "activation", 4096 * 2, this, 2, &activation_task_handle_);
    }

    // Update the status bar immediately to show the network state
    auto display = Board::GetInstance().GetDisplay();
    display->UpdateStatusBar(true);
}

void Application::HandleNetworkDisconnectedEvent() {
    network_up_ = false;
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        auto display = Board::GetInstance().GetDisplay();
        display->UpdateStatusBar(true);
        return;
    }
    auto state = GetDeviceState();
    bool close_channel = state == kDeviceStateConnecting || state == kDeviceStateListening ||
                         state == kDeviceStateSpeaking;
#if CONFIG_BOARD_TYPE_PUPPY
    if (protocol_ && state == kDeviceStateIdle && protocol_->IsAudioChannelOpened()) {
        close_channel = true;
    }
#endif
    if (protocol_ && close_channel) {
        ESP_LOGI(TAG, "Closing audio channel due to network disconnection");
        protocol_->CloseAudioChannel();
    }

    // Update the status bar immediately to show the network state
    auto display = Board::GetInstance().GetDisplay();
    display->UpdateStatusBar(true);
}

void Application::HandleActivationDoneEvent() {
    ESP_LOGI(TAG, "Activation done");

    SystemInfo::PrintHeapStats();
    SetDeviceState(kDeviceStateIdle);

    has_server_time_ = ota_->HasServerTime();

    auto display = Board::GetInstance().GetDisplay();
    std::string message = std::string(Lang::Strings::VERSION()) + ota_->GetCurrentVersion();
    display->ShowNotification(message.c_str());
    display->SetChatMessage("system", "");

    // Release OTA object after activation is complete
    ota_.reset();
    auto& board = Board::GetInstance();
    board.SetPowerSaveLevel(GetUserPowerSaveLevel());
    board.OnInitializationComplete();  // 通知板级初始化完成

    Schedule([this]() {
        // Play the success sound to indicate the device is ready
        audio_service_.PlaySound(Board::GetInstance().GetSuccessSound());
    });
}

void Application::ActivationTask() {
    // Create OTA object for activation process
    ota_ = std::make_unique<Ota>();

    // Check for new assets version
    CheckAssetsVersion();

    // Check for new firmware version
    CheckNewVersion();

    // Initialize the protocol
    InitializeProtocol();

    // Signal completion to main loop
    xEventGroupSetBits(event_group_, MAIN_EVENT_ACTIVATION_DONE);
}

void Application::CheckAssetsVersion() {
    // Only allow CheckAssetsVersion to be called once
    if (assets_version_checked_) {
        return;
    }
    assets_version_checked_ = true;

    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    auto& assets = Assets::GetInstance();

    if (!assets.partition_valid()) {
        ESP_LOGW(TAG, "Assets partition is disabled for board %s", BOARD_NAME);
        return;
    }
    
    Settings settings("assets", true);
    // Check if there is a new assets need to be downloaded
    std::string download_url = settings.GetString("download_url");

    if (!download_url.empty()) {
        settings.EraseKey("download_url");

        char message[256];
        snprintf(message, sizeof(message), Lang::Strings::FOUND_NEW_ASSETS(), download_url.c_str());
        Alert(Lang::Strings::LOADING_ASSETS(), message, "cloud_arrow_down", BOARD_SOUND(UPGRADE, UPGRADE));
        
        // Wait for the audio service to be idle for 3 seconds
        vTaskDelay(pdMS_TO_TICKS(3000));
        SetDeviceState(kDeviceStateUpgrading);
        board.SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
        display->SetChatMessage("system", Lang::Strings::PLEASE_WAIT());

        bool success = assets.Download(download_url, [this, display](int progress, size_t speed) -> void {
            char buffer[32];
            snprintf(buffer, sizeof(buffer), "%d%% %uKB/s", progress, speed / 1024);
            Schedule([display, message = std::string(buffer)]() {
                display->SetChatMessage("system", message.c_str());
            });
        });

        board.SetPowerSaveLevel(GetUserPowerSaveLevel());
        vTaskDelay(pdMS_TO_TICKS(1000));

        if (!success) {
            Alert(Lang::Strings::ERROR(), Lang::Strings::DOWNLOAD_ASSETS_FAILED(), "circle_xmark", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
            vTaskDelay(pdMS_TO_TICKS(2000));
            SetDeviceState(kDeviceStateActivating);
            return;
        }
    }

    // Apply assets
    assets.Apply();
    display->SetChatMessage("system", "");
    display->SetEmotion("happy");
}

void Application::CheckNewVersion() {
    const int MAX_RETRY = 10;
    int retry_count = 0;
    int retry_delay = 10; // Initial retry delay in seconds

    auto& board = Board::GetInstance();
    while (true) {
        auto display = board.GetDisplay();
        display->SetStatus(Lang::Strings::CHECKING_NEW_VERSION());

        esp_err_t err = ota_->CheckVersion();
        if (err != ESP_OK) {
            retry_count++;
            if (retry_count >= MAX_RETRY) {
                ESP_LOGE(TAG, "Too many retries, exit version check");
                return;
            }

            char error_message[128];
            snprintf(error_message, sizeof(error_message), "code=%d, url=%s", err, ota_->GetCheckVersionUrl().c_str());
            char buffer[256];
            snprintf(buffer, sizeof(buffer), Lang::Strings::CHECK_NEW_VERSION_FAILED(), retry_delay, error_message);
            Alert(Lang::Strings::ERROR(), buffer, "cloud_slash", BOARD_SOUND(EXCLAMATION, EXCLAMATION));

            ESP_LOGW(TAG, "Check new version failed, retry in %d seconds (%d/%d)", retry_delay, retry_count, MAX_RETRY);
            for (int i = 0; i < retry_delay; i++) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                if (GetDeviceState() == kDeviceStateIdle) {
                    break;
                }
            }
            retry_delay *= 2; // Double the retry delay
            continue;
        }

        // 检查是否需要激活
        if (ota_->HasActivationChallenge() && ActivationChallengeErasesNvs(ota_->GetCheckVersionUrl())) {
            ESP_LOGI(TAG, "Device needs activation");
            
            // 显示 wificonfig 表情
            display->SetStatus(Lang::Strings::ACTIVATION());
            display->SetEmotion("wificonfig");
            
            // 播报激活语音
            audio_service_.PlaySound(BOARD_SOUND(ACTIVATION, ACTIVATION));
            
            // 设备未激活，清除WiFi信息后重启（与长按按键逻辑一致）
            ESP_LOGW(TAG, "Device not activated, clearing WiFi credentials and restarting...");
            
            // 播放提示音
            audio_service_.PlaySound(Board::GetInstance().GetSuccessSound());
            vTaskDelay(pdMS_TO_TICKS(500));
            
            // 清除 NVS
            esp_err_t ret = nvs_flash_erase();
            if (ret == ESP_OK) {
                ESP_LOGI(TAG, "NVS erased successfully");
            } else {
                ESP_LOGE(TAG, "Failed to erase NVS: %s", esp_err_to_name(ret));
            }
            nvs_flash_init();
            
            // 重启设备
            ESP_LOGI(TAG, "Restarting device in 1 second...");
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }

        if (ota_->HasNewVersion()) {
            if (UpgradeFirmware(ota_->GetFirmwareUrl(), ota_->GetFirmwareVersion())) {
                return; // This line will never be reached after reboot
            }
            // If upgrade failed, continue to normal operation
        }

        // No new version, mark the current version as valid
        ota_->MarkCurrentVersionValid();
        break;
    }
}

void Application::InitializeProtocol() {
    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    auto codec = board.GetAudioCodec();

    display->SetStatus(Lang::Strings::LOADING_PROTOCOL());

    Settings ws_settings("websocket", false);
    BootProtocolInput protocol_input;
    protocol_input.ota_has_mqtt = ota_->HasMqttConfig();
    protocol_input.ota_has_websocket = ota_->HasWebsocketConfig();
    protocol_input.nvs_websocket_url = ws_settings.GetString("url");
    protocol_input.config_websocket_url = CONFIG_WEBSOCKET_URL;
    if (ChooseBootProtocol(protocol_input) == BootProtocol::kWebsocket) {
        protocol_ = std::make_shared<WebsocketProtocol>();
#if CONFIG_BOARD_TYPE_PUPPY
        idle_websocket_ = true;
#endif
    } else {
        if (!protocol_input.ota_has_mqtt) {
            ESP_LOGW(TAG, "No protocol specified in the OTA config, using MQTT");
        }
        protocol_ = std::make_shared<MqttProtocol>();
    }

    protocol_->OnConnected([this]() {
        DismissAlert();
    });

    protocol_->OnNetworkError([this](const std::string& message) {
        if (opening_idle_session_.load()) {
            ESP_LOGW(TAG, "Idle session open failed: %s", message.c_str());
            return;
        }
        last_error_message_ = message;
        xEventGroupSetBits(event_group_, MAIN_EVENT_ERROR);
    });
    
    protocol_->OnIncomingAudio([this](std::unique_ptr<AudioStreamPacket> packet) {
        if (GetDeviceState() == kDeviceStateSpeaking) {
            audio_service_.PushPacketToDecodeQueue(std::move(packet));
        }
    });
    
    protocol_->OnAudioChannelOpened([this, codec, &board]() {
        board.SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
        if (protocol_->server_sample_rate() != codec->output_sample_rate()) {
            ESP_LOGW(TAG, "Server sample rate %d does not match device output sample rate %d, resampling may cause distortion",
                protocol_->server_sample_rate(), codec->output_sample_rate());
        }
    });
    
    protocol_->OnAudioChannelClosed([this, &board]() {
        board.SetPowerSaveLevel(GetUserPowerSaveLevel());
        Schedule([this]() {
            HandleAudioChannelClosed();
        });
    });
    
    protocol_->OnIncomingJson([this, display](const cJSON* root) {
        // Parse JSON data
        auto type = cJSON_GetObjectItem(root, "type");
        if (strcmp(type->valuestring, "tts") == 0) {
            auto state = cJSON_GetObjectItem(root, "state");
            if (strcmp(state->valuestring, "start") == 0) {
                Schedule([this]() {
                    aborted_ = false;
                    SetDeviceState(kDeviceStateSpeaking);
                });
            } else if (strcmp(state->valuestring, "stop") == 0) {
                Schedule([this]() {
                    if (GetDeviceState() == kDeviceStateSpeaking) {
                        // 机器说完话，播放结束音效（打断模式下不播放，避免干扰）
                        if (GetAecMode() == kAecOff) {
                            audio_service_.PlaySound(BOARD_SOUND(OVER, OVER));
                        }
#if CONFIG_BOARD_TYPE_PUPPY
                        if (remote_call_) {
                            listening_mode_ = kListeningModeAutoStop;
                        }
#endif
                        if (listening_mode_ == kListeningModeManualStop) {
                            SetDeviceState(kDeviceStateIdle);
                        } else {
                            SetDeviceState(kDeviceStateListening);
                        }
                    }
                });
            } else if (strcmp(state->valuestring, "sentence_start") == 0) {
                auto text = cJSON_GetObjectItem(root, "text");
                if (cJSON_IsString(text)) {
                    ESP_LOGI(TAG, "<< %s", text->valuestring);
                    Schedule([display, message = std::string(text->valuestring)]() {
                        display->SetChatMessage("assistant", message.c_str());
                    });
                }
            }
        } else if (strcmp(type->valuestring, "stt") == 0) {
            auto text = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(text)) {
                ESP_LOGI(TAG, ">> %s", text->valuestring);
                Schedule([this, display, message = std::string(text->valuestring)]() {
                    display->SetChatMessage("user", message.c_str());
                    // 人说完话，播放发送音效（打断模式下不播放，避免干扰）
                    if (GetAecMode() == kAecOff) {
                        audio_service_.PlaySound(BOARD_SOUND(MESSAGE_SEND, MESSAGE_SEND));
                    }
                    // 收到 STT 识别结果，切换到思考状态
                    if (GetDeviceState() == kDeviceStateListening) {
                        display->SetEmotion("thinking");
                        display->SetStatus(Lang::Strings::THINKING());
                    }
                });
            }
        } else if (strcmp(type->valuestring, "llm") == 0) {
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(emotion)) {
                Schedule([display, emotion_str = std::string(emotion->valuestring)]() {
                    display->SetEmotion(emotion_str.c_str());
                });
            }
        } else if (strcmp(type->valuestring, "mcp") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            if (cJSON_IsObject(payload)) {
                McpServer::GetInstance().ParseMessage(payload);
            }
        } else if (strcmp(type->valuestring, "system") == 0) {
            auto command = cJSON_GetObjectItem(root, "command");
            if (cJSON_IsString(command)) {
                ESP_LOGI(TAG, "System command: %s", command->valuestring);
                if (strcmp(command->valuestring, "reboot") == 0) {
                    // Do a reboot if user requests a OTA update
                    Schedule([this]() {
                        Reboot();
                    });
                } else {
                    ESP_LOGW(TAG, "Unknown system command: %s", command->valuestring);
                }
            }
        } else if (strcmp(type->valuestring, "alert") == 0) {
            auto status = cJSON_GetObjectItem(root, "status");
            auto message = cJSON_GetObjectItem(root, "message");
            auto emotion = cJSON_GetObjectItem(root, "emotion");
            if (cJSON_IsString(status) && cJSON_IsString(message) && cJSON_IsString(emotion)) {
                Alert(status->valuestring, message->valuestring, emotion->valuestring, BOARD_SOUND(VIBRATION, VIBRATION));
            } else {
                ESP_LOGW(TAG, "Alert command requires status, message and emotion");
            }
        } else if (strcmp(type->valuestring, "speaker") == 0) {
            auto speaker = cJSON_GetObjectItem(root, "speaker");
            if (!cJSON_IsString(speaker)) {
                ESP_LOGW(TAG, "speaker message missing speaker");
            } else {
                auto accent_item = cJSON_GetObjectItem(root, "accent");
                const char* accent = cJSON_IsString(accent_item) ? accent_item->valuestring : nullptr;
                SpeakerFace face;
                if (ParseSpeakerMessage(speaker->valuestring, accent, &face)) {
                    Schedule([display, face]() {
                        display->SetSpeakerFace(face);
                    });
                } else {
                    ESP_LOGW(TAG, "ignored speaker message");
                }
            }
#if CONFIG_RECEIVE_CUSTOM_MESSAGE
        } else if (strcmp(type->valuestring, "custom") == 0) {
            auto payload = cJSON_GetObjectItem(root, "payload");
            ESP_LOGI(TAG, "Received custom message: %s", cJSON_PrintUnformatted(root));
            if (cJSON_IsObject(payload)) {
                Schedule([this, display, payload_str = std::string(cJSON_PrintUnformatted(payload))]() {
                    display->SetChatMessage("system", payload_str.c_str());
                });
            } else {
                ESP_LOGW(TAG, "Invalid custom message format: missing payload");
            }
#endif
        } else if (strcmp(type->valuestring, "keepalive") == 0 || strcmp(type->valuestring, "call") == 0) {
#if CONFIG_BOARD_TYPE_PUPPY
            const char* state_text = nullptr;
            if (strcmp(type->valuestring, "call") == 0) {
                auto state = cJSON_GetObjectItem(root, "state");
                if (cJSON_IsString(state)) {
                    state_text = state->valuestring;
                }
            }
            auto control = ClassifyBridgeControl(type->valuestring, state_text);
            if (control == BridgeControl::kCallStart || control == BridgeControl::kCallStop) {
                Schedule([this, control]() {
                    ApplyBridgeControl(control);
                });
            }
#else
            ESP_LOGW(TAG, "Unknown message type: %s", type->valuestring);
#endif
        } else {
            ESP_LOGW(TAG, "Unknown message type: %s", type->valuestring);
        }
    });
    
    protocol_->Start();
}

void Application::Alert(const char* status, const char* message, const char* emotion, const std::string_view& sound) {
    ESP_LOGW(TAG, "Alert [%s] %s: %s", emotion, status, message);
    auto display = Board::GetInstance().GetDisplay();
    display->SetStatus(status);
    display->SetEmotion(emotion);
    display->SetChatMessage("system", message);
    if (!sound.empty()) {
        audio_service_.PlaySound(sound);
    }
}

void Application::DismissAlert() {
    if (GetDeviceState() == kDeviceStateIdle) {
        auto display = Board::GetInstance().GetDisplay();
        display->SetStatus(Lang::Strings::STANDBY());
        display->SetEmotion("neutral");
        display->SetChatMessage("system", "");
    }
}

void Application::ToggleChatState() {
    xEventGroupSetBits(event_group_, MAIN_EVENT_TOGGLE_CHAT);
}

void Application::StartListening() {
    xEventGroupSetBits(event_group_, MAIN_EVENT_START_LISTENING);
}

void Application::StopListening() {
    xEventGroupSetBits(event_group_, MAIN_EVENT_STOP_LISTENING);
}

void Application::HandleToggleChatEvent() {
    auto state = GetDeviceState();
    
    if (state == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
        return;
    } else if (state == kDeviceStateWifiConfiguring) {
        return;
    }

    if (!protocol_) {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return;
    }

    if (state == kDeviceStateIdle) {
        ListeningMode mode = GetDefaultListeningMode();
        if (!protocol_->IsAudioChannelOpened()) {
            SetDeviceState(kDeviceStateConnecting);
            // Schedule to let the state change be processed first (UI update)
            Schedule([this, mode]() {
                ContinueOpenAudioChannel(mode);
            });
            return;
        }
        SetListeningMode(mode);
    } else if (state == kDeviceStateSpeaking) {
        AbortSpeaking(kAbortReasonNone);
    } else if (state == kDeviceStateListening) {
        protocol_->CloseAudioChannel();
    }
}

void Application::ContinueOpenAudioChannel(ListeningMode mode) {
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        if (GetDeviceState() == kDeviceStateConnecting) {
            SetDeviceState(kDeviceStateIdle);
        }
        return;
    }
    // Check state again in case it was changed during scheduling
    if (GetDeviceState() != kDeviceStateConnecting) {
        return;
    }

    if (!protocol_->IsAudioChannelOpened()) {
        if (!protocol_->OpenAudioChannel()) {
            return;
        }
    }

    SetListeningMode(mode);
}

void Application::HandleStartListeningEvent() {
    auto state = GetDeviceState();
    
    if (state == kDeviceStateActivating) {
        SetDeviceState(kDeviceStateIdle);
        return;
    } else if (state == kDeviceStateWifiConfiguring) {
        return;
    }

    if (!protocol_) {
        ESP_LOGE(TAG, "Protocol not initialized");
        return;
    }

    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return;
    }
    
    if (state == kDeviceStateIdle) {
        if (!protocol_->IsAudioChannelOpened()) {
            SetDeviceState(kDeviceStateConnecting);
            // Schedule to let the state change be processed first (UI update)
            Schedule([this]() {
                ContinueOpenAudioChannel(kListeningModeManualStop);
            });
            return;
        }
        SetListeningMode(kListeningModeManualStop);
    } else if (state == kDeviceStateSpeaking) {
        AbortSpeaking(kAbortReasonNone);
        SetListeningMode(kListeningModeManualStop);
    }
}

void Application::HandleStopListeningEvent() {
    auto state = GetDeviceState();
    ESP_LOGI(TAG, "HandleStopListeningEvent (state: %d)", (int)state);
    
    if (state == kDeviceStateListening) {
        if (protocol_) {
            protocol_->SendStopListening();
        }
        SetDeviceState(kDeviceStateIdle);
    }
}

void Application::HandleWakeWordDetectedEvent() {
    if (!protocol_) {
        return;
    }
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return;
    }

    auto state = GetDeviceState();
    auto wake_word = audio_service_.GetLastWakeWord();
    ESP_LOGI(TAG, "Wake word detected: %s (state: %d)", wake_word.c_str(), (int)state);

    if (state == kDeviceStateIdle) {
        audio_service_.EncodeWakeWord();
        auto wake_word = audio_service_.GetLastWakeWord();

        if (!protocol_->IsAudioChannelOpened()) {
            SetDeviceState(kDeviceStateConnecting);
            // Schedule to let the state change be processed first (UI update),
            // then continue with OpenAudioChannel which may block for ~1 second
            Schedule([this, wake_word]() {
                ContinueWakeWordInvoke(wake_word);
            });
            return;
        }
        // Channel already opened, continue directly
        ContinueWakeWordInvoke(wake_word);
    } else if (state == kDeviceStateSpeaking || state == kDeviceStateListening) {
        AbortSpeaking(kAbortReasonWakeWordDetected);
        // Clear send queue to avoid sending residues to server
        while (audio_service_.PopPacketFromSendQueue());

        if (state == kDeviceStateListening) {
            protocol_->SendStartListening(GetDefaultListeningMode());
            audio_service_.ResetDecoder();
            audio_service_.PlaySound(BOARD_SOUND(POPUP, POPUP));
            // Re-enable wake word detection as it was stopped by the detection itself
            audio_service_.EnableWakeWordDetection(true);
        } else {
            // Play popup sound and start listening again
            play_popup_on_listening_ = true;
            SetListeningMode(GetDefaultListeningMode());
        }
    } else if (state == kDeviceStateActivating) {
        // Restart the activation check if the wake word is detected during activation
        SetDeviceState(kDeviceStateIdle);
    }
}

void Application::ContinueWakeWordInvoke(const std::string& wake_word) {
    auto state = GetDeviceState();
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        if (state == kDeviceStateConnecting) {
            SetDeviceState(kDeviceStateIdle);
        }
        return;
    }
    if (state == kDeviceStateConnecting) {
        if (!protocol_->IsAudioChannelOpened()) {
            if (!protocol_->OpenAudioChannel()) {
                audio_service_.EnableWakeWordDetection(true);
                return;
            }
        }
#if CONFIG_BOARD_TYPE_PUPPY
    } else if (!WakeContinuesOnOpenIdle(state, protocol_->IsAudioChannelOpened())) {
        return;
    }
#else
    } else {
        return;
    }
#endif

    ESP_LOGI(TAG, "Wake word detected: %s", wake_word.c_str());
#if CONFIG_SEND_WAKE_WORD_DATA
    // Encode and send the wake word data to the server
    while (auto packet = audio_service_.PopWakeWordPacket()) {
        protocol_->SendAudio(std::move(packet));
    }
    // Set the chat state to wake word detected
    protocol_->SendWakeWordDetected(wake_word);

    // Set flag to play popup sound after state changes to listening
    play_popup_on_listening_ = true;
    SetListeningMode(GetDefaultListeningMode());
#else
    // Set flag to play popup sound after state changes to listening
    // (PlaySound here would be cleared by ResetDecoder in EnableVoiceProcessing)
    play_popup_on_listening_ = true;
    SetListeningMode(GetDefaultListeningMode());
#endif
}

void Application::HandleStateChangedEvent() {
    DeviceState new_state = state_machine_.GetState();
    clock_ticks_ = 0;

    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();
    auto led = board.GetLed();
    led->OnStateChanged();
    
    switch (new_state) {
        case kDeviceStateUnknown:
        case kDeviceStateIdle:
            display->SetStatus(Lang::Strings::STANDBY());
            display->ClearChatMessages();  // Clear messages first
            display->SetEmotion("neutral"); // Then set emotion (wechat mode checks child count)
            audio_service_.EnableVoiceProcessing(false);
            audio_service_.EnableWakeWordDetection(true);
            break;
        case kDeviceStateConnecting:
            display->SetStatus(Lang::Strings::CONNECTING());
            display->SetEmotion("neutral");
            display->SetChatMessage("system", "");
            break;
        case kDeviceStateListening:
            display->SetStatus(Lang::Strings::LISTENING());

            // Make sure the audio processor is running
            if (play_popup_on_listening_ || !audio_service_.IsAudioProcessorRunning()) {
                // For auto mode, wait for playback queue to be empty before enabling voice processing
                // This prevents audio truncation when STOP arrives late due to network jitter
                if (listening_mode_ == kListeningModeAutoStop) {
                    audio_service_.WaitForPlaybackQueueEmpty();
                }
                
                // Send the start listening command
                protocol_->SendStartListening(listening_mode_);
                audio_service_.EnableVoiceProcessing(true);
            }

            // Set emotion AFTER enabling voice processing to avoid EAF loading delay
            display->SetEmotion("listen");

#ifdef CONFIG_WAKE_WORD_DETECTION_IN_LISTENING
            // Enable wake word detection in listening mode (configured via Kconfig)
            audio_service_.EnableWakeWordDetection(audio_service_.IsAfeWakeWord());
#else
            // Disable wake word detection in listening mode
            audio_service_.EnableWakeWordDetection(false);
#endif
            
            // Play hi sound after ResetDecoder (in EnableVoiceProcessing) has been called
            if (play_popup_on_listening_) {
                play_popup_on_listening_ = false;
#if CONFIG_BOARD_TYPE_TARS
                // TARS 专属唤醒应答（boards/tars/tars_hi.ogg），替代通用 hi 音
                audio_service_.PlaySound(Lang::Sounds::OGG_TARS_HI());
#else
                audio_service_.PlaySound(Lang::Sounds::OGG_HI());
#endif
            }
            break;
        case kDeviceStateSpeaking:
            display->SetStatus(Lang::Strings::SPEAKING());

            // 进入说话状态时，确保激光剑已关闭（防止时序问题导致残留）
            // 说话状态不再强制关激光剑（仅 MCP 手动控制）
            // if (board.GetLaser()) {
            //     board.SetLaser(false);
            // }

            if (listening_mode_ != kListeningModeRealtime) {
                audio_service_.EnableVoiceProcessing(false);
                // Only AFE wake word can be detected in speaking mode
                audio_service_.EnableWakeWordDetection(audio_service_.IsAfeWakeWord());
            }
            audio_service_.ResetDecoder();
            break;
        case kDeviceStateWifiConfiguring:
            audio_service_.EnableVoiceProcessing(false);
            audio_service_.EnableWakeWordDetection(false);
            break;
        case kDeviceStateStarting:
        case kDeviceStateActivating:
            // 启动/激活状态，显示连接中（使用 wificonfig 表情）
            display->SetStatus(Lang::Strings::CONNECTING());
            display->SetEmotion("wificonfig");
            audio_service_.EnableVoiceProcessing(false);
            audio_service_.EnableWakeWordDetection(false);
            break;
        default:
            // Do nothing
            break;
    }
}

void Application::Schedule(std::function<void()>&& callback) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        main_tasks_.push_back(std::move(callback));
    }
    xEventGroupSetBits(event_group_, MAIN_EVENT_SCHEDULE);
}

void Application::AbortSpeaking(AbortReason reason) {
    ESP_LOGI(TAG, "Abort speaking");
    aborted_ = true;
    if (protocol_) {
        protocol_->SendAbortSpeaking(reason);
    }
}

void Application::SetListeningMode(ListeningMode mode) {
    listening_mode_ = mode;
    SetDeviceState(kDeviceStateListening);
}

ListeningMode Application::GetDefaultListeningMode() const {
    return aec_mode_ == kAecOff ? kListeningModeAutoStop : kListeningModeRealtime;
}

void Application::Reboot() {
    ESP_LOGI(TAG, "Rebooting...");
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kProceed) {
        if (protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        }
        protocol_.reset();
    }
    audio_service_.Stop();

    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

bool Application::UpgradeFirmware(const std::string& url, const std::string& version) {
    auto& board = Board::GetInstance();
    auto display = board.GetDisplay();

    std::string upgrade_url = url;
    std::string version_info = version.empty() ? "(Manual upgrade)" : version;

    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kProceed &&
        protocol_ && protocol_->IsAudioChannelOpened()) {
        ESP_LOGI(TAG, "Closing audio channel before firmware upgrade");
        protocol_->CloseAudioChannel();
    }
    ESP_LOGI(TAG, "Starting firmware upgrade from URL: %s", upgrade_url.c_str());

    Alert(Lang::Strings::OTA_UPGRADE(), Lang::Strings::UPGRADING(), "download", BOARD_SOUND(UPGRADE, UPGRADE));
    vTaskDelay(pdMS_TO_TICKS(3000));

    SetDeviceState(kDeviceStateUpgrading);

    std::string message = std::string(Lang::Strings::NEW_VERSION()) + version_info;
    display->SetChatMessage("system", message.c_str());

    board.SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
    audio_service_.Stop();
    vTaskDelay(pdMS_TO_TICKS(1000));

    bool upgrade_success = Ota::Upgrade(upgrade_url, [this, display](int progress, size_t speed) {
        char buffer[32];
        snprintf(buffer, sizeof(buffer), "%d%% %uKB/s", progress, speed / 1024);
        Schedule([display, message = std::string(buffer)]() {
            display->SetChatMessage("system", message.c_str());
        });
    });

    if (!upgrade_success) {
        // Upgrade failed, restart audio service and continue running
        ESP_LOGE(TAG, "Firmware upgrade failed, restarting audio service and continuing operation...");
        audio_service_.Start(); // Restart audio service
        board.SetPowerSaveLevel(GetUserPowerSaveLevel()); // Restore power save level
        Alert(Lang::Strings::ERROR(), Lang::Strings::UPGRADE_FAILED(), "circle_xmark", BOARD_SOUND(EXCLAMATION, EXCLAMATION));
        vTaskDelay(pdMS_TO_TICKS(3000));
        return false;
    } else {
        // Upgrade success, reboot immediately
        ESP_LOGI(TAG, "Firmware upgrade successful, rebooting...");
        display->SetChatMessage("system", "Upgrade successful, rebooting...");
        vTaskDelay(pdMS_TO_TICKS(1000)); // Brief pause to show message
        Reboot();
        return true;
    }
}

void Application::WakeWordInvoke(const std::string& wake_word) {
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return;
    }
    if (!protocol_) {
        return;
    }

    auto state = GetDeviceState();
    
    if (state == kDeviceStateIdle) {
        audio_service_.EncodeWakeWord();

        if (!protocol_->IsAudioChannelOpened()) {
            SetDeviceState(kDeviceStateConnecting);
            // Schedule to let the state change be processed first (UI update)
            Schedule([this, wake_word]() {
                ContinueWakeWordInvoke(wake_word);
            });
            return;
        }
        // Channel already opened, continue directly
        ContinueWakeWordInvoke(wake_word);
    } else if (state == kDeviceStateSpeaking) {
        Schedule([this]() {
            AbortSpeaking(kAbortReasonNone);
        });
    } else if (state == kDeviceStateListening) {   
        Schedule([this]() {
            if (protocol_) {
                protocol_->CloseAudioChannel();
            }
        });
    }
}

bool Application::CanEnterSleepMode() {
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return false;
    }
    if (GetDeviceState() != kDeviceStateIdle) {
        return false;
    }

    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        return false;
    }

    if (!audio_service_.IsIdle()) {
        return false;
    }

    // Now it is safe to enter sleep mode
    return true;
}

void Application::SendMcpMessage(const std::string& payload) {
    // Always schedule to run in main task for thread safety
    Schedule([this, payload = std::move(payload)]() {
        if (protocol_) {
            protocol_->SendMcpMessage(payload);
        }
    });
}

void Application::SetAecMode(AecMode mode) {
    aec_mode_ = mode;

    // 持久化到 NVS
    {
        Settings settings("audio", true);
        settings.SetInt("aec_mode", static_cast<int>(mode));
    }

    Schedule([this]() {
        auto& board = Board::GetInstance();
        auto display = board.GetDisplay();
        switch (aec_mode_) {
        case kAecOff:
            audio_service_.EnableDeviceAec(false);
            display->ShowNotification(Lang::Strings::RTC_MODE_OFF());
            break;
        case kAecOnServerSide:
            audio_service_.EnableDeviceAec(false);
            display->ShowNotification(Lang::Strings::RTC_MODE_ON());
            break;
        case kAecOnDeviceSide:
            audio_service_.EnableDeviceAec(true);
            display->ShowNotification(Lang::Strings::RTC_MODE_ON());
            break;
        }

        // If the AEC mode is changed, close the audio channel
        if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kProceed &&
            protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        }
    });
}

void Application::PlaySound(const std::string_view& sound) {
    audio_service_.PlaySound(sound);
}

void Application::ResetProtocol() {
    Schedule([this]() {
        if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
            return;
        }
        // Close audio channel if opened
        if (protocol_ && protocol_->IsAudioChannelOpened()) {
            protocol_->CloseAudioChannel();
        }
        // Reset protocol
        protocol_.reset();
    });
}

void Application::ResetProtocolSync() {
    if (TouchWhileOpeningIdle(opening_idle_session_.load()) == ChannelTouch::kLeave) {
        return;
    }
    // Synchronous version, execute directly in current thread
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        protocol_->CloseAudioChannel();
    }
    protocol_.reset();
}

void Application::ArmSessionRetry() {
    if (session_retry_seconds_ < 5) {
        session_retry_seconds_ = 5;
    }
    session_retry_wait_ = session_retry_seconds_;
    if (session_retry_seconds_ < 60) {
        session_retry_seconds_ *= 2;
        if (session_retry_seconds_ > 60) {
            session_retry_seconds_ = 60;
        }
    }
}

void Application::IdleOpenTask(void* arg) {
    PublishedIdleChannel published = *static_cast<PublishedIdleChannel*>(arg);
    Application* self = published.app;
    Protocol* channel = published.channel;
    bool opened = false;
    if (channel != nullptr) {
        opened = channel->OpenAudioChannel();
    }
    DeliverIdleOpenOnMain(
        std::move(published),
        [self](auto callback) { self->Schedule(std::move(callback)); },
        [self, opened](PublishedIdleChannel published) {
            Protocol* held = published.channel;
            self->opening_idle_session_.store(false);
            self->idle_open_task_ = nullptr;
            bool same = held != nullptr && self->protocol_ && self->protocol_.get() == held;
            bool live = opened && same && held->IsAudioChannelOpened() && self->network_up_ &&
                        self->GetDeviceState() == kDeviceStateIdle;
            if (!live) {
                if (opened && held != nullptr && held->IsAudioChannelOpened()) {
                    held->CloseAudioChannel();
                } else if (self->idle_websocket_ && self->network_up_ && self->GetDeviceState() == kDeviceStateIdle &&
                           self->session_retry_wait_ == 0) {
                    self->ArmSessionRetry();
                }
            } else {
                self->session_was_open_ = true;
                self->session_retry_wait_ = 0;
                self->session_stable_ticks_ = 0;
            }
            idle_open_channel = {};
        });
    vTaskDelete(NULL);
}

void Application::MaintainIdleSession() {
#if CONFIG_BOARD_TYPE_PUPPY
    IdleOpenInput open_input;
    open_input.enabled = idle_websocket_ && protocol_ && network_up_;
    open_input.open_in_flight = idle_open_task_ != nullptr || opening_idle_session_.load();
    open_input.state = GetDeviceState();
    open_input.session_was_open = session_was_open_;
    open_input.retry_wait = session_retry_wait_;
    open_input.channel_open = false;
    if (open_input.enabled && !open_input.open_in_flight && protocol_ &&
        (open_input.state == kDeviceStateIdle || open_input.state == kDeviceStateListening ||
         open_input.state == kDeviceStateSpeaking)) {
        open_input.channel_open = protocol_->IsAudioChannelOpened();
    }
    switch (PlanIdleOpen(open_input)) {
    case IdleOpenPlace::kSkip:
    case IdleOpenPlace::kOnMainLoop:
        return;
    case IdleOpenPlace::kTrackOpen:
        session_was_open_ = true;
        if (session_stable_ticks_ < 60) {
            session_stable_ticks_++;
        }
        if (session_stable_ticks_ >= 60) {
            session_retry_seconds_ = 5;
        }
        return;
    case IdleOpenPlace::kRearm:
        session_stable_ticks_ = 0;
        session_was_open_ = false;
        remote_call_ = false;
        if (open_input.state != kDeviceStateIdle && protocol_) {
            protocol_->CloseAudioChannel();
            SetDeviceState(kDeviceStateIdle);
        }
        if (session_retry_wait_ == 0) {
            ArmSessionRetry();
        }
        return;
    case IdleOpenPlace::kWait:
        session_stable_ticks_ = 0;
        if (session_retry_wait_ > 0) {
            session_retry_wait_--;
        }
        return;
    case IdleOpenPlace::kOffMainLoop:
        session_stable_ticks_ = 0;
        if (session_retry_wait_ > 0) {
            session_retry_wait_--;
        }
        opening_idle_session_.store(true);
        idle_open_channel = PublishIdleChannel(this, protocol_);
        if (xTaskCreate(IdleOpenTask, "idle_open", 8192, &idle_open_channel, 2, &idle_open_task_) != pdPASS) {
            opening_idle_session_.store(false);
            idle_open_task_ = nullptr;
            idle_open_channel = {};
            ArmSessionRetry();
        }
        return;
    }
#endif
}

void Application::BeginCallListening() {
    listening_mode_ = kListeningModeAutoStop;
    if (!protocol_ || !protocol_->IsAudioChannelOpened()) {
        return;
    }
    if (GetDeviceState() == kDeviceStateListening) {
        protocol_->SendStartListening(kListeningModeAutoStop);
        if (!audio_service_.IsAudioProcessorRunning()) {
            audio_service_.EnableVoiceProcessing(true);
        }
        return;
    }
    if (GetDeviceState() == kDeviceStateIdle) {
        SetListeningMode(kListeningModeAutoStop);
    }
}

void Application::ApplyBridgeControl(BridgeControl control) {
    if (!protocol_) {
        return;
    }
    auto state = GetDeviceState();
    if (control == BridgeControl::kCallStop) {
        if (!CallStopLeaves(remote_call_)) {
            return;
        }
        remote_call_ = false;
        if (state == kDeviceStateListening) {
            protocol_->SendStopListening();
            SetDeviceState(kDeviceStateIdle);
        } else if (state == kDeviceStateSpeaking) {
            SetDeviceState(kDeviceStateIdle);
        }
        return;
    }
    if (control != BridgeControl::kCallStart) {
        return;
    }
    if (!protocol_->IsAudioChannelOpened()) {
        return;
    }
    if (state != kDeviceStateIdle && state != kDeviceStateListening && state != kDeviceStateSpeaking) {
        return;
    }
    remote_call_ = true;
    listening_mode_ = kListeningModeAutoStop;
    if (state == kDeviceStateSpeaking) {
        if (audio_service_.IsAudioProcessorRunning()) {
            audio_service_.EnableVoiceProcessing(false);
        }
        return;
    }
    BeginCallListening();
}

void Application::HandleAudioChannelClosed() {
    if (opening_idle_session_.load()) {
        return;
    }
    if (protocol_ && protocol_->IsAudioChannelOpened()) {
        return;
    }
    remote_call_ = false;
    auto display = Board::GetInstance().GetDisplay();
#if CONFIG_BOARD_TYPE_PUPPY
    display->SetSpeakerFace(FaceWhileSession(false, SpeakerFace{}));
#endif
    display->SetChatMessage("system", "");
    SetDeviceState(kDeviceStateIdle);
    if (idle_websocket_ && session_retry_wait_ == 0) {
        ArmSessionRetry();
    }
}
