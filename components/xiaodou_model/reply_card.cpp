#include "reply_card.hpp"
#include "app_support.hpp"
#include "assets/weather_icons.h"
#include "cJSON.h"
#include <algorithm>
#include <cstring>

namespace {
using round_ui::px;
const char *field(const cJSON *object, const char *name) {
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    return s ? s : "";
}

struct Surface {
    cJSON *message = cJSON_CreateObject(), *nodes;
    Surface() {
        cJSON_AddStringToObject(message, "version", "1.0");
        auto *surface = cJSON_AddObjectToObject(message, "createSurface");
        cJSON_AddStringToObject(surface, "surfaceId", "reply");
        cJSON_AddStringToObject(surface, "catalogId", LVP_A2UI_CATALOG);
        nodes = cJSON_AddArrayToObject(surface, "components");
    }
    ~Surface() { cJSON_Delete(message); }
    cJSON *node(cJSON *children, const char *id, const char *kind) {
        auto *n = cJSON_CreateObject();
        cJSON_AddItemToArray(nodes, n);
        if (children)
            cJSON_AddItemToArray(children, cJSON_CreateString(id));
        cJSON_AddStringToObject(n, "id", id);
        cJSON_AddStringToObject(n, "component", kind);
        return n;
    }
    cJSON *group(cJSON *parent, const char *id, const char *kind = "Column") {
        return cJSON_AddArrayToObject(node(parent, id, kind), "children");
    }
    void text(cJSON *parent, const char *id, const std::string &value) {
        cJSON_AddStringToObject(node(parent, id, "Text"), "text", value.c_str());
    }
    void button(cJSON *parent, const char *id, const char *caption) {
        std::string label = std::string(id) + "_label";
        auto *b = node(parent, id, "Button");
        cJSON_AddStringToObject(b, "child", label.c_str());
        auto *action = cJSON_AddObjectToObject(b, "action");
        cJSON_AddStringToObject(cJSON_AddObjectToObject(action, "event"), "name", id);
        text(nullptr, label.c_str(), caption);
    }
    void lines(cJSON *parent, const std::string &text, unsigned &index) {
        for (size_t pos = 0; pos < text.size();) {
            size_t end = std::min(text.size(), pos + LVP_STRING_MAX);
            while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
                --end;
            this->text(parent, ("line" + std::to_string(index++)).c_str(), text.substr(pos, end - pos));
            pos = end;
        }
    }
};

weather_condition_t icon(const std::string &condition) {
    static const struct {
        const char *word;
        weather_condition_t image;
    } choices[] = {{"雷", WEATHER_THUNDER},  {"雪", WEATHER_SNOW}, {"雨", WEATHER_RAIN},
                   {"雾", WEATHER_FOG},      {"霾", WEATHER_FOG},  {"云", WEATHER_CLOUDY},
                   {"阴", WEATHER_OVERCAST}, {"晴", WEATHER_SUNNY}};
    for (auto &choice : choices)
        if (condition.find(choice.word) != std::string::npos)
            return choice.image;
    return WEATHER_UNKNOWN;
}

// Convert only unambiguous spoken numbers below 100. Keep ranges, unusual
// units, and other qualifiers verbatim instead of guessing a reading.
int digit(const std::string &s) {
    constexpr const char *digits[] = {"零", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
    for (int i = 0; i < 10; ++i)
        if (s == digits[i])
            return i;
    return -1;
}

std::string temperatureLabel(const std::string &text) {
    auto value = text;
    auto strip = [&](const char *token, bool prefix) {
        size_t n = strlen(token);
        if (value.size() < n)
            return false;
        size_t pos = prefix ? 0 : value.size() - n;
        if (value.compare(pos, n, token))
            return false;
        value.erase(pos, n);
        return true;
    };
    bool approximate = strip("左右", false);
    if (strip("大约", true) || strip("约", true))
        approximate = true;
    const char *unit = nullptr;
    if (strip("摄氏度", false) || strip("℃", false) || strip("°C", false))
        unit = "°C";
    else if (strip("度", false) || strip("°", false))
        unit = "°";
    if (!unit || value.empty())
        return text;
    bool negative = strip("零下", true) || strip("负", true);
    if (value.find_first_not_of("-+.0123456789") != std::string::npos) {
        int n = digit(value);
        size_t ten = value.find("十");
        if (ten != std::string::npos) {
            auto left = value.substr(0, ten), right = value.substr(ten + strlen("十"));
            int tens = left.empty() ? 1 : digit(left);
            int ones = right.empty() ? 0 : digit(right);
            if (tens > 0 && ones >= 0)
                n = tens * 10 + ones;
        }
        if (n < 0)
            return text;
        value = std::to_string(n);
    }
    return std::string(approximate ? "~" : "") + (negative ? "-" : "") + value + unit;
}

void paint(lv_obj_t *o, uint32_t color, int radius) {
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, px(radius), 0);
}
} // namespace

