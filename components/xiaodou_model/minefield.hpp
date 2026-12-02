#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

class Minefield {
  public:
    static constexpr int cells = 16;
    enum State { Playing, Won, Lost };
    void reset(unsigned seed, int count) {
        *this = {};
        mines_ = std::clamp(count, 1, 6);
        for (int i = 0; i < cells; ++i)
            order_[i] = i;
        for (int i = cells - 1; i > 0; --i) {
            seed = 1664525u * seed + 1013904223u;
            std::swap(order_[i], order_[(uint64_t(seed) * (i + 1)) >> 32]);
        }
    }
    void toggleMode() {
        if (state == Playing)
            flagging = !flagging;
    }
    void select(int cell) {
        if (state != Playing || cell < 0 || cell >= cells || open_[cell])
            return;
        if (flagging) {
            flags_[cell] = !flags_[cell];
            return;
        }
        if (flags_[cell])
            return;
        if (!started_) {
            int placed = 0;
            for (int idx : order_) {
                if (idx == cell)
                    continue;
                bombs_[idx] = true;
                if (++placed == mines_)
                    break;
            }
            started_ = true;
        }
        if (bombs_[cell]) {
            state = Lost;
            return;
        }
        reveal(cell);
        if (std::count(open_.begin(), open_.end(), true) == cells - mines_)
            state = Won;
    }
    const char *label(int i) const {
        static const char *numbers[] = {"·", "1", "2", "3", "4", "5", "6", "7", "8"};
        if (state == Lost && bombs_[i])
            return "*";
        if (flags_[i])
            return "F";
        return open_[i] ? numbers[nearby(i)] : "?";
    }
    bool flagging = false;
    State state = Playing;

  private:
    bool adjacent(int i, int j) const {
        return i != j && std::abs(i % 4 - j % 4) <= 1 && std::abs(i / 4 - j / 4) <= 1;
    }
    int nearby(int i) const {
        int count = 0;
        for (int j = 0; j < cells; ++j)
            count += adjacent(i, j) && bombs_[j];
        return count;
    }
    void reveal(int i) {
        open_[i] = true;
        if (nearby(i))
            return;
        for (int j = 0; j < cells; ++j)
            if (adjacent(i, j) && !open_[j] && !flags_[j])
                reveal(j);
    }
    std::array<bool, cells> open_{}, bombs_{}, flags_{};
    std::array<int, cells> order_{};
    int mines_ = 3;
    bool started_ = false;
};
