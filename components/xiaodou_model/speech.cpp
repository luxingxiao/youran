#include "speech.hpp"
#include "file_tool.hpp"
#include "binding.hpp"
#include "bsp/board.h"
#include "cJSON.h"
#include "encoder/impl/esp_opus_enc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "decoder/impl/esp_opus_dec.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/idf_additions.h"
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace {
constexpr int rate = 16000;
constexpr int frame = 960;
constexpr auto owner = BSP_EXTRA_AUDIO_OWNER_XIAOZHI;
std::atomic<uint32_t> generation{0};
std::atomic<bool> held{};
uint32_t active_worker = 0; // guarded by result_lock
bool interrupted(uint32_t turn) { return generation.load() != turn; }
std::mutex result_lock, cloud_lock;
XiaozhiTurn completed_turn;
std::string voice_error;

void reportError(uint32_t epoch, const char *message) {
    std::lock_guard<std::mutex> guard(result_lock);
    if (!interrupted(epoch))
        voice_error = message;
}

// A single producer appends length-prefixed Opus packets in PSRAM. Playback reads only
// published bytes. Keeping the compressed turn also allows replay with the original voice.
struct AudioReply {
    static constexpr size_t capacity = 512 * 1024;
    std::unique_ptr<uint8_t, decltype(&free)> data{
        static_cast<uint8_t *>(heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM)), free};
    std::atomic<size_t> size{};
    int sample_rate = 24000;
    int frame_ms = 60;

    bool append(const std::string &packet) {
        size_t pos = size.load();
        uint16_t len = packet.size();
        if (!data || pos + sizeof(len) + len > capacity)
            return false;
        memcpy(data.get() + pos, &len, sizeof(len));
        memcpy(data.get() + pos + sizeof(len), packet.data(), len);
        size.store(pos + sizeof(len) + len);
        return true;
    }
};
std::shared_ptr<AudioReply> last_reply;

