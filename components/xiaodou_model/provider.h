#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t xd_begin(void);
esp_err_t xd_submit(void);
// Call on the UI thread. Returns NULL if the status did not change.
const char *xd_poll(void);
#ifdef __cplusplus
}
#endif
