#include "ble_gamepad.h"

#include "sdkconfig.h"

#include "gamepad_scan.h"

#include <atomic>
#include <cstring>
#include <mutex>

#ifdef CONFIG_BT_NIMBLE_ENABLED

#include "xbox_ble_report.h"
#include "ble_remote_control.h"
#include "board_config.h"
#include "dog_move.h"
#include "robot.h"
#include "robot_action.h"
#include "system_info.h"

#include <driver/gpio.h>
#include <esp_bt.h>
#include <esp_log.h>
#include <nvs.h>

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "host/ble_store.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "host/ble_sm.h"
#include "os/os_mbuf.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr char TAG[] = "Gamepad";
constexpr uint16_t kHidService = 0x1812;
constexpr uint16_t kDisService = 0x180A;
constexpr uint16_t kPnpId = 0x2A50;
constexpr uint16_t kReport = 0x2A4D;
constexpr uint16_t kReportRef = 0x2908;
constexpr uint16_t kCccd = 0x2902;
constexpr uint16_t kXboxVendor = 0x045E;
constexpr int kMaxReports = 6;
constexpr int kPending = 0;
constexpr int kPaired = 1;
constexpr int kUnsupported = 3;

enum class Step : int {
    Idle = 0,
    NeedDisc,
    Ready,
};

struct ReportChr {
    uint16_t def;
    uint16_t val;
};

std::atomic<int> g_result{kPending};
std::atomic<bool> g_pair{false};
std::atomic<bool> g_scanning{false};
std::atomic<bool> g_connecting{false};
std::atomic<uint16_t> g_conn{BLE_HS_CONN_HANDLE_NONE};
std::atomic<bool> g_suspended{false};
std::atomic<bool> g_synced{false};

bool g_host_started = false;
bool g_have = false;
bool g_pad_laser = false;
uint8_t g_saved_type = 0xff;
uint8_t g_saved[6] = {};
uint8_t g_id_type = 0xff;
uint8_t g_id[6] = {};
uint8_t g_link_type = 0;
uint8_t g_link[6] = {};
char g_name[32] = {};
std::mutex g_name_mu;
XboxBleMemory g_memory{};
std::atomic<int> g_step{static_cast<int>(Step::Idle)};
uint16_t g_dis_start = 0;
uint16_t g_dis_end = 0;
uint16_t g_hid_start = 0;
uint16_t g_hid_end = 0;
uint16_t g_pnp = 0;
ReportChr g_reports[kMaxReports] = {};
int g_report_n = 0;
int g_report_i = 0;
uint16_t g_ref = 0;
uint16_t g_ccc = 0;

uint16_t Uuid16(const ble_uuid_any_t* uuid) {
    return ble_uuid_u16(&uuid->u);
}

Step StepNow() {
    return static_cast<Step>(g_step.load());
}

void SetStep(Step step) {
    g_step.store(static_cast<int>(step));
}

void CopyName(char* dst, size_t n) {
    std::lock_guard<std::mutex> lock(g_name_mu);
    memcpy(dst, g_name, n);
}

void RememberName(const ble_hs_adv_fields* fields) {
    if (fields->name == nullptr || fields->name_len == 0) {
        return;
    }
    size_t n = fields->name_len;
    if (n > sizeof(g_name) - 1) {
        n = sizeof(g_name) - 1;
    }
    std::lock_guard<std::mutex> lock(g_name_mu);
    memcpy(g_name, fields->name, n);
    g_name[n] = '\0';
}

bool SameAddr(uint8_t type, const uint8_t* val, const ble_addr_t* addr) {
    return type != 0xff && addr->type == type && memcmp(addr->val, val, 6) == 0;
}

bool SameSaved(const ble_addr_t* addr) {
    return g_have && (SameAddr(g_saved_type, g_saved, addr) || SameAddr(g_id_type, g_id, addr));
}

