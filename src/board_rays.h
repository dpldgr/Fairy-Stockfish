#pragma once

#include "engine_profile.h"

#include <cassert>

namespace Stockfish {

// The direction order is clockwise from north, as used by counted hoppers.
enum BoardRay {
    RAY_NORTH, RAY_NORTH_EAST, RAY_EAST, RAY_SOUTH_EAST,
    RAY_SOUTH, RAY_SOUTH_WEST, RAY_WEST, RAY_NORTH_WEST, RAY_NB
};

template<class Profile>
class BoardRays {
    using Bitboard = typename Profile::Bitboard;
    Bitboard rays[RAY_NB][Profile::cells] = {};

public:
    void init(int files, int ranks) {
        assert(files > 0 && ranks > 0 && files * ranks <= Profile::cells);
        constexpr int df[] = {0, 1, 1, 1, 0, -1, -1, -1};
        constexpr int dr[] = {1, 1, 0, -1, -1, -1, 0, 1};
        for (int d = 0; d < RAY_NB; ++d)
            for (int from = 0; from < files * ranks; ++from) {
                Bitboard ray = 0;
                for (int f = from % files + df[d], r = from / files + dr[d];
                     f >= 0 && f < files && r >= 0 && r < ranks; f += df[d], r += dr[d])
                    ray |= Bitboard(1) << (r * files + f);
                rays[d][from] = ray;
            }
    }

    Bitboard ray(int direction, unsigned from) const {
        return rays[direction][from];
    }

    template<class FirstBlocker>
    Bitboard attacks(BoardRay direction, unsigned from, Bitboard occupied, FirstBlocker first) const {
        const Bitboard targets = ray(direction, from);
        const Bitboard blockers = targets & occupied;
        return blockers ? targets ^ ray(direction, first(direction, blockers)) : targets;
    }
};

} // namespace Stockfish
