#pragma once

#include "bsp/esp-bsp.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief BOOT 按钮兼容层（GPIO0，低电平有效）。
 *
 * 1.75C 官方 BSP 声明无按钮能力（BSP_CAPS_BUTTONS=0），
 * 但板载 ESP32-S3 的 BOOT 按键接在 GPIO0 上，与 1.43C 相同。
 * 本组件提供与 1.43C bsp_board 一致的接口，供移植的官方应用使用。
 */

typedef enum {
    BSP_BUTTON_ID_BOOT = 0,
} bsp_button_id_t;

/** 初始化 BOOT 按钮（创建轮询任务）。可重复调用，幂等。 */
esp_err_t bsp_user_button_init(void);

/** 返回 BOOT 按钮累计按下次数。 */
uint32_t bsp_user_button_get_press_count(void);

/** 读取 BOOT 按钮当前物理状态（按下返回 true）。 */
esp_err_t bsp_button_get_pressed(bsp_button_id_t button, bool *pressed);

/* ---- WiFi 兼容层（供 network_service 使用） ---- */

typedef struct {
    esp_err_t i2c, display, touch;
    esp_err_t button, audio, wifi;
} bsp_init_status_t;

/** 返回板级初始化状态（兼容 1.43C bsp_get_init_status）。 */
const bsp_init_status_t *bsp_get_init_status(void);

/** 初始化 WiFi 驱动（esp_netif + esp_wifi + STA/AP netif）。 */
esp_err_t bsp_wifi_init(void);

/** 启动已初始化的 WiFi 驱动（不连接）。 */
esp_err_t bsp_wifi_start(void);

/* ---- 音频音量兼容层（stub：无真实 codec 会话，仅保持状态） ---- */

/** 设置音量（0-100），返回 ESP_OK。当前为 stub 实现。 */
esp_err_t bsp_extra_codec_volume_set(int value, int *applied);

/** 获取当前音量（0-100）。 */
int bsp_extra_codec_volume_get(void);

/* ---- 音频会话兼容层（基于 1.75C esp_codec_dev） ---- */

typedef enum {
    BSP_EXTRA_AUDIO_OWNER_NONE = 0,
    BSP_EXTRA_AUDIO_OWNER_MUSIC,
    BSP_EXTRA_AUDIO_OWNER_RECORDER,
    BSP_EXTRA_AUDIO_OWNER_XIAOZHI,
    BSP_EXTRA_AUDIO_OWNER_MAX,
} bsp_extra_audio_owner_t;

/** 获取音频会话（阻塞等待超时）。返回 true 表示获得所有权。 */
bool bsp_extra_audio_acquire(bsp_extra_audio_owner_t owner, uint32_t timeout_ms);

/** 释放音频会话。 */
void bsp_extra_audio_release(void);

/** 设置 codec 采样率（bits=16，channels 单/双声道）。 */
esp_err_t bsp_extra_codec_set_fs(uint32_t rate, uint32_t bits, i2s_slot_mode_t channels);

/** 停止 codec 设备。 */
esp_err_t bsp_extra_codec_dev_stop(void);

/** 写入 PCM 数据到扬声器。 */
esp_err_t bsp_extra_i2s_write(void *pcm, size_t bytes, size_t *written, uint32_t timeout_ms);

/** 排空音频缓冲区。 */
esp_err_t bsp_extra_audio_drain(void);

/* ---- 语音录音兼容接口（基于 1.75C ES7210 codec） ---- */

#define BSP_AUDIO_VOICE_CHANNELS 2

/** 打开/关闭语音会话（capture=true 录音，false 播放）。 */
esp_err_t bsp_audio_voice_open(uint32_t rate, bool capture);
esp_err_t bsp_audio_voice_close(void);

/** 写入语音 PCM（播放）。 */
esp_err_t bsp_audio_voice_write(void *pcm, size_t bytes, size_t *written, uint32_t timeout_ms);

/** 读取语音 PCM（录音）。 */
esp_err_t bsp_audio_voice_read(void *pcm, size_t bytes, size_t *read, uint32_t timeout_ms);

/** 静音/取消静音。 */
esp_err_t bsp_audio_voice_mute(bool mute);

/** 获取当前音频会话所有者。 */
int bsp_extra_audio_session_get_owner(void);

/** 获取会话所有者名称。 */
const char *bsp_extra_audio_owner_name(int owner);

/** 请求/释放语音会话。 */
esp_err_t bsp_extra_audio_session_acquire(bsp_extra_audio_owner_t owner);
esp_err_t bsp_extra_audio_session_release(bsp_extra_audio_owner_t owner);

#ifdef __cplusplus
}
#endif
