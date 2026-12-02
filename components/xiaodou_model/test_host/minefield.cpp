#include "../minefield.hpp"
#include <cassert>
#include <cstring>

// Exercise every possible first click. A copy of the first-click board allows
// inspection after a loss while the live board still has all its safe moves.
int main() {
    for (unsigned seed = 0; seed < 32; ++seed) {
        for (int first = 0; first < Minefield::cells; ++first) {
            Minefield board;
            board.reset(seed, 3);
            board.toggleMode();
            board.select(first);
            assert(!strcmp(board.label(first), "F"));
            board.toggleMode();
            board.select(first);
            assert(!strcmp(board.label(first), "F"));
            board.toggleMode();
            board.select(first);
            board.toggleMode();
            board.select(first);
            assert(board.state != Minefield::Lost && strcmp(board.label(first), "?"));
            Minefield revealed = board;
            for (int i = 0; i < Minefield::cells && revealed.state != Minefield::Lost; ++i) {
                Minefield trial = board;
                trial.select(i);
                if (trial.state == Minefield::Lost)
                    revealed = trial;
            }
            if (board.state == Minefield::Won)
                continue;
            assert(revealed.state == Minefield::Lost);
            int mines = 0;
            for (int i = 0; i < Minefield::cells; ++i) {
                if (!strcmp(revealed.label(i), "*")) {
                    ++mines;
                    continue;
                }
                board.select(i);
                int count = 0;
                for (int j = 0; j < Minefield::cells; ++j)
                    count += std::abs(i / 4 - j / 4) <= 1 && std::abs(i % 4 - j % 4) <= 1 &&
                             !strcmp(revealed.label(j), "*");
                assert(count ? atoi(board.label(i)) == count : !strcmp(board.label(i), "·"));
            }
            assert(mines == 3 && board.state == Minefield::Won);
            board.reset(seed + 1, 6);
            assert(board.state == Minefield::Playing && !board.flagging);
            for (int i = 0; i < Minefield::cells; ++i)
                assert(!strcmp(board.label(i), "?"));
        }
    }
}