bool AdvertisesHid(const ble_hs_adv_fields* fields) {
    for (int i = 0; i < fields->num_uuids16; i++) {
        if (ble_uuid_u16(&fields->uuids16[i].u) == kHidService) {
            return true;
        }
    }
    return false;
}

void Deadman() {
    DogMoveCancel();
    vx = 0.0f;
    vyaw = 0.0f;
    if (g_pad_laser) {
        gpio_set_level(LASER_GPIO, 0);
        g_pad_laser = false;
    }
    g_memory = {};
}

void ApplyReport(const uint8_t* data, size_t len) {
    bool was_stopped = vx == 0.0f && vyaw == 0.0f;
    XboxBleEffect effect = XboxBleReport(&g_memory, data, len);
    if (effect.ignored) {
        return;
    }
    bool action = effect.stop || effect.wave || effect.sit || effect.hug || effect.stretch ||
                  effect.shaking || effect.reset;
    bool driving = effect.dog_vx != 0 || effect.dog_vyaw != 0;
    if (EngageGait(was_stopped, !action && driving)) {
        control_mode = 0;
        motor_speed = 0;
    }
    if (effect.stop || effect.wave || effect.sit || effect.hug || effect.stretch ||
        effect.shaking || effect.reset) {
        DogMoveCancel();
        vx = 0.0f;
        vyaw = 0.0f;
        if (effect.wave) {
            Action_ID = Wave_ID;
        } else if (effect.sit) {
            Action_ID = Sit_ID;
        } else if (effect.hug) {
            Action_ID = Hug_ID;
        } else if (effect.stretch) {
            Action_ID = Stretch_ID;
        } else if (effect.shaking) {
            Action_ID = Shaking_ID;
        } else if (effect.reset) {
            Action_ID = 0;
            Clear_State(2);
        }
    } else {
        if (effect.dog_vx != 0 || effect.dog_vyaw != 0) {
            Action_ID = 0;
        }
        int scaled_vx = 0;
        int scaled_vyaw = 0;
        XboxBleScale(effect.dog_vx, effect.dog_vyaw, &scaled_vx, &scaled_vyaw);
        DogMoveCancel();
        vx = (float)scaled_vx;
        vyaw = (float)scaled_vyaw;
    }
    if (effect.laser) {
        gpio_set_level(LASER_GPIO, 1);
        g_pad_laser = true;
    } else if (g_pad_laser) {
        gpio_set_level(LASER_GPIO, 0);
        g_pad_laser = false;
    }
}

