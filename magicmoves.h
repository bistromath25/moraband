/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

/** 
 * Standalone fancy magic bitboards based on Pradyumna Kannan (2007) 
 **/

#ifndef MAGIC_MOVES_H
#define MAGIC_MOVES_H

using U64 = unsigned long long;

struct Magic {
    U64 mask;
    U64 magic;
    int shift;
    U64 *attacks;
};

extern Magic bishop_magics[64];
extern Magic rook_magics[64];

void init_magic_moves();

inline U64 Bmagic(unsigned int sq, U64 occ) {
    const Magic &m = bishop_magics[sq];
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
}

inline U64 Rmagic(unsigned int sq, U64 occ) {
    const Magic &m = rook_magics[sq];
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
}

inline U64 Qmagic(unsigned int sq, U64 occ) {
    return Bmagic(sq, occ) | Rmagic(sq, occ);
}

#endif
