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

#if defined(__BMI2__) && (defined(__x86_64__) || defined(_M_X64))
    #include <immintrin.h>
    #define USE_PEXT 1
#else
    #define USE_PEXT 0
#endif

struct Magic {
    U64 mask;
#if !USE_PEXT
    U64 magic;
    int shift;
#endif
    U64 *attacks;
};

extern Magic bishop_magics[64];
extern Magic rook_magics[64];

void init_magic_moves();

inline U64 Bmagic(unsigned int sq, U64 occ) {
    const Magic &m = bishop_magics[sq];
#if USE_PEXT
    return m.attacks[_pext_u64(occ, m.mask)];
#else
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
#endif
}

inline U64 Rmagic(unsigned int sq, U64 occ) {
    const Magic &m = rook_magics[sq];
#if USE_PEXT
    return m.attacks[_pext_u64(occ, m.mask)];
#else
    return m.attacks[((occ & m.mask) * m.magic) >> m.shift];
#endif
}

inline U64 Qmagic(unsigned int sq, U64 occ) {
    return Bmagic(sq, occ) | Rmagic(sq, occ);
}

#endif
