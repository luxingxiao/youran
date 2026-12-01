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
    XiaozhiTurn current_, queued_;
    std::deque<std::string> history_;
    std::vector<std::string> paragraphs_;

    std::string layoutPrompt() const {
        auto *data = cJSON_CreateObject();
        cJSON_AddStringToObject(data, "question", current_.question.c_str());
        auto *sentences = cJSON_AddArrayToObject(data, "spoken_sentences");
        for (const auto &sentence : current_.sentences)
            cJSON_AddItemToArray(sentences, cJSON_CreateString(sentence.c_str()));
        auto *history = cJSON_AddArrayToObject(data, "recent_turns");
        for (const auto &entry : history_)
            cJSON_AddItemToArray(history, cJSON_CreateString(entry.c_str()));
        char *payload = cJSON_PrintUnformatted(data);
        std::string prompt;
        if (payload) {
            prompt = "为本轮已经播报的小智答复选择适合小屏的分段。只返回 JSON 对象，"
                     "字段 layout 取 paragraphs 或 list，starts 是每段起始句子序号数组，"
                     "从 1 开始，最多 6 段。question 是用户原话，spoken_sentences 是本轮答复。\n";
            prompt += payload;
        }
        cJSON_free(payload);
        cJSON_Delete(data);
        return prompt;
    }
    void displayTurn(const char *layout) {
        auto *json = layout ? cJSON_Parse(layout) : nullptr;
        const char *kind = cJSON_GetStringValue(cJSON_GetObjectItem(json, "layout"));
        bool list = kind && strcmp(kind, "list") == 0;
        auto *starts = cJSON_GetObjectItem(json, "starts");
        // The model controls only paragraph boundaries and bullets. Every sentence
        // displayed comes from the spoken reply and stays in its original order.
        std::vector<bool> breaks(current_.sentences.size(), false);
        for (int i = 0; i < std::min(6, cJSON_GetArraySize(starts)); ++i) {
            auto *index = cJSON_GetArrayItem(starts, i);
            if (cJSON_IsNumber(index) && index->valuedouble == index->valueint &&
                index->valueint > 0 && size_t(index->valueint) <= breaks.size())
                breaks[index->valueint - 1] = true;
        }
        cJSON_Delete(json);
        paragraphs_.clear();
        paragraphs_.push_back(current_.question);
        std::string spoken;
        for (size_t i = 0; i < current_.sentences.size(); ++i) {
            if (!i || breaks[i])
                paragraphs_.emplace_back(list ? "• " : "");
            paragraphs_.back() += current_.sentences[i];
            spoken += current_.sentences[i];
        }
        history_.push_back(current_.question + "\n" + spoken);
        while (history_.size() > 3)
            history_.pop_front();
        if (showReply()) {
            lv_obj_remove_flag(reply_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(home_, LV_OBJ_FLAG_HIDDEN);
        } else
            app_ui::text(status_, "回复界面加载失败");
    }
    bool recording_ = false, awaiting_ = false, discard_ = false;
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
    static int replay(void *, const char *, const char *) {
        return xd_replay();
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
        if (code == LV_EVENT_PRESSED) {
            XiaozhiActivationClient::Info info;
            if (!xd_connection(info)) {
                app_ui::text(app->status_, "请先联网并绑定设备");
                return;
            }
            app->recording_ = xd_record();
            if (app->recording_) {
                app->discard_ = app->awaiting_;
                app->queued_ = {};
            }
            app_ui::text(app->status_, app->recording_ ? "正在听，松开发送" : "请等待本轮结束");
        } else if (app->recording_ && code != LV_EVENT_PRESSED) {
            app->recording_ = false;
            if (code == LV_EVENT_PRESS_LOST) {
                xd_cancel_voice();
                app_ui::text(app->status_, "已取消");
            } else {
                xd_release();
                app_ui::text(app->status_, "等待小智回复…");
            }
        }
    }
    void tick() {
        char binding[96];
        xd_binding_status(binding, sizeof(binding));
        app_ui::text(binding_, strcmp(binding, "小智设备已绑定") == 0 ? "" : binding);
        XiaozhiTurn turn;
        std::string error;
        if (xd_take_voice(turn, error)) {
            if (!error.empty())
                app_ui::text(status_, error.c_str());
            if (!turn.question.empty()) {
                queued_ = std::move(turn);
                app_ui::text(status_, "正在排版…");
            }
        }
        if (!awaiting_ && !queued_.question.empty()) {
            current_ = std::move(queued_);
            queued_ = {};
            std::string prompt = layoutPrompt();
            awaiting_ = xd_submit_text(prompt.c_str()) == ESP_OK;
            if (!awaiting_)
                displayTurn(nullptr);
        }
        const char *response = xd_poll();
        if (!response)
            return;
        if (awaiting_ && !discard_)
            displayTurn(xd_is_reply() ? response : nullptr);
        else if (!awaiting_)
            app_ui::text(status_, response);
        awaiting_ = false;
        discard_ = false;
    }
    bool back() override {
        ESP_LOGI("xiaodou", "Back navigation, reply visible=%d", reply_ && !lv_obj_has_flag(reply_, LV_OBJ_FLAG_HIDDEN));
        if (reply_ && !lv_obj_has_flag(reply_, LV_OBJ_FLAG_HIDDEN)) {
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
        queued_ = {};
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
        queued_ = {};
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
