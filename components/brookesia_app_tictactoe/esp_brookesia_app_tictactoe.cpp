/*
 * SPDX-FileCopyrightText: 2026
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "lvgl.h"
#include "esp_brookesia.hpp"
#ifdef ESP_UTILS_LOG_TAG
#   undef ESP_UTILS_LOG_TAG
#endif
#define ESP_UTILS_LOG_TAG "BS:TicTacToe"
#include "esp_lib_utils.h"
#include "esp_brookesia_app_tictactoe.hpp"

#define APP_NAME "井字棋"

using namespace std;
using namespace esp_brookesia::gui;
using namespace esp_brookesia::systems;

LV_IMG_DECLARE(esp_brookesia_app_icon_tictactoe_112_112);
LV_FONT_DECLARE(lv_font_zh_cn_20);

namespace esp_brookesia::apps {

TicTacToe *TicTacToe::_instance = nullptr;

TicTacToe *TicTacToe::requestInstance(bool use_status_bar, bool use_navigation_bar)
{
    if (_instance == nullptr) {
        _instance = new TicTacToe(use_status_bar, use_navigation_bar);
    }
    return _instance;
}

TicTacToe::TicTacToe(bool use_status_bar, bool use_navigation_bar):
    App(APP_NAME, &esp_brookesia_app_icon_tictactoe_112_112, false, use_status_bar, use_navigation_bar)
{
}

TicTacToe::~TicTacToe()
{
}

// ============================================================================
// 游戏逻辑
// ============================================================================

void TicTacToe::resetGame(void)
{
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            _board[r][c] = Cell::EMPTY;
            if (_board_btns[r][c] != nullptr) {
                lv_label_set_text(_board_btns[r][c], "");
            }
        }
    }
    _game_over = false;
    _current = Cell::X;

    if (_two_player) {
        updateStatusText("双人：X 回合");
    } else {
        updateStatusText("你的回合（X）");
    }
}

void TicTacToe::updateStatusText(const char *text)
{
    if (_status_label != nullptr) {
        lv_label_set_text(_status_label, text);
    }
}

void TicTacToe::updateModeButton(void)
{
    if (_mode_btn_lbl != nullptr) {
        lv_label_set_text(_mode_btn_lbl, _two_player ? "模式：双人" : "模式：单人 AI");
    }
}

void TicTacToe::setTwoPlayerMode(bool enabled)
{
    _two_player = enabled;
    updateModeButton();
    resetGame();
}

void TicTacToe::switchMode(void)
{
    setTwoPlayerMode(!_two_player);
}

// 返回 1=X胜, 2=O胜, 3=平局, 0=未结束
int TicTacToe::checkWinner(void)
{
    // 行
    for (int r = 0; r < 3; r++) {
        if (_board[r][0] != Cell::EMPTY && _board[r][0] == _board[r][1] && _board[r][1] == _board[r][2]) {
            return (int)_board[r][0];
        }
    }
    // 列
    for (int c = 0; c < 3; c++) {
        if (_board[0][c] != Cell::EMPTY && _board[0][c] == _board[1][c] && _board[1][c] == _board[2][c]) {
            return (int)_board[0][c];
        }
    }
    // 对角线
    if (_board[0][0] != Cell::EMPTY && _board[0][0] == _board[1][1] && _board[1][1] == _board[2][2]) {
        return (int)_board[0][0];
    }
    if (_board[0][2] != Cell::EMPTY && _board[0][2] == _board[1][1] && _board[1][1] == _board[2][0]) {
        return (int)_board[0][2];
    }
    // 平局检查
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            if (_board[r][c] == Cell::EMPTY) {
                return 0;
            }
        }
    }
    return 3;
}

void TicTacToe::onCellClicked(int row, int col)
{
    if (_game_over) {
        return;
    }
    if (_board[row][col] != Cell::EMPTY) {
        return;
    }

    // 当前方落子
    _board[row][col] = _current;
    lv_label_set_text(_board_btns[row][col], _current == Cell::X ? "X" : "O");

    int winner = checkWinner();
    if (winner == 1) {
        _game_over = true;
        updateStatusText(_two_player ? "双人：X 胜！" : "你赢了！");
        return;
    } else if (winner == 2) {
        _game_over = true;
        updateStatusText(_two_player ? "双人：O 胜！" : "你输了");
        return;
    } else if (winner == 3) {
        _game_over = true;
        updateStatusText("平局");
        return;
    }

    if (_two_player) {
        // 双人：切换落子方
        _current = (_current == Cell::X) ? Cell::O : Cell::X;
        updateStatusText(_current == Cell::X ? "双人：X 回合" : "双人：O 回合");
    } else {
        // 单人：轮到 AI
        aiMove();
    }
}

void TicTacToe::aiMove(void)
{
    // 1. AI 可获胜则直接取胜
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            if (_board[r][c] == Cell::EMPTY) {
                _board[r][c] = Cell::O;
                if (checkWinner() == 2) {
                    lv_label_set_text(_board_btns[r][c], "O");
                    _game_over = true;
                    updateStatusText("你输了");
                    return;
                }
                _board[r][c] = Cell::EMPTY;
            }
        }
    }

    // 2. 阻挡玩家获胜
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            if (_board[r][c] == Cell::EMPTY) {
                _board[r][c] = Cell::X;
                if (checkWinner() == 1) {
                    _board[r][c] = Cell::O;
                    lv_label_set_text(_board_btns[r][c], "O");
                    int w = checkWinner();
                    if (w == 3) {
                        _game_over = true;
                        updateStatusText("平局");
                    }
                    return;
                }
                _board[r][c] = Cell::EMPTY;
            }
        }
    }

    // 3. 优先中心
    if (_board[1][1] == Cell::EMPTY) {
        _board[1][1] = Cell::O;
        lv_label_set_text(_board_btns[1][1], "O");
        int w = checkWinner();
        if (w == 3) {
            _game_over = true;
            updateStatusText("平局");
        }
        return;
    }

    // 4. 优先角，再边
    static const int order[8][2] = {
        {0, 0}, {0, 2}, {2, 0}, {2, 2},
        {0, 1}, {1, 0}, {1, 2}, {2, 1}
    };
    for (int i = 0; i < 8; i++) {
        int r = order[i][0];
        int c = order[i][1];
        if (_board[r][c] == Cell::EMPTY) {
            _board[r][c] = Cell::O;
            lv_label_set_text(_board_btns[r][c], "O");
            break;
        }
    }

    int w = checkWinner();
    if (w == 2) {
        _game_over = true;
        updateStatusText("你输了");
    } else if (w == 3) {
        _game_over = true;
        updateStatusText("平局");
    }
}

// ============================================================================
// UI 与生命周期
// ============================================================================

static void cell_event_cb(lv_event_t *e)
{
    lv_obj_t *btn = (lv_obj_t *)lv_event_get_target(e);
    TicTacToe *app = (TicTacToe *)lv_event_get_user_data(e);
    int row = (int)(intptr_t)lv_obj_get_user_data(btn) / 3;
    int col = (int)(intptr_t)lv_obj_get_user_data(btn) % 3;
    app->onCellClicked(row, col);
}

static void restart_event_cb(lv_event_t *e)
{
    TicTacToe *app = (TicTacToe *)lv_event_get_user_data(e);
    app->resetGame();
}

static void mode_event_cb(lv_event_t *e)
{
    TicTacToe *app = (TicTacToe *)lv_event_get_user_data(e);
    app->switchMode();
}

bool TicTacToe::run(void)
{
    ESP_UTILS_LOGD("Run");

    /* 创建独立屏幕 */
    lv_obj_t *scr = lv_obj_create(NULL);
    ESP_UTILS_CHECK_NULL_RETURN(scr, false, "Create screen failed");
    lv_scr_load(scr);

    /* 屏幕背景 */
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101418), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* 标题 */
    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "井字棋");
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(title, &lv_font_zh_cn_20, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    auto *back_button = lv_button_create(scr);
    lv_obj_set_size(back_button, 48, 40);
    lv_obj_align(back_button, LV_ALIGN_TOP_MID, -105, 52);
    auto *back_label = lv_label_create(back_button);
    lv_label_set_text(back_label, LV_SYMBOL_LEFT);
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back_button, [](lv_event_t *event) {
        static_cast<TicTacToe *>(lv_event_get_user_data(event))->back();
    }, LV_EVENT_CLICKED, this);

    /* 状态栏标签 */
    _status_label = lv_label_create(scr);
    lv_label_set_text(_status_label, "你的回合（X）");
    lv_obj_set_style_text_color(_status_label, lv_color_hex(0x93C5FD), 0);
    lv_obj_set_style_text_font(_status_label, &lv_font_zh_cn_20, 0);
    lv_obj_align(_status_label, LV_ALIGN_TOP_MID, 0, 42);

    /* 模式切换按钮（位于状态栏下方） */
    _mode_btn = lv_button_create(scr);
    lv_obj_set_size(_mode_btn, 130, 30);
    lv_obj_align(_mode_btn, LV_ALIGN_TOP_MID, 0, 68);
    lv_obj_set_style_bg_color(_mode_btn, lv_color_hex(0x374151), 0);
    lv_obj_set_style_bg_color(_mode_btn, lv_color_hex(0x4B5563), LV_STATE_PRESSED);
    lv_obj_set_style_radius(_mode_btn, 15, 0);
    lv_obj_set_style_border_width(_mode_btn, 0, 0);
    lv_obj_add_flag(_mode_btn, LV_OBJ_FLAG_EVENT_BUBBLE);

    _mode_btn_lbl = lv_label_create(_mode_btn);
    lv_obj_center(_mode_btn_lbl);
    lv_obj_set_style_text_color(_mode_btn_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(_mode_btn_lbl, &lv_font_zh_cn_20, 0);

    lv_obj_add_event_cb(_mode_btn, mode_event_cb, LV_EVENT_CLICKED, this);

    /* 3x3 棋盘按钮 */
    const int board_top = 110;
    const int cell = 98;
    const int gap = 8;
    const int board_size = cell * 3 + gap * 2;
    const int x0 = (466 - board_size) / 2;

    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            lv_obj_t *btn = lv_button_create(scr);
            lv_obj_set_pos(btn, x0 + c * (cell + gap), board_top + r * (cell + gap));
            lv_obj_set_size(btn, cell, cell);
            lv_obj_set_style_bg_color(btn, lv_color_hex(0x1F2937), 0);
            lv_obj_set_style_bg_color(btn, lv_color_hex(0x374151), LV_STATE_PRESSED);
            lv_obj_set_style_radius(btn, 12, 0);
            lv_obj_set_style_border_width(btn, 0, 0);
            lv_obj_add_flag(btn, LV_OBJ_FLAG_EVENT_BUBBLE);

            lv_obj_t *lbl = lv_label_create(btn);
            lv_label_set_text(lbl, "");
            lv_obj_center(lbl);
            lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_text_font(lbl, &lv_font_montserrat_36, 0);

            lv_obj_set_user_data(btn, (void *)(intptr_t)(r * 3 + c));
            lv_obj_add_event_cb(btn, cell_event_cb, LV_EVENT_CLICKED, this);

            _board_btns[r][c] = lbl;
        }
    }

    /* 重新开始按钮 */
    _restart_btn = lv_button_create(scr);
    lv_obj_set_size(_restart_btn, 160, 40);
    lv_obj_align(_restart_btn, LV_ALIGN_BOTTOM_MID, 0, -16);
    lv_obj_set_style_bg_color(_restart_btn, lv_color_hex(0x2563EB), 0);
    lv_obj_set_style_bg_color(_restart_btn, lv_color_hex(0x1D4ED8), LV_STATE_PRESSED);
    lv_obj_set_style_radius(_restart_btn, 20, 0);
    lv_obj_set_style_border_width(_restart_btn, 0, 0);
    lv_obj_add_flag(_restart_btn, LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *restart_lbl = lv_label_create(_restart_btn);
    lv_label_set_text(restart_lbl, "重新开始");
    lv_obj_center(restart_lbl);
    lv_obj_set_style_text_color(restart_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(restart_lbl, &lv_font_zh_cn_20, 0);

    lv_obj_add_event_cb(_restart_btn, restart_event_cb, LV_EVENT_CLICKED, this);

    updateModeButton();
    resetGame();

    return true;
}

bool TicTacToe::back(void)
{
    ESP_UTILS_LOGD("Back");

    ESP_UTILS_CHECK_FALSE_RETURN(notifyCoreClosed(), false, "Notify core closed failed");

    return true;
}

ESP_UTILS_REGISTER_PLUGIN_WITH_CONSTRUCTOR(systems::base::App, TicTacToe, APP_NAME, []()
{
    return std::shared_ptr<TicTacToe>(TicTacToe::requestInstance(), [](TicTacToe * p) {});
})

} // namespace esp_brookesia::apps