void SavePeer(uint16_t conn) {
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc) == 0) {
        g_id_type = desc.peer_id_addr.type;
        memcpy(g_id, desc.peer_id_addr.val, 6);
    }
    nvs_handle_t handle;
    if (nvs_open("gamepad", NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    uint8_t blob[14];
    blob[0] = g_link_type;
    memcpy(blob + 1, g_link, 6);
    blob[7] = g_id_type;
    memcpy(blob + 8, g_id, 6);
    if (nvs_set_blob(handle, "peer", blob, sizeof(blob)) == ESP_OK) {
        nvs_commit(handle);
        g_saved_type = g_link_type;
        memcpy(g_saved, g_link, 6);
        g_have = true;
    }
    nvs_close(handle);
}

void ErasePeer() {
    g_have = false;
    g_saved_type = 0xff;
    g_id_type = 0xff;
    nvs_handle_t handle;
    if (nvs_open("gamepad", NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_erase_key(handle, "peer");
    nvs_commit(handle);
    nvs_close(handle);
}

void LoadPeer() {
    nvs_handle_t handle;
    if (nvs_open("gamepad", NVS_READONLY, &handle) != ESP_OK) {
        return;
    }
    uint8_t blob[14];
    size_t len = sizeof(blob);
    if (nvs_get_blob(handle, "peer", blob, &len) == ESP_OK && len == sizeof(blob)) {
        g_saved_type = blob[0];
        memcpy(g_saved, blob + 1, 6);
        g_id_type = blob[7];
        memcpy(g_id, blob + 8, 6);
        g_have = true;
    }
    nvs_close(handle);
}

void DeleteConnBond(uint16_t conn) {
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc) != 0) {
        return;
    }
    ble_store_util_delete_peer(&desc.peer_id_addr);
}

void MarkReady(uint16_t conn) {
    SetStep(Step::Ready);
    SavePeer(conn);
    char shown[32];
    CopyName(shown, sizeof(shown));
    ESP_LOGI(TAG, "paired %s", shown);
    SystemInfo::PrintHeapStats();
    if (g_pair.load()) {
        g_result.store(kPaired, std::memory_order_release);
    }
}

void RejectUnsupported(uint16_t conn) {
    DeleteConnBond(conn);
    if (g_pair.load() && g_result.load() == kPending) {
        g_result.store(kUnsupported, std::memory_order_release);
    }
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

int OnSubscribe(uint16_t conn, const struct ble_gatt_error* error, struct ble_gatt_attr* attr, void* arg) {
    (void)attr;
    (void)arg;
    if (conn != g_conn.load() || error->status != 0) {
        RejectUnsupported(conn);
        return 0;
    }
    MarkReady(conn);
    return 0;
}

void SubscribeNext(uint16_t conn);

int OnReportRef(uint16_t conn, const struct ble_gatt_error* error, struct ble_gatt_attr* attr, void* arg) {
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    uint8_t ref[2] = {};
    if (error->status == 0 && attr != nullptr && attr->om != nullptr &&
        OS_MBUF_PKTLEN(attr->om) >= 2) {
        os_mbuf_copydata(attr->om, 0, 2, ref);
    }
    if (ref[0] == 0x01 && ref[1] == 0x01 && g_ccc != 0) {
        uint8_t enable[2] = {0x01, 0x00};
        if (ble_gattc_write_flat(conn, g_ccc, enable, sizeof(enable), OnSubscribe, nullptr) != 0) {
            RejectUnsupported(conn);
        }
        return 0;
    }
    g_report_i++;
    SubscribeNext(conn);
    return 0;
}

int OnDescriptors(uint16_t conn, const struct ble_gatt_error* error, uint16_t chr_val_handle,
                  const struct ble_gatt_dsc* dsc, void* arg) {
    (void)chr_val_handle;
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    if (error->status != 0 && error->status != BLE_HS_EDONE) {
        RejectUnsupported(conn);
        return 0;
    }
    if (error->status == 0 && dsc != nullptr) {
        uint16_t uuid = Uuid16(&dsc->uuid);
        if (uuid == kReportRef) {
            g_ref = dsc->handle;
        } else if (uuid == kCccd) {
            g_ccc = dsc->handle;
        }
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        if (g_ref != 0) {
            if (ble_gattc_read(conn, g_ref, OnReportRef, nullptr) != 0) {
                RejectUnsupported(conn);
            }
            return 0;
        }
        g_report_i++;
        SubscribeNext(conn);
    }
    return 0;
}

void SubscribeNext(uint16_t conn) {
    if (g_report_i >= g_report_n || g_hid_end == 0) {
        RejectUnsupported(conn);
        return;
    }
    g_ref = 0;
    g_ccc = 0;
    uint16_t end = g_hid_end;
    if (g_report_i + 1 < g_report_n) {
        end = (uint16_t)(g_reports[g_report_i + 1].def - 1);
    }
    int rc = ble_gattc_disc_all_dscs(conn, g_reports[g_report_i].val, end, OnDescriptors, nullptr);
    if (rc != 0) {
        RejectUnsupported(conn);
    }
}

int OnHidChrs(uint16_t conn, const struct ble_gatt_error* error, const struct ble_gatt_chr* chr, void* arg) {
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    if (error->status != 0 && error->status != BLE_HS_EDONE) {
        RejectUnsupported(conn);
        return 0;
    }
    if (error->status == 0 && chr != nullptr && Uuid16(&chr->uuid) == kReport) {
        if (g_report_n < kMaxReports) {
            g_reports[g_report_n].def = chr->def_handle;
            g_reports[g_report_n].val = chr->val_handle;
            g_report_n++;
        }
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        g_report_i = 0;
        SubscribeNext(conn);
    }
    return 0;
}

int OnPnp(uint16_t conn, const struct ble_gatt_error* error, struct ble_gatt_attr* attr, void* arg) {
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    uint8_t body[7] = {};
    if (error->status != 0 || attr == nullptr || attr->om == nullptr || OS_MBUF_PKTLEN(attr->om) < 3) {
        RejectUnsupported(conn);
        return 0;
    }
    os_mbuf_copydata(attr->om, 0, 3, body);
    uint16_t vendor = (uint16_t)body[1] | ((uint16_t)body[2] << 8);
    if (vendor != kXboxVendor || g_hid_start == 0) {
        RejectUnsupported(conn);
        return 0;
    }
    g_report_n = 0;
    if (ble_gattc_disc_all_chrs(conn, g_hid_start, g_hid_end, OnHidChrs, nullptr) != 0) {
        RejectUnsupported(conn);
    }
    return 0;
}

int OnDisChrs(uint16_t conn, const struct ble_gatt_error* error, const struct ble_gatt_chr* chr, void* arg) {
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    if (error->status != 0 && error->status != BLE_HS_EDONE) {
        RejectUnsupported(conn);
        return 0;
    }
    if (error->status == 0 && chr != nullptr && Uuid16(&chr->uuid) == kPnpId) {
        g_pnp = chr->val_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        if (g_pnp == 0 || ble_gattc_read(conn, g_pnp, OnPnp, nullptr) != 0) {
            RejectUnsupported(conn);
        }
    }
    return 0;
}

int OnServices(uint16_t conn, const struct ble_gatt_error* error, const struct ble_gatt_svc* service, void* arg) {
    (void)arg;
    if (conn != g_conn.load()) {
        return 0;
    }
    if (error->status != 0 && error->status != BLE_HS_EDONE) {
        RejectUnsupported(conn);
        return 0;
    }
    if (error->status == 0 && service != nullptr) {
        uint16_t uuid = Uuid16(&service->uuid);
        if (uuid == kDisService) {
            g_dis_start = service->start_handle;
            g_dis_end = service->end_handle;
        } else if (uuid == kHidService) {
            g_hid_start = service->start_handle;
            g_hid_end = service->end_handle;
        }
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        if (g_dis_start == 0 ||
            ble_gattc_disc_all_chrs(conn, g_dis_start, g_dis_end, OnDisChrs, nullptr) != 0) {
            RejectUnsupported(conn);
        }
    }
    return 0;
}

void BeginDiscover(uint16_t conn) {
    if (StepNow() != Step::NeedDisc) {
        return;
    }
    SetStep(Step::Idle);
    g_dis_start = 0;
    g_dis_end = 0;
    g_hid_start = 0;
    g_hid_end = 0;
    g_pnp = 0;
    if (ble_gattc_disc_all_svcs(conn, OnServices, nullptr) != 0) {
        RejectUnsupported(conn);
    }
}

void UpdateConnParams(uint16_t conn) {
    struct ble_gap_upd_params params;
    memset(&params, 0, sizeof(params));
    params.itvl_min = 12;
    params.itvl_max = 24;
    params.latency = 0;
    params.supervision_timeout = 100;
    int rc = ble_gap_update_params(conn, &params);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_update_params failed rc=%d, keeping the controller values", rc);
    }
}

void StartScan(bool active);

int GapEvent(struct ble_gap_event* event, void* arg) {
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_DISC: {
            if (g_suspended.load() || g_connecting.load() ||
                g_conn.load() != BLE_HS_CONN_HANDLE_NONE) {
                return 0;
            }
            struct ble_hs_adv_fields fields;
            if (ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data) != 0) {
                return 0;
            }
            bool wanted = g_pair.load() ? AdvertisesHid(&fields) : SameSaved(&event->disc.addr);
            if (!wanted) {
                return 0;
            }
            RememberName(&fields);
            g_link_type = event->disc.addr.type;
            memcpy(g_link, event->disc.addr.val, 6);
            g_connecting = true;
            ble_gap_disc_cancel();
            uint8_t own = 0;
            if (ble_hs_id_infer_auto(0, &own) != 0 ||
                ble_gap_connect(own, &event->disc.addr, 10000, nullptr, GapEvent, nullptr) != 0) {
                g_connecting = false;
                g_scanning = false;
            }
            return 0;
        }
        case BLE_GAP_EVENT_DISC_COMPLETE:
            g_scanning = false;
            return 0;
        case BLE_GAP_EVENT_CONNECT: {
            g_connecting = false;
            g_scanning = false;
            if (event->connect.status != 0) {
                ESP_LOGW(TAG, "connect failed status=%d", event->connect.status);
                g_conn = BLE_HS_CONN_HANDLE_NONE;
                SetStep(Step::Idle);
                return 0;
            }
            g_conn = event->connect.conn_handle;
            SetStep(Step::NeedDisc);
            UpdateConnParams(event->connect.conn_handle);
            int rc = ble_gap_security_initiate(event->connect.conn_handle);
            if (rc == BLE_HS_EALREADY || rc != 0) {
                BeginDiscover(event->connect.conn_handle);
            }
            return 0;
        }
        case BLE_GAP_EVENT_DISCONNECT:
            g_conn = BLE_HS_CONN_HANDLE_NONE;
            g_connecting = false;
            SetStep(Step::Idle);
            Deadman();
            ESP_LOGI(TAG, "gamepad disconnected reason=%d", event->disconnect.reason);
            if (!g_suspended.load() && g_have && !g_pair.load()) {
                StartScan(false);
            }
            return 0;
        case BLE_GAP_EVENT_CONN_UPDATE:
            if (event->conn_update.status != 0) {
                ESP_LOGW(TAG, "peer kept its connection parameters, status=%d",
                         event->conn_update.status);
            }
            return 0;
        case BLE_GAP_EVENT_ENC_CHANGE:
            if (event->enc_change.status != 0) {
                ESP_LOGW(TAG, "encryption failed status=%d", event->enc_change.status);
            }
            BeginDiscover(event->enc_change.conn_handle);
            return 0;
        case BLE_GAP_EVENT_NOTIFY_RX: {
            if (event->notify_rx.om == nullptr) {
                return 0;
            }
            uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
            uint8_t buf[32];
            if (len > sizeof(buf)) {
                len = sizeof(buf);
            }
            if (len == 0 || os_mbuf_copydata(event->notify_rx.om, 0, len, buf) != 0) {
                return 0;
            }
            ApplyReport(buf, len);
            return 0;
        }
        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
                ble_store_util_delete_peer(&desc.peer_id_addr);
            }
            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
        case BLE_GAP_EVENT_PASSKEY_ACTION: {
            struct ble_sm_io io;
            memset(&io, 0, sizeof(io));
            if (event->passkey.params.action == BLE_SM_IOACT_NUMCMP) {
                io.action = event->passkey.params.action;
                io.numcmp_accept = 1;
                ble_sm_inject_io(event->passkey.conn_handle, &io);
            }
            return 0;
        }
        default:
            return 0;
    }
}

