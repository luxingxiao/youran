#pragma once
#include "XiaozhiActivationClient.hpp"

void xd_start_binding();
void xd_binding_status(char *text, unsigned capacity);
bool xd_connection(esp_brookesia::apps::XiaozhiActivationClient::Info &info);
void xd_refresh_connection();
