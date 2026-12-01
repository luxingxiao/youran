#pragma once
#include "ble_service.h"
#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {
class Settings : public systems::phone::App {
public:
    static Settings *requestInstance(bool use_status_bar = false, bool use_navigation_bar = false);
    ~Settings() override;
protected:
    Settings(bool status_bar, bool navigation_bar);
    bool init() override;
    bool run() override;
    bool back() override;
    bool close() override;
    bool deinit() override;
    bool pause() override;
    bool resume() override;
private:
    enum Page { HOME, WIFI, ABOUT, PROVISION, STATUS, BLUETOOTH };
    static Settings *instance_;
    static void event(lv_event_t *event);
    static void poll(lv_timer_t *timer);
    static void wifi_row_event(lv_event_t *event);
    static void pw_connect_event(lv_event_t *event);
    static void pw_cancel_event(lv_event_t *event);
    void show(Page page);
    void refresh();
    void commit_controls();
    void showPasswordDialog(const char *ssid);
    void hidePasswordDialog();
    Page page_ = HOME;
    lv_obj_t *root_ = nullptr, *body_ = nullptr, *title_ = nullptr, *scroll_hint_ = nullptr;
    lv_obj_t *sliders_[2] = {}, *percent_[2] = {}, *notes_[2] = {};
    lv_obj_t *values_[8] = {}, *scan_names_[4] = {}, *scan_details_[4] = {}, *scan_rows_[4] = {};
    lv_obj_t *ble_rows_[YOURAN_BLE_PEERS] = {};
    lv_obj_t *ble_scan_ = nullptr, *ble_advertise_ = nullptr, *ble_disconnect_ = nullptr;
    lv_obj_t *wifi_disconnect_ = nullptr;
    bool ble_started_ = false;
    lv_obj_t *scan_button_ = nullptr, *previous_ = nullptr, *next_ = nullptr;
    lv_obj_t *qr_ = nullptr, *qr_hint_ = nullptr;
    lv_obj_t *pw_dialog_ = nullptr, *pw_ta_ = nullptr, *pw_label_ = nullptr, *pw_kb_ = nullptr;
    char pw_ssid_[33] = {};
    bool portal_requested_ = false, qr_valid_ = false;
    char qr_ssid_[33] = {};
    lv_timer_t *timer_ = nullptr;
    bool dirty_[2] = {};
    int current_[2] = {};
    unsigned scan_page_ = 0;
};
}
