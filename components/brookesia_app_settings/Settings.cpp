#include "round_ui.hpp"
// Round-screen Settings: all main entries fit the visible home page.
#include "esp_brookesia.hpp"
#include "Settings.hpp"
#include "settings_service.h"
#include "wifi_manager.h"
#include "bsp/board.h"
#include "esp_netif.h"
#include "location_service.h"
#include "battery_service.h"
#include <cstdio>
#include <cstring>
#include <new>

LV_IMAGE_DECLARE(img_app_settings);
LV_FONT_DECLARE(lv_font_zh_cn_16);

namespace {
constexpr uint32_t BACKGROUND = 0xf3f6fb, INK = 0x1d2b42, MUTED = 0x78859a, ACCENT = 0x376df6;
constexpr int CONTENT_W = 248;
enum Action { BACK = 1, OPEN_STATUS, OPEN_WIFI, OPEN_ABOUT, SCAN, PREVIOUS, NEXT, BRIGHTNESS, VOLUME, OPEN_SETUP, WIFI_DISCONNECT, OPEN_BLE, SCAN_BLE, ADVERTISE_BLE, DISCONNECT_BLE, BLE_ROW = 100 };

lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int width,
                const lv_font_t *font = &lv_font_zh_cn_16, uint32_t color = INK)
{
    auto *obj = lv_label_create(parent);
    lv_obj_set_pos(obj, round_ui::px(x), round_ui::px(y));
    lv_obj_set_width(obj, round_ui::px(width));
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_text(obj, text);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h)
{
    auto *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, round_ui::px(x), round_ui::px(y)); lv_obj_set_size(obj, round_ui::px(w), round_ui::px(h));
    lv_obj_set_style_bg_color(obj, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, round_ui::px(14), 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                 Action action, lv_event_cb_t callback, void *context, bool primary = false)
{
    auto *obj = box(parent, x, y, w, h);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? ACCENT : 0xffffff), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(primary ? 0x2555d5 : 0xe4ebf7), LV_STATE_PRESSED);
    lv_obj_set_style_opa(obj, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_user_data(obj, reinterpret_cast<void *>(action));
    lv_obj_add_event_cb(obj, callback, LV_EVENT_CLICKED, context);
    if (text) {
        const bool arrow = action == BACK || action == PREVIOUS || action == NEXT;
        auto *caption = label(obj, text, 0, 0, w, arrow ? &lv_font_montserrat_20 : &lv_font_zh_cn_16,
                              primary ? 0xffffff : INK);
        lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(caption);
    }
    return obj;
}

void set_text(lv_obj_t *obj, const char *text)
{
    if (obj && std::strcmp(lv_label_get_text(obj), text)) lv_label_set_text(obj, text);
}
void enabled(lv_obj_t *obj, bool value)
{
    if (value) lv_obj_remove_state(obj, LV_STATE_DISABLED);
    else lv_obj_add_state(obj, LV_STATE_DISABLED);
}
}

