/*
 * SPDX-FileCopyrightText: 2026
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "systems/phone/esp_brookesia_phone_app.hpp"

namespace esp_brookesia::apps {

/**
 * @brief 井字棋（Tic-Tac-Toe）游戏应用。
 *        支持单人（玩家执 X，AI 执 O）与双人对战（X/O 轮流落子）。
 */
class TicTacToe: public systems::phone::App {
public:
    static TicTacToe *requestInstance(bool use_status_bar = false, bool use_navigation_bar = false);
    ~TicTacToe();

    using systems::phone::App::startRecordResource;
    using systems::phone::App::endRecordResource;

    // 供事件回调（自由函数）访问
    void onCellClicked(int row, int col);
    void resetGame(void);
    void setTwoPlayerMode(bool enabled);
    void switchMode(void);

protected:
    TicTacToe(bool use_status_bar, bool use_navigation_bar);

    bool run(void) override;
    bool back(void) override;

private:
    static TicTacToe *_instance;

    // 游戏状态
    enum class Cell : uint8_t { EMPTY = 0, X = 1, O = 2 };

    lv_obj_t *_board_btns[3][3] = {};
    lv_obj_t *_status_label = nullptr;
    lv_obj_t *_mode_btn = nullptr;
    lv_obj_t *_mode_btn_lbl = nullptr;
    lv_obj_t *_restart_btn = nullptr;
    Cell _board[3][3] = {};
    bool _game_over = false;
    bool _two_player = false;  // false=单人(对AI), true=双人
    Cell _current = Cell::X;   // 双人模式下当前落子方

    void aiMove(void);
    int checkWinner(void);   // 返回 1=X胜, 2=O胜, 3=平局, 0=未结束
    void updateStatusText(const char *text);
    void updateModeButton(void);
};

} // namespace esp_brookesia::apps
