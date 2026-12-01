        #include "emote_display.h"

// Standard C++ headers
#include <cstring>
#include <memory>
#include <unordered_map>
#include <tuple>
#include <algorithm>
#include <atomic>
#include <cinttypes>

// Standard C headers
#include <sys/time.h>
#include <time.h>

// ESP-IDF headers
#include <esp_log.h>
#include <esp_lcd_panel_io.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

// FreeRTOS headers
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Project headers
#include "assets/lang_config.h"
#include "assets.h"
#include "board.h"
#include "gfx.h"
#include "expression_emote.h"
#include "speaker_palette.h"


namespace emote {

// ============================================================================
// Constants and Type Definitions
// ============================================================================

static const char* TAG = "EmoteDisplay";

// ============================================================================
// Forward Declarations
// ============================================================================

class EmoteDisplay;

// ============================================================================
// Helper Functions
// ============================================================================

static bool OnFlushIoReady(const esp_lcd_panel_io_handle_t panel_io,
    esp_lcd_panel_io_event_data_t* const edata, void* user_ctx)
{
    emote_handle_t handle = static_cast<emote_handle_t>(user_ctx);
    if (handle) {
        emote_notify_flush_finished(handle);
    }
    return true;
}

// Flush callback for emote
//
// IDF 的 esp_lcd panel_io 不设置 SPI_TRANS_DMA_USE_PSRAM，PSRAM 条带缓冲每次
// flush 都会临时 malloc 一块内部 DMA 副本（spi_master setup_dma_priv_buffer），
// 内存紧张时刷屏失败。这里改为两块持久内部 bounce 缓冲（对应 SPI trans queue
// depth 2，轮转使用），每帧只做 memcpy，不再有临时分配。
static uint16_t* s_flush_bounce[2] = {};
static uint8_t s_flush_bounce_idx = 0;
static size_t s_flush_bounce_size = 0;
static int s_panel_width = 0;
static int s_panel_height = 0;
static SpeakerFace s_speaker_faces[2] = {};
static std::atomic<int> s_speaker_face_published{0};
static std::atomic<uint64_t> s_keep_preview{0};
static std::atomic<uint64_t> s_keep_camera{0};

static void PublishSpeakerFace(const SpeakerFace& face) {
    const int next = s_speaker_face_published.load(std::memory_order_relaxed) ^ 1;
    s_speaker_faces[next] = face;
    s_speaker_face_published.store(next, std::memory_order_release);
}

static SpeakerFace LoadSpeakerFace() {
    const int current = s_speaker_face_published.load(std::memory_order_acquire);
    return s_speaker_faces[current];
}

static uint64_t PackRect(const PixelRect& rect) {
    const auto field = [](int value) {
        return static_cast<uint64_t>(static_cast<uint16_t>(static_cast<int16_t>(value)));
    };
    return field(rect.x) | (field(rect.y) << 16) | (field(rect.w) << 32) | (field(rect.h) << 48);
}

static PixelRect UnpackRect(uint64_t bits) {
    PixelRect rect;
    rect.x = static_cast<int16_t>(bits & 0xFFFF);
    rect.y = static_cast<int16_t>((bits >> 16) & 0xFFFF);
    rect.w = static_cast<int16_t>((bits >> 32) & 0xFFFF);
    rect.h = static_cast<int16_t>((bits >> 48) & 0xFFFF);
    return rect;
}

static void PublishKeep(bool preview, const PixelRect& rect) {
    const uint64_t bits = PackRect(rect);
    if (preview) {
        s_keep_preview.store(bits, std::memory_order_release);
    } else {
        s_keep_camera.store(bits, std::memory_order_release);
    }
}

static void RecolorFlush(uint16_t* pixels, int width, int rows, int x_start, int y_start) {
    const SpeakerFace face = LoadSpeakerFace();
    if (!face.active || s_panel_height <= 0 || width <= 0 || rows <= 0) {
        return;
    }
    const PixelRect preview = UnpackRect(s_keep_preview.load(std::memory_order_acquire));
    const PixelRect camera = UnpackRect(s_keep_camera.load(std::memory_order_acquire));
    for (int row = 0; row < rows; ++row) {
        uint16_t* line = pixels + static_cast<size_t>(row) * static_cast<size_t>(width);
        const int y = y_start + row;
        for (int col = 0; col < width; ++col) {
            line[col] = RecolorFacePixel(line[col], x_start + col, y, s_panel_height, face, preview, camera);
        }
    }
}

static void OnFlushCallback(int x_start, int y_start, int x_end, int y_end, const void* data, emote_handle_t handle)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)emote_get_user_data(handle);
    if (panel != nullptr) {
        const int rows = y_end - y_start;
        const size_t len = static_cast<size_t>(x_end - x_start) * static_cast<size_t>(rows) * sizeof(uint16_t);
        const void* src = data;
        if (len <= s_flush_bounce_size && s_flush_bounce[0] != nullptr && s_flush_bounce[1] != nullptr) {
            uint16_t* pixels = s_flush_bounce[s_flush_bounce_idx];
            memcpy(pixels, data, len);
            const int width = rows > 0 ? static_cast<int>(len / (sizeof(uint16_t) * static_cast<size_t>(rows))) : 0;
            RecolorFlush(pixels, width, rows, x_start, y_start);
            src = pixels;
            s_flush_bounce_idx ^= 1;
        }
        // 刷屏失败（多为内部内存紧张导致 DMA 副本分配失败）不中断渲染流程：
        // GFX 引擎下一帧会重新触发刷屏，此处仅记录并跳过，避免单次失败影响整体。
        esp_err_t err = esp_lcd_panel_draw_bitmap(panel, x_start, y_start, x_end, y_end, src);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "draw_bitmap failed: %s, frame skipped (will redraw next flush)", esp_err_to_name(err));
        }
    }
}

