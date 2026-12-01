#include "speech.hpp"
#include "binding.hpp"
#include "bsp/board.h"
#include "cJSON.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_websocket_client.h"
#include "freertos/idf_additions.h"
extern "C" {
#include "esp_tts_voice_xiaole.h"
}
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace {
constexpr int rate = 16000;
constexpr int frame = 960;
constexpr auto owner = BSP_EXTRA_AUDIO_OWNER_XIAOZHI;
std::atomic<bool> held, cancelled, busy;
std::mutex result_lock;
std::string result;
bool recognized;

struct Session {
    std::atomic<bool> connected{}, hello{}, ended{}, got_text{};
    std::string fragment, session_id, text;
    static void event(void *arg, esp_event_base_t, int32_t id, void *payload) {
        auto &s = *static_cast<Session *>(arg);
        if (id == WEBSOCKET_EVENT_CONNECTED)
            s.connected = true;
        if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_ERROR)
            s.ended = true;
        if (id != WEBSOCKET_EVENT_DATA)
            return;
        auto &p = *static_cast<esp_websocket_event_data_t *>(payload);
        if (p.op_code != 1 || p.payload_len > 8192 || p.data_len <= 0)
            return;
        if (!p.payload_offset)
            s.fragment.clear();
        if (p.payload_offset != static_cast<int>(s.fragment.size()))
            return;
        s.fragment.append(p.data_ptr, p.data_len);
        if (s.fragment.size() != static_cast<size_t>(p.payload_len))
            return;
        auto *json = cJSON_Parse(s.fragment.c_str());
        auto field = [json](const char *key) {
            const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(json, key));
            return std::string(v ? v : "");
        };
        auto type = field("type");
        if (type == "hello" && !s.hello) {
            s.session_id = field("session_id");
            s.hello = !s.session_id.empty();
        } else if (type == "stt" && !s.got_text) {
            s.text = field("text");
            s.got_text = !s.text.empty();
        }
        cJSON_Delete(json);
    }
    bool wait(std::atomic<bool> &flag, int ms) {
        for (int n = 0; !flag && !ended && !cancelled && n < ms; n += 20)
            vTaskDelay(pdMS_TO_TICKS(20));
        return flag && !cancelled;
    }
};

bool sendText(esp_websocket_client_handle_t ws, const std::string &text) {
    return esp_websocket_client_send_text(ws, text.data(), text.size(), pdMS_TO_TICKS(8000)) ==
           static_cast<int>(text.size());
}
bool listen(esp_websocket_client_handle_t ws, const std::string &id, const char *state) {
    auto *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "type", "listen");
    cJSON_AddStringToObject(json, "session_id", id.c_str());
    cJSON_AddStringToObject(json, "mode", "manual");
    cJSON_AddStringToObject(json, "state", state);
    char *data = cJSON_PrintUnformatted(json);
    bool ok = data && sendText(ws, data);
    cJSON_free(data);
    cJSON_Delete(json);
    return ok;
}
bool upload(esp_websocket_client_handle_t ws, const int16_t *pcm, int samples) {
    esp_opus_enc_config_t cfg = ESP_OPUS_ENC_CONFIG_DEFAULT();
    cfg.sample_rate = rate;
    cfg.channel = 1;
    cfg.bits_per_sample = 16;
    cfg.complexity = 0;
    cfg.frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    void *enc = nullptr;
    if (esp_opus_enc_open(&cfg, sizeof(cfg), &enc) != ESP_AUDIO_ERR_OK)
        return false;
    int in_size = 0, out_size = 0;
    bool ok = esp_opus_enc_get_frame_size(enc, &in_size, &out_size) == ESP_AUDIO_ERR_OK &&
              in_size == frame * 2 && out_size > 0;
    std::vector<uint8_t> packet(ok ? out_size : 0);
    for (int pos = 0; ok && !cancelled && pos < samples; pos += frame) {
        esp_audio_enc_in_frame_t in{};
        in.buffer = (uint8_t *)(pcm + pos);
        in.len = in_size;
        esp_audio_enc_out_frame_t out{};
        out.buffer = packet.data();
        out.len = out_size;
        ok = esp_opus_enc_process(enc, &in, &out) == ESP_AUDIO_ERR_OK && out.encoded_bytes > 0 &&
             esp_websocket_client_send_bin(ws, (const char *)out.buffer, out.encoded_bytes,
                                           pdMS_TO_TICKS(8000)) == out.encoded_bytes;
        vTaskDelay(pdMS_TO_TICKS(60));
    }
    esp_opus_enc_close(enc);
    return ok && !cancelled;
}

