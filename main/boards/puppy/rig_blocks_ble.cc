#include "sdkconfig.h"

#ifdef CONFIG_BT_NIMBLE_ENABLED

#include "rig_blocks_ble.h"

#include "rig_repl.h"
#include "robot.h"
#include "robot_action.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include "host/ble_hs.h"
#include "host/ble_gatt.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"

static_assert(Wave_ID == 1, "Wave_ID must match the REPL wave action");

static const char* TAG = "RigBlocks";

static ble_uuid128_t g_svc_uuid = BLE_UUID128_INIT(
    kRigBlocksUuidService[0], kRigBlocksUuidService[1], kRigBlocksUuidService[2],
    kRigBlocksUuidService[3], kRigBlocksUuidService[4], kRigBlocksUuidService[5],
    kRigBlocksUuidService[6], kRigBlocksUuidService[7], kRigBlocksUuidService[8],
    kRigBlocksUuidService[9], kRigBlocksUuidService[10], kRigBlocksUuidService[11],
    kRigBlocksUuidService[12], kRigBlocksUuidService[13], kRigBlocksUuidService[14],
    kRigBlocksUuidService[15]);

static ble_uuid128_t g_rx_uuid = BLE_UUID128_INIT(
    kRigBlocksUuidRx[0], kRigBlocksUuidRx[1], kRigBlocksUuidRx[2], kRigBlocksUuidRx[3],
    kRigBlocksUuidRx[4], kRigBlocksUuidRx[5], kRigBlocksUuidRx[6], kRigBlocksUuidRx[7],
    kRigBlocksUuidRx[8], kRigBlocksUuidRx[9], kRigBlocksUuidRx[10], kRigBlocksUuidRx[11],
    kRigBlocksUuidRx[12], kRigBlocksUuidRx[13], kRigBlocksUuidRx[14], kRigBlocksUuidRx[15]);

static ble_uuid128_t g_tx_uuid = BLE_UUID128_INIT(
    kRigBlocksUuidTx[0], kRigBlocksUuidTx[1], kRigBlocksUuidTx[2], kRigBlocksUuidTx[3],
    kRigBlocksUuidTx[4], kRigBlocksUuidTx[5], kRigBlocksUuidTx[6], kRigBlocksUuidTx[7],
    kRigBlocksUuidTx[8], kRigBlocksUuidTx[9], kRigBlocksUuidTx[10], kRigBlocksUuidTx[11],
    kRigBlocksUuidTx[12], kRigBlocksUuidTx[13], kRigBlocksUuidTx[14], kRigBlocksUuidTx[15]);

static uint16_t g_rx_handle = 0;
static uint16_t g_tx_handle = 0;
static uint16_t g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static bool g_accepting = false;
static unsigned g_applied_seq = 0;

static void rig_blocks_log_heap() {
    size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    ESP_LOGW(TAG, "RigBlocks heap internal=%u psram=%u",
             static_cast<unsigned>(internal), static_cast<unsigned>(psram));
}

static void rig_blocks_apply() {
    RigReplMotion motion = RigReplMotionNow();
    if (motion.seq == g_applied_seq) {
        return;
    }
    g_applied_seq = motion.seq;
    switch (motion.effect) {
        case kRigEffectStand:
            Clear_State(2);
            break;
        case kRigEffectForward:
            vx = motion.vx;
            vyaw = motion.vyaw;
            control_mode = motion.control_mode;
            motor_speed = static_cast<uint16_t>(motion.motor_speed);
            Action_ID = static_cast<uint8_t>(motion.action_id);
            break;
        case kRigEffectStop:
        case kRigEffectHalt:
            vx = 0.0f;
            vyaw = 0.0f;
            control_mode = 0;
            motor_speed = 0;
            Action_ID = 0;
            break;
        case kRigEffectWave:
            vx = 0.0f;
            vyaw = 0.0f;
            control_mode = 0;
            Action_ID = Wave_ID;
            break;
        default:
            break;
    }
}

static void rig_blocks_flush();

static void rig_blocks_flush_from_script(void* user) {
    (void)user;
    ble_hs_lock();
    rig_blocks_flush();
    ble_hs_unlock();
}

