/*
 * IP 定位服务：基于出口 IP 通过 ip-api.com 免费接口定位到城市。
 * 无需 API key，仅支持 HTTP（http://ip-api.com/json/）。
 */
#include "location_service.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wifi_manager.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "location";
static TaskHandle_t worker;
static location_info_t location;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

static void set_location(const location_info_t *info)
{
    portENTER_CRITICAL(&lock);
    location = *info;
    portEXIT_CRITICAL(&lock);
}

static bool parse_response(const char *body, int length, location_info_t *out)
{
    cJSON *root = cJSON_ParseWithLength(body, length);
    if (!root) return false;

    cJSON *success = cJSON_GetObjectItem(root, "success");
    bool ok = success && cJSON_IsTrue(success);
    if (ok) {
        memset(out, 0, sizeof(*out));
        out->valid = true;
        const char *s;
        s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "country"));
        if (s) strncpy(out->country, s, sizeof(out->country) - 1);
        s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "region"));
        if (s) strncpy(out->region, s, sizeof(out->region) - 1);
        s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "city"));
        if (s) strncpy(out->city, s, sizeof(out->city) - 1);
        s = cJSON_GetStringValue(cJSON_GetObjectItem(root, "ip"));
        if (s) strncpy(out->ip, s, sizeof(out->ip) - 1);
    }
    cJSON_Delete(root);
    return ok;
}

static bool fetch_location(void)
{
    char *body = NULL;
    int body_len = 0;
    const esp_http_client_config_t config = {
        .url = "http://ipwho.is/",
        .timeout_ms = 8000,
        .buffer_size = 512,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
        .user_agent = "Waveshare-S3-Location/1.0",
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        ESP_LOGW(TAG, "Location client unavailable");
        return false;
    }

    ESP_LOGI(TAG, "Fetching location...");
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        if (esp_http_client_fetch_headers(client) < 0) err = ESP_FAIL;
    }
    int status = esp_http_client_get_status_code(client);

    if (err == ESP_OK && status == 200) {
        /* 流式读取，避免 chunked 编码问题 */
        size_t cap = 2048;
        body = (char *)malloc(cap);
        if (body) {
            size_t total = 0;
            while (1) {
                if (total + 256 >= cap) {
                    cap *= 2;
                    char *n = (char *)realloc(body, cap);
                    if (!n) { free(body); body = NULL; break; }
                    body = n;
                }
                int r = esp_http_client_read(client, body + total, cap - total - 1);
                if (r <= 0) break;
                total += r;
            }
            if (body) {
                body[total] = 0;
                body_len = total;
            }
        }
    }
    esp_http_client_cleanup(client);

    if (!body) {
        ESP_LOGW(TAG, "Location fetch failed: status=%d, err=%s", status, esp_err_to_name(err));
        return false;
    }

    location_info_t info;
    bool ok = parse_response(body, body_len, &info);
    free(body);
    if (ok) {
        set_location(&info);
        ESP_LOGI(TAG, "Located: %s %s %s (IP %s)", info.country, info.region, info.city, info.ip);
    } else {
        ESP_LOGW(TAG, "Location parse failed");
    }
    return ok;
}

static void location_worker(void *arg)
{
    (void)arg;
    int64_t next_fetch = 0;
    bool was_connected = false;
    for (;;) {
        wifi_manager_snapshot_t net;
        wifi_manager_get_snapshot(&net);
        int64_t now = esp_timer_get_time();
        if (!net.connected) {
            was_connected = false;
        } else {
            if (!was_connected) next_fetch = 0;
            was_connected = true;
            if (now >= next_fetch) {
                fetch_location();
                next_fetch = esp_timer_get_time() + (60LL * 60 * 1000000); // 每小时刷新一次
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    }
}

bool location_service_start(void)
{
    if (worker) return true;
    return xTaskCreate(location_worker, "ip_loc", 4096, NULL, 3, &worker) == pdPASS;
}

void location_service_get(location_info_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&lock);
    *out = location;
    portEXIT_CRITICAL(&lock);
}

void location_service_refresh(void)
{
    if (worker) xTaskNotifyGive(worker);
}
