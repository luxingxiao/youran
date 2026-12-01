#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YOURAN_BLE_PEERS 24
typedef struct {
    bool ready, advertising, scanning, connecting, connected;
    unsigned count;
    char peers[YOURAN_BLE_PEERS][52];
    char status[96];
} youran_ble_view_t;

bool youran_ble_start(void);
void youran_ble_snapshot(youran_ble_view_t *out);
typedef enum { BLE_SCAN, BLE_ADVERTISE, BLE_CONNECT, BLE_DISCONNECT } youran_ble_action_t;
bool youran_ble_request(youran_ble_action_t action, unsigned index);

#ifdef __cplusplus
}
#endif
