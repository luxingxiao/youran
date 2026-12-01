#include "esp_brookesia.hpp"
#include "esp_log.h"
#include "app_support.hpp"
#include "binding.hpp"
#include "cJSON.h"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include "provider.h"
#include "speech.hpp"
#include "reply_card.hpp"
#include <ctime>
#include <deque>
#include <utility>
LV_IMAGE_DECLARE(img_xiaodou);

namespace esp_brookesia::apps {
namespace {
const char *timestamp(void *) {
    static char date[32];
    time_t now = time(nullptr);
    struct tm utc;
    return gmtime_r(&now, &utc) && strftime(date, sizeof(date), "%FT%TZ", &utc) ? date : nullptr;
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
    ReplyCard card_;
    std::string pending_action_;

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
            prompt = "为小智已播报的答复选择小屏界面。只返回 JSON 对象。layout 选 weather（具体天气或预报）、"
                     "steps（分步操作）、list 或 paragraphs。starts 为最多6个段落起始句序号，从1编号。"
                     "天气时附 weather 对象，place 地点、period 时段、condition 天况、temperature 气温、"
                     "wind 风向风力、humidity 湿度、feels 体感温度、tip 简短出行建议。各值必须从本轮 spoken_sentences 连续逐字摘取，"
                     "保留单位、范围、约数和负号，缺失省略。多日或多地时 weather 为最多4项的数组，附 quote 为该项对应的连续原文，字段只从各自 quote 摘取。\n";
            prompt += payload;
        }
        cJSON_free(payload);
        cJSON_Delete(data);
        return prompt;
    }
    void displayTurn(const char *layout) {
        card_.load(current_, layout);
        std::string spoken;
        for (const auto &sentence : current_.sentences)
            spoken += sentence;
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
        if (view)
            app->card_.style(view, app->reply_);
        return 1;
    }
    static int action(void *user, const char *message, const char *) {
        auto *app = static_cast<XiaodouModel *>(user);
        auto *json = cJSON_Parse(message);
        auto *event = cJSON_GetObjectItemCaseSensitive(json, "action");
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event, "name"));
        bool ok = name != nullptr;
        if (name && !strcmp(name, "replay"))
            ok = xd_replay();
        else if (name)
            app->pending_action_ = name; // Rebuild after the A2UI event callback has returned.
        cJSON_Delete(json);
        return ok;
    }
    bool showReply() {
        if (session_)
            lvp_a2ui_destroy(session_);
        lvp_a2ui_config cfg{(uint16_t)round_ui::px(ReplyCard::width),
                            (uint16_t)round_ui::px(ReplyCard::height), this, present, timestamp, action};
        session_ = lvp_a2ui_create(&cfg);
        return card_.render(session_);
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

        reply_ = app_ui::box(root_, 0, 0, 360, 360, 0x10283d);
        auto *dismiss = app_ui::button(reply_, LV_SYMBOL_CLOSE, 158, 10, 44, 36, 2, tap, this);
        lv_obj_set_style_radius(dismiss, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dismiss, lv_color_hex(0x294858), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(dismiss, 0), lv_color_hex(0xdeeee9), 0);
        panel_ = app_ui::box(reply_, (360 - ReplyCard::width) / 2, 54, ReplyCard::width, ReplyCard::height);
        lv_obj_set_style_bg_opa(panel_, LV_OPA_TRANSP, 0);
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
        if (!pending_action_.empty()) {
            if (card_.navigate(pending_action_))
                showReply();
            pending_action_.clear();
        }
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
        pending_action_.clear();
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
        pending_action_.clear();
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
        pending_action_.clear();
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
