#pragma once
#include "speech.hpp"
#include "lvglplus_a2ui.h"
#include "lvglplus_ui.h"
#include "lvgl.h"

// A2UI owns the content and action tree. Native styling supplies the round-screen
// typography, palette and bundled weather illustrations for those components.
class ReplyCard {
  public:
    static constexpr int width = 272, height = 249;
    void load(const XiaozhiTurn &turn, const char *layout);
    bool navigate(const std::string &action);
    bool render(lvp_a2ui *session) const;
    void style(lvp_ui *view, lv_obj_t *backdrop) const;

  private:
    enum class Scene { Answer, Weather, Steps };
    Scene scene_ = Scene::Answer;
    bool reading_ = false;
    size_t step_ = 0;
    struct Forecast {
        std::string city, period, condition, temperature, wind, humidity, feels, tip;
    };
    std::vector<Forecast> forecasts_;
    size_t forecast_ = 0;
    std::string question_;
    std::vector<std::string> paragraphs_;
};
