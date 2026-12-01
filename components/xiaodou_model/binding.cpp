#include "binding.hpp"
#include "XiaozhiActivationClient.hpp"
#include "wifi_manager.h"
#include <cstdio>
#include <mutex>

namespace {
using Client = esp_brookesia::apps::XiaozhiActivationClient;
std::mutex lock;
bool running;
Client::Info connection;
char status[96] = "等待连接 Wi-Fi";

void publish(const char *message, const char *code = "") {
    std::lock_guard<std::mutex> guard(lock);
    snprintf(status, sizeof(status), "%s%s", message, code);
}

void check(void *) {
    {
        Client client;
        while (true) {
            if (!wifi_manager_is_connected()) {
                publish("等待连接 Wi-Fi");
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
            Client::Info info;
            auto err = client.fetchInfo(info);
            if (err == ESP_OK && info.state == Client::BindingState::Bound &&
                info.has_websocket_config) {
                {
                    std::lock_guard<std::mutex> guard(lock);
                    connection = std::move(info);
                    running = false;
                }
                publish("小智设备已绑定");
                printf("XD_BIND READY\n");
                break;
            }
            if (err == ESP_OK && !info.code.empty()) {
                publish("设备验证码 ", info.code.c_str());
                for (int i = 0; i < 12 && wifi_manager_is_connected(); ++i) {
                    vTaskDelay(pdMS_TO_TICKS(5000));
                    int http = 0;
                    if (client.activate(info, http) != ESP_ERR_TIMEOUT)
                        break;
                }
            } else {
                publish("正在重试小智连接");
                printf("XD_BIND RETRY %s HTTP %d\n", esp_err_to_name(err), info.http_status);
                vTaskDelay(pdMS_TO_TICKS(15000));
            }
        }
    }
    vTaskDelete(nullptr);
}
} // namespace

void xd_start_binding() {
    std::lock_guard<std::mutex> guard(lock);
    if (!running && !connection.has_websocket_config)
        running = xTaskCreate(check, "xd_binding", 8192, nullptr, 3, nullptr) == pdPASS;
}
void xd_binding_status(char *text, unsigned capacity) {
    std::lock_guard<std::mutex> guard(lock);
    snprintf(text, capacity, "%s", status);
}

bool xd_connection(Client::Info &info) {
    std::lock_guard<std::mutex> guard(lock);
    info = connection;
    return info.has_websocket_config;
}
void xd_refresh_connection() {
    {
        std::lock_guard<std::mutex> guard(lock);
        connection = {};
    }
    xd_start_binding();
}