// Xiaozhi also uses sentence_start for tool progress (e.g. "% get_weather...").
bool isToolStatus(const std::string &text) {
    constexpr char identifier[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
    return text.size() > 5 && text.compare(0, 2, "% ") == 0 &&
           text.compare(text.size() - 3, 3, "...") == 0 &&
           text.find_first_not_of(identifier, 2) == std::string::npos;
}

struct Session {
    std::atomic<bool> connected{}, hello{}, ended{}, got_text{};
    std::string fragment, session_id;
    std::atomic<bool> stopped{}, overflow{};
    unsigned message_type = 0;
    size_t frame_offset = 0;
    XiaozhiTurn turn;
    size_t text_bytes = 0;
    bool paired = false, incomplete_text = false;
    AudioReply &audio;
    uint32_t epoch;
    Session(AudioReply &reply, uint32_t epoch) : audio(reply), epoch(epoch) {}
    static void event(void *arg, esp_event_base_t, int32_t id, void *payload) {
        auto &s = *static_cast<Session *>(arg);
        if (interrupted(s.epoch)) return;
        if (id == WEBSOCKET_EVENT_CONNECTED)
            s.connected = true;
        if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_ERROR)
            s.ended = true;
        if (id != WEBSOCKET_EVENT_DATA)
            return;
        auto &p = *static_cast<esp_websocket_event_data_t *>(payload);
        if (p.op_code > 2)
            return;
        if (p.payload_offset == 0) {
            if (p.op_code != 0) {
                s.fragment.clear();
                s.message_type = p.op_code;
            }
            s.frame_offset = s.fragment.size();
        }
        if (!s.message_type || p.payload_offset < 0 || p.data_len < 0 ||
            s.frame_offset + p.payload_offset != s.fragment.size() ||
            s.fragment.size() + p.data_len > 8192) {
            if (s.message_type == 1)
                s.incomplete_text = true;
            s.message_type = 0;
            return;
        }
        if (p.data_len)
            s.fragment.append(p.data_ptr, p.data_len);
        if (!p.fin || p.payload_offset + p.data_len != p.payload_len)
            return;
        unsigned type_code = s.message_type;
        s.message_type = 0;
        if (type_code == 2) {
            if (s.fragment.empty())
                return;
            if (!s.audio.append(s.fragment))
                s.overflow = true;
            return;
        }
        auto *json = cJSON_Parse(s.fragment.c_str());
        auto field = [json](const char *key) {
            const char *v = cJSON_GetStringValue(cJSON_GetObjectItem(json, key));
            return std::string(v ? v : "");
        };
        auto type = field("type");
        if (type == "hello" && !s.hello) {
            s.session_id = field("session_id");
            auto *params = cJSON_GetObjectItem(json, "audio_params");
            auto *hz = cJSON_GetObjectItem(params, "sample_rate");
            auto *ms = cJSON_GetObjectItem(params, "frame_duration");
            if (cJSON_IsNumber(hz))
                s.audio.sample_rate = hz->valueint;
            if (cJSON_IsNumber(ms))
                s.audio.frame_ms = ms->valueint;
            s.hello = !s.session_id.empty();
        } else if (type == "mcp" && !interrupted(s.epoch) && s.hello) {
            auto reply = xd_file_rpc(cJSON_GetObjectItemCaseSensitive(json, "payload"), s.session_id);
            if (!reply.empty())
                esp_websocket_client_send_text(p.client, reply.data(), reply.size(), pdMS_TO_TICKS(3000));
        } else if (type == "stt" && !s.got_text) {
            auto text = field("text");
            if (!text.empty()) {
                s.turn.question = std::move(text);
                s.got_text = true;
                printf("XD_VOICE stt=1\n");
            }
        } else if (type == "tts") {
            auto state = field("state");
            if (state == "sentence_start") {
                auto sentence = field("text");
                if (isToolStatus(sentence))
                    sentence.clear();
                s.text_bytes += sentence.size();
                if (s.text_bytes > 6000) {
                    s.incomplete_text = true;
                } else if (!sentence.empty()) {
                    if (s.turn.sentences.size() >= 64)
                        s.turn.sentences.back() += sentence;
                    else
                        s.turn.sentences.push_back(std::move(sentence));
                }
            } else if (state == "stop") {
                s.stopped = true;
            }
        } else if (type == "goodbye") {
            s.ended = true;
        }
        cJSON_Delete(json);
        if (!s.paired && s.stopped && s.got_text && !s.incomplete_text && !s.turn.sentences.empty()) {
            std::lock_guard<std::mutex> guard(result_lock);
            if (!interrupted(s.epoch)) {
                printf("XD_VOICE paired sentences=%u bytes=%u\n", unsigned(s.turn.sentences.size()),
                       unsigned(s.text_bytes));
                completed_turn = std::move(s.turn);
                s.paired = true;
            }
        }
    }
    bool wait(std::atomic<bool> &flag, int ms) {
        for (int n = 0; !flag && !ended && !interrupted(epoch) && n < ms; n += 20)
            vTaskDelay(pdMS_TO_TICKS(20));
        return flag && !interrupted(epoch);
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
bool upload(uint32_t epoch, esp_websocket_client_handle_t ws, const int16_t *pcm, int samples) {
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
    for (int pos = 0; ok && !interrupted(epoch) && pos < samples; pos += frame) {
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
    return ok && !interrupted(epoch);
}

// With a live session consume packets as they arrive. With a completed reply the
// same decoder and speaker path can replay it without another network request.
bool play(uint32_t epoch, AudioReply &audio, Session *live) {
    esp_opus_dec_cfg_t cfg = ESP_OPUS_DEC_CONFIG_DEFAULT();
    constexpr int durations[] = {5, 10, 20, 40, 60, 80, 100, 120};
    auto duration = std::find(std::begin(durations), std::end(durations), audio.frame_ms);
    if (duration == std::end(durations) ||
        (audio.sample_rate != 8000 && audio.sample_rate != 12000 && audio.sample_rate != 16000 &&
         audio.sample_rate != 24000 && audio.sample_rate != 48000))
        return false;
    cfg.channel = 1;
    cfg.sample_rate = audio.sample_rate;
    cfg.frame_duration = static_cast<esp_opus_dec_frame_duration_t>(ESP_OPUS_DEC_FRAME_DURATION_5_MS +
                                                                    (duration - durations));
    void *decoder = nullptr;
    if (esp_opus_dec_open(&cfg, sizeof(cfg), &decoder) != ESP_AUDIO_ERR_OK)
        return false;
    std::vector<int16_t> mono(audio.sample_rate * audio.frame_ms / 1000);
    int16_t stereo[512];
    bool owned = bsp_extra_audio_session_acquire(owner) == ESP_OK;
    bool opened = owned && bsp_audio_voice_open(audio.sample_rate, false) == ESP_OK;
    bool ok = opened && bsp_audio_voice_mute(false) == ESP_OK;
    size_t pos = 0, written = 0;
    int64_t last_packet = esp_timer_get_time();
    while (ok && !interrupted(epoch)) {
        // Read completion before the byte count so the last packet is always drained.
        bool done = !live || live->stopped || live->ended;
        if (live && live->overflow) {
            ok = false;
            break;
        }
        if (pos == audio.size.load()) {
            if (done || esp_timer_get_time() - last_packet > 45000000)
                break;
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        uint16_t len;
        memcpy(&len, audio.data.get() + pos, sizeof(len));
        pos += sizeof(len);
        esp_audio_dec_in_raw_t in{};
        in.buffer = audio.data.get() + pos;
        in.len = len;
        pos += len;
        esp_audio_dec_out_frame_t out{};
        out.buffer = reinterpret_cast<uint8_t *>(mono.data());
        out.len = mono.size() * sizeof(int16_t);
        esp_audio_dec_info_t info{};
        ok = esp_opus_dec_decode(decoder, &in, &out, &info) == ESP_AUDIO_ERR_OK && out.decoded_size &&
             out.decoded_size <= out.len && out.decoded_size % 2 == 0;
        for (size_t offset = 0; ok && !interrupted(epoch) && offset < out.decoded_size / 2;) {
            size_t count = std::min<size_t>(256, out.decoded_size / 2 - offset);
            for (size_t n = 0; n < count; ++n)
                stereo[2 * n] = stereo[2 * n + 1] = mono[offset + n];
            size_t bytes = 0;
            ok = bsp_audio_voice_write(stereo, count * 4, &bytes, 100) == ESP_OK && bytes == count * 4;
            offset += count;
            written += bytes;
        }
        if (written && pos == sizeof(len) + len)
            printf("XD_VOICE cloud_audio_started rate=%d\n", audio.sample_rate);
        last_packet = esp_timer_get_time();
    }
    if (opened) {
        if (written && !interrupted(epoch))
            vTaskDelay(pdMS_TO_TICKS(110));
        bsp_audio_voice_close();
    }
    if (owned)
        bsp_extra_audio_session_release(owner);
    esp_opus_dec_close(decoder);
    ok = ok && written && !interrupted(epoch) && (!live || live->stopped);
    printf("XD_VOICE cloud_tts=%d pcm_bytes=%u replay=%d\n", ok, unsigned(written), !live);
    return ok;
}

void converse(uint32_t epoch, const int16_t *pcm, int samples) {
    // A new press can capture immediately while the previous TLS session closes.
    std::unique_lock<std::mutex> network(cloud_lock, std::defer_lock);
    while (!interrupted(epoch) && !network.try_lock()) vTaskDelay(pdMS_TO_TICKS(10));
    if (interrupted(epoch)) return;
    using Client = esp_brookesia::apps::XiaozhiActivationClient;
    Client::Info info;
    if (!xd_connection(info) || info.websocket_url.rfind("wss://", 0) != 0 || interrupted(epoch)) {
        reportError(epoch, "请先联网并绑定设备");
        return;
    }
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
    cfg.task_stack = 8192;
    cfg.buffer_size = 2048;
    auto audio = std::make_shared<AudioReply>();
    auto ws = audio->data ? esp_websocket_client_init(&cfg) : nullptr;
    if (!ws) {
        reportError(epoch, "无法建立语音连接");
        return;
    }
    Session s(*audio, epoch);
    esp_websocket_register_events(ws, WEBSOCKET_EVENT_ANY, Session::event, &s);
    bool started = esp_websocket_client_start(ws) == ESP_OK;
    const char *hello =
        R"({"type":"hello","version":1,"transport":"websocket","features":{"mcp":true},"audio_params":{"format":"opus","sample_rate":16000,"channels":1,"frame_duration":60}})";
    bool ok = started && s.wait(s.connected, 12000) && sendText(ws, hello) && s.wait(s.hello, 8000) &&
              listen(ws, s.session_id, "start") && upload(epoch, ws, pcm, samples) &&
              listen(ws, s.session_id, "stop");
    bool played = ok && !interrupted(epoch) && play(epoch, *audio, &s);
    if (ok && !played && !s.stopped)
        s.wait(s.stopped, 15000);
    if (ok && !s.got_text)
        s.wait(s.got_text, 15000);
    if (started && interrupted(epoch) && s.hello && esp_websocket_client_is_connected(ws)) {
        auto *abort = cJSON_CreateObject();
        cJSON_AddStringToObject(abort,"type","abort");
        cJSON_AddStringToObject(abort,"session_id",s.session_id.c_str());
        char *msg = cJSON_PrintUnformatted(abort);
        if (msg) esp_websocket_client_send_text(ws,msg,strlen(msg),pdMS_TO_TICKS(100));
        cJSON_free(msg);
        cJSON_Delete(abort);
    }
    if (started)
        esp_websocket_client_stop(ws);
    esp_websocket_client_destroy(ws);
    if (played) {
        std::lock_guard<std::mutex> guard(result_lock);
        if (!interrupted(epoch))
            last_reply = std::move(audio);
    }
    if (!s.got_text)
        reportError(epoch, "没有收到转写，请重试");
    else if (!s.paired)
        reportError(epoch, "未收到完整答复文本");
    else if (!played)
        reportError(epoch, "小智语音回复未完成");
    if (!s.connected && !interrupted(epoch))
        xd_refresh_connection();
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

void finishWorker(uint32_t epoch) {
    std::lock_guard<std::mutex> guard(result_lock);
    if (active_worker == epoch) active_worker = 0;
}

void recordTask(void *arg) {
    const auto epoch = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    {
        constexpr int limit = rate * 15;
        std::unique_ptr<int16_t, decltype(&free)> pcm(
            static_cast<int16_t *>(heap_caps_calloc(limit + frame, 2, MALLOC_CAP_SPIRAM)), free);
        int count = 0;
        int warmup = rate / 10;
        bool owned = false;
        for (int i = 0; pcm && held && !interrupted(epoch) && !owned && i < 60; ++i) {
            owned = bsp_extra_audio_session_acquire(owner) == ESP_OK;
            if (!owned) vTaskDelay(pdMS_TO_TICKS(10));
        }
        bool opened = owned && bsp_audio_voice_open(rate, true) == ESP_OK;
        int16_t stereo[512];
        bool valid = opened;
        while (valid && held && !interrupted(epoch) && count < limit) {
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
        if (valid && !interrupted(epoch) && count >= rate / 5) {
            normalizeRecording(pcm.get(), count);
            converse(epoch, pcm.get(), count);
        } else {
            reportError(epoch, valid ? "请按住按钮说完再松开" : "麦克风未就绪");
        }
    }
    finishWorker(epoch);
    vTaskDeleteWithCaps(nullptr);
}

void replayTask(void *arg) {
    const auto epoch = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    {
        std::shared_ptr<AudioReply> reply;
        {
            std::lock_guard<std::mutex> guard(result_lock);
            reply = last_reply;
        }
        if (reply && !interrupted(epoch))
            play(epoch, *reply, nullptr);
    }
    finishWorker(epoch);
    vTaskDeleteWithCaps(nullptr);
}
} // namespace

bool xd_record() {
    std::lock_guard<std::mutex> guard(result_lock);
    uint32_t epoch = ++generation;
    completed_turn = {};
    voice_error.clear();
    last_reply.reset();
    held = true;
    active_worker = epoch;
    if (xTaskCreateWithCaps(recordTask, "xd_record", 40 * 1024, reinterpret_cast<void *>(uintptr_t(epoch)),
                            4, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS)
        return true;
    active_worker = 0;
    held = false;
    return false;
}
void xd_release() { held = false; }
void xd_cancel_voice() {
    std::lock_guard<std::mutex> guard(result_lock);
    ++generation;
    held = false;
    completed_turn = {};
    voice_error.clear();
    last_reply.reset();
}
bool xd_take_voice(XiaozhiTurn &turn, std::string &error) {
    std::lock_guard<std::mutex> guard(result_lock);
    if (completed_turn.question.empty() && voice_error.empty())
        return false;
    turn = std::move(completed_turn);
    completed_turn = {};
    error.swap(voice_error);
    voice_error.clear();
    return true;
}
bool xd_replay() {
    std::lock_guard<std::mutex> guard(result_lock);
    if (active_worker || !last_reply) return false;
    uint32_t epoch = ++generation;
    active_worker = epoch;
    if (xTaskCreateWithCaps(replayTask, "xd_replay", 40 * 1024, reinterpret_cast<void *>(uintptr_t(epoch)),
                            4, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS)
        return true;
    active_worker = 0;
    return false;
}
