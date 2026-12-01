/*
 * SPDX-FileCopyrightText: 2023-2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: CC0-1.0
 */

#include "bsp/esp-bsp.h"
#include "bsp/board.h"
#include "esp_brookesia.hpp"
#include "wifi_manager.h"
#include "settings_service.h"
#include "location_service.h"
#include "battery_service.h"
#include "boost/thread.hpp"
#ifdef ESP_UTILS_LOG_TAG
#   undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "Main"
#include "esp_lib_utils.h"

using namespace esp_brookesia;
using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems::phone;

constexpr bool EXAMPLE_SHOW_MEM_INFO = false;
constexpr uint32_t LVGL_TASK_STACK_SIZE = 40 * 1024;

// Dispatch on the LVGL task, including when an app owns the full touch surface.
static void poll_home_button(lv_timer_t *timer)
{
    static uint32_t pressed_at;
    static bool tracking, handled;
    bool pressed = false;
    if (bsp_button_get_pressed(BSP_BUTTON_ID_BOOT, &pressed) != ESP_OK || !pressed) {
        tracking = handled = false;
        return;
    }
    if (!tracking) {
        tracking = true;
        pressed_at = lv_tick_get();
    } else if (!handled && lv_tick_elaps(pressed_at) >= 1000) {
        handled = true;
        auto *phone = static_cast<Phone *>(lv_timer_get_user_data(timer));
        phone->sendNavigateEvent(systems::base::Manager::NavigateType::HOME);
    }
}

extern "C" void app_main(void)
{
    ESP_UTILS_LOGI("悠然 (Youran) phone demo");

    /* Brookesia screen creation exceeds the adapter's 8 KB default on this board. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    esp_lv_adapter_config_t lv_adapter_config = ESP_LV_ADAPTER_DEFAULT_CONFIG();
#pragma GCC diagnostic pop
    lv_adapter_config.task_stack_size = LVGL_TASK_STACK_SIZE;
    lv_adapter_config.stack_in_psram = true;

    bsp_display_cfg_t display_config = {};
    display_config.lv_adapter_cfg = lv_adapter_config;
    display_config.rotation = ESP_LV_ADAPTER_ROTATE_0;
    display_config.tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE;
    display_config.touch_flags.mirror_x = 1;
    display_config.touch_flags.mirror_y = 1;

    ESP_UTILS_CHECK_NULL_EXIT(
        bsp_display_start_with_config(&display_config), "Start display failed"
    );
    ESP_UTILS_CHECK_ERROR_EXIT(bsp_display_backlight_on(), "Turn on display backlight failed");

    /* BOOT 按钮兼容层（供移植的官方应用使用） */
    if (bsp_user_button_init() != ESP_OK) {
        ESP_LOGW("Main", "BOOT button unavailable");
    }

    /* WiFi 初始化（供 Settings/Weather 使用） */
    if (bsp_wifi_init() != ESP_OK) {
        ESP_LOGW("Main", "Wi-Fi driver unavailable");
    }
    if (!wifi_manager_init()) {
        ESP_LOGW("Main", "Network worker unavailable");
    }
    if (!settings_service_start()) {
        ESP_LOGW("Main", "Settings worker unavailable");
    }
    if (!location_service_start()) {
        ESP_LOGW("Main", "Location worker unavailable");
    }
    if (!battery_service_start()) {
        ESP_LOGW("Main", "Battery worker unavailable");
    }

    /* Configure GUI lock */
    LvLock::registerCallbacks([](int timeout_ms) {
        esp_err_t ret = bsp_display_lock(timeout_ms);
        ESP_UTILS_CHECK_FALSE_RETURN(ret == ESP_OK, false, "Lock failed (timeout_ms: %d)", timeout_ms);

        return true;
    }, []() {
        bsp_display_unlock();
        return true;
    });

    /* Create a phone object */
    Phone *phone = new (std::nothrow) Phone();
    ESP_UTILS_CHECK_NULL_EXIT(phone, "Create phone failed");

    {
        // When operating on non-GUI tasks, should acquire a lock before operating on LVGL
        LvLockGuard gui_guard;

        /* 显式加载适配 466x466 屏幕的样式表（含壁纸）。
         * 若不主动加载，官方 480x480 样式表会因尺寸校验失败被跳过，
         * 系统回退到无壁纸的 default 样式表。 */
        ESP_UTILS_CHECK_FALSE_EXIT(
            phone->addStylesheet(ESP_BROOKESIA_PHONE_480_480_DARK_STYLESHEET()),
            "Add 480x480 stylesheet failed"
        );
        ESP_UTILS_CHECK_FALSE_EXIT(
            phone->activateStylesheet(ESP_BROOKESIA_PHONE_480_480_DARK_STYLESHEET()),
            "Activate 480x480 stylesheet failed"
        );

        /* Begin the phone */
        ESP_UTILS_CHECK_FALSE_EXIT(phone->begin(), "Begin failed");
        // assert(phone->getDisplay().showContainerBorder() && "Show container border failed");

        /* Init and install apps from registry */
        std::vector<systems::base::Manager::RegistryAppInfo> inited_apps;
        ESP_UTILS_CHECK_FALSE_EXIT(phone->initAppFromRegistry(inited_apps), "Init app registry failed");
        ESP_UTILS_CHECK_FALSE_EXIT(phone->installAppFromRegistry(inited_apps), "Install app registry failed");

        ESP_UTILS_CHECK_NULL_EXIT(lv_timer_create(poll_home_button, 50, phone), "Create home button timer failed");

        for (const auto &[name, app] : inited_apps) {
            if (name == "小豆") {
                using Context = systems::base::Context;
                Context::AppEventData start{app->getId(), Context::AppEventType::START, nullptr};
                if (!phone->sendAppEvent(&start)) ESP_LOGE("Main", "Cannot launch Xiaodou");
                break;
            }
        }

        /* 状态栏已禁用，不再创建时钟定时器（时间显示由设置页提供） */
    }

    if constexpr (EXAMPLE_SHOW_MEM_INFO) {
        esp_utils::thread_config_guard thread_config({
            .name = "mem_info",
            .stack_size = 4096,
        });
        boost::thread([ = ]() {
            char buffer[128];    /* Make sure buffer is enough for `sprintf` */
            size_t internal_free = 0;
            size_t internal_total = 0;
            size_t external_free = 0;
            size_t external_total = 0;

            while (1) {
                internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
                internal_total = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
                external_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                external_total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
                sprintf(buffer,
                        "\t           Biggest /     Free /    Total\n"
                        "\t  SRAM : [%8d / %8d / %8d]\n"
                        "\t PSRAM : [%8d / %8d / %8d]",
                        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), internal_free, internal_total,
                        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), external_free, external_total);
                ESP_UTILS_LOGI("\n%s", buffer);

                {
                    LvLockGuard gui_guard;
                    ESP_UTILS_CHECK_FALSE_EXIT(
                        phone->getDisplay().getRecentsScreen()->setMemoryLabel(
                            internal_free / 1024, internal_total / 1024, external_free / 1024, external_total / 1024
                        ), "Set memory label failed"
                    );
                }

                boost::this_thread::sleep_for(boost::chrono::seconds(5));
            }
        }).detach();
    }
}