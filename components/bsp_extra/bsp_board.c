/*
 * BOOT 按钮兼容层：GPIO0 低电平有效，轮询计数。
 * 提供与 1.43C bsp_board 一致的接口。
 */
#include "bsp/board.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>

#define BOOT_GPIO GPIO_NUM_0
#define POLL_PERIOD_MS 20

static atomic_bool g_initialized = false;
static atomic_uint g_press_count = 0;
static TaskHandle_t g_task = NULL;

static void button_poll_task(void *arg)
{
    bool prev = true; /* 初始视为未按下（高电平） */
    for (;;) {
        bool now = (gpio_get_level(BOOT_GPIO) == 0);
        if (now && !prev) {
            atomic_fetch_add(&g_press_count, 1);
        }
        prev = now;
        vTaskDelay(pdMS_TO_TICKS(POLL_PERIOD_MS));
    }
}

esp_err_t bsp_user_button_init(void)
{
    if (atomic_load(&g_initialized)) {
        return ESP_OK;
    }

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << BOOT_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&cfg);
    if (ret != ESP_OK) {
        return ret;
    }

    BaseType_t res = xTaskCreate(button_poll_task, "boot_btn", 2048, NULL, 5, &g_task);
    if (res != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    atomic_store(&g_initialized, true);
    return ESP_OK;
}

uint32_t bsp_user_button_get_press_count(void)
{
    return atomic_load(&g_press_count);
}

esp_err_t bsp_button_get_pressed(bsp_button_id_t button, bool *pressed)
{
    if (pressed == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (button != BSP_BUTTON_ID_BOOT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!atomic_load(&g_initialized)) {
        return ESP_ERR_INVALID_STATE;
    }
    *pressed = (gpio_get_level(BOOT_GPIO) == 0);
    return ESP_OK;
}

/* ---------------- WiFi 兼容层 ---------------- */

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"

static bsp_init_status_t g_status = {
    .i2c = ESP_ERR_INVALID_STATE,
    .display = ESP_ERR_INVALID_STATE,
    .touch = ESP_ERR_INVALID_STATE,
    .button = ESP_ERR_INVALID_STATE,
    .audio = ESP_ERR_INVALID_STATE,
    .wifi = ESP_ERR_INVALID_STATE,
};
static bool g_wifi_ready = false;

const bsp_init_status_t *bsp_get_init_status(void)
{
    return &g_status;
}

esp_err_t bsp_wifi_init(void)
{
    if (g_wifi_ready) {
        return ESP_OK;
    }
    /* WiFi 需要 NVS 存储配置 */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW("bsp_extra", "NVS init failed (%s), erasing...", esp_err_to_name(ret));
        ret = nvs_flash_erase();
        if (ret != ESP_OK) return ret;
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) return ret;
    ret = esp_netif_init();
    if (ret != ESP_OK) return ret;
    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) return ret;
    static esp_netif_t *sta = NULL, *ap = NULL;
    if (!sta) sta = esp_netif_create_default_wifi_sta();
    if (!ap) ap = esp_netif_create_default_wifi_ap();
    if (!sta || !ap) return ESP_ERR_NO_MEM;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&cfg);
    if (ret != ESP_OK) return ret;
    ret = esp_wifi_set_mode(WIFI_MODE_STA);
    if (ret != ESP_OK) { esp_wifi_deinit(); return ret; }
    g_wifi_ready = true;
    g_status.wifi = ESP_OK;
    return ESP_OK;
}

