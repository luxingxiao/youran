#pragma once
#include <string>
bool xd_record();
void xd_release();
void xd_cancel_voice();
bool xd_take_voice(std::string &text, bool &success);
bool xd_speak(const std::string &text);
