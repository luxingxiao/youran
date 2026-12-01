#include "ble_service.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char name[] = "Youran";
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
// Only the NimBLE host modifies live state and the index-to-address mapping.
static youran_ble_view_t live, published;
static ble_addr_t addresses[YOURAN_BLE_PEERS];
static uint8_t own_type;
static uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
static bool started, pending;
static youran_ble_action_t action;
static unsigned selected;
static struct ble_npl_event command;

static void publish(void)
{
    portENTER_CRITICAL(&lock);
    published = live;
    portEXIT_CRITICAL(&lock);
}

void youran_ble_snapshot(youran_ble_view_t *out)
{
    portENTER_CRITICAL(&lock);
    *out = published;
    portEXIT_CRITICAL(&lock);
}

static void address_text(const ble_addr_t *addr, char text[18])
{
    const uint8_t *a = addr->val;
    snprintf(text, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[5],a[4],a[3],a[2],a[1],a[0]);
}

static void discovery(const struct ble_gap_disc_desc *d)
{
    unsigned i = 0;
    while (i < live.count && ble_addr_cmp(&addresses[i], &d->addr)) ++i;
    if (i == YOURAN_BLE_PEERS) return;
    if (i == live.count) {
        if (d->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
            d->event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND) return;
        addresses[i] = d->addr;
        ++live.count;
        address_text(&d->addr, live.peers[i]);
    }
    struct ble_hs_adv_fields fields;
    if (!ble_hs_adv_parse_fields(&fields, d->data, d->length_data) && fields.name_len) {
        char addr[18];
        address_text(&d->addr, addr);
        snprintf(live.peers[i], sizeof(live.peers[i]), "%.*s  %s",
                 fields.name_len > 28 ? 28 : fields.name_len, (const char *)fields.name, addr);
    }
    publish();
}

static int gap_event(struct ble_gap_event *e, void *arg)
{
    switch (e->type) {
    case BLE_GAP_EVENT_DISC:
        discovery(&e->disc);
        return 0;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        live.scanning = false;
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        live.advertising = false;
        break;
    case BLE_GAP_EVENT_CONNECT:
        live.connecting = false;
        live.advertising = ble_gap_adv_active();
        if (e->connect.status) {
            snprintf(live.status, sizeof(live.status), "连接失败 (%d)", e->connect.status);
        } else {
            struct ble_gap_conn_desc desc;
            char addr[18] = "";
            handle = e->connect.conn_handle;
            if (!ble_gap_conn_find(handle, &desc)) address_text(&desc.peer_ota_addr, addr);
            live.connected = true;
            snprintf(live.status, sizeof(live.status), "已连接 %s", addr);
            ESP_LOGI("youran_ble", "BLE link established");
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        handle = BLE_HS_CONN_HANDLE_NONE;
        live.connected = live.connecting = false;
        snprintf(live.status, sizeof(live.status), "已断开");
        ESP_LOGI("youran_ble", "BLE disconnected, reason %d", e->disconnect.reason);
        break;
    default:
        return 0;
    }
    publish();
    return 0;
}

static void execute(struct ble_npl_event *unused)
{
    int rc = BLE_HS_EBUSY;
    if (action == BLE_DISCONNECT) {
        if (live.connected) rc = ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
        else if (live.connecting) rc = ble_gap_conn_cancel();
    } else if (live.ready && !live.connected && !live.connecting) {
        if (action == BLE_ADVERTISE && live.advertising) {
            rc = ble_gap_adv_stop();
        } else {
            if (live.scanning) ble_gap_disc_cancel();
            if (live.advertising) ble_gap_adv_stop();
            if (action == BLE_SCAN) {
                struct ble_gap_disc_params params = {.filter_duplicates = 1};
                live.count = 0;
                rc = ble_gap_disc(own_type, 8000, &params, gap_event, NULL);
            } else if (action == BLE_CONNECT && selected < live.count) {
                rc = ble_gap_connect(own_type, &addresses[selected], 15000, NULL, gap_event, NULL);
                live.connecting = rc == 0;
            } else if (action == BLE_ADVERTISE) {
                struct ble_hs_adv_fields fields = {.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
                    .name = (uint8_t *)name, .name_len = sizeof(name)-1, .name_is_complete = 1};
                struct ble_gap_adv_params params = {.conn_mode = BLE_GAP_CONN_MODE_UND,
                    .disc_mode = BLE_GAP_DISC_MODE_GEN};
                rc = ble_gap_adv_set_fields(&fields);
                if (!rc) rc = ble_gap_adv_start(own_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
            }
        }
    }
    live.scanning = ble_gap_disc_active();
    live.advertising = ble_gap_adv_active();
    if (rc) snprintf(live.status, sizeof(live.status), "操作失败 (%d)", rc);
    else if (action != BLE_DISCONNECT) live.status[0] = 0;
    publish();
    portENTER_CRITICAL(&lock);
    pending = false;
    portEXIT_CRITICAL(&lock);
}

bool youran_ble_request(youran_ble_action_t request, unsigned index)
{
    portENTER_CRITICAL(&lock);
    bool accept = published.ready && !pending;
    if (accept) {
        pending = true;
        action = request;
        selected = index;
    }
    portEXIT_CRITICAL(&lock);
    if (accept) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &command);
    return accept;
}

static void synced(void)
{
    live.ready = ble_hs_id_infer_auto(0, &own_type) == 0;
    publish();
}

static void reset(int reason)
{
    handle = BLE_HS_CONN_HANDLE_NONE;
    memset(&live, 0, sizeof(live));
    snprintf(live.status, sizeof(live.status), "蓝牙重启 (%d)", reason);
    publish();
}

static void host(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// Called only from the Settings page, on the LVGL task.
bool youran_ble_start(void)
{
    if (started) return true;
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = synced;
    ble_hs_cfg.reset_cb = reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(name);
    ble_npl_event_init(&command, execute, NULL);
    started = true;
    nimble_port_freertos_init(host);
    return true;
}
