#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "app_support.hpp"
#include "binding.hpp"
#include "cJSON.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include "provider.h"
#include "speech.hpp"
#include <algorithm>
#include <ctime>
#include <deque>
#include <vector>
LV_IMAGE_DECLARE(img_xiaodou);

namespace esp_brookesia::apps {
namespace {
constexpr char card[] =
    R"({"version":"1.0","createSurface":{"surfaceId":"reply","catalogId":"urn:lvglplus:a2ui:mcu:1","dataModel":{},"components":[{"id":"root","component":"Column","children":["replay"]},{"id":"replay","component":"Button","child":"caption","action":{"event":{"name":"replay"}}},{"id":"caption","component":"Text","text":"再听一次"}]}})";
const char *timestamp(void *) {
    static char date[32];
    time_t now = time(nullptr);
    struct tm utc;
    return gmtime_r(&now, &utc) && strftime(date, sizeof(date), "%FT%TZ", &utc) ? date : nullptr;
}
void style(lv_obj_t *obj) {
    lv_obj_set_style_text_font(obj, &lv_font_zh_cn_20, 0);
    if (lv_obj_check_type(obj, &lv_label_class) &&
        !lv_obj_check_type(lv_obj_get_parent(obj), &lv_button_class)) {
        lv_obj_set_width(obj, LV_PCT(100));
        lv_label_set_long_mode(obj, LV_LABEL_LONG_WRAP);
    }
    for (unsigned i = 0; i < lv_obj_get_child_count(obj); ++i)
        style(lv_obj_get_child(obj, i));
}
} // namespace
class XiaodouModel final : public systems::phone::App {
  public:
    XiaodouModel() : App("小豆", &img_xiaodou, true, false, false) {}

  private:
    lv_obj_t *root_ = nullptr, *status_ = nullptr, *binding_ = nullptr, *panel_ = nullptr;
    lv_obj_t *home_ = nullptr, *reply_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    lvp_a2ui *session_ = nullptr;
    lvp_ui *view_ = nullptr;
    std::string question_, answer_;
    std::deque<std::string> history_;
    std::vector<std::string> paragraphs_;

    void readReply(const char *response) {
        paragraphs_.clear();
        answer_ = response;
        const char *start = response;
        if (strncmp(start, "```", 3) == 0) {
            const char *newline = strchr(start, '\n');
            if (newline) start = newline + 1;
        }
        auto *json = cJSON_Parse(start);
        auto *spoken = cJSON_GetObjectItemCaseSensitive(json, "answer");
        if (cJSON_IsString(spoken) && spoken->valuestring[0]) {
            answer_ = spoken->valuestring;
            auto *title = cJSON_GetObjectItemCaseSensitive(json, "title");
            if (cJSON_IsString(title) && title->valuestring[0])
                paragraphs_.emplace_back(title->valuestring);
            auto *items = cJSON_GetObjectItemCaseSensitive(json, "items");
            if (cJSON_IsArray(items)) {
                for (int i = 0; i < std::min(4, cJSON_GetArraySize(items)); ++i) {
                    auto *item = cJSON_GetArrayItem(items, i);
                    if (cJSON_IsString(item) && item->valuestring[0])
                        paragraphs_.emplace_back(std::string("• ") + item->valuestring);
                }
            }
        }
        cJSON_Delete(json);
        if (paragraphs_.size() < 2)
            paragraphs_.push_back(answer_);
    }
    bool recording_ = false, awaiting_ = false, discard_ = false, speak_next_ = false;
    bool init() override {
        xd_start_binding();
        return true;
    }

