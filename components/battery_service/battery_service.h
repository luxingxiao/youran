#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 电池状态信息。
 */
typedef struct {
    bool valid;          // 是否成功读取到电池数据
    bool charging;       // 是否正在充电
    int voltage_mv;      // 电池电压（毫伏）
    int percent;         // 电量百分比（0-100，-1 表示无电池）
} battery_info_t;

/**
 * @brief 启动电池监测服务（后台 worker，周期读取 AXP2101）。
 * @return 是否启动成功
 */
bool battery_service_start(void);

/**
 * @brief 获取最近一次电池状态。
 */
void battery_service_get(battery_info_t *out);

#ifdef __cplusplus
}
#endif
