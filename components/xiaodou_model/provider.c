#include "provider.h"
#include "claw_core.h"
#include "nvs_flash.h"
#include "wifi_manager.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "mbedtls/platform_util.h"
#include "driver/usb_serial_jtag.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <inttypes.h>
#include <stdatomic.h>
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static claw_core_handle_t core;
static uint32_t pending;
static int expected;
static char status[160];
static bool conversation, reply_ready, cancelling;
static char *reply_text;

static bool authenticated;

// Only the startup task touches core until it publishes READY.
enum startup_state { IDLE, STARTING, READY, FAILED };
static atomic_int startup = ATOMIC_VAR_INIT(IDLE);

static esp_err_t initialize_provider(void)
{
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 512, .rx_buffer_size = 512};
        // USB is optional and only accepts a test-start character.
        usb_serial_jtag_driver_install(&usb);
    }
    char key[512] = {0};
    size_t size = sizeof(key);
    nvs_handle_t handle;
    esp_err_t storage = nvs_flash_init_partition("xd_model");
    if (storage != ESP_OK) return storage;
    storage = nvs_open_from_partition("xd_model", "tokenhub", NVS_READONLY, &handle);
    if (storage == ESP_OK) {
        storage = nvs_get_str(handle, "api_key", key, &size);
        nvs_close(handle);
    }
    if (storage != ESP_OK && storage != ESP_ERR_NVS_NOT_FOUND) return storage;
    authenticated = storage == ESP_OK && key[0];
    claw_core_config_t cfg = {
        .backend_type = "openai_compatible", .model = "glm-5.3",
        .auth_type = authenticated ? "bearer" : "none", .api_key = authenticated ? key : NULL,
        .base_url = "https://tokenhub.tencentmaas.com/v1", .reasoning_effort = "low", .timeout_ms = 300000,
        .system_prompt = "你是小豆。遵循本次请求的输出格式，完整生成所要求的内容。", .max_tokens = 8192,
        .task_core = tskNO_AFFINITY, .request_queue_len = 1, .response_queue_len = 1,
    };
    esp_err_t err = claw_core_create(&cfg, &core);
    mbedtls_platform_zeroize(key, sizeof(key));
    if (err == ESP_OK) err = claw_core_start(core);
    if (err != ESP_OK && core) { claw_core_destroy(core); core = NULL; }
    return err;
}

static void start_provider(void *arg)
{
    esp_err_t err = initialize_provider();
    if (err != ESP_OK) ESP_LOGE("xiaodou", "Provider initialization failed: %s", esp_err_to_name(err));
    atomic_store(&startup, err == ESP_OK ? READY : FAILED);
    vTaskDeleteWithCaps(NULL);
}

esp_err_t xd_begin(void)
{
    int previous = atomic_load(&startup);
    if (previous == READY || previous == STARTING) return ESP_OK;
    if (!atomic_compare_exchange_strong(&startup, &previous, STARTING)) return ESP_OK;

    // Flash cache can be disabled while NVS opens the credentials partition.
    // The caller is the LVGL task and has its stack in PSRAM.
    if (xTaskCreateWithCaps(start_provider, "xd_provider", 8192, NULL, 3, NULL,
                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        atomic_store(&startup, IDLE);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool xd_is_reply(void) { return reply_ready; }

esp_err_t xd_submit_text(const char *text)
{
    if (atomic_load(&startup) != READY || pending || !text || !*text) return ESP_ERR_INVALID_STATE;
    if (!wifi_manager_is_connected()) return ESP_ERR_WIFI_NOT_CONNECT;
    uint32_t id = esp_random() | 1;
    claw_core_request_t req = {.request_id=id, .session_id="xiaodou-voice", .user_text=text};
    esp_err_t err = claw_core_start_run(core, &req, 0);
    if (err == ESP_OK) {
        pending = id;
        conversation = true;
    }
    return err;
}

esp_err_t xd_submit(void)
{
    if (atomic_load(&startup) != READY || pending) return ESP_ERR_INVALID_STATE;
    if (!wifi_manager_is_connected()) return ESP_ERR_WIFI_NOT_CONNECT;
    int a = 100 + esp_random() % 890, b = 100 + esp_random() % 890;
    expected = a + b;
    char prompt[160];
    snprintf(prompt, sizeof(prompt), "计算 %d 加 %d，只回复十进制整数。", a, b);
    uint32_t id = esp_random() | 1;
    claw_core_request_t req = {.request_id=id, .session_id="xiaodou-probe", .user_text=prompt};
    esp_err_t err = claw_core_start_run(core, &req, 0);
    if (err == ESP_OK) {
        pending = id;
        printf("XD_DIRECT glm-5.3 %d+%d auth=%s\n", a, b, authenticated ? "configured" : "missing");
        fflush(stdout);
    }
    return err;
}

void xd_cancel_model(void)
{
    if (pending) {
        cancelling = true;
        claw_core_cancel_request(core, pending);
    }
}

const char *xd_poll(void)
{
    reply_ready = false;
    int state = atomic_load(&startup);
    if (state == FAILED) {
        atomic_store(&startup, IDLE);
        return "模型初始化失败，请重新打开小豆";
    }
    if (state != READY) return NULL;
    if (!pending) {
        char cmd;
        if (usb_serial_jtag_is_driver_installed() && usb_serial_jtag_read_bytes(&cmd, 1, 0) == 1 && cmd == '?' && xd_submit() == ESP_OK)
            return "正在等待模型回复…";
        return NULL;
    }
    if (cancelling) claw_core_cancel_request(core, pending);
    claw_core_response_t response = {0};
    if (claw_core_receive_for(core, pending, &response, 2) != ESP_OK) return NULL;
    if (cancelling) {
        cancelling = conversation = false;
        pending = 0;
        claw_core_response_free(&response);
        return "";
    }
    if (conversation) {
        free(reply_text);
        reply_text = NULL;
        reply_ready = response.status == CLAW_CORE_RESPONSE_STATUS_OK && response.text && response.text[0];
        if (reply_ready && strlen(response.text) <= 16384) {
            reply_text = response.text;
            response.text = NULL;
        }
        reply_ready = reply_text != NULL;
        conversation = false;
        pending = 0;
        claw_core_response_free(&response);
        printf("XD_VOICE glm=%d\n", reply_ready);
        return reply_ready ? reply_text : "模型未返回可用界面";
    }
    char answer[12];
    snprintf(answer, sizeof(answer), "%d", expected);
    bool valid = response.status == CLAW_CORE_RESPONSE_STATUS_OK && response.text && !strcmp(answer, response.text);
    snprintf(status, sizeof(status), "%s：%.128s", valid ? "校验通过" : "校验失败",
             response.text ? response.text : (authenticated ? "模型请求失败" : "请配置 TokenHub API Key"));
    printf("XD_RESULT %s verified_answer=%d\n", valid ? "PASS" : "FAIL", valid ? expected : -1);
    fflush(stdout);
    claw_core_response_free(&response);
    pending = 0;
    return status;
}