    static int present(void *user, lvp_context *ctx) {
        auto *app = static_cast<XiaodouModel *>(user);
        auto *view = ctx ? lvp_ui_embed(ctx, app->panel_) : nullptr;
        if (ctx && !view)
            return 0;
        lvp_ui_destroy(app->view_);
        app->view_ = view;
        if (view) {
            style(app->panel_);
            if (auto *page = lv_obj_get_child(app->panel_, -1)) {
                lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_set_scroll_dir(page, LV_DIR_VER);
            }
            lv_obj_add_flag(app->panel_, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(app->panel_, LV_DIR_VER);
        }
        return 1;
    }
    static int replay(void *user, const char *, const char *) {
        auto *app = static_cast<XiaodouModel *>(user);
        return xd_speak(app->answer_);
    }
    bool showReply() {
        if (session_)
            lvp_a2ui_destroy(session_);
        lvp_a2ui_config cfg{
            (uint16_t)round_ui::px(270), (uint16_t)round_ui::px(200), this, present, timestamp, replay};
        session_ = lvp_a2ui_create(&cfg);
        auto *json = cJSON_Parse(card);
        auto *surface = cJSON_GetObjectItem(json, "createSurface");
        // Split on UTF-8 boundaries to respect the renderer's per-value limit.
        auto *components = cJSON_GetObjectItem(surface, "components");
        auto *children = cJSON_GetObjectItem(cJSON_GetArrayItem(components, 0), "children");
        int index = 0;
        for (const auto &paragraph : paragraphs_) {
            size_t pos = 0;
            while (pos < paragraph.size()) {
                size_t end = std::min(paragraph.size(), pos + LVP_STRING_MAX);
                while (end < paragraph.size() &&
                       (static_cast<unsigned char>(paragraph[end]) & 0xc0) == 0x80)
                    --end;
                std::string id = "line" + std::to_string(index);
                auto *line = cJSON_CreateObject();
                cJSON_AddStringToObject(line, "id", id.c_str());
                cJSON_AddStringToObject(line, "component", "Text");
                cJSON_AddStringToObject(line, "text", paragraph.substr(pos, end - pos).c_str());
                cJSON_AddItemToArray(components, line);
                cJSON_InsertItemInArray(children, index++, cJSON_CreateString(id.c_str()));
                pos = end;
            }
        }
        char *payload = cJSON_PrintUnformatted(json);
        char error[128]{};
        bool ok = session_ && payload &&
                  lvp_a2ui_receive(session_, payload, strlen(payload), error, sizeof(error)) == LVP_OK;
        cJSON_free(payload);
        cJSON_Delete(json);
        printf("XD_VOICE a2ui=%d %s\n", ok, error);
        return ok;
    }
    bool run() override {
        ESP_LOGI("xiaodou", "Voice screen opened");
        root_ = app_ui::box(lv_screen_active(), 0, 0, 360, 360, 0x10272a);
        home_ = app_ui::box(root_, 0, 0, 360, 360, 0x10272a);
        // Fixed-size rings and bars keep the touch target steady throughout a press.
        app_ui::box(home_, 73, 73, 214, 214, 0x19383a, LV_RADIUS_CIRCLE);
        app_ui::box(home_, 80, 80, 200, 200, 0x315253, LV_RADIUS_CIRCLE);
        auto *button = app_ui::box(home_, 84, 84, 192, 192, 0x91e0bc, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x5ec89a), LV_STATE_PRESSED);
        lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
        constexpr int heights[] = {15, 30, 48, 36, 20};
        for (int i = 0; i < 5; ++i)
            app_ui::box(button, 61 + 15 * i, 76 - heights[i] / 2, 9, heights[i], 0x143d36, 5);
        status_ = app_ui::label(button, "按住说话", 8, 111, 176, &lv_font_zh_cn_20, 0x12392f);
        lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_CENTER, 0);
        binding_ = app_ui::label(home_, "", 45, 292, 270, &lv_font_zh_cn_20, 0xe3f4ed);
        lv_obj_set_style_text_align(binding_, LV_TEXT_ALIGN_CENTER, 0);