std::string transcribe(const int16_t *pcm, int samples) {
    using Client = esp_brookesia::apps::XiaozhiActivationClient;
    Client::Info info;
    if (!xd_connection(info) || info.websocket_url.rfind("wss://", 0) != 0 || cancelled)
        return {};
    // Protocol v1 carries raw Opus frames. The device explicitly negotiates this version.
    std::string headers = "Protocol-Version: 1\r\nDevice-Id: " + info.device_id +
                          "\r\nClient-Id: " + info.client_id + "\r\n";
    if (!info.websocket_token.empty()) {
        headers += "Authorization: ";
        if (info.websocket_token.find(' ') == std::string::npos)
            headers += "Bearer ";
        headers += info.websocket_token + "\r\n";
    }
    esp_websocket_client_config_t cfg{};
    cfg.uri = info.websocket_url.c_str();
    cfg.headers = headers.c_str();
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_reconnect = true;
    cfg.network_timeout_ms = 10000;
    cfg.task_stack = 6144;
    cfg.buffer_size = 2048;
    auto ws = esp_websocket_client_init(&cfg);
    if (!ws)
        return {};
    Session s;
    esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, Session::event, &s);
    bool started = esp_websocket_client_start(ws) == ESP_OK;
    const char *hello =
        R"({"type":"hello","version":1,"transport":"websocket","audio_params":{"format":"opus","sample_rate":16000,"channels":1,"frame_duration":60}})";
    bool ok = started && s.wait(s.connected, 12000) && sendText(ws, hello) && s.wait(s.hello, 8000) &&
              listen(ws, s.session_id, "start") && upload(ws, pcm, samples) &&
              listen(ws, s.session_id, "stop") && s.wait(s.got_text, 15000);
    if (started)
        esp_websocket_client_stop(ws);
    esp_websocket_client_destroy(ws);
    printf("XD_VOICE websocket=%d hello=%d stt=%d\n", int(s.connected.load()), int(s.hello.load()),
           int(ok));
    if (!s.connected && !cancelled)
        xd_refresh_connection();
    return ok ? s.text : "";
}

// A quiet microphone can leave most of the Opus input range unused. Use one
// gain for the entire utterance, excluding the codec startup transient.
void normalizeRecording(int16_t *pcm, int samples) {
    int peak = 1;
    int64_t sum = 0;
    for (int i = 0; i < samples; ++i)
        sum += pcm[i];
    int offset = static_cast<int>(sum / samples);
    for (int i = 0; i < samples; ++i)
        peak = std::max(peak, std::abs(int(pcm[i]) - offset));
    float gain = std::clamp(24000.0f / peak, 1.0f, 8.0f);
    for (int i = 0; i < samples; ++i)
        pcm[i] = static_cast<int16_t>(std::clamp(int((pcm[i] - offset) * gain), -32768, 32767));
}

void recordTask(void *) {
    {
        constexpr int limit = rate * 15;
        std::unique_ptr<int16_t, decltype(&free)> pcm(
            static_cast<int16_t *>(heap_caps_calloc(limit + frame, 2, MALLOC_CAP_SPIRAM)), free);
        int count = 0;
        int warmup = rate / 10;
        bool owned = pcm && bsp_extra_audio_session_acquire(owner) == ESP_OK;
        bool opened = owned && bsp_audio_voice_open(rate, true) == ESP_OK;
        int16_t stereo[512];
        bool valid = opened;
        while (valid && held && !cancelled && count < limit) {
            size_t bytes = 0;
            auto err = bsp_audio_voice_read(stereo, sizeof(stereo), &bytes, 100);
            valid =
                (err == ESP_OK || err == ESP_ERR_TIMEOUT) && bytes <= sizeof(stereo) && bytes % 4 == 0;
            size_t skip = std::min<size_t>(warmup, bytes / 4);
            warmup -= skip;
            for (size_t i = skip; valid && i < bytes / 4 && count < limit; ++i)
                pcm.get()[count++] = stereo[2 * i];
        }
        if (opened)
            bsp_audio_voice_close();
        if (owned)
            bsp_extra_audio_session_release(owner);
        std::string text;
        if (valid && !cancelled && count >= rate / 5) {
            normalizeRecording(pcm.get(), count);
            text = transcribe(pcm.get(), count);
        }
        std::lock_guard<std::mutex> guard(result_lock);
        if (!cancelled) {
            recognized = !text.empty();
            result =
                recognized ? text : (count < rate / 5 ? "请按住按钮说完再松开" : "没有收到转写，请重试");
        }
    }
    busy = false;
    vTaskDeleteWithCaps(nullptr);
}

