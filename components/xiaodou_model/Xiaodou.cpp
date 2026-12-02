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

    bool expectApp_ = false, retried_ = false;
    uint32_t pageStarted_ = 0;
    // Preserve explicit launch/build requests even if the model mislabels its reply as an answer.
    // Other requests are classified semantically by GLM in the response envelope.
    static bool asksForApp(const std::string &question) {
        for (auto request : {"我想玩", "我要玩", "给我玩", "开发一个", "开发一款", "做个可操作", "做个互动"})
            if (question.find(request) != std::string::npos) return true;
        for (auto verb : {"做", "制作", "写", "建", "设计", "生成", "开发", "打开", "启动", "想玩", "玩个", "玩一"})
            if (question.find(verb) != std::string::npos)
                for (auto noun : {"应用", "游戏", "工具", "记录器", "计算器", "计时器", "小程序", "交互界面"})
                    if (question.find(noun) != std::string::npos) return true;
        return false;
    }

    std::string layoutPrompt(const char *repair = nullptr) const {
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
            prompt = R"XD(你是小豆的应用生成 Agent。判断 question 要达成的目标。spoken_sentences 是语音搭档小智说过的话：问答要保持事实和数字一致；若用户要创建、玩、使用或操作应用，执行用户的目标。小智关于自身能力的拒绝、转移话题和建议不能代表小豆的能力。recent_turns 只用于理解上下文。
直接返回 JSON {"intent":"application 或 answer","dashboardXml":"...","modelXml":"..."}。应用要提供可操作的最小完整功能，操作后立即呈现状态变化。先实现最关键的一项任务，复杂主题选能在小屏完成的一种玩法或操作，不必实现所有现实细节。优先使用一屏、十余个控件、短变量名和紧凑 XML；能通过点击完成一回合的应用无需模拟每一帧。信息查询可以生成信息卡和后续操作。只使用下面的设备能力。没有联网数据或真实外设能力时如实表达。只输出完整 JSON，不加 Markdown。优先输出约 3000 字节，两份 XML 都必须闭合。核心操作按钮放在首屏，不添加用户没要求的指标。装饰使用几何图形或已注册图片，设备字库无法显示彩色 emoji。
dashboardXml 根为 <dashboard version='1'><page id='main' direction='column' scroll='vertical'>...</page></dashboard>。容器 panel 可用 direction='row' 或 'column'；自由定位的容器不写 direction，用数值 x/y。组件限 panel,text,button,bar,slider,arc,switch,image。所有中文文本和按钮用 font='xiaodou'，text='标题'。尺寸为整数或百分比，bg/color 为 #RRGGBB。可用圆角 panel 和 x/y 绑定绘制并移动图形。天气图标 src='A:w/sun.png' 等。多页应用可用 button 的 navigate 属性指定另一个 page 的 id。button 内 <on event='click' command='add'/>；text 内 <bind property='text' signal='n' format='次数 %d'/>；slider 内 <bind property='value' signal='level' direction='two-way'/>。id 全局唯一。属性严格限于 id,x,y,width,height,bg,color,radius,padding,gap,direction,align,fontSize,textAlign,text,min,max,value,hidden,border,borderColor,opacity,bgOpacity,grow,src,navigate,startAngle,endAngle,font,bgEnd,gradientDirection,clip,scroll。按钮直接用 text 属性。
modelXml 根为 <model version='1'>。可定义 <signal name='n' type='integer' initial='0'/>、<computed name='total' expression='n*2'/>、<action name='add'><set target='n' expression='n+1'/></action>。action 可含多个 set，每个 target 在同一 action 只能写一次，表达式读取操作前的值。set/computed/guard 只支持数字和布尔值，不支持字符串赋值或拼接。连续量用 number，integer 必须始终写入整数。状态说明用多个固定 text 绑定 hidden 来切换，数字用 bind 的 format 显示。按钮通过同名 action 更新状态。定时功能用 <timer intervalMs='100' command='step'/> 触发本地 action，周期动作可写 <action name='step' guard='running'><set target='n' expression='n+1'/></action>。guard 是属性，action 子元素只能是 set。需要可暂停时钟时用 <clock name='sim' running='running'/> 并绑定 sim.ms，running 必须是 boolean 信号。支持四则、比较、布尔、?:、sin/cos（弧度）、abs/floor/ceil/min/max/hypot/sqrt/clamp。XML 属性中的 < 和 & 必须写成 &lt; 和 &amp;。不要生成脚本、未声明的信号、未支持的标签或属性。上限 64 个组件、32 个信号，定时器最短 40ms。
用这些构件自由实现当前目标，自行设计状态、计算、控件和操作。动态应用包含能操作的对象、操作规则、结果反馈和再次操作的方式。仅当点击需要语言推理时使用空 <command name='details'/> 让小豆携带当前状态请求下一页。信息卡也可返回标准 LVGL Plus A2UI createSurface。已有可选扫雷组件使用 intent=minesweeper、mines 和 dashboardXml 中的 <panel id='minefield'/>。)XD";
            prompt += "\n显示区域像素 " + std::to_string(round_ui::px(ReplyCard::width)) + "x" +
                      std::to_string(round_ui::px(ReplyCard::height));
            if (expectApp_) prompt += "\n本轮明确要求可执行应用，intent=application。";
            if (repair) prompt += std::string("\n上一版未通过设备验证。根据以下原因重新生成完整可执行的两个 XML：") + repair;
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
                                    round_ui::px(ReplyCard::width), round_ui::px(ReplyCard::height), expectApp_))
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
        if (timer_) lv_timer_set_period(timer_, 100);
    }
    void interrupt() {
        xd_cancel_voice();
        xd_cancel_model();
        GeneratedPage::cancel();
        discard_ = awaiting_;
        queued_ = {};
        recording_ = false;
        event_.clear();
        retried_ = expectApp_ = false;
        dropPage();
    }
    void showHome() {
        lv_obj_add_flag(reply_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(home_, LV_OBJ_FLAG_HIDDEN);
    }
    void updatePage() {
        auto next = GeneratedPage::take();
        if (!next) return;
        auto *view = next->context && next->validationError.empty() ? lvp_ui_embed(next->context, panel_) : nullptr;
        if (!view && next->application && next->validationError.empty())
            next->validationError = "LVGL could not create controls; simplify the layout and check font names and ranges";
        if (!next->validationError.empty()) {
            expectApp_ = true;
            showHome();
            if (!retried_) {
                retried_ = true;
                std::string prompt = layoutPrompt(next->validationError.c_str());
                if (!next->envelope.empty())
                    prompt += "\n待修正的上一版输出：\n" + next->envelope;
                awaiting_ = xd_submit_text(prompt.c_str()) == ESP_OK;
                if (awaiting_) {
                    app_ui::text(status_, "正在修正界面…");
                    return;
                }
            }
            app_ui::text(status_, "应用生成失败，按住重试");
            return;
        }
        if (!view) {
            showHome();
            app_ui::text(status_, "界面加载失败，按住重试");
            return;
        }
        dropPage();
        page_ = std::move(next);
        view_ = view;
        pageStarted_ = lv_tick_get();
        lvp_tick(page_->context, 0);
        const auto *program = lvp_get_schema(page_->context)->program;
        lv_timer_set_period(timer_, program && (program->clock_count || program->timer_count) ? 40 : 100);
        if (page_->usedFallback) page_->fallback.style(view_,reply_);
        else {
            page_->stylePages(view_);
            lv_obj_set_style_bg_color(reply_, lv_color_hex(0x10283d), 0);
        }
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
        if (page_) lvp_tick(page_->context, lv_tick_elaps(pageStarted_));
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
                app_ui::text(status_, "正在生成界面…");
            }
        }
        if (!awaiting_ && !queued_.question.empty()) {
            current_ = std::move(queued_);
            queued_ = {};
            expectApp_ = asksForApp(current_.question);
            retried_ = false;
            std::string prompt = layoutPrompt();
            awaiting_ = xd_submit_text(prompt.c_str()) == ESP_OK;
            std::string summary = current_.question + "\n";
            for (const auto &sentence : current_.sentences) summary += sentence;
            history_.push_back(std::move(summary));
            if (history_.size() > 3) history_.pop_front();
            if (!awaiting_)
                app_ui::text(status_, "模型连接失败，按住重试");
        }
        const char *response = xd_poll();
        if (!response)
            return;
        if (awaiting_ && !discard_) {
            if (xd_is_reply()) displayTurn(response);
            else if (expectApp_) app_ui::text(status_, "模型请求失败，按住重试");
            else displayTurn(nullptr);
        }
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
