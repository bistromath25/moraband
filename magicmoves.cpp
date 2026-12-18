/**
 * Moraband, known in antiquity as Korriban, was an 
 * Outer Rim planet that was home to the ancient Sith 
 **/

/** 
 * Standalone fancy magic bitboards based on Pradyumna Kannan (2007) 
 **/

#include "magicmoves.h"
#include <cstring>

Magic bishop_magics[64];
Magic rook_magics[64];

/** Flat tables sized for exact non-overlapping fancy magic packing */
static U64 bishop_table[5248];
static U64 rook_table[102400];

#if !USE_PEXT
/** Fixed seed for deterministic xorshift64* magic number generation */
static U64 rng_state = 0x123456789ABCDEF0ULL;

static U64 random_u64() {
    U64 x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

/** Sparse random numbers yield fewer hash collisions when multiplied by occupancies */
static U64 random_magic_candidate() {
    return random_u64() & random_u64() & random_u64();
}
#endif

static inline int popcount(U64 x) {
    return __builtin_popcountll(x);
}

/** Relevant blocker mask for a rook, excluding outer board edges */
static U64 mask_rook_attacks(int sq) {
    U64 attacks = 0ULL;
    int r = sq / 8, f = sq % 8;
    for (int i = r + 1; i <= 6; ++i) attacks |= (1ULL << (i * 8 + f));
    for (int i = r - 1; i >= 1; --i) attacks |= (1ULL << (i * 8 + f));
    for (int i = f + 1; i <= 6; ++i) attacks |= (1ULL << (r * 8 + i));
    for (int i = f - 1; i >= 1; --i) attacks |= (1ULL << (r * 8 + i));
    return attacks;
}

/** Relevant blocker mask for a bishop, excluding outer board edges */
static U64 mask_bishop_attacks(int sq) {
    U64 attacks = 0ULL;
    int r = sq / 8, f = sq % 8;
    for (int i = r + 1, j = f + 1; i <= 6 && j <= 6; ++i, ++j) attacks |= (1ULL << (i * 8 + j));
    for (int i = r + 1, j = f - 1; i <= 6 && j >= 1; ++i, --j) attacks |= (1ULL << (i * 8 + j));
    for (int i = r - 1, j = f + 1; i >= 1 && j <= 6; --i, ++j) attacks |= (1ULL << (i * 8 + j));
    for (int i = r - 1, j = f - 1; i >= 1 && j >= 1; --i, --j) attacks |= (1ULL << (i * 8 + j));
    return attacks;
}

/** On-the-fly ray casting for rook attacks, stopping at (and including) the first blocker */
static U64 rook_attacks_slow(int sq, U64 occ) {
    U64 attacks = 0ULL;
    int r = sq / 8, f = sq % 8;
    for (int i = r + 1; i <= 7; ++i) {
        U64 b = 1ULL << (i * 8 + f);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = r - 1; i >= 0; --i) {
        U64 b = 1ULL << (i * 8 + f);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = f + 1; i <= 7; ++i) {
        U64 b = 1ULL << (r * 8 + i);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = f - 1; i >= 0; --i) {
        U64 b = 1ULL << (r * 8 + i);
        attacks |= b;
        if (occ & b) break;
    }
    return attacks;
}

/** On-the-fly ray casting for bishop attacks, stopping at (and including) the first blocker */
static U64 bishop_attacks_slow(int sq, U64 occ) {
    U64 attacks = 0ULL;
    int r = sq / 8, f = sq % 8;
    for (int i = r + 1, j = f + 1; i <= 7 && j <= 7; ++i, ++j) {
        U64 b = 1ULL << (i * 8 + j);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = r + 1, j = f - 1; i <= 7 && j >= 0; ++i, --j) {
        U64 b = 1ULL << (i * 8 + j);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = r - 1, j = f + 1; i >= 0 && j <= 7; --i, ++j) {
        U64 b = 1ULL << (i * 8 + j);
        attacks |= b;
        if (occ & b) break;
    }
    for (int i = r - 1, j = f - 1; i >= 0 && j >= 0; --i, --j) {
        U64 b = 1ULL << (i * 8 + j);
        attacks |= b;
        if (occ & b) break;
    }
    return attacks;
}

/** Finds a collision-free magic for one square and fills its slice in the flat table */
static int init_square(int sq, bool is_bishop, Magic &out, U64 *flat_table, int offset) {
    U64 mask = is_bishop ? mask_bishop_attacks(sq) : mask_rook_attacks(sq);
    int relevant_bits = popcount(mask);
    int num_occ = 1 << relevant_bits;
    U64 *slice = flat_table + offset;

#if USE_PEXT
    // Enumerate all blocker subsets and populate the slice directly via PEXT
    U64 subset = 0ULL;
    for (int i = 0; i < num_occ; ++i) {
        U64 attacks = is_bishop ? bishop_attacks_slow(sq, subset) : rook_attacks_slow(sq, subset);
        slice[_pext_u64(subset, mask)] = attacks;
        subset = (subset - mask) & mask;
    }

    out.mask = mask;
    out.attacks = slice;
    return offset + num_occ;
#else
    int shift = 64 - relevant_bits;
    U64 occupancies[4096];
    U64 attacks[4096];

    // Enumerate all blocker subsets via Carry-Rippler
    U64 subset = 0ULL;
    for (int i = 0; i < num_occ; ++i) {
        occupancies[i] = subset;
        attacks[i] = is_bishop ? bishop_attacks_slow(sq, subset) : rook_attacks_slow(sq, subset);
        subset = (subset - mask) & mask;
    }

    while (true) {
        U64 magic = random_magic_candidate();

        // Skip candidates that don't pack enough bits into the top byte
        if (popcount((mask * magic) & 0xFF00000000000000ULL) < 6) {
            continue;
        }

        std::memset(slice, 0, sizeof(U64) * num_occ);
        bool fail = false;

        for (int i = 0; i < num_occ; ++i) {
            int idx = (occupancies[i] * magic) >> shift;
            if (slice[idx] == 0ULL) {
                slice[idx] = attacks[i];
            }
            // Destructive collision: different attacks mapped to the same index
            else if (slice[idx] != attacks[i]) {
                fail = true;
                break;
            }
        }

        if (!fail) {
            out.mask = mask;
            out.magic = magic;
            out.shift = shift;
            out.attacks = slice;
            return offset + num_occ;
        }
    }
#endif
}

void init_magic_moves() {
    int bishop_offset = 0;
    int rook_offset = 0;

    for (int sq = 0; sq < 64; ++sq) {
        bishop_offset = init_square(sq, true, bishop_magics[sq], bishop_table, bishop_offset);
        rook_offset = init_square(sq, false, rook_magics[sq], rook_table, rook_offset);
    }
}
