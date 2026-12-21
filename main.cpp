/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

#include "bench.h"
#include "board.h"
#include "magicmoves.h"
#include "nnue.h"
#include "uci.h"
#include "zobrist.h"
#include <iostream>
#include <string>

int main(int argc, char *argv[]) {
    std::cout << " ___  ___                _                     _ \n\
 |  \\/  |               | |                   | | \n\
 |      | ___  _ __ __ _| |__   __ _ _ __   __| | \n\
 | |\\/| |/ _ \\| '__/ _` | '_ \\ / _` | '_ \\ / _` | \n\
 | |  | | (_) | | | (_| | |_) | (_| | | | | (_| | \n\
 \\_|  |_/\\___/|_|  \\__,_|_.__/ \\__,_|_| |_|\\__,_|"
              << std::endl;

    std::cout << "Moraband, known in antiquity as Korriban, was an\n";
    std::cout << " Outer Rim planet that was home to the ancient Sith\n"
              << std::endl;

    init_magic_moves();
    Zobrist::init();
    bb_init();
    NNUE::load_weights();

    if (argc > 1) {
        if (std::string(argv[1]) == "bench") {
            if (argc > 2) {
                bench(std::stoi(argv[2]));
            }
            else {
                bench();
            }
        }
    }
    else {
        uci();
    }
    return 0;
}