// Xiaole has a short pause, but its dictionary lacks the parser's long-pause
// syllable. Normalize separators before calling the ESP-SR binary parser.
std::string pronunciation(const std::string &input) {
    std::string output;
    bool separator = false;
    for (size_t i = 0; i < input.size();) {
        unsigned char lead = input[i];
        size_t n = lead < 128 ? 1 : lead < 224 ? 2 : lead < 240 ? 3 : 4;
        if (i + n > input.size())
            break;
        unsigned cp = n == 1 ? lead : lead & (0x7f >> n);
        for (size_t j = 1; j < n; ++j)
            cp = (cp << 6) | (input[i + j] & 63);
        if ((cp >= 0x4e00 && cp <= 0x9fa5) || (cp >= '0' && cp <= '9')) {
            if (separator && !output.empty())
                output += "，";
            output.append(input, i, n);
            separator = false;
        } else {
            separator = true;
        }
        i += n;
    }
    return output;
}

void speakTask(void *arg) {
    {
        std::unique_ptr<std::string> text(static_cast<std::string *>(arg));
        auto *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "tts");
        const void *data = nullptr;
        esp_partition_mmap_handle_t mapping{};
        bool mapped = part && esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &data,
                                                 &mapping) == ESP_OK;
        auto *voice =
            mapped ? esp_tts_voice_set_init(&esp_tts_voice_xiaole, const_cast<void *>(data)) : nullptr;
        auto *tts = voice ? esp_tts_create(voice) : nullptr;
        bool owned = tts && !cancelled && bsp_extra_audio_session_acquire(owner) == ESP_OK;
        bool opened = owned && bsp_audio_voice_open(voice->sample_rate, false) == ESP_OK;
        const auto spoken = pronunciation(*text);
        bool ok = opened && !spoken.empty() && bsp_audio_voice_mute(false) == ESP_OK &&
                  esp_tts_parse_chinese(tts, spoken.c_str());
        size_t played = 0;
        int len = 0;
        while (ok && !cancelled) {
            short *mono = esp_tts_stream_play(tts, &len, 3);
            if (!mono || len <= 0)
                break;
            for (int p = 0; p < len && ok && !cancelled;) {
                int16_t stereo[256];
                int n = std::min(len - p, 128);
                for (int i = 0; i < n; ++i)
                    stereo[2 * i] = stereo[2 * i + 1] = mono[p + i];
                size_t bytes = 0;
                ok = bsp_audio_voice_write(stereo, 4 * n, &bytes, 100) == ESP_OK && bytes &&
                     bytes % 4 == 0;
                p += bytes / 4;
                played += bytes;
            }
        }
        if (opened) {
            vTaskDelay(pdMS_TO_TICKS(110));
            bsp_audio_voice_close();
        }
        if (owned)
            bsp_extra_audio_session_release(owner);
        if (tts)
            esp_tts_destroy(tts);
        if (voice)
            esp_tts_voice_set_free(voice);
        if (mapped)
            esp_partition_munmap(mapping);
        printf("XD_VOICE tts=%d pcm_bytes=%u\n", int(ok && !cancelled && played > 0), unsigned(played));
    }
    busy = false;
    vTaskDelete(nullptr);
}
} // namespace

bool xd_record() {
    if (busy.exchange(true))
        return false;
    held = true;
    cancelled = false;
    if (xTaskCreateWithCaps(recordTask, "xd_record", 40 * 1024, nullptr, 4, nullptr,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        busy = false;
        return false;
    }
    return true;
}
void xd_release() { held = false; }
void xd_cancel_voice() {
    cancelled = true;
    held = false;
    std::lock_guard<std::mutex> guard(result_lock);
    result.clear();
}
bool xd_take_voice(std::string &text, bool &ok) {
    std::lock_guard<std::mutex> guard(result_lock);
    if (result.empty())
        return false;
    text.swap(result);
    result.clear();
    ok = recognized;
    return true;
}
bool xd_speak(const std::string &text) {
    if (busy.exchange(true))
        return false;
    cancelled = false;
    auto *copy = new (std::nothrow) std::string(text);
    if (!copy || xTaskCreate(speakTask, "xd_speak", 8192, copy, 3, nullptr) != pdPASS) {
        delete copy;
        busy = false;
        return false;
    }
    return true;
}