        reply_ = app_ui::box(root_, 0, 0, 360, 360, 0xffffff);
        auto *dismiss = app_ui::button(reply_, LV_SYMBOL_CLOSE, 158, 23, 44, 40, 2, tap, this);
        lv_obj_set_style_radius(dismiss, LV_RADIUS_CIRCLE, 0);
        panel_ = app_ui::box(reply_, 45, 76, 270, 200, 0xffffff);
        lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
        for (auto code : {LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
            lv_obj_add_event_cb(button, voiceEvent, code, this);
        if (xd_begin() != ESP_OK)
            app_ui::text(status_, "模型初始化失败");
        timer_ = lv_timer_create(
            [](lv_timer_t *t) { static_cast<XiaodouModel *>(lv_timer_get_user_data(t))->tick(); }, 100,
            this);
        return true;
    }
    static void tap(lv_event_t *event) {
        auto *app = static_cast<XiaodouModel *>(lv_event_get_user_data(event));
        app->back();
    }
    static void voiceEvent(lv_event_t *e) {
        auto *app = static_cast<XiaodouModel *>(lv_event_get_user_data(e));
        auto code = lv_event_get_code(e);
        if (code == LV_EVENT_PRESSED && !app->awaiting_) {
            XiaozhiActivationClient::Info info;
            if (!xd_connection(info)) {
                app_ui::text(app->status_, "请先联网并绑定设备");
                return;
            }
            app->recording_ = xd_record();
            app_ui::text(app->status_, app->recording_ ? "正在听，松开发送" : "请等待本轮结束");
        } else if (app->recording_ && code != LV_EVENT_PRESSED) {
            app->recording_ = false;
            if (code == LV_EVENT_PRESS_LOST) {
                xd_cancel_voice();
                app_ui::text(app->status_, "已取消");
            } else {
                xd_release();
                app_ui::text(app->status_, "正在转写…");
            }
        }
    }
    void tick() {
        char binding[96];
        xd_binding_status(binding, sizeof(binding));
        app_ui::text(binding_, strcmp(binding, "小智设备已绑定") == 0 ? "" : binding);
        if (speak_next_) {
            speak_next_ = false;
            if (!xd_speak(answer_))
                app_ui::text(status_, "请点击再听一次");
        }
        std::string text;
        bool ok = false;
        if (xd_take_voice(text, ok)) {
            app_ui::text(status_, ok ? "正在思考…" : text.c_str());
            if (ok) {
                std::string prompt = "只输出 JSON 对象，字段 title 为与问题相关的短标题，answer "
                                     "为可直接朗读的简短中文回答，items "
                                     "为数组。若适合列举，写最多四条涵盖回答要点的短句，否则用空数组。禁"
                                     "止 Markdown 代码块。\n";
                for (const auto &turn : history_)
                    prompt += turn;
                prompt += "当前问题：" + text;
                if (xd_submit_text(prompt.c_str()) == ESP_OK) {
                    awaiting_ = true;
                    question_ = text;
                } else
                    app_ui::text(status_, "模型未就绪，请重试");
            }
        }
        const char *response = xd_poll();
        if (!response)
            return;
        awaiting_ = false;
        if (discard_) {
            discard_ = false;
            return;
        }
        if (!xd_is_reply()) {
            app_ui::text(status_, response);
            return;
        }
        readReply(response);
        history_.push_back("用户：" + question_ + "\n小豆：" + answer_ + "\n");
        while (history_.size() > 3)
            history_.pop_front();
        speak_next_ = showReply();
        if (speak_next_) {
            lv_obj_remove_flag(reply_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(home_, LV_OBJ_FLAG_HIDDEN);
        } else
            app_ui::text(status_, "回复界面加载失败");
    }
    bool back() override {
        ESP_LOGI("xiaodou", "Back navigation, reply visible=%d", reply_ && !lv_obj_has_flag(reply_, LV_OBJ_FLAG_HIDDEN));
        if (reply_ && !lv_obj_has_flag(reply_, LV_OBJ_FLAG_HIDDEN)) {
            speak_next_ = false;
            xd_cancel_voice();
            lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(home_, LV_OBJ_FLAG_HIDDEN);
            app_ui::text(status_, "按住说话");
            return true;
        }
        return notifyCoreClosed();
    }
    bool close() override {
        ESP_LOGI("xiaodou", "Voice screen closed");
        xd_cancel_voice();
        recording_ = false;
        speak_next_ = false;
        discard_ = awaiting_;
        if (timer_)
            lv_timer_delete(timer_);
        if (session_)
            lvp_a2ui_destroy(session_);
        if (root_)
            lv_obj_delete(root_);
        timer_ = nullptr;
        session_ = nullptr;
        root_ = reply_ = home_ = nullptr;
        return true;
    }
    bool pause() override {
        ESP_LOGI("xiaodou", "Voice screen paused");
        xd_cancel_voice();
        recording_ = false;
        speak_next_ = false;
        if (timer_)
            lv_timer_pause(timer_);
        discard_ = awaiting_;
        return true;
    }
    bool resume() override {
        if (timer_)
            lv_timer_resume(timer_);
        return true;
    }
    bool deinit() override { return close(); }
};
ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, XiaodouModel, "小豆", []() {
    static auto app = std::make_shared<XiaodouModel>();
    return app;
})
} // namespace esp_brookesia::apps