void StartScan(bool active) {
    if (g_suspended.load() || !g_synced.load()) {
        return;
    }
    uint8_t own = 0;
    if (ble_hs_id_infer_auto(0, &own) != 0) {
        return;
    }
    ble_gap_disc_cancel();
    struct ble_gap_disc_params params;
    memset(&params, 0, sizeof(params));
    params.passive = active ? 0 : 1;
    params.filter_duplicates = active ? 1 : 0;
    params.itvl = active ? 0x50 : 2048;
    params.window = 48;
    int32_t duration = active ? 30000 : BLE_HS_FOREVER;
    int rc = ble_gap_disc(own, duration, &params, GapEvent, nullptr);
    g_scanning = (rc == 0);
    if (rc != 0) {
        ESP_LOGW(TAG, "scan failed rc=%d", rc);
    }
}

void ArmScan() {
    bool pairing = g_pair.load() && g_result.load() == kPending;
    GamepadScan plan = PlanGamepadScan(g_synced.load(), g_suspended.load(), g_connecting.load(),
                                       g_conn.load() != BLE_HS_CONN_HANDLE_NONE, g_scanning.load(),
                                       pairing, g_have);
    if (plan == GamepadScan::kActive) {
        StartScan(true);
    } else if (plan == GamepadScan::kPassive) {
        StartScan(false);
    }
}

