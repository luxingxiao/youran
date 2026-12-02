#pragma once
#include "esp_err.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t xd_begin(void);
esp_err_t xd_submit(void);
esp_err_t xd_submit_text(const char *text);
void xd_cancel_model(void);
bool xd_is_reply(void);
// Call on the UI thread. Returns NULL if the status did not change.
const char *xd_poll(void);
#ifdef __cplusplus
}
#endif