namespace esp_brookesia::apps {
Settings *Settings::instance_;
Settings *Settings::requestInstance(bool status, bool navigation)
{
    if (!instance_) instance_ = new (std::nothrow) Settings(status, navigation);
    return instance_;
}
Settings::Settings(bool status, bool navigation) : App("设置", &img_app_settings, true, status, navigation) {}
Settings::~Settings() { instance_ = nullptr; }
bool Settings::init() { return settings_service_start(); }

bool Settings::run()
{
    root_ = box(lv_screen_active(), 0, 0, 360, 360);
    lv_obj_set_style_radius(root_, round_ui::px(0), 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(BACKGROUND), 0);
    button(root_, LV_SYMBOL_LEFT, 76, 40, 36, 36, BACK, event, this);
    title_ = label(root_, "设置", 118, 46, 166, &lv_font_zh_cn_16);
    body_ = box(root_, (360-CONTENT_W)/2, 88, CONTENT_W, 210);
    lv_obj_set_style_bg_opa(body_, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(body_, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(body_, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_set_scrollbar_mode(body_, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_scroll_dir(body_, LV_DIR_VER);
    lv_obj_set_style_pad_bottom(body_, round_ui::px(12), 0);
    scroll_hint_ = label(root_, "滚动查看详情", 108, 316, 144, &lv_font_zh_cn_16, MUTED);
    lv_obj_set_style_text_align(scroll_hint_, LV_TEXT_ALIGN_CENTER, 0);
    show(HOME);
    timer_ = lv_timer_create(poll, 150, this);
    if (!timer_) { close(); return false; }
    return true;
}

void Settings::commit_controls()
{
    if (dirty_[0]) settings_service_set_brightness(current_[0], true);
    if (dirty_[1]) settings_service_set_volume(current_[1], true);
    dirty_[0] = dirty_[1] = false;
}

void Settings::show(Page page)
{
    commit_controls();
    if(page_==PROVISION && page!=PROVISION) wifi_manager_stop_provisioning();
    lv_obj_clean(body_);
    lv_obj_scroll_to_y(body_, 0, LV_ANIM_OFF);
    page_ = page;
    std::memset(ble_rows_, 0, sizeof(ble_rows_));
    lv_obj_remove_flag(scroll_hint_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_bottom(body_, round_ui::px(page == HOME ? 0 : 12), 0);
    qr_ = qr_hint_ = nullptr;
    portal_requested_ = qr_valid_ = false;
    qr_ssid_[0] = '\0';
    std::memset(sliders_, 0, sizeof(sliders_));
    std::memset(percent_, 0, sizeof(percent_));
    std::memset(notes_, 0, sizeof(notes_));
    std::memset(values_, 0, sizeof(values_));
    if (page == HOME) {
        set_text(title_, "设置");
        const char *names[] = {"亮度", "音量"};
        const char *icons[] = {LV_SYMBOL_IMAGE, LV_SYMBOL_VOLUME_MAX};
        for (int i = 0; i < 2; ++i) {
            auto *card = box(body_, 0, i * 64, CONTENT_W, 56);
            label(card, icons[i], 12, 6, 22, &lv_font_montserrat_18, ACCENT);
            label(card, names[i], 40, 6, 136, &lv_font_zh_cn_16);
            percent_[i] = label(card, "", 180, 6, 54, &lv_font_montserrat_18);
            lv_obj_set_style_text_align(percent_[i], LV_TEXT_ALIGN_RIGHT, 0);
            sliders_[i] = lv_slider_create(card);
            lv_obj_set_pos(sliders_[i], round_ui::px(22), round_ui::px(32)); lv_obj_set_size(sliders_[i], round_ui::px(204), round_ui::px(5));
            lv_slider_set_range(sliders_[i], i == 0 ? 10 : 0, 100);
            lv_obj_set_style_bg_color(sliders_[i], lv_color_hex(0xe2e9f5), LV_PART_MAIN);
            lv_obj_set_style_bg_color(sliders_[i], lv_color_hex(ACCENT), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(sliders_[i], lv_color_hex(ACCENT), LV_PART_KNOB);
            lv_obj_set_style_pad_all(sliders_[i], round_ui::px(7), LV_PART_KNOB);
            lv_obj_set_ext_click_area(sliders_[i], round_ui::px(10));
            lv_obj_remove_flag(sliders_[i], LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_user_data(sliders_[i], reinterpret_cast<void *>(i == 0 ? BRIGHTNESS : VOLUME));
            lv_obj_add_event_cb(sliders_[i], event, LV_EVENT_ALL, this);
            notes_[i] = label(card, "", 14, 43, 220, &lv_font_zh_cn_16, MUTED);
            lv_label_set_long_mode(notes_[i], LV_LABEL_LONG_DOT);
        }
        enabled(sliders_[1], BSP_CAPS_AUDIO_SPEAKER);
        const char *titles[] = {"连接状态", "Wi-Fi 扫描", "连接 Wi-Fi", "设备信息", "蓝牙"};
        const Action actions[] = {OPEN_STATUS, OPEN_WIFI, OPEN_SETUP, OPEN_ABOUT, OPEN_BLE};
        for (int i = 0; i < 5; ++i) {
            auto *tile = button(body_, nullptr, (i % 2) * 128, 128 + (i / 2) * 42,
                                120, 36, actions[i], event, this);
            auto *caption = label(tile, titles[i], 6, 0, 108, &lv_font_zh_cn_16);
            lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(caption);
        }
    } else if (page == WIFI) {
        set_text(title_, "Wi-Fi 扫描");
        scan_button_ = button(body_, "重新扫描", 0, 0, 120, 40, SCAN, event, this, true);
        wifi_disconnect_ = button(body_, "断开 Wi-Fi", 128, 0, 120, 40, WIFI_DISCONNECT, event, this);
        values_[0] = label(body_, "", 4, 51, 240, &lv_font_zh_cn_16, MUTED);
        for (int i = 0; i < 4; ++i) {
            scan_rows_[i] = box(body_, 0, 74 + i * 68, CONTENT_W, 62);
            lv_obj_add_flag(scan_rows_[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_user_data(scan_rows_[i], reinterpret_cast<void *>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(scan_rows_[i], wifi_row_event, LV_EVENT_CLICKED, this);
            scan_names_[i] = label(scan_rows_[i], "", 12, 9, 224, &lv_font_zh_cn_16);
            lv_label_set_long_mode(scan_names_[i], LV_LABEL_LONG_DOT);
            scan_details_[i] = label(scan_rows_[i], "", 12, 37, 224, &lv_font_zh_cn_16, MUTED);
        }
        previous_ = button(body_, LV_SYMBOL_LEFT, 0, 354, 52, 36, PREVIOUS, event, this);
        next_ = button(body_, LV_SYMBOL_RIGHT, 196, 354, 52, 36, NEXT, event, this);
        values_[1] = label(body_, "", 58, 364, 132, &lv_font_zh_cn_16, MUTED);
        lv_obj_set_style_text_align(values_[1], LV_TEXT_ALIGN_CENTER, 0);
    } else if (page == PROVISION) {
        set_text(title_, "Wi-Fi 设置");
        auto *intro = label(body_, "扫描加入设备热点", 0, 0, CONTENT_W, &lv_font_zh_cn_16);
        lv_obj_set_style_text_align(intro, LV_TEXT_ALIGN_CENTER, 0);
        auto *qr_card = box(body_, 0, 28, CONTENT_W, 168);
        qr_ = lv_qrcode_create(qr_card);
        if (qr_) {
            lv_qrcode_set_size(qr_, round_ui::px(160));
            lv_qrcode_set_dark_color(qr_, lv_color_black());
            lv_qrcode_set_light_color(qr_, lv_color_white());
            lv_qrcode_set_quiet_zone(qr_, true);
            lv_obj_center(qr_);
            lv_obj_remove_flag(qr_, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_add_flag(qr_, LV_OBJ_FLAG_HIDDEN);
        }
        qr_hint_ = label(qr_card, "正在启动热点...", 12, 0, 224, &lv_font_zh_cn_16, MUTED);
        lv_obj_set_style_text_align(qr_hint_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(qr_hint_);
        auto *card=box(body_,0,224,CONTENT_W,92);
        values_[0]=label(card,"",12,14,224,&lv_font_montserrat_20);
        label(card,"密码：" WIFI_PROVISION_PASSWORD,12,40,224,&lv_font_zh_cn_16,MUTED);
        label(card,WIFI_PROVISION_URL,12,64,224,&lv_font_montserrat_18,ACCENT);
        label(body_,"加入后打开 192.168.4.1\n输入 2.4 GHz Wi-Fi 信息。",8,324,232,&lv_font_zh_cn_16,MUTED);
        values_[1]=label(body_,"",8,360,232,&lv_font_zh_cn_16,ACCENT);
    } else if (page == BLUETOOTH) {
        set_text(title_, "蓝牙");
        ble_started_ = youran_ble_start();
        values_[0] = label(body_, "", 4, 0, 240, &lv_font_zh_cn_16);
        ble_scan_ = button(body_, "扫描设备", 0, 54, 120, 40, SCAN_BLE, event, this);
        ble_advertise_ = button(body_, "允许连接", 128, 54, 120, 40, ADVERTISE_BLE, event, this);
        ble_disconnect_ = button(body_, "断开连接", 0, 102, CONTENT_W, 40, DISCONNECT_BLE, event, this);
    } else if (page == STATUS) {
        set_text(title_, "连接状态");
        values_[0] = label(body_, "Wi-Fi", 8, 4, 80, &lv_font_zh_cn_16, MUTED);
        values_[1] = label(body_, "", 90, 4, 146, &lv_font_zh_cn_16);
        values_[2] = label(body_, "蓝牙", 8, 60, 80, &lv_font_zh_cn_16, MUTED);
        values_[3] = label(body_, "", 90, 60, 146, &lv_font_zh_cn_16);
        values_[4] = label(body_, "位置", 8, 116, 80, &lv_font_zh_cn_16, MUTED);
        values_[5] = label(body_, "", 90, 116, 146, &lv_font_zh_cn_16);
        values_[6] = label(body_, "电池", 8, 172, 80, &lv_font_zh_cn_16, MUTED);
        values_[7] = label(body_, "", 90, 172, 146, &lv_font_zh_cn_16);
        wifi_disconnect_ = button(body_, "断开 Wi-Fi", 0, 228, CONTENT_W, 40, WIFI_DISCONNECT, event, this);
        button(body_, "蓝牙", 0, 278, CONTENT_W, 40, OPEN_BLE, event, this);
    } else {
        set_text(title_, "关于");
        label(body_, "悠然\nESP32-S3 AMOLED 1.75C", 8, 4, 232, &lv_font_zh_cn_16);
        settings_snapshot_t snapshot;
        settings_service_snapshot(&snapshot);
        char flash[24], psram[24];
        std::snprintf(flash, sizeof(flash), "%lu MB", (unsigned long)snapshot.flash_mb);
        std::snprintf(psram, sizeof(psram), "%lu MB", (unsigned long)snapshot.psram_mb);
        const char *names[] = {"固件", "ESP-IDF", "显示", "闪存", "PSRAM", "MAC"};
        const char *texts[] = {snapshot.firmware, snapshot.sdk, "466 x 466", flash, psram, snapshot.mac};
        for (int i = 0; i < 6; ++i) {
            auto *row = box(body_, 0, 84 + i * 50, CONTENT_W, 44);
            label(row, names[i], 12, 14, 76, &lv_font_zh_cn_16, MUTED);
            auto *value = label(row, texts[i], 90, 14, 146, &lv_font_zh_cn_16);
            lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        }
    }
    lv_obj_update_layout(body_);
    lv_obj_scroll_to_y(body_, 0, LV_ANIM_OFF);
    refresh();
}

void Settings::refresh()
{
    if (!body_) return;
    settings_snapshot_t snapshot;
    settings_service_snapshot(&snapshot, scan_page_ * SETTINGS_SCAN_PAGE_SIZE);
    char text[96];
    if (page_ == HOME) {
        for (int i = 0; i < 2; ++i) {
            if (!dirty_[i] && !lv_slider_is_dragged(sliders_[i])) {
                current_[i] = i == 0 ? snapshot.brightness : snapshot.volume;
                lv_slider_set_value(sliders_[i], current_[i], LV_ANIM_OFF);
            }
            std::snprintf(text, sizeof(text), "%d%%", current_[i]);
            set_text(percent_[i], text);
            const char *note = snapshot.controls_pending ? "应用设置中..." : "";
            if (snapshot.controls_error != ESP_OK) note = "无法应用设置";
            if (snapshot.save_error != ESP_OK) note = "无法保存设置";
            if (i == 1 && !BSP_CAPS_AUDIO_SPEAKER) note = "音频不可用";
            set_text(notes_[i], note);
        }
    } else if (page_ == WIFI) {
        unsigned pages = (snapshot.scan_count + SETTINGS_SCAN_PAGE_SIZE - 1) / SETTINGS_SCAN_PAGE_SIZE;
        if (scan_page_ >= pages && scan_page_) {
            scan_page_ = 0;
            settings_service_snapshot(&snapshot, 0);
        }
        if (snapshot.scan_busy) std::snprintf(text, sizeof(text), "正在扫描附近网络...");
        else if (snapshot.scan_error != ESP_OK) std::snprintf(text, sizeof(text), "扫描失败：%s", esp_err_to_name(snapshot.scan_error));
        else if (!snapshot.scan_count) std::snprintf(text, sizeof(text), "未找到网络");
        else std::snprintf(text, sizeof(text), "%u 个网络 / 点击连接", snapshot.scan_count);
        set_text(values_[0], text);
        wifi_manager_snapshot_t net;
        wifi_manager_get_snapshot(&net);
        enabled(wifi_disconnect_, net.connected || net.connecting);
        enabled(scan_button_, !snapshot.scan_busy);
        enabled(previous_, scan_page_ > 0);
        enabled(next_, scan_page_ + 1 < pages);
        for (unsigned i = 0; i < 4; ++i) {
            if (i >= snapshot.scan_page_count) { lv_obj_add_flag(scan_rows_[i], LV_OBJ_FLAG_HIDDEN); continue; }
            lv_obj_remove_flag(scan_rows_[i], LV_OBJ_FLAG_HIDDEN);
            const auto &ap = snapshot.networks[i];
            set_text(scan_names_[i], ap.ssid[0] ? ap.ssid : "<隐藏 SSID>");
            std::snprintf(text, sizeof(text), "%s   %d dBm   CH %u", ap.security, ap.rssi, ap.channel);
            set_text(scan_details_[i], text);
        }
        std::snprintf(text, sizeof(text), "%u / %u", pages ? scan_page_ + 1 : 0, pages);
        set_text(values_[1], text);
    } else if (page_ == PROVISION) {
        wifi_manager_snapshot_t net={}; wifi_manager_get_snapshot(&net);
        // Retry only until the worker accepts this visit's request. Never reopen
        // the hotspot automatically after successful provisioning or an error.
        if (!portal_requested_ && net.ready) {
            portal_requested_ = wifi_manager_start_provisioning();
            wifi_manager_get_snapshot(&net);
            if (portal_requested_) std::snprintf(net.message, sizeof(net.message), "正在启动热点...");
        }
        set_text(values_[0],net.ap_ssid[0]?net.ap_ssid:"正在启动 Wi-Fi...");
        const char *status = net.message[0] ? net.message : "等待 Wi-Fi...";
        const char *hint = status;
        const bool provisioned = net.provisioning_success && net.connected;
        if (provisioned) {
            hint = "已连接！\n可以返回。";
            status = net.credentials_saved ? "已连接并保存。" : "已连接；无法保存 Wi-Fi。";
        } else if (net.provisioning) {
            if (qr_ && net.ap_ssid[0] && std::strcmp(qr_ssid_, net.ap_ssid)) {
                // The generated AP name/password contain no QR-reserved characters.
                char payload[128];
                int length = std::snprintf(payload, sizeof(payload), "WIFI:T:WPA;P:%s;S:%s;H:false;;",
                                           WIFI_PROVISION_PASSWORD, net.ap_ssid);
                qr_valid_ = length > 0 && static_cast<size_t>(length) < sizeof(payload) &&
                            lv_qrcode_update(qr_, payload, length) == LV_RESULT_OK;
                std::snprintf(qr_ssid_, sizeof(qr_ssid_), "%s", net.ap_ssid);
            }
            hint = "二维码不可用。\n请手动加入热点。";
        }
        const bool show_qr = net.provisioning && !provisioned && qr_valid_;
        if (qr_) {
            if (show_qr) lv_obj_remove_flag(qr_, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(qr_, LV_OBJ_FLAG_HIDDEN);
        }
        if (show_qr) lv_obj_add_flag(qr_hint_, LV_OBJ_FLAG_HIDDEN);
        else {
            set_text(qr_hint_, hint);
            lv_obj_remove_flag(qr_hint_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_center(qr_hint_);
        }
        set_text(values_[1], status);

    } else if (page_ == BLUETOOTH) {
        youran_ble_view_t ble;
        youran_ble_snapshot(&ble);
        const char *status = ble.status[0] ? ble.status : "选择扫描或允许连接";
        if (!ble.ready) status = ble_started_ ? "正在启动蓝牙" : "蓝牙启动失败，请返回重试";
        if (ble.scanning) status = "正在扫描附近设备";
        if (ble.advertising) status = "手机可连接 Youran";
        if (ble.connecting) status = "正在连接";
        set_text(values_[0], status);
        enabled(ble_scan_, ble.ready && !ble.scanning && !ble.connected && !ble.connecting);
        enabled(ble_advertise_, ble.ready && !ble.connected && !ble.connecting);
        set_text(lv_obj_get_child(ble_advertise_, 0), ble.advertising ? "停止广播" : "允许连接");
        enabled(ble_disconnect_, ble.connected || ble.connecting);
        for (unsigned i = 0; i < YOURAN_BLE_PEERS; ++i) {
            if (i >= ble.count) {
                if (ble_rows_[i]) lv_obj_add_flag(ble_rows_[i], LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            if (!ble_rows_[i]) {
                ble_rows_[i] = button(body_, "", 0, 154 + 52*i, CONTENT_W, 48,
                                      static_cast<Action>(BLE_ROW+i), event, this);
            }
            lv_obj_remove_flag(ble_rows_[i], LV_OBJ_FLAG_HIDDEN);
            set_text(lv_obj_get_child(ble_rows_[i], 0), ble.peers[i]);
            enabled(ble_rows_[i], !ble.connected && !ble.connecting);
        }
    } else if (page_ == STATUS) {
        /* WiFi 状态 */
        wifi_manager_snapshot_t net = {};
        wifi_manager_get_snapshot(&net);
        if (!net.ready) {
            set_text(values_[1], "未初始化");
        } else if (net.connected) {
            int8_t rssi = wifi_manager_get_rssi();
            const char *sig = rssi > -55 ? "强" : rssi > -67 ? "中" : "弱";
            /* IP 地址 */
            esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
            char ipbuf[20] = "无";
            if (sta) {
                esp_netif_ip_info_t ip;
                if (esp_netif_get_ip_info(sta, &ip) == ESP_OK) {
                    snprintf(ipbuf, sizeof(ipbuf), IPSTR, IP2STR(&ip.ip));
                }
            }
            std::snprintf(text, sizeof(text), "已连接 %s（信号%s）IP:%s", net.ssid, sig, ipbuf);
            set_text(values_[1], text);
        } else if (net.connecting) {
            std::snprintf(text, sizeof(text), "正在连接 %s...", net.ssid);
            set_text(values_[1], text);
        } else if (net.connection_failed) {
            std::snprintf(text, sizeof(text), "连接失败 (%u)，请重新选择网络", net.disconnect_reason);
            set_text(values_[1], text);
        } else {
            set_text(values_[1], "未连接");
        }

        enabled(wifi_disconnect_, net.connected || net.connecting);
        youran_ble_view_t ble;
        youran_ble_snapshot(&ble);
        set_text(values_[3], ble.connected ? "已连接" : "未连接");
        /* 位置信息 */
        location_info_t loc;
        location_service_get(&loc);
        if (loc.valid) {
            std::snprintf(text, sizeof(text), "%s %s %s", loc.country, loc.region, loc.city);
            set_text(values_[5], text);
        } else {
            set_text(values_[5], net.connected ? "定位中..." : "连接 Wi-Fi 后定位");
        }
        /* 电池电量 */
        battery_info_t batt;
        battery_service_get(&batt);
        if (batt.valid && batt.percent >= 0) {
            std::snprintf(text, sizeof(text), "%d%%  %s", batt.percent,
                          batt.charging ? "（充电中）" : "");
            set_text(values_[7], text);
        } else if (batt.valid && batt.percent < 0) {
            set_text(values_[7], "无电池");
        } else {
            set_text(values_[7], "无法读取");
        }
    }
}

void Settings::event(lv_event_t *e)
{
    auto *app = static_cast<Settings *>(lv_event_get_user_data(e));
    auto *target = static_cast<lv_obj_t *>(lv_event_get_target(e));
    Action action = static_cast<Action>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
    auto code = lv_event_get_code(e);
    if (action == BRIGHTNESS || action == VOLUME) {
        const int index = action == BRIGHTNESS ? 0 : 1;
        if (code == LV_EVENT_VALUE_CHANGED) {
            app->current_[index] = lv_slider_get_value(target);
            app->dirty_[index] = true;
            if (index == 0) settings_service_set_brightness(app->current_[index], false);
            else settings_service_set_volume(app->current_[index], false);
            app->refresh();
        } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST || code == LV_EVENT_DEFOCUSED) app->commit_controls();
        return;
    }
    if (code != LV_EVENT_CLICKED) return;
    if (action >= BLE_ROW && action < BLE_ROW + YOURAN_BLE_PEERS) {
        youran_ble_request(BLE_CONNECT, action - BLE_ROW);
        return;
    }
    switch (action) {
    case WIFI_DISCONNECT: wifi_manager_disconnect(); break;
    case OPEN_BLE: app->show(BLUETOOTH); break;
    case SCAN_BLE: youran_ble_request(BLE_SCAN, 0); break;
    case ADVERTISE_BLE: youran_ble_request(BLE_ADVERTISE, 0); break;
    case DISCONNECT_BLE: youran_ble_request(BLE_DISCONNECT, 0); break;
    case BACK: app->back(); break;
    case OPEN_STATUS: app->show(STATUS); break;
    case OPEN_WIFI: app->scan_page_ = 0; settings_service_scan(); app->show(WIFI); break;
    case OPEN_ABOUT: app->show(ABOUT); break;
    case OPEN_SETUP: app->show(PROVISION); break;
    case SCAN: app->scan_page_ = 0; settings_service_scan(); app->refresh(); break;
    case PREVIOUS: if (app->scan_page_) --app->scan_page_; app->refresh(); break;
    case NEXT: ++app->scan_page_; app->refresh(); break;
    default: break;
    }
}
void Settings::poll(lv_timer_t *timer) { static_cast<Settings *>(lv_timer_get_user_data(timer))->refresh(); }

void Settings::wifi_row_event(lv_event_t *e)
{
    auto *app = static_cast<Settings *>(lv_event_get_user_data(e));
    auto *row = static_cast<lv_obj_t *>(lv_event_get_target(e));
    int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(row)));

    settings_snapshot_t snapshot;
    settings_service_snapshot(&snapshot, app->scan_page_ * SETTINGS_SCAN_PAGE_SIZE);
    if (index < 0 || index >= SETTINGS_SCAN_PAGE_SIZE) return;
    const auto &ap = snapshot.networks[index];
    if (!ap.ssid[0]) return;
    app->showPasswordDialog(ap.ssid);
}

void Settings::showPasswordDialog(const char *ssid)
{
    hidePasswordDialog();
    strncpy(pw_ssid_, ssid, sizeof(pw_ssid_) - 1);

    /* 半透明遮罩 */
    pw_dialog_ = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(pw_dialog_);
    lv_obj_set_size(pw_dialog_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(pw_dialog_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pw_dialog_, LV_OPA_50, 0);
    lv_obj_add_flag(pw_dialog_, LV_OBJ_FLAG_CLICKABLE);

    /* 对话框卡片 */
    lv_obj_t *card = lv_obj_create(pw_dialog_);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 300, 152);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 62);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1F2937), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_border_width(card, 0, 0);

    /* SSID 标题 */
    char title[64];
    snprintf(title, sizeof(title), "连接 Wi-Fi：%s", pw_ssid_);
    pw_label_ = lv_label_create(card);
    lv_label_set_text(pw_label_, title);
    lv_obj_set_style_text_color(pw_label_, lv_color_white(), 0);
    lv_obj_set_style_text_font(pw_label_, &lv_font_zh_cn_16, 0);
    lv_obj_align(pw_label_, LV_ALIGN_TOP_MID, 0, 12);
    lv_label_set_long_mode(pw_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(pw_label_, 260);

    /* 密码输入框 */
    pw_ta_ = lv_textarea_create(card);
    lv_obj_set_size(pw_ta_, 260, 40);
    lv_obj_align(pw_ta_, LV_ALIGN_TOP_MID, 0, 44);
    lv_textarea_set_placeholder_text(pw_ta_, "输入密码（开放网络留空）");
    lv_textarea_set_one_line(pw_ta_, true);
    lv_textarea_set_password_mode(pw_ta_, true);
    lv_textarea_set_max_length(pw_ta_, 64);
    lv_obj_set_style_text_font(pw_ta_, &lv_font_zh_cn_16, 0);
    lv_obj_set_style_text_color(pw_ta_, lv_color_white(), 0);
    lv_obj_set_style_bg_color(pw_ta_, lv_color_hex(0x374151), 0);
    lv_obj_set_style_bg_opa(pw_ta_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pw_ta_, 0, 0);
    lv_obj_set_style_radius(pw_ta_, 8, 0);

    /* 绑定键盘：点击输入框弹出键盘 */
    pw_kb_ = lv_keyboard_create(lv_layer_top());
    // Keep the outer keys inside the circular glass as well as below the card.
    lv_obj_set_size(pw_kb_, round_ui::px(266), round_ui::px(121));
    lv_obj_align(pw_kb_, LV_ALIGN_BOTTOM_MID, 0, -round_ui::px(64));
    lv_keyboard_set_textarea(pw_kb_, pw_ta_);
    lv_keyboard_set_mode(pw_kb_, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_add_flag(pw_kb_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(pw_ta_, [](lv_event_t *e) {
        lv_obj_t *kb = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
        lv_obj_clear_flag(kb, LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_CLICKED, pw_kb_);
    auto dismiss_keyboard = [](lv_event_t *e) {
        lv_obj_add_flag(static_cast<lv_obj_t *>(lv_event_get_current_target(e)), LV_OBJ_FLAG_HIDDEN);
    };
    lv_obj_add_event_cb(pw_kb_, dismiss_keyboard, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(pw_kb_, dismiss_keyboard, LV_EVENT_CANCEL, nullptr);

    /* 连接按钮 */
    lv_obj_t *connect_btn = lv_button_create(card);
    lv_obj_set_size(connect_btn, 82, 44);
    lv_obj_align(connect_btn, LV_ALIGN_BOTTOM_LEFT, 13, -10);
    lv_obj_set_style_bg_color(connect_btn, lv_color_hex(0x2563EB), 0);
    lv_obj_set_style_radius(connect_btn, 20, 0);
    lv_obj_set_style_border_width(connect_btn, 0, 0);
    lv_obj_add_event_cb(connect_btn, pw_connect_event, LV_EVENT_CLICKED, this);
    lv_obj_t *connect_lbl = lv_label_create(connect_btn);
    lv_label_set_text(connect_lbl, "连接");
    lv_obj_center(connect_lbl);
    lv_obj_set_style_text_font(connect_lbl, &lv_font_zh_cn_16, 0);
    lv_obj_set_style_text_color(connect_lbl, lv_color_white(), 0);

    lv_obj_t *hide_btn = lv_button_create(card);
    lv_obj_set_size(hide_btn, 94, 44);
    lv_obj_align(hide_btn, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_add_event_cb(hide_btn, [](lv_event_t *event) {
        auto *keyboard = static_cast<lv_obj_t *>(lv_event_get_user_data(event));
        lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_CLICKED, pw_kb_);
    auto *hide_label = lv_label_create(hide_btn);
    lv_obj_set_style_text_font(hide_label, &lv_font_zh_cn_16, 0);
    lv_label_set_text(hide_label, "收起键盘");
    lv_obj_center(hide_label);

    /* 取消按钮 */
    lv_obj_t *cancel_btn = lv_button_create(card);
    lv_obj_set_size(cancel_btn, 82, 44);
    lv_obj_align(cancel_btn, LV_ALIGN_BOTTOM_RIGHT, -13, -10);
    lv_obj_set_style_bg_color(cancel_btn, lv_color_hex(0x374151), 0);
    lv_obj_set_style_radius(cancel_btn, 20, 0);
    lv_obj_set_style_border_width(cancel_btn, 0, 0);
    lv_obj_add_event_cb(cancel_btn, pw_cancel_event, LV_EVENT_CLICKED, this);
    lv_obj_t *cancel_lbl = lv_label_create(cancel_btn);
    lv_label_set_text(cancel_lbl, "取消");
    lv_obj_center(cancel_lbl);
    lv_obj_set_style_text_font(cancel_lbl, &lv_font_zh_cn_16, 0);
    lv_obj_set_style_text_color(cancel_lbl, lv_color_white(), 0);
}

void Settings::hidePasswordDialog()
{
    if (pw_kb_) {
        lv_obj_delete(pw_kb_);
        pw_kb_ = nullptr;
    }
    if (pw_dialog_) {
        lv_obj_delete(pw_dialog_);
        pw_dialog_ = pw_ta_ = pw_label_ = nullptr;
    }
}

void Settings::pw_connect_event(lv_event_t *e)
{
    auto *app = static_cast<Settings *>(lv_event_get_user_data(e));
    if (!app->pw_ta_) return;
    const char *password = lv_textarea_get_text(app->pw_ta_);
    if (!wifi_manager_connect(app->pw_ssid_, password)) {
        lv_label_set_text(app->pw_label_, "请检查密码或稍后重试");
        return;
    }
    app->hidePasswordDialog();
    app->show(STATUS);
}

void Settings::pw_cancel_event(lv_event_t *e)
{
    auto *app = static_cast<Settings *>(lv_event_get_user_data(e));
    app->hidePasswordDialog();
}

bool Settings::back()
{
    if (pw_dialog_) { hidePasswordDialog(); return true; }
    if (page_ != HOME) { show(HOME); return true; }
    return notifyCoreClosed();
}
bool Settings::close()
{
    if(page_==PROVISION) wifi_manager_stop_provisioning();
    hidePasswordDialog();
    commit_controls();
    if (timer_) { lv_timer_delete(timer_); timer_ = nullptr; }
    if (root_) lv_obj_delete(root_);
    root_ = body_ = title_ = scroll_hint_ = nullptr;
    qr_ = qr_hint_ = nullptr;
    portal_requested_ = qr_valid_ = false;
    qr_ssid_[0] = '\0';
    return true;
}
bool Settings::deinit() { return close(); }
bool Settings::pause()
{
    hidePasswordDialog();
    commit_controls();
    if (page_ == PROVISION) show(HOME);
    if (timer_) lv_timer_pause(timer_);
    return true;
}
bool Settings::resume() { if (timer_) lv_timer_resume(timer_); refresh(); return true; }

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, Settings, "设置", []()
{
    return std::shared_ptr<Settings>(Settings::requestInstance(), [](Settings * p) {});
})

}
