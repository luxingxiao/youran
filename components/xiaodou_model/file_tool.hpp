#pragma once
#include "cJSON.h"
#include <string>

// Returns a serialized Xiaozhi MCP envelope, or an empty string for notifications.
std::string xd_file_rpc(const cJSON *request, const std::string &session);