void ReplyCard::load(const XiaozhiTurn &turn, const char *layout) {
    *this = ReplyCard{};
    question_ = turn.question;
    std::string spoken;
    for (const auto &s : turn.sentences)
        spoken += s;
    auto *json = layout ? cJSON_Parse(layout) : nullptr;
    std::string kind = field(json, "layout");
    auto *starts = cJSON_GetObjectItemCaseSensitive(json, "starts");
    std::vector<bool> breaks(turn.sentences.size());
    for (int i = 0; i < std::min(6, cJSON_GetArraySize(starts)); ++i) {
        auto *n = cJSON_GetArrayItem(starts, i);
        if (cJSON_IsNumber(n) && n->valuedouble == n->valueint && n->valueint > 0 &&
            size_t(n->valueint) <= breaks.size())
            breaks[n->valueint - 1] = true;
    }
    for (size_t i = 0; i < breaks.size(); ++i) {
        if (!i || breaks[i])
            paragraphs_.emplace_back(kind == "list" ? "• " : "");
        paragraphs_.back() += turn.sentences[i];
    }
    if (kind == "steps" && paragraphs_.size() >= 2)
        scene_ = Scene::Steps;
    if (kind == "weather") {
        auto *weather = cJSON_GetObjectItemCaseSensitive(json, "weather");
        bool multiple = cJSON_IsArray(weather);
        int count = multiple ? std::min(4, cJSON_GetArraySize(weather)) : 1;
        for (int i = 0; i < count; ++i) {
            auto *w = multiple ? cJSON_GetArrayItem(weather, i) : weather;
            std::string passage = multiple ? field(w, "quote") : spoken;
            if (passage.empty() || (multiple && spoken.find(passage) == std::string::npos))
                continue;
            auto excerpt = [&](const char *key, size_t max) -> std::string {
                std::string s = field(w, key);
                return s.size() <= max && passage.find(s) != std::string::npos ? s : "";
            };
            Forecast f{excerpt("place", 30),
                       excerpt("period", 24),
                       excerpt("condition", 30),
                       temperatureLabel(excerpt("temperature", 26)),
                       excerpt("wind", 36),
                       excerpt("humidity", 20),
                       temperatureLabel(excerpt("feels", 26)),
                       excerpt("tip", 90)};
            if (!f.condition.empty() || !f.temperature.empty())
                forecasts_.push_back(std::move(f));
        }
        if (!forecasts_.empty())
            scene_ = Scene::Weather;
    }
    cJSON_Delete(json);
}

bool ReplyCard::navigate(const std::string &action) {
    if (action == "original" && scene_ == Scene::Weather)
        reading_ = !reading_;
    else if (action == "forecast" && scene_ == Scene::Weather && !reading_ && forecasts_.size() > 1)
        forecast_ = (forecast_ + 1) % forecasts_.size();
    else if (action == "next" && scene_ == Scene::Steps && step_ + 1 < paragraphs_.size())
        ++step_;
    else if (action == "prev" && scene_ == Scene::Steps && step_)
        --step_;
    else
        return false;
    return true;
}

