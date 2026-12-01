#include "provider.h"
#include "claw_core_llm.h"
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
static char status[192];

static esp_err_t provider_init(const claw_llm_backend_config_t *cfg,
    const claw_llm_model_profile_t *profile, claw_endpoint_handle_t endpoint,
    void **ctx, char **error)
{
    *ctx = NULL;
    return ESP_OK;
}

static esp_err_t chat(void *ctx, const claw_llm_model_profile_t *profile,
    const claw_llm_chat_request_t *request, claw_llm_response_t *out, char **error)
{
    uint32_t tag = esp_random();
    cJSON *packet = cJSON_CreateObject();
    if (!packet || !cJSON_AddNumberToObject(packet, "id", tag) ||
        !cJSON_AddItemReferenceToObject(packet, "messages", request->messages)) {
        cJSON_Delete(packet);
        return ESP_ERR_NO_MEM;
    }
    char *body = cJSON_PrintUnformatted(packet);
    cJSON_Delete(packet);
    if (!body) return ESP_ERR_NO_MEM;
    printf("\nXD_REQUEST %s\n", body);
    fflush(stdout);
    cJSON_free(body);

    char line[1024];
    size_t used = 0;
    bool overflow = false;
    int64_t until = esp_timer_get_time() + 90000000;
    while (esp_timer_get_time() < until && !(request->abort_flag && *request->abort_flag)) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(50)) != 1) continue;
        if (ch != '\n') {
            if (used + 1 < sizeof(line)) line[used++] = ch;
            else overflow = true;
            continue;
        }
        line[used] = 0;
        cJSON *reply = overflow ? NULL : cJSON_Parse(line);
        used = 0;
        overflow = false;
        cJSON *id = cJSON_GetObjectItemCaseSensitive(reply, "id");
        cJSON *text = cJSON_GetObjectItemCaseSensitive(reply, "text");
        if (!cJSON_IsNumber(id) || id->valuedouble != tag) { cJSON_Delete(reply); continue; }
        if (!cJSON_IsString(text) || !text->valuestring[0]) { cJSON_Delete(reply); return ESP_FAIL; }
        cJSON *message = cJSON_CreateObject();
        if (message && cJSON_AddStringToObject(message, "role", "assistant") &&
            cJSON_AddStringToObject(message, "content", text->valuestring)) {
            out->raw_message_json = cJSON_PrintUnformatted(message);
            out->text = strdup(text->valuestring);
        }
        cJSON_Delete(message);
        cJSON_Delete(reply);
        return out->text && out->raw_message_json ? ESP_OK : ESP_ERR_NO_MEM;
    }
    return ESP_ERR_TIMEOUT;
}

static const claw_llm_backend_vtable_t backend = {.init = provider_init, .chat = chat};
esp_err_t xd_begin(void)
{
    if (core) return ESP_OK;
    static bool registered;
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 512, .rx_buffer_size = 2048};
        esp_err_t err = usb_serial_jtag_driver_install(&usb);
        if (err != ESP_OK) return err;
    }
    if (!registered) {
        claw_llm_custom_backend_registration_t reg = {.id = "workbuddy_usb", .vtable = &backend};
        esp_err_t err = claw_core_llm_register_custom_backend(&reg);
        if (err != ESP_OK) return err;
        registered = true;
    }
    claw_core_config_t cfg = {
        .backend_type = "workbuddy_usb", .model = "workbuddy-subscription",
        .auth_type = "none", .base_url = "http://localhost", .system_prompt = "你是小豆，请用中文简短回答。",
        .task_core = tskNO_AFFINITY, .request_queue_len = 1, .response_queue_len = 1,
    };
    esp_err_t err = claw_core_create(&cfg, &core);
    if (err == ESP_OK) err = claw_core_start(core);
    if (err != ESP_OK && core) { claw_core_destroy(core); core = NULL; }
    return err;
}

esp_err_t xd_submit(void)
{
    if (!core || pending) return ESP_ERR_INVALID_STATE;
    int a = 100 + esp_random() % 890, b = 100 + esp_random() % 890;
    expected = a + b;
    char prompt[160];
    snprintf(prompt, sizeof(prompt), "计算 %d 加 %d，只回复十进制整数。", a, b);
    uint32_t id = esp_random() | 1;
    claw_core_request_t req = {.request_id=id, .session_id="xiaodou-probe", .user_text=prompt};
    esp_err_t err = claw_core_start_run(core, &req, 0);
    if (err == ESP_OK) pending = id;
    return err;
}

const char *xd_poll(void)
{
    if (!core) return NULL;
    if (!pending) {
        char cmd;
        if (usb_serial_jtag_read_bytes(&cmd, 1, 0) == 1 && cmd == '?' && xd_submit() == ESP_OK)
            return "正在等待模型回复…";
        return NULL;
    }
    claw_core_response_t response = {0};
    if (claw_core_receive_for(core, pending, &response, 2) != ESP_OK) return NULL;
    char answer[12];
    snprintf(answer, sizeof(answer), "%d", expected);
    bool valid = response.status == CLAW_CORE_RESPONSE_STATUS_OK && response.text && !strcmp(answer, response.text);
    snprintf(status, sizeof(status), "%s：%.128s", valid ? "校验通过" : "校验失败",
             response.text ? response.text : "订阅服务未返回结果");
    printf("XD_RESULT %s\n", valid ? "PASS" : "FAIL");
    fflush(stdout);
    claw_core_response_free(&response);
    pending = 0;
    return status;
}