esp_err_t bsp_wifi_start(void)
{
    if (!g_wifi_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    return esp_wifi_start();
}

/* ---------------- 音频音量 stub ---------------- */

static atomic_int g_volume = 80;

esp_err_t bsp_extra_codec_volume_set(int value, int *applied)
{
    if (value < 0 || value > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    atomic_store(&g_volume, value);
    if (applied) {
        *applied = value;
    }
    return ESP_OK;
}

int bsp_extra_codec_volume_get(void)
{
    return atomic_load(&g_volume);
}

/* ---------------- 音频会话层（基于 1.75C esp_codec_dev） ---------------- */

#include "esp_codec_dev.h"
#include <string.h>

static esp_codec_dev_handle_t g_speaker = NULL;
static SemaphoreHandle_t g_audio_mutex = NULL;
static bsp_extra_audio_owner_t g_audio_owner = BSP_EXTRA_AUDIO_OWNER_NONE;
static TaskHandle_t g_audio_task = NULL;
static uint32_t g_audio_rate = 16000;
static i2s_slot_mode_t g_audio_channels = I2S_SLOT_MODE_MONO;
static bool g_codec_opened = false;

static bool audio_mutex_init(void)
{
    if (g_audio_mutex == NULL) {
        g_audio_mutex = xSemaphoreCreateMutex();
    }
    return g_audio_mutex != NULL;
}

bool bsp_extra_audio_acquire(bsp_extra_audio_owner_t owner, uint32_t timeout_ms)
{
    if (!audio_mutex_init()) return false;
    TickType_t ticks = timeout_ms ? pdMS_TO_TICKS(timeout_ms) : portMAX_DELAY;
    if (xSemaphoreTake(g_audio_mutex, ticks) != pdTRUE) return false;
    bool ok = (g_audio_owner == BSP_EXTRA_AUDIO_OWNER_NONE);
    if (ok) {
        g_audio_owner = owner;
        g_audio_task = xTaskGetCurrentTaskHandle();
    }
    xSemaphoreGive(g_audio_mutex);
    return ok;
}

void bsp_extra_audio_release(void)
{
    if (!audio_mutex_init()) return;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    if (g_audio_task == xTaskGetCurrentTaskHandle()) {
        if (g_codec_opened && g_speaker) {
            esp_codec_dev_close(g_speaker);
            g_codec_opened = false;
        }
        g_audio_task = NULL;
        g_audio_owner = BSP_EXTRA_AUDIO_OWNER_NONE;
    }
    xSemaphoreGive(g_audio_mutex);
}

static esp_err_t open_speaker(void)
{
    if (g_codec_opened) {
        return ESP_OK;
    }
    if (g_speaker == NULL) {
        g_speaker = bsp_audio_codec_speaker_init();
        if (g_speaker == NULL) {
            return ESP_FAIL;
        }
    }
    esp_codec_dev_sample_info_t fs = {};
    fs.sample_rate = g_audio_rate;
    fs.channel = (g_audio_channels == I2S_SLOT_MODE_STEREO) ? 2 : 1;
    fs.bits_per_sample = 16;
    int ret = esp_codec_dev_open(g_speaker, &fs);
    if (ret != ESP_CODEC_DEV_OK) {
        return ESP_FAIL;
    }
    esp_codec_dev_set_out_vol(g_speaker, atomic_load(&g_volume));
    g_codec_opened = true;
    return ESP_OK;
}

esp_err_t bsp_extra_codec_set_fs(uint32_t rate, uint32_t bits, i2s_slot_mode_t channels)
{
    if (bits != 16 || rate < 8000 || rate > 48000) return ESP_ERR_INVALID_ARG;
    if (channels != I2S_SLOT_MODE_MONO && channels != I2S_SLOT_MODE_STEREO) return ESP_ERR_INVALID_ARG;
    g_audio_rate = rate;
    g_audio_channels = channels;
    return ESP_OK;
}

esp_err_t bsp_extra_codec_dev_stop(void)
{
    if (!audio_mutex_init()) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (g_audio_task == xTaskGetCurrentTaskHandle()) {
        if (g_codec_opened && g_speaker) {
            esp_codec_dev_close(g_speaker);
            g_codec_opened = false;
        }
        ret = ESP_OK;
    }
    xSemaphoreGive(g_audio_mutex);
    return ret;
}

esp_err_t bsp_extra_i2s_write(void *pcm, size_t bytes, size_t *written, uint32_t timeout_ms)
{
    if (written) *written = 0;
    if (!pcm || !bytes || bytes % 2) return ESP_ERR_INVALID_ARG;
    if (g_audio_task != xTaskGetCurrentTaskHandle()) return ESP_ERR_INVALID_STATE;
    esp_err_t ret = open_speaker();
    if (ret != ESP_OK) return ret;
    int result = esp_codec_dev_write(g_speaker, pcm, (int)bytes);
    if (result != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (written) *written = bytes;
    return ESP_OK;
}

esp_err_t bsp_extra_audio_drain(void)
{
    vTaskDelay(pdMS_TO_TICKS(200));
    return ESP_OK;
}

/* ---------------- 语音录音兼容层 ---------------- */

static esp_codec_dev_handle_t g_microphone = NULL;
static bool g_voice_capture = false;
static bool g_voice_opened = false;

int bsp_extra_audio_session_get_owner(void)
{
    return (int)g_audio_owner;
}

const char *bsp_extra_audio_owner_name(int owner)
{
    switch ((bsp_extra_audio_owner_t)owner) {
    case BSP_EXTRA_AUDIO_OWNER_MUSIC: return "Music";
    case BSP_EXTRA_AUDIO_OWNER_RECORDER: return "Recorder";
    case BSP_EXTRA_AUDIO_OWNER_XIAOZHI: return "Xiaozhi";
    default: return "None";
    }
}

esp_err_t bsp_extra_audio_session_acquire(bsp_extra_audio_owner_t owner)
{
    if (!audio_mutex_init()) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (g_audio_owner == BSP_EXTRA_AUDIO_OWNER_NONE) {
        g_audio_owner = owner;
        g_audio_task = xTaskGetCurrentTaskHandle();
        ret = ESP_OK;
    }
    xSemaphoreGive(g_audio_mutex);
    return ret;
}

esp_err_t bsp_extra_audio_session_release(bsp_extra_audio_owner_t owner)
{
    if (!audio_mutex_init()) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (g_audio_owner == owner && !g_voice_opened && !g_codec_opened) {
        g_audio_owner = BSP_EXTRA_AUDIO_OWNER_NONE;
        g_audio_task = NULL;
        ret = ESP_OK;
    }
    xSemaphoreGive(g_audio_mutex);
    return ret;
}

esp_err_t bsp_audio_voice_open(uint32_t rate, bool capture)
{
    if (!audio_mutex_init()) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (!g_voice_opened && (g_audio_owner == BSP_EXTRA_AUDIO_OWNER_RECORDER || g_audio_owner == BSP_EXTRA_AUDIO_OWNER_MUSIC || g_audio_owner == BSP_EXTRA_AUDIO_OWNER_XIAOZHI)) {
        g_audio_rate = rate;
        g_voice_capture = capture;
        g_audio_channels = BSP_AUDIO_VOICE_CHANNELS == 2 ? I2S_SLOT_MODE_STEREO : I2S_SLOT_MODE_MONO;
        if (capture) {
            if (g_microphone == NULL) {
                g_microphone = bsp_audio_codec_microphone_init();
                if (g_microphone == NULL) {
                    xSemaphoreGive(g_audio_mutex);
                    return ESP_FAIL;
                }
            }
            esp_codec_dev_sample_info_t fs = {};
            fs.sample_rate = rate;
            fs.channel = BSP_AUDIO_VOICE_CHANNELS;
            fs.bits_per_sample = 16;
            int r = esp_codec_dev_open(g_microphone, &fs);
            if (r != ESP_CODEC_DEV_OK) {
                xSemaphoreGive(g_audio_mutex);
                return ESP_FAIL;
            }
        } else {
            ret = open_speaker();
            if (ret != ESP_OK) {
                xSemaphoreGive(g_audio_mutex);
                return ret;
            }
        }
        g_voice_opened = true;
        ret = ESP_OK;
    }
    xSemaphoreGive(g_audio_mutex);
    return ret;
}

esp_err_t bsp_audio_voice_close(void)
{
    if (!audio_mutex_init()) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(g_audio_mutex, portMAX_DELAY);
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (g_voice_opened) {
        if (g_voice_capture && g_microphone) {
            esp_codec_dev_close(g_microphone);
        } else if (!g_voice_capture && g_speaker && g_codec_opened) {
            esp_codec_dev_close(g_speaker);
            g_codec_opened = false;
        }
        g_voice_opened = false;
        ret = ESP_OK;
    }
    xSemaphoreGive(g_audio_mutex);
    return ret;
}

esp_err_t bsp_audio_voice_write(void *pcm, size_t bytes, size_t *written, uint32_t timeout_ms)
{
    if (written) *written = 0;
    if (!pcm || !bytes || bytes % 2) return ESP_ERR_INVALID_ARG;
    if (!g_voice_opened || g_voice_capture) return ESP_ERR_INVALID_STATE;
    if (g_audio_task != xTaskGetCurrentTaskHandle()) return ESP_ERR_INVALID_STATE;
    int result = esp_codec_dev_write(g_speaker, pcm, (int)bytes);
    if (result != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (written) *written = bytes;
    return ESP_OK;
}

esp_err_t bsp_audio_voice_read(void *pcm, size_t bytes, size_t *read, uint32_t timeout_ms)
{
    if (read) *read = 0;
    if (!pcm || !bytes || bytes % 2) return ESP_ERR_INVALID_ARG;
    if (!g_voice_opened || !g_voice_capture) return ESP_ERR_INVALID_STATE;
    int result = esp_codec_dev_read(g_microphone, pcm, (int)bytes);
    if (result != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (read) *read = bytes;
    return ESP_OK;
}

esp_err_t bsp_audio_voice_mute(bool mute)
{
    if (!g_voice_opened) return ESP_ERR_INVALID_STATE;
    if (g_speaker) {
        esp_codec_dev_set_out_mute(g_speaker, mute);
    }
    return ESP_OK;
}
