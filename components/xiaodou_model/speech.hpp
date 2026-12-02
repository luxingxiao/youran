#pragma once
#include <string>
#include <vector>

struct XiaozhiTurn {
    std::string question;
    std::vector<std::string> sentences;
};

bool xd_record();
void xd_release();
void xd_cancel_voice();
bool xd_take_voice(XiaozhiTurn &turn, std::string &error);
bool xd_replay();
