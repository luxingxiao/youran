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
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static claw_core_handle_t core;
static uint32_t pending;
static int expected;
static char status[2048];
static bool conversation, reply_ready;

static bool authenticated;

esp_err_t xd_begin(void)
{
    if (core) return ESP_OK;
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
        .base_url = "https://tokenhub.tencentmaas.com/v1", .timeout_ms = 90000,
        .system_prompt = "你是小豆，请用中文简短回答。", .max_tokens = 1024,
        .task_core = tskNO_AFFINITY, .request_queue_len = 1, .response_queue_len = 1,
    };
    esp_err_t err = claw_core_create(&cfg, &core);
    mbedtls_platform_zeroize(key, sizeof(key));
    if (err == ESP_OK) err = claw_core_start(core);
    if (err != ESP_OK && core) { claw_core_destroy(core); core = NULL; }
    return err;
}

bool xd_is_reply(void) { return reply_ready; }

esp_err_t xd_submit_text(const char *text)
{
    if (!core || pending || !text || !*text) return ESP_ERR_INVALID_STATE;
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
    if (!core || pending) return ESP_ERR_INVALID_STATE;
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

const char *xd_poll(void)
{
    reply_ready = false;
    if (!core) return NULL;
    if (!pending) {
        char cmd;
        if (usb_serial_jtag_is_driver_installed() && usb_serial_jtag_read_bytes(&cmd, 1, 0) == 1 && cmd == '?' && xd_submit() == ESP_OK)
            return "正在等待模型回复…";
        return NULL;
    }
    claw_core_response_t response = {0};
    if (claw_core_receive_for(core, pending, &response, 2) != ESP_OK) return NULL;
    if (conversation) {
        reply_ready = response.status == CLAW_CORE_RESPONSE_STATUS_OK && response.text && response.text[0];
        snprintf(status, sizeof(status), "%s", reply_ready ? response.text : "模型请求失败，请重试");
        if (reply_ready && strlen(response.text) >= sizeof(status)) {
            size_t cut = sizeof(status)-1;
            while (cut && ((unsigned char)response.text[cut] & 0xc0) == 0x80) --cut;
            status[cut] = 0;
        }
        conversation = false;
        pending = 0;
        claw_core_response_free(&response);
        printf("XD_VOICE glm=%d\n", reply_ready);
        return status;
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