static void AllocateFlushBounce(size_t buf_pixels)
{
    s_flush_bounce_size = buf_pixels * sizeof(uint16_t);
    for (auto& buf : s_flush_bounce) {
        buf = static_cast<uint16_t*>(heap_caps_malloc(s_flush_bounce_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    }
    if (s_flush_bounce[0] != nullptr && s_flush_bounce[1] != nullptr) {
        ESP_LOGI(TAG, "Flush bounce buffers: 2 x %u bytes (internal DMA)", s_flush_bounce_size);
    } else {
        ESP_LOGW(TAG, "Flush bounce allocation failed, falling back to per-transfer bounce");
        for (auto& buf : s_flush_bounce) {
            heap_caps_free(buf);
            buf = nullptr;
        }
        s_flush_bounce_size = 0;
    }
}

static void FreeFlushBounce()
{
    for (auto& buf : s_flush_bounce) {
        heap_caps_free(buf);
        buf = nullptr;
    }
    s_flush_bounce_size = 0;
}

// ============================================================================
// Graphics Initialization Functions
// ============================================================================

static emote_handle_t InitializeEmote(const esp_lcd_panel_handle_t panel, const int width, const int height)
{
    if (!panel) {
        ESP_LOGE(TAG, "Invalid panel");
        return nullptr;
    }

    emote_config_t emote_cfg = {
        .flags = {
            .swap = true,
            .double_buffer = true,
            .buff_dma = false,
            // GFX 条带渲染缓冲放到 PSRAM，降低内部 RAM 压力。
            // 注意不能与 buff_dma 同时开启；flush bounce 仍留在内部 DMA 内存（SPI3 不支持 PSRAM DMA）。
            .buff_spiram = true,
        },
        .gfx_emote = {
            .h_res = width,
            .v_res = height,
            .fps = 30,
        },
        .buffers = {
            .buf_pixels = static_cast<size_t>(width * 16),
        },
        .task = {
            .task_priority = 5,
            .task_stack = 6 * 1024,
            .task_affinity = 0,
            // 渲染任务栈迁到 PSRAM，进一步释放内部 RAM
            .task_stack_in_ext = true,
        },
        .flush_cb = OnFlushCallback,
        .user_data = (void*)panel,
    };

    s_panel_width = width;
    s_panel_height = height;
    emote_handle_t emote_handle = emote_init(&emote_cfg);
    if (!emote_handle) {
        ESP_LOGE(TAG, "Failed to initialize emote");
        return nullptr;
    }

    // 条带缓冲确定后分配持久 SPI bounce（在首次 flush 前完成）
    AllocateFlushBounce(emote_cfg.buffers.buf_pixels);

    return emote_handle;
}

// ============================================================================
// EmoteDisplay Class Implementation
// ============================================================================

EmoteDisplay::EmoteDisplay(const esp_lcd_panel_handle_t panel, const esp_lcd_panel_io_handle_t panel_io,
                           const int width, const int height)
{
    emote_handle_ = InitializeEmote(panel, width, height);

    const esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = OnFlushIoReady,
    };
    esp_lcd_panel_io_register_event_callbacks(panel_io, &cbs, emote_handle_);
}

EmoteDisplay::~EmoteDisplay()
{
    // 释放预览定时器
    if (preview_timer_) {
        esp_timer_stop(preview_timer_);
        esp_timer_delete(preview_timer_);
        preview_timer_ = nullptr;
    }
    // 释放预览数据缓冲区
    if (preview_data_) {
        heap_caps_free(preview_data_);
        preview_data_ = nullptr;
        preview_data_size_ = 0;
    }
    // 释放 emote 句柄
    if (emote_handle_) {
        FreeFlushBounce();
        emote_deinit(emote_handle_);
        emote_handle_ = nullptr;
    }
    PublishKeep(true, PixelRect{});
    PublishKeep(false, PixelRect{});
}

void EmoteDisplay::SetEmotion(const char* const emotion)
{
    ESP_LOGI(TAG, "SetEmotion: %s", emotion);
    if (emote_handle_ && emotion && strlen(emotion) > 0) {
        emote_set_anim_emoji(emote_handle_, emotion);
    }
}

void EmoteDisplay::SetChatMessage(const char* const role, const char* const content)
{
    // 不显示对话内容，直接返回
    (void)role;
    (void)content;
}

void EmoteDisplay::SetStatus(const char* const status)
{
    ESP_LOGI(TAG, "SetStatus: %s", status);
    if (emote_handle_ && status && strlen(status) > 0) {
        // 统一使用 EMOTE_MGR_EVT_IDLE，避免设置 icon (没有 icon 资源)
        // LISTENING 原本用 EMOTE_MGR_EVT_LISTEN (设置 icon_mic)
        // SPEAKING 原本用 EMOTE_MGR_EVT_SPEAK (设置 icon_speaker)
        emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_IDLE, NULL);
    }
}