bool ReplyCard::render(lvp_a2ui *session) const {
    Surface s;
    auto *root = s.group(nullptr, "root");
    auto *body = s.group(root, "body");
    bool weather = scene_ == Scene::Weather && !reading_;
    unsigned index = 0;
    if (weather) {
        const auto &f = forecasts_[forecast_];
        std::string title = f.city.empty() ? "天气" : f.city;
        if (!f.period.empty())
            title += "  ·  " + f.period;
        if (forecasts_.size() > 1)
            title += "   " + std::to_string(forecast_ + 1) + "/" + std::to_string(forecasts_.size());
        s.text(body, "heading", title);
        auto *hero = s.group(body, "hero", "Row");
        auto *reading = s.group(hero, "reading");
        if (!f.temperature.empty())
            s.text(reading, "temperature", f.temperature);
        if (!f.condition.empty())
            s.text(reading, "condition", f.condition);
        s.group(hero, "art");
        auto *metrics = s.group(body, "metrics", "Row");
        auto metric = [&](const char *id, const char *label, const std::string &value) {
            if (value.empty())
                return;
            auto *tile = s.group(metrics, id);
            s.text(tile, (std::string(id) + "_name").c_str(), label);
            s.text(tile, (std::string(id) + "_value").c_str(), value);
        };
        metric("wind", "风况", f.wind);
        metric("humidity", "湿度", f.humidity);
        metric("feels", "体感", f.feels);
        if (!f.tip.empty())
            s.text(body, "tip", f.tip);
    } else {
        if (scene_ == Scene::Steps) {
            s.text(body, "heading",
                   "步骤  " + std::to_string(step_ + 1) + " / " + std::to_string(paragraphs_.size()));
            s.lines(body, paragraphs_[step_], index);
        } else {
            s.lines(body, question_, index);
            for (const auto &p : paragraphs_)
                s.lines(body, p, index);
        }
    }
    auto *actions = s.group(root, "actions", "Row");
    if (scene_ == Scene::Weather)
        s.button(actions, "original", reading_ ? "天气概览" : "查看原文");
    if (weather && forecasts_.size() > 1)
        s.button(actions, "forecast", "切换");
    if (scene_ == Scene::Steps && step_ > 0)
        s.button(actions, "prev", "上一步");
    s.button(actions, "replay", "重播");
    if (scene_ == Scene::Steps && step_ + 1 < paragraphs_.size())
        s.button(actions, "next", "下一步");
    char *payload = cJSON_PrintUnformatted(s.message);
    char error[128]{};
    bool ok = session && payload &&
              lvp_a2ui_receive(session, payload, strlen(payload), error, sizeof(error)) == LVP_OK;
    cJSON_free(payload);
    printf("XD_VOICE a2ui=%d scene=%s %s\n", ok,
           weather                  ? "weather"
           : scene_ == Scene::Steps ? "steps"
                                    : "answer",
           error);
    return ok;
}

