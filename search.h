/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

#ifndef SEARCH_H
#define SEARCH_H

#include "history.h"
#include "position.h"
#include "timeman.h"
#include "variation.h"
#include <array>

constexpr int NULL_MOVE_DEPTH = 2;
constexpr int REVERSE_FUTILITY_DEPTH = 5;
constexpr int FUTILITY_DEPTH = 6;
constexpr int RAZOR_DEPTH = 2;
constexpr int RAZOR_MARGIN = 300;
constexpr int LATE_MOVE_REDUCTION_DEPTH = 3;
constexpr int ASPIRATION_WINDOW = 30;

/** Search information */
struct SearchInfo {
    SearchInfo() : time{}, inc{}, movesToGo(0), depth(MAX_PLY), nodes(0), prevNodes(0), maxNodes(0), totalNodes(0), moveTime(0), quit(false), stopped(false), infinite(false) {}
    void new_game() {
        *this = SearchInfo{};
    }
    void new_search() {
        nodes = 0;
        prevNodes = 0;
        totalNodes = 0;
        clock.set();
    }
    int time[PLAYER_SIZE], inc[PLAYER_SIZE];
    int movesToGo, depth, nodes, prevNodes;
    U64 maxNodes, totalNodes;
    U64 moveTime;
    Clock clock;
    bool quit, stopped, infinite;
};

/** Global search information */
struct GlobalInfo {
    GlobalInfo() {
        new_game();
    }
    void new_game() {
        nodes = 0;
        history.new_game();
        variation.clearPv();
        std::fill(evalHistory.begin(), evalHistory.end(), NEG_INF);
    }
    void new_search() {
        nodes = 0;
        history.age_heuristics();
        variation.clearPv();
        std::fill(evalHistory.begin(), evalHistory.end(), NEG_INF);
    }
    U64 nodes;
    History history;
    Variation variation;
    std::array<int, 64> evalHistory;
};

constexpr int MAX_THREADS = 64;
extern int NUM_THREADS;
extern std::array<GlobalInfo, MAX_THREADS> global_info;

#ifdef TUNE
int qsearch(Position &s, SearchInfo &si, GlobalInfo &gi, int ply, int alpha, int beta);
#endif
Move search(Position &s, SearchInfo &si);

#endif
