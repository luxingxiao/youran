#include "esp_brookesia.hpp"
#include "app_support.hpp"
#include "provider.h"

LV_IMAGE_DECLARE(img_app_settings);

namespace esp_brookesia::apps {
class XiaodouModel final : public systems::phone::App {
public:
    XiaodouModel() : App("小豆", &img_app_settings, true, false, false) {}
private:
    lv_obj_t *root_ = nullptr, *status_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    bool init() override { return true; }
    bool run() override {
        root_ = app_ui::screen("小豆", tap, this);
        status_ = app_ui::label(root_, "连上 Wi-Fi 后可直接调用 GLM-5.3。", 62, 116, 236, &lv_font_zh_cn_16);
        auto *button = app_ui::button(root_, "验证直连模型", 92, 201, 176, 44, 1, tap, this, true);
        if (xd_begin() != ESP_OK) {
            app_ui::text(status_, "端侧 Agent 启动失败");
            app_ui::enabled(button, false);
        }
        timer_ = lv_timer_create([](lv_timer_t *t) {
            auto *app = static_cast<XiaodouModel *>(lv_timer_get_user_data(t));
            if (const char *text = xd_poll()) app_ui::text(app->status_, text);
        }, 100, this);
        return true;
    }
    static void tap(lv_event_t *event) {
        auto *app = static_cast<XiaodouModel *>(lv_event_get_user_data(event));
        if (!app_ui::action(event)) { app->notifyCoreClosed(); return; }
        auto err = xd_submit();
        if (err == ESP_OK) app_ui::text(app->status_, "正在等待模型回复…");
        else if (err != ESP_ERR_INVALID_STATE) app_ui::text(app->status_, "请检查 Wi-Fi 连接后重试");
    }
    bool back() override { return notifyCoreClosed(); }
    bool close() override {
        if (timer_) lv_timer_delete(timer_);
        if (root_) lv_obj_delete(root_);
        timer_ = nullptr;
        root_ = nullptr;
        return true;
    }
    bool deinit() override { return close(); }
};
ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, XiaodouModel, "小豆", []() {
    static auto app = std::make_shared<XiaodouModel>();
    return app;
})
}