void ReplyCard::style(lvp_ui *view, lv_obj_t *backdrop) const {
    auto obj = [&](const char *id) { return static_cast<lv_obj_t *>(lvp_ui_object(view, id)); };
    const bool weather = scene_ == Scene::Weather;
    const uint32_t sky = weather ? 0x10283d : 0x153833;
    const uint32_t tile = weather ? 0x26485c : 0x284d44;
    const uint32_t accent = weather ? 0xaedff0 : 0xb5ebc7;
    const uint32_t paper = 0xf2f6f3;
    paint(backdrop, sky, 0);

    auto *page = obj("a2-page"), *root = obj("root"), *body = obj("body"), *actions = obj("actions");
    for (auto *o : {page, root, body, actions}) {
        lv_obj_set_style_pad_all(o, 0, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 0, 0);
    }
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_row(root, px(7), 0);
    lv_obj_set_style_text_font(root, &lv_font_zh_cn_20, 0);
    lv_obj_set_style_text_color(root, lv_color_hex(paper), 0);
    lv_obj_set_height(body, 0);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_row(body, px(6), 0);
    // Source text labels wrap; only the body scrolls, leaving actions within reach.
    for (unsigned i = 0; i < lv_obj_get_child_count(body); ++i) {
        auto *child = lv_obj_get_child(body, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            lv_obj_set_width(child, LV_PCT(100));
            lv_obj_set_style_text_font(child, &lv_font_zh_cn_20, 0);
            lv_obj_set_style_text_color(child, lv_color_hex(paper), 0);
            lv_label_set_long_mode(child, LV_LABEL_LONG_WRAP);
        }
    }
    if (auto *head = obj("heading")) {
        lv_obj_set_style_text_color(head, lv_color_hex(accent), 0);
        lv_obj_set_style_text_align(head, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (auto *hero = obj("hero")) {
        paint(hero, tile, 20);
        lv_obj_set_height(hero, px(94));
        lv_obj_set_style_pad_hor(hero, px(18), 0);
        lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        auto *reading = obj("reading"), *art = obj("art");
        lv_obj_set_width(reading, 0);
        lv_obj_set_flex_grow(reading, 1);
        lv_obj_set_style_bg_opa(reading, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_row(reading, 0, 0);
        for (auto *id : {"temperature", "condition"}) {
            auto *label = obj(id);
            if (!label)
                continue;
            bool numeric = !strcmp(id, "temperature") &&
                           forecasts_[forecast_].temperature.find_first_not_of("~-+.0123456789°C") ==
                               std::string::npos;
            lv_obj_set_style_text_font(label, numeric ? &lv_font_montserrat_48 : &lv_font_zh_cn_20, 0);
            lv_obj_set_style_text_color(label, lv_color_hex(paper), 0);
            lv_obj_set_width(label, LV_PCT(100));
            lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        }
        lv_obj_set_size(art, px(93), px(86));
        lv_obj_set_style_bg_opa(art, LV_OPA_TRANSP, 0);
        lv_obj_set_layout(art, LV_LAYOUT_NONE);
        auto *image = lv_image_create(art);
        lv_image_set_src(image, &weather_icons[icon(forecasts_[forecast_].condition)]);
        lv_image_set_pivot(image, 0, 0);
        lv_image_set_scale(image, px(207));
        lv_obj_set_pos(image, px(2), px(7));
        auto *metrics = obj("metrics");
        lv_obj_set_style_bg_opa(metrics, LV_OPA_TRANSP, 0);
        lv_obj_set_style_pad_column(metrics, px(4), 0);
        for (auto *id : {"wind", "humidity", "feels"}) {
            auto *cell = obj(id);
            if (!cell)
                continue;
            paint(cell, tile, 12);
            lv_obj_set_width(cell, 0);
            lv_obj_set_flex_grow(cell, 1);
            lv_obj_set_style_pad_ver(cell, px(5), 0);
            lv_obj_set_style_pad_row(cell, px(2), 0);
            for (unsigned i = 0; i < 2; ++i) {
                auto *label = lv_obj_get_child(cell, i);
                lv_obj_set_width(label, LV_PCT(100));
                lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
                lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_style_text_font(label, &lv_font_zh_cn_20, 0);
                lv_obj_set_style_text_color(label, lv_color_hex(i ? paper : accent), 0);
            }
        }
    }
    lv_obj_set_height(actions, px(39));
    lv_obj_set_style_pad_column(actions, px(6), 0);
    lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    for (unsigned i = 0; i < lv_obj_get_child_count(actions); ++i) {
        auto *button = lv_obj_get_child(actions, i);
        bool primary = button == obj("original") || button == obj("next");
        lv_obj_set_size(button, px(primary && weather ? 110 : 66), px(37));
        paint(button, primary ? accent : tile, 19);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_set_style_bg_color(button, lv_color_hex(0x468088), LV_STATE_PRESSED);
        auto *caption = lv_obj_get_child(button, 0);
        lv_obj_set_style_text_font(caption, &lv_font_zh_cn_20, 0);
        lv_obj_set_style_text_color(caption, lv_color_hex(primary ? sky : paper), 0);
    }
}
