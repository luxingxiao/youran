/*
 * 电池监测服务：通过 I2C 读取 AXP2101 电源管理芯片的电池信息。
 * 寄存器定义参照 Waveshare 官方 AXP2101 示例。
 */
#include "battery_service.h"
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "battery";

/* AXP2101 I2C 地址和寄存器（官方定义） */
#define AXP2101_I2C_ADDR        0x34
#define AXP2101_REG_STATUS1     0x00  /* bit3=电池接入 */
#define AXP2101_REG_STATUS2     0x01  /* bit5-7=充放电状态 */
#define AXP2101_REG_ADC_CTRL    0x30  /* ADC 通道使能 */
#define AXP2101_REG_ADC_RESULT0 0x34  /* 电池电压高5位 */
#define AXP2101_REG_ADC_RESULT1 0x35  /* 电池电压低8位 */
#define AXP2101_REG_BAT_PERCENT 0xA4  /* 电量百分比（0-100） */

static TaskHandle_t worker;
static battery_info_t battery;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static i2c_master_dev_handle_t dev_handle;

static void set_battery(const battery_info_t *info)
{
    portENTER_CRITICAL(&lock);
    battery = *info;
    portEXIT_CRITICAL(&lock);
}

static bool reg_read(uint8_t reg, uint8_t *val)
{
    if (!dev_handle) return false;
    return i2c_master_transmit_receive(dev_handle, &reg, 1, val, 1, 100) == ESP_OK;
}

static bool reg_write(uint8_t reg, uint8_t val)
{
    if (!dev_handle) return false;
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(dev_handle, buf, 2, 100) == ESP_OK;
}

/* 读位 */
static bool reg_get_bit(uint8_t reg, uint8_t bit, bool *out)
{
    uint8_t v = 0;
    if (!reg_read(reg, &v)) return false;
    *out = (v >> bit) & 0x01;
    return true;
}

/* 设置位 */
static bool reg_set_bit(uint8_t reg, uint8_t bit, bool enable)
{
    uint8_t v = 0;
    if (!reg_read(reg, &v)) return false;
    if (enable) v |= (1U << bit);
    else v &= ~(1U << bit);
    return reg_write(reg, v);
}

/* 电池电压：高5位(0x34) + 低8位(0x35)，单位 1.1mV */
static bool read_voltage(int *mv)
{
    uint8_t hi = 0, lo = 0;
    if (!reg_read(AXP2101_REG_ADC_RESULT0, &hi)) return false;
    if (!reg_read(AXP2101_REG_ADC_RESULT1, &lo)) return false;
    uint16_t raw = ((hi & 0x1F) << 8) | lo;
    *mv = (int)(raw * 11 / 10); /* 1.1mV 步进 */
    return true;
}

static bool read_battery(battery_info_t *out)
{
    bool batt_connected = false;
    if (!reg_get_bit(AXP2101_REG_STATUS1, 3, &batt_connected)) return false;

    memset(out, 0, sizeof(*out));
    out->valid = true;

    if (!batt_connected) {
        /* 无电池接入 */
        out->percent = -1;
        out->voltage_mv = 0;
        out->charging = false;
        return true;
    }

    /* 电量百分比（直接寄存器） */
    uint8_t pct = 0;
    if (reg_read(AXP2101_REG_BAT_PERCENT, &pct)) {
        out->percent = (int)pct;
        if (out->percent < 0) out->percent = 0;
        if (out->percent > 100) out->percent = 100;
    } else {
        out->percent = -1;
    }

    /* 电池电压 */
    int mv = 0;
    if (read_voltage(&mv)) {
        out->voltage_mv = mv;
    }

    /* 充电状态：STATUS2 bit5-7，0x01=充电，0x02=放电 */
    uint8_t status2 = 0;
    if (reg_read(AXP2101_REG_STATUS2, &status2)) {
        uint8_t charge_state = (status2 >> 5) & 0x07;
        out->charging = (charge_state == 0x01);
    }

    return true;
}

static void battery_worker(void *arg)
{
    (void)arg;
    esp_err_t ret = bsp_i2c_init();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "I2C init failed: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP2101_I2C_ADDR,
        .scl_speed_hz = 100000,
    };
    if (i2c_master_bus_add_device(bus, &dev_cfg, &dev_handle) != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 device add failed (address 0x34)");
        vTaskDelete(NULL);
        return;
    }

    /* 使能 ADC 电池通道（官方初始化序列） */
    reg_set_bit(AXP2101_REG_ADC_CTRL, 4, true);
    reg_set_bit(AXP2101_REG_ADC_CTRL, 3, true);
    reg_set_bit(AXP2101_REG_ADC_CTRL, 2, true);
    reg_set_bit(AXP2101_REG_ADC_CTRL, 0, true);
    reg_set_bit(AXP2101_REG_ADC_CTRL, 1, false);

    for (;;) {
        battery_info_t info;
        if (read_battery(&info)) {
            set_battery(&info);
            if (info.percent >= 0) {
                ESP_LOGI(TAG, "Battery: %d%% (%dmV)%s", info.percent, info.voltage_mv,
                         info.charging ? " charging" : "");
            } else {
                ESP_LOGI(TAG, "Battery: not connected");
            }
        } else {
            ESP_LOGW(TAG, "Battery read failed");
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

bool battery_service_start(void)
{
    if (worker) return true;
    return xTaskCreate(battery_worker, "battery", 3072, NULL, 3, &worker) == pdPASS;
}

void battery_service_get(battery_info_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&lock);
    *out = battery;
    portEXIT_CRITICAL(&lock);
}
