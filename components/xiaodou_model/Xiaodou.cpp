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
#include "generated_page.hpp"
#include <deque>
#include <utility>
LV_IMAGE_DECLARE(img_xiaodou);

namespace esp_brookesia::apps {
class XiaodouModel final : public systems::phone::App {
  public:
    XiaodouModel() : App("小豆", &img_xiaodou, true, false, false) {}

  private:
    lv_obj_t *root_ = nullptr, *status_ = nullptr, *binding_ = nullptr, *panel_ = nullptr;
    lv_obj_t *home_ = nullptr, *reply_ = nullptr;
    lv_obj_t *talkCaption_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    std::unique_ptr<GeneratedPage> page_;
    lvp_ui *view_ = nullptr;
    XiaozhiTurn current_, queued_;
    std::deque<std::string> history_;
    std::string event_;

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
            prompt = R"(你是小豆的界面 Agent。根据本轮 question 判断意图，直接返回一个可交互的中文圆屏应用。事实与数字以同轮 spoken_sentences 为准。用户要求扫雷时返回 {"intent":"minesweeper","title":"扫雷","mines":3,"dashboardXml":"<dashboard version='1'><page id='game' direction='column' scroll='vertical' bg='#123647'><panel id='minefield'/></page></dashboard>"}，可按用户要求自由设计 XML 外观和说明，保留精确占位 <panel id='minefield'/>，端侧填入可玩的棋盘。其他意图请自由组合组件实现，不受预设场景限制。只返回完整 JSON，无 Markdown。
优先返回 {"dashboardXml":"<dashboard version='1'><page id='main' direction='column' scroll='vertical' padding='6' gap='4' bg='#10283d'><text id='heading' font='xiaodou' color='#91e0bc' width='100%' text='标题'/><button id='more' font='xiaodou' text='展开'><on event='click' command='details'/></button></page></dashboard>","modelXml":"<model version='1'><command name='details'/></model>"}。这是 LVGL Plus 原生布局和模型 XML。用 panel 排版，text 用 text 属性，所有中文使用 xiaodou 字体。可用 signal/computed、bind、slider 和 button 实现互动；需要继续推理的操作声明 command。天气 image.src 用 A:w/sun.png 等本地图片。返回成对完整 XML，妥善转义属性。
也可以返回标准 LVGL Plus A2UI 消息，由设备编译成上述 XML。示例：{"version":"1.0","createSurface":{"surfaceId":"result","catalogId":"urn:lvglplus:a2ui:mcu:2","components":[{"id":"root","component":"Column","style":"page","children":["title","text","more"]},{"id":"title","component":"Text","style":"heading","text":"标题"},{"id":"text","component":"Text","style":"body","text":"回答"},{"id":"more","component":"Button","style":"control","child":"label","action":{"event":{"name":"details","context":{"topic":"详细信息"}}}},{"id":"label","component":"Text","text":"展开"}]}}
组件 ID 唯一，用英文字母开头。Row/Column 用 children 引用子组件，各子组件仅引用一次。Button 的 child 必须是无 style 的 Text。Text 建议使用 body 或 heading。Slider 用 value:{"@path":"/level"} 绑定 createSurface.dataModel 里的整数。Image.asset 可选 sun/cloud/overcast/rain/thunder/snow/fog。天气应包含图标和明确的地点、温度和时段。按钮 event.name=replay 可重播语音；自定义事件由你根据 context 和之前页面继续生成下一页。对于板子无法执行的外部操作，请说明能力边界。最多 64 个组件，优先精简。)";
            if (!event_.empty() && page_) {
                prompt += "\n上次界面：" + page_->envelope + "\n本次用户操作：" + event_;
            }
            prompt += payload;
        }
        cJSON_free(payload);
        cJSON_Delete(data);
        return prompt;
    }
    void displayTurn(const char *layout) {
        ReplyCard fallback;
        fallback.load(current_, nullptr);
        if (!GeneratedPage::request(layout ? layout : "", std::move(fallback),
                                    round_ui::px(ReplyCard::width), round_ui::px(ReplyCard::height)))
            app_ui::text(status_, "界面内存不足");
    }
    bool recording_ = false, awaiting_ = false, discard_ = false;
    bool init() override {
        xd_start_binding();
        return true;
    }
    void dropPage() {
        lvp_ui_destroy(view_);
        view_ = nullptr;
        page_.reset();
    }
    void interrupt() {
        xd_cancel_voice();
        xd_cancel_model();
        GeneratedPage::cancel();
        discard_ = awaiting_;
        queued_ = {};
        recording_ = false;
        event_.clear();
        dropPage();
    }
    void showHome() {
        lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(home_, LV_OBJ_FLAG_HIDDEN);
    }
    void updatePage() {
        auto next = GeneratedPage::take();
        if (!next) return;
        auto *view = next->context ? lvp_ui_embed(next->context, panel_) : nullptr;
        if (!view) {
            showHome();
            app_ui::text(status_, "界面加载失败，按住重试");
            return;
        }
        dropPage();
        page_ = std::move(next);
        view_ = view;
        if (page_->usedFallback) page_->fallback.style(view_,reply_);
        else lv_obj_set_style_bg_color(reply_, lv_color_hex(0x10283d), 0);
        app_ui::text(talkCaption_, "按住说话");
        lv_obj_remove_flag(reply_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(home_, LV_OBJ_FLAG_HIDDEN);
    }
    void handleAction() {
        if (!page_ || page_->action.empty() || awaiting_) return;
        std::string message;
        message.swap(page_->action);
        auto *json = cJSON_Parse(message.c_str());
        auto *event = cJSON_GetObjectItemCaseSensitive(json,"action");
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"name"));
        auto *cell = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(event,"context"),"cell");
        if (name) {
            if (!strcmp(name,"replay")) xd_replay();
            else if (!page_->handleGame(name,cJSON_IsNumber(cell) ? cell->valueint : -1)) {
                event_ = std::move(message);
                awaiting_ = xd_submit_text(layoutPrompt().c_str()) == ESP_OK;
                event_.clear();
                if (awaiting_) {
                    showHome();
                    app_ui::text(status_,"正在处理…");
                }
            }
        }
        cJSON_Delete(json);
    }
    bool run() override {
        ESP_LOGI("xiaodou", "Voice screen opened");
        GeneratedPage::registerAssets();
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
        auto *talk = app_ui::box(reply_, 117, 305, 126, 38, 0x266458, 18);
        talkCaption_ = app_ui::label(talk, "按住说话", 0, 4, 126, &lv_font_zh_cn_20, 0xffffff);
        lv_obj_set_style_text_align(talkCaption_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_add_flag(talk, LV_OBJ_FLAG_CLICKABLE);
        for (auto *target : {button,talk})
            for (auto code : {LV_EVENT_PRESSED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
                lv_obj_add_event_cb(target, voiceEvent, code, this);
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
            app->interrupt();
            XiaozhiActivationClient::Info info;
            if (!xd_connection(info)) {
                app->showHome();
                app_ui::text(app->status_, "请先联网并绑定设备");
                return;
            }
            app->recording_ = xd_record();
            app_ui::text(app->talkCaption_, "松开发送");
            if (!app->recording_) app->showHome();
            app_ui::text(app->status_, app->recording_ ? "正在听，松开发送" : "录音启动失败");
        } else if (app->recording_ && code != LV_EVENT_PRESSED) {
            app->recording_ = false;
            app->showHome();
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
        updatePage();
        handleAction();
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
            std::string summary = current_.question + "\n";
            for (const auto &sentence : current_.sentences) summary += sentence;
            history_.push_back(std::move(summary));
            if (history_.size() > 3) history_.pop_front();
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
        interrupt();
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
        interrupt();
        if (timer_)
            lv_timer_delete(timer_);
        if (root_)
            lv_obj_delete(root_);
        timer_ = nullptr;
        root_ = reply_ = home_ = nullptr;
        return true;
    }
    bool pause() override {
        interrupt();
        if (home_ && reply_) showHome();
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
