#pragma once
#include "sdkconfig.h"

#include <atomic>
#include <lvgl.h>
#include <mutex>
#include <thread>
#include <memory>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "camera.h"
#include "esp_camera.h"
#include "jpg/image_to_jpeg.h"

struct JpegChunk
{
    uint8_t *data;
    size_t len;
};

class Esp32Camera : public Camera
{
private:
    camera_config_t camera_config_{};
    std::atomic<bool> camera_enabled_{false};
    bool streaming_on_ = false;
    bool swap_bytes_enabled_ = true;  // Swap pixel byte order for RGB565, enabled by default
    std::string explain_url_;
    std::string explain_token_;
    std::thread encoder_thread_;
    camera_fb_t *current_fb_ = nullptr;
    uint8_t *encode_buf_ = nullptr;  // Buffer for JPEG encoding (with optional byte swap)
    size_t encode_buf_size_ = 0;
    std::mutex mu_;

    void JoinEncoder();
    void ReleaseFrameUnlocked();
    void FreeEncodeBuf();

public:
    Esp32Camera(const camera_config_t &config);
    ~Esp32Camera();

    virtual void SetExplainUrl(const std::string &url, const std::string &token) override;
    virtual bool SetEnabled(bool enabled) override;
    virtual bool IsEnabled() const override;
    virtual bool Capture() override;
    bool CopyRgb565(uint8_t* dst, size_t cap, size_t* out_len, int* width, int* height);
    virtual void ReleaseFrame() override;
    virtual bool SetHMirror(bool enabled) override;
    virtual bool SetVFlip(bool enabled) override;
    virtual bool SetSwapBytes(bool enabled) override;
    virtual std::string Explain(const std::string &question) override;
};