void EmoteDisplay::ShowNotification(const char* notification, int duration_ms)
{
    ESP_LOGI(TAG, "ShowNotification: %s", notification);
    if (emote_handle_ && notification && strlen(notification) > 0) {
        // 使用 EMOTE_MGR_EVT_IDLE 避免设置 icon_tips (没有 icon 资源)
        emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_IDLE, notification);
    }
}

void EmoteDisplay::UpdateStatusBar(bool update_all)
{
    ESP_LOGD(TAG, "UpdateStatusBar: %s", update_all ? "true" : "false");
    if (!emote_handle_) {
        return;
    }
}

void EmoteDisplay::SetPowerSaveMode(bool on)
{
    ESP_LOGI(TAG, "SetPowerSaveMode: %s", on ? "ON" : "OFF");
    if (!emote_handle_) {
        return;
    }
}

void EmoteDisplay::SetPreviewImage(const void* image)
{
    if (image) {
        ESP_LOGI(TAG, "SetPreviewImage: Preview image not supported, using default icon");
    }
}

void EmoteDisplay::SetPreviewRgb565(const void* data, int width, int height, int stride)
{
    if (!emote_handle_) {
        return;
    }

    // 如果 data 为空，隐藏预览图像
    if (data == nullptr) {
        if (preview_obj_) {
            emote_lock(emote_handle_);
            gfx_obj_set_visible(preview_obj_, false);
            emote_unlock(emote_handle_);
        }
        if (preview_timer_) {
            esp_timer_stop(preview_timer_);
        }
        PublishKeep(true, PixelRect{});
        ESP_LOGI(TAG, "SetPreviewRgb565: Hide preview");
        return;
    }

    // 先隐藏旧预览，再更新数据后显示，强制 GFX 引擎重新渲染以避免显示旧图像
    emote_lock(emote_handle_);
    if (preview_obj_) {
        gfx_obj_set_visible(preview_obj_, false);
    }
    emote_unlock(emote_handle_);

    // 创建预览图像对象（如果不存在）
    if (!preview_obj_) {
        preview_obj_ = emote_create_obj_by_type(emote_handle_, EMOTE_OBJ_TYPE_IMAGE, "camera_preview");
        if (!preview_obj_) {
            ESP_LOGE(TAG, "Failed to create preview image object");
            return;
        }

        // 创建预览隐藏定时器
        esp_timer_create_args_t timer_args = {
            .callback = [](void* arg) {
                auto display = static_cast<EmoteDisplay*>(arg);
                if (display && display->preview_obj_ && display->emote_handle_) {
                    emote_lock(display->emote_handle_);
                    gfx_obj_set_visible(display->preview_obj_, false);
                    emote_unlock(display->emote_handle_);
                }
                PublishKeep(true, PixelRect{});
            },
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "preview_timer",
            .skip_unhandled_events = true,
        };
        esp_timer_create(&timer_args, &preview_timer_);
    }

    // 计算数据大小并复制数据（需要字节交换 RGB565 LE -> BE，LCD 需要大端序）
    size_t data_size = height * stride;
    if (preview_data_size_ < data_size) {
        // 重新分配缓冲区
        if (preview_data_) {
            heap_caps_free(preview_data_);
        }
        preview_data_ = (uint8_t*)heap_caps_malloc(data_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!preview_data_) {
            ESP_LOGE(TAG, "Failed to allocate preview data buffer");
            preview_data_size_ = 0;
            PublishKeep(true, PixelRect{});
            return;
        }
        preview_data_size_ = data_size;
    }
    
    // RGB565 字节交换: 高低字节交换 (LCD 需要大端序)
    const uint16_t* src = reinterpret_cast<const uint16_t*>(data);
    uint16_t* dst = reinterpret_cast<uint16_t*>(preview_data_);
    size_t pixel_count = width * height;
    for (size_t i = 0; i < pixel_count; i++) {
        dst[i] = __builtin_bswap16(src[i]);
    }

    // 设置图像描述符
    preview_img_dsc_.header.magic = 0x19;  // C_ARRAY_HEADER_MAGIC
    preview_img_dsc_.header.cf = GFX_COLOR_FORMAT_RGB565;
    preview_img_dsc_.header.w = width;
    preview_img_dsc_.header.h = height;
    preview_img_dsc_.header.stride = stride;
    preview_img_dsc_.data = preview_data_;
    preview_img_dsc_.data_size = data_size;

    emote_lock(emote_handle_);
    gfx_img_set_src(preview_obj_, &preview_img_dsc_);
    gfx_obj_align(preview_obj_, GFX_ALIGN_CENTER, 0, 0);
    PublishKeep(true, CenteredImageRect(s_panel_width, s_panel_height, width, height));
    gfx_obj_set_visible(preview_obj_, true);
    emote_unlock(emote_handle_);

    // 启动定时器，5秒后自动隐藏
    esp_timer_stop(preview_timer_);
    esp_timer_start_once(preview_timer_, 5000000);  // 5秒

    ESP_LOGI(TAG, "SetPreviewRgb565: %dx%d, stride=%d", width, height, stride);
}

