#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief IP 定位结果（通过 ip-api.com 免费接口，基于出口 IP）。
 */
typedef struct {
    bool valid;          // 定位是否成功
    char country[32];    // 国家（如"中国"）
    char region[32];     // 省/州（如"广东"）
    char city[32];       // 城市（如"深圳"）
    char ip[20];         // 出口 IP
} location_info_t;

/**
 * @brief 启动定位服务（后台 worker，WiFi 连接后自动定位）。
 * @return 是否启动成功
 */
bool location_service_start(void);

/**
 * @brief 获取最近一次定位结果。
 */
void location_service_get(location_info_t *out);

/**
 * @brief 手动触发一次定位。
 */
void location_service_refresh(void);

#ifdef __cplusplus
}
#endif
