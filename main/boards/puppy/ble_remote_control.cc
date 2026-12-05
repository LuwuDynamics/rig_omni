/**
 * BLE 遥控控制模块
 * 提供与小程序/APP的蓝牙遥控通信
 * 协议兼容遥控 APP
 */

#include "sdkconfig.h"

#ifdef CONFIG_BT_NIMBLE_ENABLED

#include "ble_remote_control.h"
#include "rig_blocks_ble.h"

#include <cstring>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_bt.h>

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char* TAG = "BleRemote";

// 蓝牙名称前缀（与 BluFi 保持一致）
#define BLE_DEVICE_NAME_PREFIX "RIG-Puppy"

// GATT 服务 UUID（遥控协议）
// Service: 0xFFF0, RX(Notify): 0xFFF1, TX(Write): 0xFFF2
static const ble_uuid16_t REMOTE_SERVICE_UUID = BLE_UUID16_INIT(0xFFF0);
static const ble_uuid16_t REMOTE_CHAR_RX_UUID = BLE_UUID16_INIT(0xFFF1);  // 设备 -> APP (Notify)
static const ble_uuid16_t REMOTE_CHAR_TX_UUID = BLE_UUID16_INIT(0xFFF2);  // APP -> 设备 (Write)

// 状态变量
static uint16_t g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t g_char_rx_handle = 0;
static uint16_t g_char_tx_handle = 0;
static bool g_ble_running = false;
static bool g_ble_initialized = false;
static char g_device_name[24] = "RIG-Puppy0000";

// 前向声明
static void ble_remote_advertise();
static void ble_remote_on_sync();
static void ble_remote_on_reset(int reason);
static void ble_remote_host_task(void* param);

/**
 * @brief GATT 特征访问回调
 */
static int ble_remote_gatt_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                      struct ble_gatt_access_ctxt* ctxt, void* arg) {
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        if (attr_handle == g_char_tx_handle && ctxt->om != NULL) {
            uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
            if (len > 0 && len <= 256) {
                uint8_t buf[256];
                os_mbuf_copydata(ctxt->om, 0, len, buf);
                ble_remote_on_rx(buf, len);
            }
        }
    }
    return 0;
}

// GATT 服务定义
static const struct ble_gatt_svc_def g_gatt_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &REMOTE_SERVICE_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                // RX Characteristic (Notify/Read): 设备 -> APP
                .uuid = &REMOTE_CHAR_RX_UUID.u,
                .access_cb = ble_remote_gatt_access_cb,
                .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ,
                .val_handle = &g_char_rx_handle,
            },
            {
                // TX Characteristic (Write/Write_NR): APP -> 设备
                .uuid = &REMOTE_CHAR_TX_UUID.u,
                .access_cb = ble_remote_gatt_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                .val_handle = &g_char_tx_handle,
            },
            {0}  // 结束标记
        },
    },
    {0}  // 结束标记
};

/**
 * @brief GAP 事件回调
 */
static int ble_remote_gap_event(struct ble_gap_event* event, void* arg) {
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                g_conn_handle = event->connect.conn_handle;
                ESP_LOGI(TAG, "BLE connected, handle=%d", g_conn_handle);
                rig_blocks_on_connect(g_conn_handle);
            } else {
                g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
                ESP_LOGW(TAG, "BLE connect failed, status=%d", event->connect.status);
                ble_remote_advertise();
            }
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "BLE disconnected, reason=%d", event->disconnect.reason);
            rig_blocks_on_disconnect();
            g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            // 重新广播
            if (g_ble_running) {
                ble_remote_advertise();
            }
            break;

        case BLE_GAP_EVENT_ADV_COMPLETE:
            ESP_LOGI(TAG, "Advertising complete");
            if (g_ble_running) {
                ble_remote_advertise();
            }
            break;

        case BLE_GAP_EVENT_MTU:
            ESP_LOGI(TAG, "MTU updated: conn_handle=%d, mtu=%d",
                     event->mtu.conn_handle, event->mtu.value);
            rig_blocks_set_mtu(event->mtu.value);
            break;

        case BLE_GAP_EVENT_SUBSCRIBE:
            rig_blocks_on_subscribe(event->subscribe.attr_handle, event->subscribe.cur_notify);
            break;

        default:
            break;
    }
    return 0;
}

/**
 * @brief 启动 BLE 广播
 */
static void ble_remote_advertise() {
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    int rc;

    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    fields.name = (uint8_t*)g_device_name;
    fields.name_len = strlen(g_device_name);
    fields.name_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "Error setting advertisement fields: %d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    adv_params.itvl_min = BLE_GAP_ADV_FAST_INTERVAL1_MIN;
    adv_params.itvl_max = BLE_GAP_ADV_FAST_INTERVAL1_MAX;

    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &adv_params,
                           ble_remote_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "Error starting advertising: %d", rc);
        return;
    }

    ESP_LOGI(TAG, "Started advertising as: %s", g_device_name);
}

/**
 * @brief NimBLE 主机同步回调
 */
static void (*g_saved_sync)(void) = nullptr;
static void (*g_saved_reset)(int) = nullptr;

static void ble_remote_on_sync() {
    if (g_saved_sync != nullptr && g_saved_sync != ble_remote_on_sync) {
        g_saved_sync();
    }
    ESP_LOGI(TAG, "BLE host synced");
    ble_remote_advertise();
}

/**
 * @brief NimBLE 主机重置回调
 */