void EmoteDisplay::SetTheme(Theme* const theme)
{
    ESP_LOGI(TAG, "SetTheme: %p", theme);
}

void EmoteDisplay::SetSpeakerFace(const SpeakerFace& face)
{
#if CONFIG_BOARD_TYPE_PUPPY
    PublishSpeakerFace(face);
    RefreshAll();
#else
    (void)face;
#endif
}

bool EmoteDisplay::Lock(const int timeout_ms)
{
    (void)timeout_ms;
    return true;
}

void EmoteDisplay::Unlock()
{
}

bool EmoteDisplay::StopAnimDialog()
{
    ESP_LOGI(TAG, "StopAnimDialog");
    if (emote_handle_) {
        return emote_stop_anim_dialog(emote_handle_);
    }
    return false;
}

bool EmoteDisplay::InsertAnimDialog(const char* emoji_name, uint32_t duration_ms)
{
    ESP_LOGI(TAG, "InsertAnimDialog: %s, %" PRIu32, emoji_name, duration_ms);
    if (emote_handle_ && emoji_name) {
        return emote_insert_anim_dialog(emote_handle_, emoji_name, duration_ms);
    }
    return false;
}

void EmoteDisplay::SetCameraIndicator(bool visible)
{
    camera_indicator_on_ = visible;
    if (!emote_handle_) {
        return;
    }

    emote_lock(emote_handle_);
    if (!camera_indicator_) {
        camera_indicator_ = emote_create_obj_by_type(emote_handle_, EMOTE_OBJ_TYPE_LABEL, "camera_on");
        if (!camera_indicator_) {
            emote_unlock(emote_handle_);
            ESP_LOGE(TAG, "Failed to create camera indicator");
            return;
        }
        const PixelRect badge = CameraBadgeRect(s_panel_width);
        gfx_label_set_text(camera_indicator_, "CAM");
        gfx_label_set_color(camera_indicator_, GFX_COLOR_HEX(0xFFFFFF));
        gfx_label_set_bg_enable(camera_indicator_, true);
        gfx_label_set_bg_color(camera_indicator_, GFX_COLOR_HEX(0x00C853));
        gfx_label_set_text_align(camera_indicator_, GFX_TEXT_ALIGN_CENTER);
        gfx_obj_set_size(camera_indicator_, badge.w, badge.h);
        gfx_obj_align(camera_indicator_, GFX_ALIGN_TOP_MID, 0, badge.y);
    }
    gfx_obj_set_visible(camera_indicator_, camera_indicator_on_);
    emote_unlock(emote_handle_);
    if (camera_indicator_on_ && camera_indicator_ != nullptr) {
        PublishKeep(false, CameraBadgeRect(s_panel_width));
    } else {
        PublishKeep(false, PixelRect{});
    }
}

void EmoteDisplay::RefreshAll()
{
    if (emote_handle_) {
        emote_notify_all_refresh(emote_handle_);
        return;
    }
}

} // namespace emote