static void rig_blocks_flush() {
    if (!g_accepting || g_conn_handle == BLE_HS_CONN_HANDLE_NONE || g_tx_handle == 0) {
        RigReplDiscardPending();
        return;
    }
    uint8_t buf[244];
    size_t n = 0;
    while ((n = RigReplDrain(buf, sizeof(buf))) > 0) {
        struct os_mbuf* om = ble_hs_mbuf_from_flat(buf, n);
        if (om == nullptr) {
            ESP_LOGW(TAG, "notify alloc failed bytes=%u", static_cast<unsigned>(n));
            RigReplDiscardPending();
            return;
        }
        int rc = ble_gatts_notify_custom(g_conn_handle, g_tx_handle, om);
        if (rc != 0) {
            ESP_LOGW(TAG, "notify failed rc=%d bytes=%u", rc, static_cast<unsigned>(n));
            RigReplDiscardPending();
            return;
        }
    }
}

static int rig_blocks_access(uint16_t conn_handle, uint16_t attr_handle,
                             struct ble_gatt_access_ctxt* ctxt, void* arg) {
    (void)conn_handle;
    (void)arg;
    if (!g_accepting || ctxt == nullptr || ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return 0;
    }
    if (attr_handle != g_rx_handle || ctxt->om == nullptr) {
        return 0;
    }
    uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    uint16_t off = 0;
    int64_t now_ms = esp_timer_get_time() / 1000;
    uint8_t buf[128];
    while (off < len) {
        uint16_t n = static_cast<uint16_t>(len - off);
        if (n > sizeof(buf)) {
            n = sizeof(buf);
        }
        if (os_mbuf_copydata(ctxt->om, off, n, buf) != 0) {
            return 0;
        }
        RigReplFeed(buf, n, now_ms);
        off = static_cast<uint16_t>(off + n);
    }
    rig_blocks_apply();
    rig_blocks_flush();
    return 0;
}

static const struct ble_gatt_svc_def g_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &g_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                .uuid = &g_rx_uuid.u,
                .access_cb = rig_blocks_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                .val_handle = &g_rx_handle,
            },
            {
                .uuid = &g_tx_uuid.u,
                .access_cb = rig_blocks_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &g_tx_handle,
            },
            {0},
        },
    },
    {0},
};

const struct ble_gatt_svc_def* rig_blocks_gatt_services() {
    return g_svcs;
}

void rig_blocks_on_start() {
    g_accepting = true;
    g_applied_seq = 0;
    RigReplReset();
    RigReplSetNotifyMax(20);
    RigReplSetFlush(rig_blocks_flush_from_script, nullptr);
    rig_blocks_log_heap();
}

void rig_blocks_on_stop() {
    g_accepting = false;
    RigReplOnDisconnect();
    rig_blocks_apply();
    g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
}

void rig_blocks_on_connect(uint16_t conn_handle) {
    g_conn_handle = conn_handle;
    rig_blocks_log_heap();
    RigReplOnConnect();
    rig_blocks_flush();
}

void rig_blocks_on_disconnect() {
    rig_blocks_log_heap();
    RigReplOnDisconnect();
    rig_blocks_apply();
    g_conn_handle = BLE_HS_CONN_HANDLE_NONE;
}

void rig_blocks_on_subscribe(uint16_t attr_handle, int cur_notify) {
    if (!g_accepting || attr_handle != g_tx_handle || !cur_notify) {
        return;
    }
    RigReplOnSubscribe();
    rig_blocks_flush();
}

void rig_blocks_set_mtu(uint16_t mtu) {
    if (mtu > 3) {
        RigReplSetNotifyMax(static_cast<size_t>(mtu - 3));
    }
}

#else

#include "rig_blocks_ble.h"

const struct ble_gatt_svc_def* rig_blocks_gatt_services() {
    return nullptr;
}

void rig_blocks_on_start() {}
void rig_blocks_on_stop() {}
void rig_blocks_on_connect(uint16_t) {}
void rig_blocks_on_disconnect() {}
void rig_blocks_on_subscribe(uint16_t, int) {}
void rig_blocks_set_mtu(uint16_t) {}

#endif
