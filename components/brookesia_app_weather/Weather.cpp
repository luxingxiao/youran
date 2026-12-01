#include "round_ui.hpp"
#include "esp_brookesia.hpp"
#include "Weather.hpp"
#include "app_support.hpp"
#include "weather_service.h"
#include "assets/weather_icons.h"
#include <cstdio>
#include <cstring>
#include <new>
LV_IMAGE_DECLARE(img_app_weather);
LV_FONT_DECLARE(lv_font_zh_cn_16);
using namespace app_ui;
namespace {
constexpr uint32_t PAPER = 0xf6faf8, TEXT = 0x20362e, SECONDARY = 0x6a7e74;
constexpr uint32_t ACCENT = 0x16765b, RULE = 0xe0eae4, WARNING = 0xa9701e;
void single_line(lv_obj_t *object)
{
    lv_label_set_long_mode(object, LV_LABEL_LONG_DOT);
    lv_obj_set_height(object, lv_obj_get_style_text_font(object, LV_PART_MAIN)->line_height);
}
lv_obj_t *toolbar_button(lv_obj_t *parent, const char *symbol, int x, int id,
                         lv_event_cb_t callback, void *context)
{
    auto *object = button(parent, symbol, x, 40, 36, 36, id, callback, context);
    lv_obj_set_style_radius(object, round_ui::px(8), 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(PAPER), 0);
    lv_obj_set_style_bg_color(object, lv_color_hex(0xe1eee7), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(lv_obj_get_child(object, 0), lv_color_hex(ACCENT), 0);
    return object;
}
}
namespace esp_brookesia::apps {
Weather *Weather::instance_;
Weather *Weather::requestInstance() { if(!instance_) instance_=new(std::nothrow) Weather; return instance_; }
Weather::Weather():App("天气",&img_app_weather,true,false,false) {}
Weather::~Weather() { close(); instance_=nullptr; }
bool Weather::init()
{
    // Match RLCD: start the background service when the APP is installed.
    // Keep the APP available for an on-screen retry if task creation fails.
    service_ready_=weather_service_start();
    return true;
}
bool Weather::run() {
    root_=box(lv_screen_active(),0,0,360,360,PAPER,0);
    toolbar_button(root_,LV_SYMBOL_LEFT,76,0,event,this);
    label(root_,"天气",120,46,122,&lv_font_zh_cn_16,TEXT);
    refresh_button_=toolbar_button(root_,LV_SYMBOL_REFRESH,248,1,event,this);
    city_=label(root_,"天气",66,88,228,&lv_font_zh_cn_16,TEXT);
    lv_obj_set_style_text_align(city_,LV_TEXT_ALIGN_CENTER,0); single_line(city_);
    date_=label(root_,"--",66,119,228,&lv_font_montserrat_16,SECONDARY);
    lv_obj_set_style_text_align(date_,LV_TEXT_ALIGN_CENTER,0); single_line(date_);
    icon_=lv_image_create(root_); lv_image_set_src(icon_,&weather_icons[WEATHER_UNKNOWN]);
    lv_image_set_pivot(icon_,0,0); lv_image_set_scale(icon_,round_ui::px(144));
    lv_obj_set_pos(icon_, round_ui::px(205), round_ui::px(144));
    temp_=label(root_,"-- C",66,155,148,&lv_font_montserrat_42,TEXT); single_line(temp_);
    condition_=label(root_,"等待天气数据",66,204,228,&lv_font_zh_cn_16,TEXT);
    lv_obj_set_style_text_align(condition_,LV_TEXT_ALIGN_CENTER,0); single_line(condition_);
    auto *details=box(root_,66,234,228,60,0xffffff,10);
    box(details,112,8,1,44,RULE,0);
    label(details,"湿度",12,8,96,&lv_font_zh_cn_16,SECONDARY);
    label(details,"风速",126,8,96,&lv_font_zh_cn_16,SECONDARY);
    humidity_=label(details,"-- %",12,28,96,&lv_font_montserrat_26,TEXT);
    wind_=label(details,"-- m/s",126,26,96,&lv_font_montserrat_20,TEXT); single_line(wind_);
    direction_=label(details,"--",126,46,96,&lv_font_montserrat_16,SECONDARY); single_line(direction_);
    status_dot_=box(root_,102,307,6,6,SECONDARY,LV_RADIUS_CIRCLE);
    status_=label(root_,"等待 Wi-Fi",114,302,150,&lv_font_zh_cn_16,SECONDARY); single_line(status_);
    message_=label(root_,"",102,322,156,&lv_font_montserrat_16,SECONDARY);
    lv_obj_set_height(message_, round_ui::px(16)); lv_label_set_long_mode(message_,LV_LABEL_LONG_SCROLL_CIRCULAR);
    icon_condition_=-1; status_color_=0;
    timer_=lv_timer_create(poll,500,this);
    if(!timer_) { close(); return false; }
    if(!service_ready_) service_ready_=weather_service_start();
    refresh(); return true;
}
void Weather::refresh() {
    if(!service_ready_) { text(condition_,"天气不可用"); text(status_,"天气不可用"); text(message_,"点击刷新重试。"); return; }
    weather_snapshot_t s={}; weather_service_get_snapshot(&s);
    text(city_,s.data.city[0]?s.data.city:"天气"); text(date_,s.data.date[0]?s.data.date:"--");
    int icon = WEATHER_UNKNOWN;
    if(s.cached) {
        char v[64]; snprintf(v,sizeof(v),"%s\xc2\xb0" "C",s.data.temp); text(temp_,v);
        // Keep unusually long readings inside the temperature and wind columns.
        const lv_font_t *temperature_font=std::strlen(s.data.temp)>5?&lv_font_montserrat_32:&lv_font_montserrat_42;
        if(lv_obj_get_style_text_font(temp_,LV_PART_MAIN)!=temperature_font)
            lv_obj_set_style_text_font(temp_,temperature_font,0);
        text(condition_,s.data.weather);
        snprintf(v,sizeof(v),"%s %%",s.data.humi); text(humidity_,v);
        snprintf(v,sizeof(v),"%s m/s",s.data.wind_speed); text(wind_,v);
        const lv_font_t *wind_font=std::strlen(s.data.wind_speed)>4?&lv_font_montserrat_18:&lv_font_montserrat_20;
        if(lv_obj_get_style_text_font(wind_,LV_PART_MAIN)!=wind_font)
            lv_obj_set_style_text_font(wind_,wind_font,0);
        snprintf(v,sizeof(v),"%s",s.data.wind_dir); text(direction_,v);
        if(s.data.condition>=WEATHER_UNKNOWN && s.data.condition<WEATHER_ICON_COUNT) icon=s.data.condition;
    } else {
        text(condition_,s.state==WEATHER_LOADING?"正在获取天气":s.state==WEATHER_ERROR?"天气不可用":"等待 Wi-Fi");
    }
    if(icon_condition_!=icon) { lv_image_set_src(icon_,&weather_icons[icon]); icon_condition_=icon; }
    const char *status="实时天气", *message="";
    uint32_t color=ACCENT;
    switch(s.state) {
    case WEATHER_WAIT_NETWORK:
        status=s.cached?"离线 / 已保存读数":"等待 Wi-Fi";
        message="请在 设置 > Wi-Fi 设置 中连接。"; color=SECONDARY; break;
    case WEATHER_LOADING:
        status=s.cached?"更新中 / 已保存读数":"更新天气中"; break;
    case WEATHER_ERROR:
        status=s.cached?"已保存读数":"天气不可用";
        message=s.message; color=WARNING; break;
    case WEATHER_READY: break;
    }
    text(status_,status); text(message_,message);
    if(status_color_!=color) {
        lv_obj_set_style_bg_color(status_dot_,lv_color_hex(color),0);
        lv_obj_set_style_text_color(status_,lv_color_hex(color),0);
        status_color_=color;
    }
    enabled(refresh_button_,s.state!=WEATHER_LOADING);
}
void Weather::event(lv_event_t *e) {
    auto *a=static_cast<Weather *>(lv_event_get_user_data(e));
    if(action(e)==0) { a->back(); return; }
    if(!a->service_ready_) a->service_ready_=weather_service_start();
    weather_service_request_refresh(); a->refresh();
}
void Weather::poll(lv_timer_t *t) { static_cast<Weather *>(lv_timer_get_user_data(t))->refresh(); }
bool Weather::pause() { if(timer_) lv_timer_pause(timer_); return true; }
bool Weather::resume() { if(timer_) lv_timer_resume(timer_); refresh(); return true; }
bool Weather::close() { if(timer_) { lv_timer_delete(timer_); timer_=nullptr; } if(root_) lv_obj_delete(root_); root_=nullptr; return true; }

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, Weather, "天气", []()
{
    return std::shared_ptr<Weather>(Weather::requestInstance(), [](Weather * p) {});
})

}