void OnSync() {
    g_synced = true;
    ArmScan();
}

void OnReset(int reason) {
    g_synced = false;
    g_scanning = false;
    ESP_LOGW(TAG, "NimBLE reset reason=%d", reason);
}

void HostTask(void* param) {
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

struct SavedSm {
    bool have;
    decltype(ble_hs_cfg.sm_io_cap) io_cap;
    decltype(ble_hs_cfg.sm_bonding) bonding;
    decltype(ble_hs_cfg.sm_mitm) mitm;
    decltype(ble_hs_cfg.sm_sc) sc;
    decltype(ble_hs_cfg.sm_our_key_dist) our_key;
    decltype(ble_hs_cfg.sm_their_key_dist) their_key;
    decltype(ble_hs_cfg.store_status_cb) store_status;
};

SavedSm g_saved_sm{};

void RestoreBlufiSecurity() {
    if (!g_saved_sm.have) {
        return;
    }
    ble_hs_cfg.sm_io_cap = g_saved_sm.io_cap;
    ble_hs_cfg.sm_bonding = g_saved_sm.bonding;
    ble_hs_cfg.sm_mitm = g_saved_sm.mitm;
    ble_hs_cfg.sm_sc = g_saved_sm.sc;
    ble_hs_cfg.sm_our_key_dist = g_saved_sm.our_key;
    ble_hs_cfg.sm_their_key_dist = g_saved_sm.their_key;
    ble_hs_cfg.store_status_cb = g_saved_sm.store_status;
}

void ConfigureSecurity() {
    if (!g_saved_sm.have) {
        g_saved_sm.io_cap = ble_hs_cfg.sm_io_cap;
        g_saved_sm.bonding = ble_hs_cfg.sm_bonding;
        g_saved_sm.mitm = ble_hs_cfg.sm_mitm;
        g_saved_sm.sc = ble_hs_cfg.sm_sc;
        g_saved_sm.our_key = ble_hs_cfg.sm_our_key_dist;
        g_saved_sm.their_key = ble_hs_cfg.sm_their_key_dist;
        g_saved_sm.store_status = ble_hs_cfg.store_status_cb;
        g_saved_sm.have = true;
    }
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
}

bool EnsureHost() {
    esp_bt_controller_status_t status = esp_bt_controller_get_status();
    if (status == ESP_BT_CONTROLLER_STATUS_ENABLED) {
        g_synced = true;
        ConfigureSecurity();
        return true;
    }
    if (g_host_started) {
        return true;
    }
    if (nimble_port_init() != 0) {
        ESP_LOGE(TAG, "nimble_port_init failed");
        return false;
    }
    ble_hs_cfg.sync_cb = OnSync;
    ble_hs_cfg.reset_cb = OnReset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ConfigureSecurity();
    nimble_port_freertos_init(HostTask);
    g_host_started = true;
    return true;
}

}  // namespace

