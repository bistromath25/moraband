/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

#ifndef HISTORY_H
#define HISTORY_H

#include "defs.h"
#include "move.h"
#include "position.h"
#include <array>
#include <vector>

/** History heuristic for move ordering */
class History {
public:
    History() {
        game_history.reserve(1024);
        clear_heuristics();
    }

    History(const Position &s) : History() {
        push(std::make_pair(NULL_MOVE, s.getKey()));
    }

    std::size_t size() const {
        return game_history.size();
    }

    void new_game() {
        clear_heuristics();
        game_history.clear();
    }

    void clear_heuristics() {
        killers = {};
        history = {};
    }

    void push(const std::pair<Move, U64> &p) {
        game_history.push_back(p);
    }

    void set_root(const Position &s) {
        game_history.clear();
        game_history.push_back(std::make_pair(NULL_MOVE, s.getKey()));
    }

    void pop() {
        if (!game_history.empty()) {
            game_history.pop_back();
        }
    }

    bool isThreefoldRepetition(const Position &s) const {
        int cnt = 0;
        for (int i = static_cast<int>(game_history.size()) - 3; i >= 0; i -= 2) {
            if (game_history[i].second == s.getKey() && ++cnt == 2) {
                return true;
            }
        }
        return false;
    }

    void updateHistory(Color side, Move move, int bonus) {
        int clampedBonus = clamp(bonus, -MAX_HISTORY, MAX_HISTORY);
        int &entry = history[side][getSrc(move)][getDst(move)];
        entry += clampedBonus - entry * abs(clampedBonus) / MAX_HISTORY;
    }

    void updateCutoff(Color side, Move bestMove, const Move *quietMoves, int quietCount, int depth, int ply) {
        if (killers[ply].first != bestMove) {
            killers[ply].second = killers[ply].first;
            killers[ply].first = bestMove;
        }
        int bonus = std::min(depth * depth, 400);
        updateHistory(side, bestMove, bonus);
        for (int i = 0; i < quietCount; ++i) {
            if (quietMoves[i] != bestMove) {
                updateHistory(side, quietMoves[i], -bonus);
            }
        }
    }

    const std::pair<Move, Move> &getKiller(int ply) const {
        return killers[ply];
    }

    int getHistoryScore(Color side, Move move) const {
        return history[side][getSrc(move)][getDst(move)];
    }

    void age_heuristics() {
        killers = {};
        for (auto &table : history) {
            for (auto &row : table) {
                for (int &entry : row) {
                    entry /= 2;
                }
            }
        }
    }

private:
    static constexpr int MAX_HISTORY = 16384;
    std::vector<std::pair<Move, U64>> game_history;
    std::array<std::pair<Move, Move>, MAX_PLY> killers;
    std::array<std::array<std::array<int, BOARD_SIZE>, BOARD_SIZE>, 2> history;
};

#endif