static void ble_remote_on_reset(int reason) {
    ESP_LOGW(TAG, "BLE host reset, reason=%d", reason);
    if (g_saved_reset != nullptr && g_saved_reset != ble_remote_on_reset) {
        g_saved_reset(reason);
    }
}

/**
 * @brief NimBLE 主机任务
 */
static void ble_remote_host_task(void* param) {
    ESP_LOGI(TAG, "NimBLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool ble_remote_add_gatt_services() {
    int rc = ble_gatts_count_cfg(g_gatt_services);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        return false;
    }
    rc = ble_gatts_count_cfg(rig_blocks_gatt_services());
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        return false;
    }
    rc = ble_gatts_add_svcs(g_gatt_services);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return false;
    }
    rc = ble_gatts_add_svcs(rig_blocks_gatt_services());
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return false;
    }
    rig_blocks_on_start();
    return true;
}

extern "C" bool ble_remote_init() {
    if (g_ble_running) {
        ESP_LOGW(TAG, "BLE remote already running");
        return true;
    }

    // 生成设备名（与 BluFi 保持一致格式）
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(g_device_name, sizeof(g_device_name), "%s%02X%02X",
             BLE_DEVICE_NAME_PREFIX, mac[4], mac[5]);

    ESP_LOGI(TAG, "Initializing BLE remote control as: %s", g_device_name);

    int rc;

    // 检查蓝牙控制器状态来判断 NimBLE 是否已由 BluFi 初始化
    esp_bt_controller_status_t bt_status = esp_bt_controller_get_status();
    bool nimble_already_running = (bt_status == ESP_BT_CONTROLLER_STATUS_ENABLED);
    
    ESP_LOGI(TAG, "BT controller status: %d", bt_status);
    
    if (nimble_already_running) {
        // NimBLE 已经在运行（由 BluFi 初始化），复用它
        ESP_LOGI(TAG, "NimBLE already running, reusing existing stack");
        
        if (ble_hs_cfg.sync_cb != ble_remote_on_sync) {
            g_saved_sync = ble_hs_cfg.sync_cb;
        }
        if (ble_hs_cfg.reset_cb != ble_remote_on_reset) {
            g_saved_reset = ble_hs_cfg.reset_cb;
        }
        ble_hs_cfg.sync_cb = ble_remote_on_sync;
        ble_hs_cfg.reset_cb = ble_remote_on_reset;
        
        // 添加 BLE 遥控的 GATT 服务
        if (!ble_remote_add_gatt_services()) {
            return false;
        }

        // 更新设备名并开始广播
        ble_svc_gap_device_name_set(g_device_name);
        ble_remote_advertise();
        
        g_ble_initialized = true;
    } else if (!g_ble_initialized) {
        // NimBLE 未运行，需要完整初始化
        ESP_LOGI(TAG, "Initializing NimBLE from scratch");
        
        rc = nimble_port_init();
        if (rc != 0) {
            ESP_LOGE(TAG, "nimble_port_init failed: %d", rc);
            return false;
        }

        // 配置 NimBLE host
        ble_hs_cfg.sync_cb = ble_remote_on_sync;
        ble_hs_cfg.reset_cb = ble_remote_on_reset;

        // 初始化 GATT 服务
        ble_svc_gap_init();
        ble_svc_gatt_init();

        if (!ble_remote_add_gatt_services()) {
            return false;
        }

        // 设置设备名
        ble_svc_gap_device_name_set(g_device_name);

        // 启动 NimBLE host task
        nimble_port_freertos_init(ble_remote_host_task);

        g_ble_initialized = true;
    } else {
        rig_blocks_on_start();
        ble_remote_advertise();
    }

    g_ble_running = true;
    ESP_LOGI(TAG, "BLE remote control initialized successfully");
    return true;
}

extern "C" void ble_remote_deinit() {
    if (!g_ble_running) {
        return;
    }

    ESP_LOGI(TAG, "Stopping BLE remote control");
    rig_blocks_on_stop();

    // 停止广播
    ble_gap_adv_stop();

    // 断开连接
    if (g_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(g_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    }

    if (g_saved_sync != nullptr) {
        ble_hs_cfg.sync_cb = g_saved_sync;
    }
    if (g_saved_reset != nullptr) {
        ble_hs_cfg.reset_cb = g_saved_reset;
    }
    g_saved_sync = nullptr;
    g_saved_reset = nullptr;
    g_ble_running = false;
    ESP_LOGI(TAG, "BLE remote control stopped");
}

extern "C" bool ble_remote_is_running() {
    return g_ble_running;
}

extern "C" void ble_remote_send(const uint8_t* data, size_t len) {
    if (!g_ble_running || g_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return;
    }

    struct os_mbuf* om = ble_hs_mbuf_from_flat(data, len);
    if (om == NULL) {
        ESP_LOGE(TAG, "Failed to allocate mbuf for send");
        return;
    }

    int rc = ble_gatts_notify_custom(g_conn_handle, g_char_rx_handle, om);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gatts_notify_custom failed: %d", rc);
    }
}


#else  // CONFIG_BT_NIMBLE_ENABLED

// BT/NimBLE 未启用时的空实现
extern "C" bool ble_remote_init() {
    return false;
}

extern "C" void ble_remote_deinit() {}

extern "C" bool ble_remote_is_running() {
    return false;
}

extern "C" void ble_remote_send(const uint8_t* data, size_t len) {}

#endif  // CONFIG_BT_NIMBLE_ENABLED