GamepadCall gamepad_pair() {
    GamepadCall call{};
    call.error = "No gamepad found";
    if (ble_remote_is_running() || g_suspended.load()) {
        call.error = "BLE remote active";
        return call;
    }
    if (StepNow() == Step::Ready && g_conn.load() != BLE_HS_CONN_HANDLE_NONE) {
        call.ok = true;
        CopyName(call.name, sizeof(call.name));
        RestoreBlufiSecurity();
        return call;
    }
    {
        std::lock_guard<std::mutex> lock(g_name_mu);
        g_name[0] = '\0';
    }
    g_result.store(kPending);
    g_pair = true;
    if (!EnsureHost()) {
        g_pair = false;
        RestoreBlufiSecurity();
        return call;
    }
    ArmScan();
    int limit = 600;
    for (int i = 0; i < limit; i++) {
        int result = g_result.load(std::memory_order_acquire);
        if (result != kPending) {
            break;
        }
        if (g_conn.load() != BLE_HS_CONN_HANDLE_NONE && i >= 599) {
            limit = 800;
        }
        ArmScan();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    int result = g_result.load(std::memory_order_acquire);
    g_pair = false;
    if (result == kPaired) {
        call.ok = true;
        call.error = nullptr;
        CopyName(call.name, sizeof(call.name));
        RestoreBlufiSecurity();
        return call;
    }
    ble_gap_disc_cancel();
    g_scanning = false;
    if (result != kUnsupported && g_conn.load() != BLE_HS_CONN_HANDLE_NONE && StepNow() != Step::Ready) {
        ble_gap_terminate(g_conn.load(), BLE_ERR_REM_USER_CONN_TERM);
    }
    if (result == kUnsupported) {
        call.error = "Unsupported gamepad";
    }
    if (g_have && g_conn.load() == BLE_HS_CONN_HANDLE_NONE) {
        ArmScan();
    }
    RestoreBlufiSecurity();
    return call;
}

bool gamepad_forget() {
    g_pair = false;
    g_result.store(kPending);
    ble_addr_t saved{};
    saved.type = g_saved_type;
    memcpy(saved.val, g_saved, 6);
    ble_addr_t identity{};
    identity.type = g_id_type;
    memcpy(identity.val, g_id, 6);
    bool had = g_have;
    ErasePeer();
    ble_gap_disc_cancel();
    g_scanning = false;
    uint16_t conn = g_conn.load();
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        DeleteConnBond(conn);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    if (had && saved.type != 0xff) {
        ble_store_util_delete_peer(&saved);
    }
    if (identity.type != 0xff) {
        ble_store_util_delete_peer(&identity);
    }
    Deadman();
    return true;
}

bool gamepad_connected() {
    if (g_suspended.load()) {
        return false;
    }
    return g_conn.load() != BLE_HS_CONN_HANDLE_NONE;
}

void gamepad_remote_set(bool enabled) {
    g_suspended = enabled;
    if (enabled) {
        g_pair = false;
        ble_gap_disc_cancel();
        g_scanning = false;
        uint16_t conn = g_conn.load();
        if (conn != BLE_HS_CONN_HANDLE_NONE) {
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        }
        Deadman();
        return;
    }
    if (g_have && g_conn.load() == BLE_HS_CONN_HANDLE_NONE) {
        ArmScan();
    }
}

void gamepad_boot() {
    LoadPeer();
    if (!g_have) {
        return;
    }
    if (ble_remote_is_running()) {
        g_suspended = true;
    }
}

void gamepad_on_wifi() {
    if (!g_have || g_suspended.load() || ble_remote_is_running()) {
        return;
    }
    if (!EnsureHost()) {
        return;
    }
    ArmScan();
}

#else

GamepadCall gamepad_pair() {
    GamepadCall call{};
    call.error = "No gamepad found";
    return call;
}

bool gamepad_forget() {
    return true;
}

void gamepad_remote_set(bool enabled) {
    (void)enabled;
}

bool gamepad_connected() {
    return false;
}

void gamepad_boot() {}

void gamepad_on_wifi() {}

#endif
