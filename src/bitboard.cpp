/*
  Stockfish, a UCI chess playing engine derived from Glaurung 2.1
  Copyright (C) 2004-2022 The Stockfish developers (see AUTHORS file)

  Stockfish is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  Stockfish is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <memory>

#include "bitboard.h"
#include "magic.h"
#include "misc.h"
#include "piece.h"

namespace Stockfish {

uint8_t PopCnt16[1 << 16];
uint8_t SquareDistance[SQUARE_NB][SQUARE_NB];

Bitboard SquareBB[SQUARE_NB];
Bitboard LineBB[SQUARE_NB][SQUARE_NB];
Bitboard BetweenBB[SQUARE_NB][SQUARE_NB];
Bitboard PseudoAttacks[COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
Bitboard PseudoMoves[2][COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
Bitboard LeaperAttacks[COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
Bitboard LeaperMoves[2][COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
uint64_t LionValidPathMask[SQUARE_NB];
Square LionVia[SQUARE_NB][64];
Square LionTo[SQUARE_NB][64];
Square LionDogSquares[SQUARE_NB][32][3];
uint32_t LionDogValidPathMask[SQUARE_NB];
Bitboard BoardSizeBB[BOARD_FILES][BOARD_RANKS];
RiderType AttackRiderTypes[PIECE_TYPE_NB];
RiderType MoveRiderTypes[2][PIECE_TYPE_NB];
std::vector<SkipRayProfile> SkipRayProfiles;
std::vector<unsigned> SkipAttackProfiles[PIECE_TYPE_NB];
std::vector<unsigned> SkipMoveProfiles[2][PIECE_TYPE_NB];
std::vector<CountedHopperProfile> CountedHopperProfiles;
std::vector<unsigned> CountedAttackProfiles[PIECE_TYPE_NB];
std::vector<unsigned> CountedMoveProfiles[2][PIECE_TYPE_NB];
struct CountedRayGeometry { Bitboard rays[8][SQUARE_NB]; };
static std::unique_ptr<CountedRayGeometry> CountedRays;

struct SkipRayBaseAttacks { Bitboard squares[COLOR_NB][SQUARE_NB]; };
static std::unique_ptr<SkipRayBaseAttacks> SkipRayBase[PIECE_TYPE_NB];
static std::unique_ptr<SkipRayBaseAttacks> CountedMoveBase[2][PIECE_TYPE_NB];

Magic RookMagicsH[SQUARE_NB];
Magic RookMagicsV[SQUARE_NB];
Magic BishopMagics[SQUARE_NB];
Magic CannonMagicsH[SQUARE_NB];
Magic CannonMagicsV[SQUARE_NB];
Magic LameDabbabaMagics[SQUARE_NB];
Magic HorseMagics[SQUARE_NB];
Magic ElephantMagics[SQUARE_NB];
Magic JanggiElephantMagics[SQUARE_NB];
Magic CannonDiagMagics[SQUARE_NB];
Magic NightriderMagics[SQUARE_NB];
Magic GrasshopperMagicsH[SQUARE_NB];
Magic GrasshopperMagicsV[SQUARE_NB];
Magic GrasshopperMagicsD[SQUARE_NB];

Magic* magics[] = {BishopMagics, RookMagicsH, RookMagicsV, CannonMagicsH, CannonMagicsV,
                   LameDabbabaMagics, HorseMagics, ElephantMagics, JanggiElephantMagics, CannonDiagMagics, NightriderMagics,
                   GrasshopperMagicsH, GrasshopperMagicsV, GrasshopperMagicsD};

namespace {

#ifdef FSF_VARIANT_STRIDE
#ifndef BITBOARD_MULTIWORD
#ifndef USE_PEXT
  std::vector<Bitboard> RookTableH;
  std::vector<Bitboard> RookTableV;
  std::vector<Bitboard> BishopTable;
#endif
  std::vector<Bitboard> CannonTableH;
  std::vector<Bitboard> CannonTableV;
  std::vector<Bitboard> LameDabbabaTable;
  std::vector<Bitboard> HorseTable;
  std::vector<Bitboard> ElephantTable;
  std::vector<Bitboard> JanggiElephantTable;
  std::vector<Bitboard> CannonDiagTable;
  std::vector<Bitboard> NightriderTable;
  std::vector<Bitboard> GrasshopperTableH;
  std::vector<Bitboard> GrasshopperTableV;
  std::vector<Bitboard> GrasshopperTableD;
#endif
#else
  constexpr int square_file(int s) { return s % BOARD_FILES; }
  constexpr int square_rank(int s) { return s / BOARD_FILES; }
  constexpr int abs_int(int x) { return x < 0 ? -x : x; }
  constexpr int square_distance(int s1, int s2) {
    return std::max(abs_int(square_file(s1) - square_file(s2)), abs_int(square_rank(s1) - square_rank(s2)));
  }
  constexpr bool square_is_ok(int s) { return s >= SQ_MIN && s <= (BOARD_SQUARES - 1); }

  template <size_t N>
  constexpr size_t magic_table_size(const int (&directions)[N]) {
    size_t tableSize = 0;

    for (int sq = SQ_MIN; sq <= (BOARD_SQUARES - 1); ++sq)
    {
        size_t bits = 0;

        for (int s = SQ_MIN; s <= (BOARD_SQUARES - 1); ++s)
        {
            bool edge = (((square_rank(s) == RANK_1 || square_rank(s) == RANK_MAX) && square_rank(s) != square_rank(sq))
                      || ((square_file(s) == FILE_A || square_file(s) == (BOARD_FILES - 1)) && square_file(s) != square_file(sq)));
            bool inMask = false;

            for (int d : directions)
                for (int to = sq + d; square_is_ok(to) && square_distance(to, to - d) <= 2; to += d)
                    if (to == s)
                        inMask = true;

            if (inMask && !edge)
                ++bits;
        }

        tableSize += size_t(1) << bits;
    }

    return tableSize;
  }

  constexpr int RookHTableDirections[] = { EAST, WEST };
  constexpr int RookVTableDirections[] = { BOARD_FILES, (-BOARD_FILES) };
  constexpr int BishopTableDirections[] = { (BOARD_FILES + 1), (1 - BOARD_FILES), (-1 - BOARD_FILES), (BOARD_FILES - 1) };
  constexpr int NightriderTableDirections[] = { 2 * (-BOARD_FILES) + WEST, 2 * (-BOARD_FILES) + EAST, (-BOARD_FILES) + 2 * WEST, (-BOARD_FILES) + 2 * EAST,
                                                BOARD_FILES + 2 * WEST, BOARD_FILES + 2 * EAST, 2 * BOARD_FILES + WEST, 2 * BOARD_FILES + EAST };

// Some magics need to be split in order to reduce memory consumption.
// Otherwise on a 12x10 board they can be >100 MB.
#ifndef BITBOARD_MULTIWORD
#ifdef LARGEBOARDS
  Bitboard RookTableH[magic_table_size(RookHTableDirections)];  // To store horizontal rook attacks
  Bitboard RookTableV[magic_table_size(RookVTableDirections)];  // To store vertical rook attacks
  Bitboard BishopTable[magic_table_size(BishopTableDirections)]; // To store bishop attacks
  Bitboard CannonTableH[magic_table_size(RookHTableDirections)];  // To store horizontal cannon attacks
  Bitboard CannonTableV[magic_table_size(RookVTableDirections)];  // To store vertical cannon attacks
  Bitboard LameDabbabaTable[0x800];  // To store lame dabbaba attacks
  Bitboard HorseTable[0x2000];  // To store horse attacks
  Bitboard ElephantTable[0x800];  // To store elephant attacks
  Bitboard JanggiElephantTable[0x40000];  // To store janggi elephant attacks
  Bitboard CannonDiagTable[magic_table_size(BishopTableDirections)]; // To store diagonal cannon attacks
  Bitboard NightriderTable[magic_table_size(NightriderTableDirections)]; // To store nightrider attacks
  Bitboard GrasshopperTableH[magic_table_size(RookHTableDirections)];  // To store horizontal grasshopper attacks
  Bitboard GrasshopperTableV[magic_table_size(RookVTableDirections)];  // To store vertical grasshopper attacks
  Bitboard GrasshopperTableD[magic_table_size(BishopTableDirections)]; // To store diagonal grasshopper attacks
#else
  Bitboard RookTableH[magic_table_size(RookHTableDirections)];  // To store horizontal rook attacks
  Bitboard RookTableV[magic_table_size(RookVTableDirections)];  // To store vertical rook attacks
  Bitboard BishopTable[magic_table_size(BishopTableDirections)]; // To store bishop attacks
  Bitboard CannonTableH[magic_table_size(RookHTableDirections)];  // To store horizontal cannon attacks
  Bitboard CannonTableV[magic_table_size(RookVTableDirections)];  // To store vertical cannon attacks
  Bitboard LameDabbabaTable[0x240];  // To store lame dabbaba attacks
  Bitboard HorseTable[0x240];  // To store horse attacks
  Bitboard ElephantTable[0x1A0];  // To store elephant attacks
  Bitboard JanggiElephantTable[0x5C00];  // To store janggi elephant attacks
  Bitboard CannonDiagTable[magic_table_size(BishopTableDirections)]; // To store diagonal cannon attacks
  Bitboard NightriderTable[magic_table_size(NightriderTableDirections)]; // To store nightrider attacks
  Bitboard GrasshopperTableH[magic_table_size(RookHTableDirections)];  // To store horizontal grasshopper attacks
  Bitboard GrasshopperTableV[magic_table_size(RookVTableDirections)];  // To store vertical grasshopper attacks
  Bitboard GrasshopperTableD[magic_table_size(BishopTableDirections)]; // To store diagonal grasshopper attacks
#endif
#endif

#endif

#ifdef FSF_VARIANT_STRIDE
  std::map<Direction, int> RookDirectionsV;
  std::map<Direction, int> RookDirectionsH;
  std::map<Direction, int> BishopDirections;
  std::map<Direction, int> LameDabbabaDirections;
  std::map<Direction, int> HorseDirections;
  std::map<Direction, int> ElephantDirections;
  std::map<Direction, int> JanggiElephantDirections;
  std::map<Direction, int> GrasshopperDirectionsV;
  std::map<Direction, int> GrasshopperDirectionsH;
  std::map<Direction, int> GrasshopperDirectionsD;
#else
  // Rider directions
  const std::map<Direction, int> RookDirectionsV { {NORTH, 0}, {SOUTH, 0}};
  const std::map<Direction, int> RookDirectionsH { {EAST, 0}, {WEST, 0} };
  const std::map<Direction, int> BishopDirections { {NORTH_EAST, 0}, {SOUTH_EAST, 0}, {SOUTH_WEST, 0}, {NORTH_WEST, 0} };
  const std::map<Direction, int> LameDabbabaDirections { {2 * NORTH, 0}, {2 * EAST, 0}, {2 * SOUTH, 0}, {2 * WEST, 0} };
  const std::map<Direction, int> HorseDirections { {2 * SOUTH + WEST, 0}, {2 * SOUTH + EAST, 0}, {SOUTH + 2 * WEST, 0}, {SOUTH + 2 * EAST, 0},
                                                   {NORTH + 2 * WEST, 0}, {NORTH + 2 * EAST, 0}, {2 * NORTH + WEST, 0}, {2 * NORTH + EAST, 0} };
  const std::map<Direction, int> ElephantDirections { {2 * NORTH_EAST, 0}, {2 * SOUTH_EAST, 0}, {2 * SOUTH_WEST, 0}, {2 * NORTH_WEST, 0} };
  const std::map<Direction, int> JanggiElephantDirections { {NORTH + 2 * NORTH_EAST, 0}, {EAST  + 2 * NORTH_EAST, 0},
                                                            {EAST  + 2 * SOUTH_EAST, 0}, {SOUTH + 2 * SOUTH_EAST, 0},
                                                            {SOUTH + 2 * SOUTH_WEST, 0}, {WEST  + 2 * SOUTH_WEST, 0},
                                                            {WEST  + 2 * NORTH_WEST, 0}, {NORTH + 2 * NORTH_WEST, 0} };
  const std::map<Direction, int> GrasshopperDirectionsV { {NORTH, 1}, {SOUTH, 1}};
  const std::map<Direction, int> GrasshopperDirectionsH { {EAST, 1}, {WEST, 1} };
  const std::map<Direction, int> GrasshopperDirectionsD { {NORTH_EAST, 1}, {SOUTH_EAST, 1}, {SOUTH_WEST, 1}, {NORTH_WEST, 1} };

#endif

#ifdef FSF_VARIANT_STRIDE
  void set_rider_directions() {
      const auto [north, northEast, east, southEast, south, southWest, west, northWest] = piece_compass();
      RookDirectionsV = { {north, 0}, {south, 0}};
      RookDirectionsH = { {east, 0}, {west, 0} };
      BishopDirections = { {northEast, 0}, {southEast, 0}, {southWest, 0}, {northWest, 0} };
      LameDabbabaDirections = { {2 * north, 0}, {2 * east, 0}, {2 * south, 0}, {2 * west, 0} };
      HorseDirections = { {2 * south + west, 0}, {2 * south + east, 0}, {south + 2 * west, 0}, {south + 2 * east, 0},
                                                   {north + 2 * west, 0}, {north + 2 * east, 0}, {2 * north + west, 0}, {2 * north + east, 0} };
      ElephantDirections = { {2 * northEast, 0}, {2 * southEast, 0}, {2 * southWest, 0}, {2 * northWest, 0} };
      JanggiElephantDirections = { {north + 2 * northEast, 0}, {east  + 2 * northEast, 0},
                                                            {east  + 2 * southEast, 0}, {south + 2 * southEast, 0},
                                                            {south + 2 * southWest, 0}, {west  + 2 * southWest, 0},
                                                            {west  + 2 * northWest, 0}, {north + 2 * northWest, 0} };
      GrasshopperDirectionsV = { {north, 1}, {south, 1}};
      GrasshopperDirectionsH = { {east, 1}, {west, 1} };
      GrasshopperDirectionsD = { {northEast, 1}, {southEast, 1}, {southWest, 1}, {northWest, 1} };
  }
#endif

  enum MovementType { RIDER, HOPPER, LAME_LEAPER, HOPPER_RANGE };

#if defined(FSF_VARIANT_STRIDE) && (!defined(BITBOARD_MULTIWORD) || defined(USE_PEXT))
  template <MovementType MT, typename Entry>
  void init_magics(std::vector<Bitboard>& table, Entry magics[], const std::map<Direction, int>& directions);
#else
  template <MovementType MT, size_t TableSize>
#ifdef PRECOMPUTED_MAGICS
  void init_magics(Bitboard (&table)[TableSize], Magic magics[], std::map<Direction, int> directions, const Bitboard magicsInit[]);
#else
  void init_magics(Bitboard (&table)[TableSize], Magic magics[], std::map<Direction, int> directions);
#endif

#endif

#ifdef FSF_GENERIC_BB64
  Square piece_destination(Square s, Direction d, int steps = 1) {
    const auto [dr, df] = piece_direction_coordinates(d);
    int rank = rank_of(s) + steps * dr;
    int file = file_of(s) + steps * df;
    return rank >= 0 && rank < RANK_NB && file >= 0 && file < FILE_NB
         ? make_square(File(file), Rank(rank)) : SQ_NONE;
  }
#endif

  template <MovementType MT>
  Bitboard sliding_attack(std::map<Direction, int> directions, Square sq, Bitboard occupied, Color c = WHITE) {
    assert(MT != LAME_LEAPER);

    Bitboard attack = 0;

    for (auto const& [d, limit] : directions)
    {
        int count = 0;
        bool hurdle = false;
        const Direction step = c == WHITE ? d : -d;
#ifdef FSF_GENERIC_BB64
        for (Square s = piece_destination(sq, step); s != SQ_NONE; s = piece_destination(s, step))
#else
        for (Square s = sq + step; is_ok(s) && distance(s, s - step) <= 2; s += step)
#endif
        {
            if (MT != HOPPER || hurdle)
            {
                attack |= s;
                // For hoppers we consider limit == 1 as a grasshopper,
                // but limit > 1 as a limited distance hopper
                if (limit && !(MT == HOPPER_RANGE && limit == 1) && ++count >= limit)
                    break;
            }

            if (occupied & s)
            {
                if (MT == HOPPER && !hurdle)
                    hurdle = true;
                else
                    break;
            }
        }
    }

    return attack;
  }

  Bitboard lame_leaper_path(Direction d, Square s) {
#ifdef FSF_GENERIC_BB64
    const auto [rank, file] = piece_direction_coordinates(d);
    const Direction dr = rank < 0 ? SOUTH : NORTH;
    const Direction df = file < 0 ? WEST : EAST;
    Square to = piece_destination(s, d);
#else
    Direction dr = d > 0 ? NORTH : SOUTH;
    Direction df = (std::abs(d % NORTH) < NORTH / 2 ? d % NORTH : -(d % NORTH)) < 0 ? WEST : EAST;
    Square to = s + d;
#endif
    Bitboard b = 0;
    if (!is_ok(to) || distance(s, to) >= 4)
        return b;
    while (s != to)
    {
        int diff = std::abs(file_of(to) - file_of(s)) - std::abs(rank_of(to) - rank_of(s));
        if (diff > 0)
            s += df;
        else if (diff < 0)
            s += dr;
        else
            s += df + dr;

        if (s != to)
            b |= s;
    }
    return b;
  }

#if !defined(BITBOARD_MULTIWORD) || (defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT))
  Bitboard lame_leaper_path(std::map<Direction, int> directions, Square s) {
    Bitboard b = 0;
    for (const auto& i : directions)
        b |= lame_leaper_path(i.first, s);
    return b;
  }
#endif

  Bitboard lame_leaper_attack(std::map<Direction, int> directions, Square s, Bitboard occupied) {
    Bitboard b = 0;
    for (const auto& i : directions)
    {
#ifdef FSF_GENERIC_BB64
        Square to = piece_destination(s, i.first);
#else
        Square to = s + i.first;
#endif
        if (is_ok(to) && distance(s, to) < 4 && !(lame_leaper_path(i.first, s) & occupied))
            b |= to;
    }
    return b;
  }

}

Bitboard skip_ray_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                         Bitboard walls, bool quiet, bool initial) {
    Bitboard result = 0;
    const auto& profiles = quiet ? SkipMoveProfiles[initial][pt] : SkipAttackProfiles[pt];
    for (unsigned index : profiles)
    {
        const auto& profile = SkipRayProfiles[index];
        // A wall stays opaque even when it occupies the ignored prefix.
        Bitboard blockers = occupied & ~(profile.ignored[c][from] & ~walls);
        Bitboard attacks = 0;
        for (RiderType riders = profile.riders; riders;)
            attacks |= rider_attacks_bb(pop_rider(&riders), from, blockers);
        result |= attacks & profile.destinations[c][from];
    }
    return result & ~walls;
}

Bitboard counted_hopper_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                               Bitboard walls, bool quiet, bool initial) {
    Bitboard result = 0;
    const auto& profiles = quiet ? CountedMoveProfiles[initial][pt] : CountedAttackProfiles[pt];
    constexpr RiderType straight[] = {RIDER_ROOK_V, RIDER_BISHOP, RIDER_ROOK_H, RIDER_BISHOP,
                                      RIDER_ROOK_V, RIDER_BISHOP, RIDER_ROOK_H, RIDER_BISHOP};
    for (unsigned index : profiles)
    {
        const auto& profile = CountedHopperProfiles[index];
        Bitboard first = 0;
        // Start after the first screen directly, using the existing Cannon tables.
        if (profile.riders & RIDER_ROOK_V) first |= rider_attacks_bb<RIDER_CANNON_V>(from, occupied);
        if (profile.riders & RIDER_ROOK_H) first |= rider_attacks_bb<RIDER_CANNON_H>(from, occupied);
        if (profile.riders & RIDER_BISHOP) first |= rider_attacks_bb<RIDER_CANNON_DIAG>(from, occupied);
        unsigned last = 63u - unsigned(__builtin_clzll(profile.counts));
        for (int d = 0; d < 8; ++d)
            if (profile.directions & (1 << d))
            {
                int actual = (d + (c == BLACK ? 4 : 0)) % 8;
                Bitboard ray = CountedRays->rays[actual][from];
                if (walls) ray &= rider_attacks_bb(straight[d], from, walls) & ~walls;
                Bitboard segment = first & ray;
                bool increasing = actual < 3 || actual == 7;
                auto nearest = [&](Bitboard b) { return increasing ? lsb(b) : msb(b); };
                for (unsigned count = 1; segment && count <= last; ++count)
                {
                    if (profile.counts & (uint64_t(1) << count))
                        result |= (profile.range == 1 ? square_bb(nearest(segment)) : segment)
                                & profile.destinations[c][from];
                    Bitboard screens = segment & occupied;
                    if (!screens) break;
                    Square screen = nearest(screens);
                    Bitboard remaining = ray & CountedRays->rays[actual][screen];
                    Bitboard next = remaining & occupied;
                    segment = next ? remaining & ~CountedRays->rays[actual][nearest(next)] : remaining;
                }
            }
    }
    return result;
}

Bitboard counted_piece_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                               Bitboard walls, bool quiet, bool initial) {
    Bitboard result = quiet ? LeaperMoves[initial][c][pt][from] : LeaperAttacks[c][pt][from];
    RiderType riders = quiet ? MoveRiderTypes[initial][pt] : AttackRiderTypes[pt];
    for (RiderType regular = riders & ~SPECIAL_RIDERS; regular;)
        result |= rider_attacks_bb(pop_rider(&regular), from, occupied);
    // A counted term's broad pseudo-ray must not extend another term's range.
    result &= quiet ? CountedMoveBase[initial][pt]->squares[c][from] : SkipRayBase[pt]->squares[c][from];
    if (riders & RIDER_SKIP) result |= skip_ray_attacks(c, pt, from, occupied, walls, quiet, initial);
    return result | counted_hopper_attacks(c, pt, from, occupied, walls, quiet, initial);
}

Bitboard counted_hopper_potential(Color c, PieceType pt, Square from, Bitboard walls, bool initial) {
    Bitboard result = 0;
    for (const auto* profiles : {&CountedAttackProfiles[pt], &CountedMoveProfiles[initial][pt]})
        for (unsigned index : *profiles)
        {
            const auto& profile = CountedHopperProfiles[index];
            if (!walls) result |= profile.destinations[c][from];
            else
            {
                Bitboard rays = 0;
                for (RiderType riders = profile.riders; riders;)
                    rays |= rider_attacks_bb(pop_rider(&riders), from, walls);
                result |= profile.destinations[c][from] & rays & ~walls;
            }
        }
    return result;
}

Bitboard regular_pseudo_attacks(Color c, PieceType pt, Square from) {
    return SkipRayBase[pt] ? SkipRayBase[pt]->squares[c][from] : PseudoAttacks[c][pt][from];
}

Bitboard regular_attacks_bb(Color c, PieceType pt, Square from, Bitboard occupied) {
    Bitboard result = LeaperAttacks[c][pt][from];
    for (RiderType riders = AttackRiderTypes[pt] & ~SPECIAL_RIDERS; riders;)
        result |= rider_attacks_bb(pop_rider(&riders), from, occupied);
    return result & regular_pseudo_attacks(c, pt, from);
}

Bitboard skip_checking_squares(Color c, PieceType pt, Square target, Bitboard occupied, Bitboard walls) {
    Bitboard result = 0, candidates = PseudoAttacks[~c][pt][target] & ~walls;
    while (candidates)
    {
        Square from = pop_lsb(candidates);
        if (attacks_bb(c, pt, from, occupied, walls) & target) result |= from;
    }
    return result;
}

#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
namespace {

  enum RookAxis { ROOK_HORIZONTAL, ROOK_VERTICAL, ROOK_AXES };

  struct SliderPextEntry {
    Bitboard mask;
    Bitboard* attacks;
#ifdef BITBOARD_MULTIWORD
    std::array<unsigned, BITBOARD_WORDS> shifts;
#endif

    template<int Words>
    Bitboard lookup(Bitboard occupied) const {
#ifdef BITBOARD_MULTIWORD
        unsigned index = 0;
        for (int word = BITBOARD_WORDS - 1; word >= BITBOARD_WORDS - Words; --word)
            index |= unsigned(_pext_u64(occupied.b64[word], mask.b64[word])) << shifts[word];
        return attacks[index];
#else
        return attacks[pext(occupied, mask)];
#endif
    }
  };

  struct SliderPextTable {
    std::vector<Bitboard> attacks;
    SliderPextEntry squares[SQUARE_NB];
  };

  // The second rook table per axis holds the opposite ray on larger boards.
  SliderPextTable rookTables[2][ROOK_AXES];
  SliderPextTable bishopTables[2];
  bool splitRookRays;

  void init_slider_table(SliderPextTable& table, const std::map<Direction, int>& directions) {
      init_magics<RIDER>(table.attacks, table.squares, directions);
#ifdef BITBOARD_MULTIWORD
      for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
      {
          auto& entry = table.squares[s];
          unsigned shift = 0;
          for (int word = BITBOARD_WORDS - 1; word >= 0; --word)
          {
              entry.shifts[word] = shift;
              shift += software_popcount64(entry.mask.b64[word]);
          }
      }
#endif
  }

  void init_slider_pext() {
      splitRookRays = FILE_NB > 12 || RANK_NB > 12;
      const auto [north, northEast, east, southEast, south, southWest, west, northWest] = piece_compass();
      const Direction rookDirections[ROOK_AXES][2] = {{east, west}, {north, south}};
      for (int axis = 0; axis < ROOK_AXES; ++axis)
      {
          const auto [forward, backward] = rookDirections[axis];
          if (splitRookRays)
          {
              init_slider_table(rookTables[0][axis], {{forward, 0}});
              init_slider_table(rookTables[1][axis], {{backward, 0}});
          }
          else
          {
              init_slider_table(rookTables[0][axis], {{forward, 0}, {backward, 0}});
              std::vector<Bitboard>().swap(rookTables[1][axis].attacks);
          }
      }

      if (splitRookRays)
      {
          init_slider_table(bishopTables[0], {{northEast, 0}, {southWest, 0}});
          init_slider_table(bishopTables[1], {{northWest, 0}, {southEast, 0}});
      }
      else
      {
          init_slider_table(bishopTables[0], {{northEast, 0}, {southWest, 0}, {northWest, 0}, {southEast, 0}});
          std::vector<Bitboard>().swap(bishopTables[1].attacks);
      }
  }

  template<int Words, bool LargeBoard>
  Bitboard slider_pext_lookup(RiderType rider, Square s, Bitboard occupied) {
      const auto rook_attacks = [&](RookAxis axis) {
          Bitboard attacks = rookTables[0][axis].squares[s].lookup<Words>(occupied);
          if constexpr (LargeBoard)
              attacks |= rookTables[1][axis].squares[s].lookup<Words>(occupied);
          return attacks;
      };
      switch (rider)
      {
      case RIDER_ROOK_H: return rook_attacks(ROOK_HORIZONTAL);
      case RIDER_ROOK_V: return rook_attacks(ROOK_VERTICAL);
      default:
          assert(rider == RIDER_BISHOP);
          Bitboard attacks = bishopTables[0].squares[s].lookup<Words>(occupied);
          if constexpr (LargeBoard)
              attacks |= bishopTables[1].squares[s].lookup<Words>(occupied);
          return attacks;
      }
  }

} // namespace

Bitboard slider_pext_attacks(RiderType rider, Square s, Bitboard occupied) {
#ifdef BITBOARD_MULTIWORD
    if (splitRookRays)
        return slider_pext_lookup<BITBOARD_WORDS, true>(rider, s, occupied);
    if (SQ_MAX < 64)
        return slider_pext_lookup<1, false>(rider, s, occupied);
    if (SQ_MAX < 128)
        return slider_pext_lookup<2, false>(rider, s, occupied);
    // Boards through 12x12 fit in three words.
    return slider_pext_lookup<3, false>(rider, s, occupied);
#else
    if (splitRookRays)
        return slider_pext_lookup<1, true>(rider, s, occupied);
    return slider_pext_lookup<1, false>(rider, s, occupied);
#endif
}
#endif

#ifdef BITBOARD_MULTIWORD
#if !defined(FSF_VARIANT_STRIDE) || !defined(USE_PEXT)
  enum RayIndex {
    RAY_NORTH, RAY_SOUTH, RAY_EAST, RAY_WEST,
    RAY_NORTH_EAST, RAY_SOUTH_WEST, RAY_NORTH_WEST, RAY_SOUTH_EAST,
    RAY_NB
  };

  Bitboard RayBB[RAY_NB][SQUARE_NB];

  Bitboard ray_attacks(RayIndex idx, Square s, Bitboard occupied) {
    Bitboard attacks = RayBB[idx][s];
    Bitboard blockers = attacks & occupied;
    if (!blockers)
        return attacks;

    Square blocker = idx == RAY_NORTH || idx == RAY_EAST || idx == RAY_NORTH_EAST || idx == RAY_NORTH_WEST
                   ? lsb(blockers) : msb(blockers);
    return attacks ^ RayBB[idx][blocker];
  }
#endif

Bitboard rider_attacks_bb_256(RiderType R, Square s, Bitboard occupied) {
  switch (R)
  {
#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
  case RIDER_BISHOP:
  case RIDER_ROOK_H:
  case RIDER_ROOK_V: return slider_pext_attacks(R, s, occupied);
#else
  case RIDER_BISHOP: return   ray_attacks(RAY_NORTH_EAST, s, occupied)
                            | ray_attacks(RAY_SOUTH_WEST, s, occupied)
                            | ray_attacks(RAY_NORTH_WEST, s, occupied)
                            | ray_attacks(RAY_SOUTH_EAST, s, occupied);
  case RIDER_ROOK_H: return ray_attacks(RAY_EAST, s, occupied) | ray_attacks(RAY_WEST, s, occupied);
  case RIDER_ROOK_V: return ray_attacks(RAY_NORTH, s, occupied) | ray_attacks(RAY_SOUTH, s, occupied);
#endif
  case RIDER_CANNON_H: return sliding_attack<HOPPER>(RookDirectionsH, s, occupied);
  case RIDER_CANNON_V: return sliding_attack<HOPPER>(RookDirectionsV, s, occupied);
  case RIDER_LAME_DABBABA: return lame_leaper_attack(LameDabbabaDirections, s, occupied);
  case RIDER_HORSE: return lame_leaper_attack(HorseDirections, s, occupied);
  case RIDER_ELEPHANT: return lame_leaper_attack(ElephantDirections, s, occupied);
  case RIDER_JANGGI_ELEPHANT: return lame_leaper_attack(JanggiElephantDirections, s, occupied);
  case RIDER_CANNON_DIAG: return sliding_attack<HOPPER>(BishopDirections, s, occupied);
  case RIDER_NIGHTRIDER: return sliding_attack<RIDER>(HorseDirections, s, occupied);
  case RIDER_GRASSHOPPER_H: return sliding_attack<HOPPER>(GrasshopperDirectionsH, s, occupied);
  case RIDER_GRASSHOPPER_V: return sliding_attack<HOPPER>(GrasshopperDirectionsV, s, occupied);
  case RIDER_GRASSHOPPER_D: return sliding_attack<HOPPER>(GrasshopperDirectionsD, s, occupied);
  default: assert(false); return Bitboard(0);
  }
}
#endif

/// safe_destination() returns the bitboard of target square for the given step
/// from the given square. If the step is off the board, returns empty bitboard.

inline Bitboard safe_destination(Square s, Direction step) {
#ifdef FSF_GENERIC_BB64
    Square to = piece_destination(s, step);
#else
    Square to = s + step;
#endif
    return is_ok(to) && distance(s, to) <= 3 ? square_bb(to) : Bitboard(0);
}


/// Bitboards::pretty() returns an ASCII representation of a bitboard suitable
/// to be printed to standard output. Useful for debugging.

std::string Bitboards::pretty(Bitboard b) {

  std::string s = "+---+---+---+---+---+---+---+---+---+---+---+---+\n";

  for (Rank r = RANK_MAX; r >= RANK_1; --r)
  {
      for (File f = FILE_A; f <= FILE_MAX; ++f)
          s += b & make_square(f, r) ? "| X " : "|   ";

      s += "| " + std::to_string(1 + r) + "\n+---+---+---+---+---+---+---+---+---+---+---+---+\n";
  }
  s += "  a   b   c   d   e   f   g   h   i   j   k   l\n";

  return s;
}

/// Bitboards::init_pieces() initializes piece move/attack bitboards and rider types

void Bitboards::init_pieces() {

  if (std::getenv("FSF_INIT_TELEMETRY"))
      sync_cout << "info string Bitboards::init_pieces(): entered" << sync_endl;

  CountedHopperProfiles.clear();
  auto counted_index = [](const CountedHopper& term) {
      for (unsigned i = 0; i < CountedHopperProfiles.size(); ++i)
          if (CountedHopperProfiles[i].counts == term.counts && CountedHopperProfiles[i].range == term.range
              && CountedHopperProfiles[i].directions == term.directions) return i;
      constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
      if (!CountedRays)
      {
          CountedRays.reset(new CountedRayGeometry{});
          for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
              for (int d = 0; d < 8; ++d)
                  for (int f = file_of(from) + df[d], r = rank_of(from) + dr[d];
                       f >= 0 && f < FILE_NB && r >= 0 && r < RANK_NB; f += df[d], r += dr[d])
                      CountedRays->rays[d][from] |= make_square(File(f), Rank(r));
      }
      CountedHopperProfile profile{};
      profile.counts = term.counts; profile.range = term.range; profile.directions = term.directions;
      if (term.directions & 0xAA) profile.riders |= RIDER_BISHOP;
      if (term.directions & 0x11) profile.riders |= RIDER_ROOK_V;
      if (term.directions & 0x44) profile.riders |= RIDER_ROOK_H;
      unsigned minimum = unsigned(__builtin_ctzll(term.counts));
      for (Color c : {WHITE, BLACK})
          for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
              for (int d = 0; d < 8; ++d)
                  if (term.directions & (1 << d))
                  {
                      int actual = (d + (c == BLACK ? 4 : 0)) % 8;
                      unsigned distance = 1;
                      for (int f = file_of(from) + df[actual], r = rank_of(from) + dr[actual];
                           f >= 0 && f < FILE_NB && r >= 0 && r < RANK_NB;
                           f += df[actual], r += dr[actual], ++distance)
                          if (distance > minimum && (term.range <= 1 || distance <= term.range))
                              profile.destinations[c][from] |= make_square(File(f), Rank(r));
                  }
      CountedHopperProfiles.push_back(std::move(profile));
      return unsigned(CountedHopperProfiles.size() - 1);
  };
  SkipRayProfiles.clear();
  std::vector<RayPrefixPolicy> prefixPolicies;
  auto profile_index = [&](const SkipRay& term) {
      for (unsigned i = 0; i < SkipRayProfiles.size(); ++i)
          if (SkipRayProfiles[i].skip == term.skip && SkipRayProfiles[i].range == term.range
              && SkipRayProfiles[i].directions == term.directions && prefixPolicies[i] == term.policy) return i;
      SkipRayProfile profile{};
      profile.skip = term.skip; profile.range = term.range; profile.directions = term.directions;
      if (term.directions & 0xAA) profile.riders |= RIDER_BISHOP;
      if (term.directions & 0x11) profile.riders |= RIDER_ROOK_V;
      if (term.directions & 0x44) profile.riders |= RIDER_ROOK_H;
      constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
      for (Color c : {WHITE, BLACK})
          for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
              for (int d = 0; d < 8; ++d)
                  if (term.directions & (1 << d))
                  {
                      int actual = (d + (c == BLACK ? 4 : 0)) % 8;
                      unsigned distance = 1;
                      for (int f = file_of(from) + df[actual], r = rank_of(from) + dr[actual];
                           f >= 0 && f < FILE_NB && r >= 0 && r < RANK_NB;
                           f += df[actual], r += dr[actual], ++distance)
                      {
                          Square to = make_square(File(f), Rank(r));
                          if (distance <= term.skip)
                          {
                              if (term.policy == RayPrefixPolicy::Ignore) profile.ignored[c][from] |= to;
                          }
                          else if (!term.range || distance <= term.range) profile.destinations[c][from] |= to;
                      }
                  }
      SkipRayProfiles.push_back(std::move(profile));
      prefixPolicies.push_back(term.policy);
      return unsigned(SkipRayProfiles.size() - 1);
  };
  auto separate_intervals = [](const PieceInfo* pi, bool initial, MoveModality mode) {
      return std::any_of(pi->skipped[initial][mode].begin(), pi->skipped[initial][mode].end(),
                         [](const SkipRay& term) { return term.policy == RayPrefixPolicy::Block; });
  };
  for (PieceType pt = PAWN; pt <= KING; ++pt)
  {
      const PieceInfo* pi = pieceMap.find(pt)->second;
      CountedAttackProfiles[pt].clear();
      SkipAttackProfiles[pt].clear();
      SkipRayBase[pt].reset();
      for (bool initial : {false, true})
      {
          CountedMoveBase[initial][pt].reset();
          CountedMoveProfiles[initial][pt].clear();
          for (const auto& term : pi->counted[initial][MODALITY_QUIET])
              CountedMoveProfiles[initial][pt].push_back(counted_index(term));
          if (!CountedMoveProfiles[initial][pt].empty() || separate_intervals(pi, initial, MODALITY_QUIET))
              CountedMoveBase[initial][pt].reset(new SkipRayBaseAttacks{});
          SkipMoveProfiles[initial][pt].clear();
          for (const auto& term : pi->skipped[initial][MODALITY_QUIET])
              SkipMoveProfiles[initial][pt].push_back(profile_index(term));
      }
      for (const auto& term : pi->skipped[false][MODALITY_CAPTURE])
          SkipAttackProfiles[pt].push_back(profile_index(term));
      for (const auto& term : pi->counted[false][MODALITY_CAPTURE])
          CountedAttackProfiles[pt].push_back(counted_index(term));
      if (!SkipAttackProfiles[pt].empty() || !CountedAttackProfiles[pt].empty()) SkipRayBase[pt].reset(new SkipRayBaseAttacks{});

      // Detect rider types
      for (auto modality : {MODALITY_QUIET, MODALITY_CAPTURE})
      {
          for (bool initial : {false, true})
          {
              // We do not support initial captures
              if (modality == MODALITY_CAPTURE && initial)
                  continue;
              auto& riderTypes = modality == MODALITY_CAPTURE ? AttackRiderTypes[pt] : MoveRiderTypes[initial][pt];
              riderTypes = NO_RIDER;
              for (auto const& [d, limit] : pi->steps[initial][modality])
              {
                  if (limit && LameDabbabaDirections.find(d) != LameDabbabaDirections.end())
                      riderTypes |= RIDER_LAME_DABBABA;
                  if (limit && HorseDirections.find(d) != HorseDirections.end())
                      riderTypes |= RIDER_HORSE;
                  if (limit && ElephantDirections.find(d) != ElephantDirections.end())
                      riderTypes |= RIDER_ELEPHANT;
                  if (limit && JanggiElephantDirections.find(d) != JanggiElephantDirections.end())
                      riderTypes |= RIDER_JANGGI_ELEPHANT;
              }
              for (auto const& [d, limit] : pi->slider[initial][modality])
              {
                  if (BishopDirections.find(d) != BishopDirections.end())
                      riderTypes |= RIDER_BISHOP;
                  if (RookDirectionsH.find(d) != RookDirectionsH.end())
                      riderTypes |= RIDER_ROOK_H;
                  if (RookDirectionsV.find(d) != RookDirectionsV.end())
                      riderTypes |= RIDER_ROOK_V;
                  if (HorseDirections.find(d) != HorseDirections.end())
                      riderTypes |= RIDER_NIGHTRIDER;
              }
              if (!separate_intervals(pi, initial, modality))
                  for (const auto& term : pi->intervals[initial][modality])
                  {
                      if (term.directions & 0xAA) riderTypes |= RIDER_BISHOP;
                      if (term.directions & 0x11) riderTypes |= RIDER_ROOK_V;
                      if (term.directions & 0x44) riderTypes |= RIDER_ROOK_H;
                  }
              for (auto const& [d, limit] : pi->hopper[initial][modality])
              {
                  if (RookDirectionsH.find(d) != RookDirectionsH.end())
                      riderTypes |= limit == 1 ? RIDER_GRASSHOPPER_H : RIDER_CANNON_H;
                  if (RookDirectionsV.find(d) != RookDirectionsV.end())
                      riderTypes |= limit == 1 ? RIDER_GRASSHOPPER_V : RIDER_CANNON_V;
                  if (BishopDirections.find(d) != BishopDirections.end())
                      riderTypes |= limit == 1 ? RIDER_GRASSHOPPER_D : RIDER_CANNON_DIAG;
              }
              if (!(modality == MODALITY_CAPTURE ? SkipAttackProfiles[pt] : SkipMoveProfiles[initial][pt]).empty())
                  riderTypes |= RIDER_SKIP;
              // The existing counted dispatcher also keeps ordinary masks
              // separate from interval profiles in compound definitions.
              if (!(modality == MODALITY_CAPTURE ? CountedAttackProfiles[pt] : CountedMoveProfiles[initial][pt]).empty()
                  || separate_intervals(pi, initial, modality))
                  riderTypes |= RIDER_COUNTED;
          }
      }

      // Initialize move/attack bitboards
      for (Color c : { WHITE, BLACK })
      {
          for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
          {
              for (auto modality : {MODALITY_QUIET, MODALITY_CAPTURE})
              {
                  for (bool initial : {false, true})
                  {
                      // We do not support initial captures
                      if (modality == MODALITY_CAPTURE && initial)
                          continue;
                      auto& pseudo = modality == MODALITY_CAPTURE ? PseudoAttacks[c][pt][s] : PseudoMoves[initial][c][pt][s];
                      auto& leaper = modality == MODALITY_CAPTURE ? LeaperAttacks[c][pt][s] : LeaperMoves[initial][c][pt][s];
                      pseudo = 0;
                      leaper = 0;
                      if (pi->universal[initial][modality])
                          pseudo = leaper = AllSquares & ~square_bb(s);
                      for (auto const& [d, limit] : pi->steps[initial][modality])
                      {
                          pseudo |= safe_destination(s, c == WHITE ? d : -d);
                          if (!limit)
                              leaper |= safe_destination(s, c == WHITE ? d : -d);
                      }
                      for (const auto& step : pi->coordinate[initial][modality])
                      {
                          if (std::abs(step.file) > FILE_MAX || std::abs(step.rank) > RANK_MAX) continue;
                          int f = file_of(s) + (c == WHITE ? step.file : -step.file);
                          int r = rank_of(s) + (c == WHITE ? step.rank : -step.rank);
                          if (f >= 0 && f <= FILE_MAX && r >= 0 && r <= RANK_MAX)
                              pseudo |= leaper |= make_square(File(f), Rank(r));
                      }
                      pseudo |= sliding_attack<RIDER>(pi->slider[initial][modality], s, 0, c);
                      pseudo |= sliding_attack<HOPPER_RANGE>(pi->hopper[initial][modality], s, 0, c);
                      if (!separate_intervals(pi, initial, modality))
                          for (const auto& term : pi->intervals[initial][modality])
                          {
                              constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
                              for (int d = 0; d < 8; ++d)
                                  if (term.directions & (1 << d))
                                  {
                                      int direction = (d + (c == BLACK ? 4 : 0)) % 8;
                                      unsigned distance = 1;
                                      for (int f = file_of(s) + df[direction], r = rank_of(s) + dr[direction];
                                           f >= 0 && f < FILE_NB && r >= 0 && r < RANK_NB && distance <= term.maximum;
                                           f += df[direction], r += dr[direction], ++distance)
                                          if (distance >= term.minimum) pseudo |= make_square(File(f), Rank(r));
                                  }
                          }
                      if (modality == MODALITY_CAPTURE && SkipRayBase[pt])
                          SkipRayBase[pt]->squares[c][s] = pseudo;
                      if (modality == MODALITY_QUIET && CountedMoveBase[initial][pt])
                          CountedMoveBase[initial][pt]->squares[c][s] = pseudo;
                      const auto& profiles = modality == MODALITY_CAPTURE ? SkipAttackProfiles[pt] : SkipMoveProfiles[initial][pt];
                      for (unsigned index : profiles) pseudo |= SkipRayProfiles[index].destinations[c][s];
                      const auto& counted = modality == MODALITY_CAPTURE ? CountedAttackProfiles[pt] : CountedMoveProfiles[initial][pt];
                      for (unsigned index : counted) pseudo |= CountedHopperProfiles[index].destinations[c][s];
                  }
              }
          }
      }
  }
}


/// Bitboards::init() initializes various bitboard tables. It is called at
/// startup and relies on global objects to be already zero-initialized.

#ifdef FSF_VARIANT_STRIDE
void Bitboards::set_board_geometry(int files, int ranks) {
  assert(files >= MinGeometryDimension && ranks >= MinGeometryDimension && board_fits(files, ranks));
  FILE_NB = files;
  FILE_MAX = File(files - 1);
  RANK_NB = ranks;
  RANK_MAX = Rank(ranks - 1);
  SQ_MAX = Square(files * ranks - 1);
  for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
      SquareBB[s] = make_bitboard(s);
  NORTH = Direction(files);
  SOUTH = Direction(-files);
  NORTH_EAST = Direction(files + 1);
  NORTH_WEST = Direction(files - 1);
  SOUTH_EAST = Direction(1 - files);
  SOUTH_WEST = Direction(-1 - files);

#define FSF_REFRESH_MASK(name, expr) name = expr;
  FSF_GEOMETRY_MASKS(FSF_REFRESH_MASK)
#undef FSF_REFRESH_MASK
  for (int f = 0; f < 16; ++f)
      KingFlank[f] = make_king_flank(File(f));

  std::fill_n(LionValidPathMask, SQUARE_NB, 0);
  std::fill_n(LionDogValidPathMask, SQUARE_NB, 0);
  for (auto& row : LineBB)
      std::fill_n(row, SQUARE_NB, Bitboard(0));
  for (auto& row : BetweenBB)
      std::fill_n(row, SQUARE_NB, Bitboard(0));
  CountedRays.reset();
}
#endif

void Bitboards::init() {
#ifdef FSF_VARIANT_STRIDE
  set_rider_directions();
#endif
  const auto active_square_distance = [](Square a, Square b) {
      return std::max(std::abs(file_of(a) - file_of(b)), std::abs(rank_of(a) - rank_of(b)));
  };
#ifdef FSF_GENERIC_BB64
  const auto LionDirections = piece_compass();
#else
  const Direction LionDirections[] = {
      NORTH, NORTH_EAST, EAST, SOUTH_EAST, SOUTH, SOUTH_WEST, WEST, NORTH_WEST
  };
#endif
  const auto lion_destination = [&](Square from, int d, int steps = 1) {
#ifdef FSF_GENERIC_BB64
      return piece_destination(from, LionDirections[d], steps);
#else
      return from + steps * LionDirections[d];
#endif
  };

  if (std::getenv("FSF_INIT_TELEMETRY"))
      sync_cout << "info string Bitboards::init(): entered" << sync_endl;

  for (unsigned i = 0; i < (1 << 16); ++i)
      PopCnt16[i] = uint8_t(std::bitset<16>(i).count());

  for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
      SquareBB[s] = make_bitboard(s);

  for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
  {
      for (int first = 0; first < 8; ++first)
      {
          Square via = lion_destination(from, first);
          if (!is_ok(via) || active_square_distance(from, via) != 1)
              continue;

          for (int second = 0; second < 8; ++second)
          {
              int path = first * 8 + second;
              Square to = lion_destination(via, second);
              if (!is_ok(to) || active_square_distance(via, to) != 1 || active_square_distance(from, to) > 2)
                  continue;

              LionValidPathMask[from] |= 1ULL << path;
              LionVia[from][path] = via;
              LionTo[from][path] = to;
          }
      }
  }

  // Four Silverman routes per ray; no step followed by a two-square jump.
  constexpr int offsets[4][3] = {{1, 2, 3}, {1, 2, 1}, {2, 3, 3}, {2, 1, 1}};
  for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
      for (int d = 0; d < 8; ++d)
          for (int kind = 0; kind < 4; ++kind)
          {
              int path = d * 4 + kind;
              bool valid = true;
              for (int leg = 0; leg < lion_dog_legs(path); ++leg)
              {
                  Square to = lion_destination(from, d, offsets[kind][leg]);
                  if (!is_ok(to) || active_square_distance(from, to) != offsets[kind][leg]) valid = false;
                  LionDogSquares[from][path][leg] = to;
              }
              if (valid) LionDogValidPathMask[from] |= uint32_t(1) << path;
          }

  for (File f = FILE_A; f <= FILE_MAX; ++f)
      for (Rank r = RANK_1; r <= RANK_MAX; ++r)
          BoardSizeBB[f][r] = forward_file_bb(BLACK, make_square(f, r)) | SquareBB[make_square(f, r)] | (f > FILE_A ? BoardSizeBB[f - 1][r] : Bitboard(0));

  for (Square s1 = SQ_MIN; s1 <= SQ_MAX; ++s1)
      for (Square s2 = SQ_MIN; s2 <= SQ_MAX; ++s2)
              SquareDistance[s1][s2] = std::max(distance<File>(s1, s2), distance<Rank>(s1, s2));

  if (std::getenv("FSF_INIT_TELEMETRY"))
      sync_cout << "info string Bitboards::init(): init_magics begin" << sync_endl;

#ifdef BITBOARD_MULTIWORD
#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
  init_slider_pext();
#else
  if (std::getenv("FSF_INIT_TELEMETRY"))
      sync_cout << "info string Bitboards::init(): init 256-bit ray attack masks" << sync_endl;
  const std::map<RayIndex, Direction> rayDirections {
      { RAY_NORTH, NORTH }, { RAY_SOUTH, SOUTH }, { RAY_EAST, EAST }, { RAY_WEST, WEST },
      { RAY_NORTH_EAST, NORTH_EAST }, { RAY_SOUTH_WEST, SOUTH_WEST },
      { RAY_NORTH_WEST, NORTH_WEST }, { RAY_SOUTH_EAST, SOUTH_EAST }
  };
  for (const auto& [idx, d] : rayDirections)
      for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
          RayBB[idx][s] = sliding_attack<RIDER>({ { d, 0 } }, s, 0);
#endif
#elif defined(PRECOMPUTED_MAGICS)
  init_magics<RIDER>(RookTableH, RookMagicsH, RookDirectionsH, RookMagicHInit);
  init_magics<RIDER>(RookTableV, RookMagicsV, RookDirectionsV, RookMagicVInit);
  init_magics<RIDER>(BishopTable, BishopMagics, BishopDirections, BishopMagicInit);
  init_magics<HOPPER>(CannonTableH, CannonMagicsH, RookDirectionsH, CannonMagicHInit);
  init_magics<HOPPER>(CannonTableV, CannonMagicsV, RookDirectionsV, CannonMagicVInit);
  init_magics<LAME_LEAPER>(LameDabbabaTable, LameDabbabaMagics, LameDabbabaDirections, LameDabbabaMagicInit);
  init_magics<LAME_LEAPER>(HorseTable, HorseMagics, HorseDirections, HorseMagicInit);
  init_magics<LAME_LEAPER>(ElephantTable, ElephantMagics, ElephantDirections, ElephantMagicInit);
  init_magics<LAME_LEAPER>(JanggiElephantTable, JanggiElephantMagics, JanggiElephantDirections, JanggiElephantMagicInit);
  init_magics<HOPPER>(CannonDiagTable, CannonDiagMagics, BishopDirections, CannonDiagMagicInit);
  init_magics<RIDER>(NightriderTable, NightriderMagics, HorseDirections, NightriderMagicInit);
  init_magics<HOPPER>(GrasshopperTableH, GrasshopperMagicsH, GrasshopperDirectionsH, GrasshopperMagicHInit);
  init_magics<HOPPER>(GrasshopperTableV, GrasshopperMagicsV, GrasshopperDirectionsV, GrasshopperMagicVInit);
  init_magics<HOPPER>(GrasshopperTableD, GrasshopperMagicsD, GrasshopperDirectionsD, GrasshopperMagicDInit);
#else
#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
  init_slider_pext();
#else
  init_magics<RIDER>(RookTableH, RookMagicsH, RookDirectionsH);
  init_magics<RIDER>(RookTableV, RookMagicsV, RookDirectionsV);
  init_magics<RIDER>(BishopTable, BishopMagics, BishopDirections);
#endif
  init_magics<HOPPER>(CannonTableH, CannonMagicsH, RookDirectionsH);
  init_magics<HOPPER>(CannonTableV, CannonMagicsV, RookDirectionsV);
  init_magics<LAME_LEAPER>(LameDabbabaTable, LameDabbabaMagics, LameDabbabaDirections);
  init_magics<LAME_LEAPER>(HorseTable, HorseMagics, HorseDirections);
  init_magics<LAME_LEAPER>(ElephantTable, ElephantMagics, ElephantDirections);
  init_magics<LAME_LEAPER>(JanggiElephantTable, JanggiElephantMagics, JanggiElephantDirections);
  init_magics<HOPPER>(CannonDiagTable, CannonDiagMagics, BishopDirections);
  init_magics<RIDER>(NightriderTable, NightriderMagics, HorseDirections);
  init_magics<HOPPER>(GrasshopperTableH, GrasshopperMagicsH, GrasshopperDirectionsH);
  init_magics<HOPPER>(GrasshopperTableV, GrasshopperMagicsV, GrasshopperDirectionsV);
  init_magics<HOPPER>(GrasshopperTableD, GrasshopperMagicsD, GrasshopperDirectionsD);
#endif

  init_pieces();

  if (std::getenv("FSF_INIT_TELEMETRY"))
      sync_cout << "info string Bitboards::init(): init_pieces done" << sync_endl;

  for (Square s1 = SQ_MIN; s1 <= SQ_MAX; ++s1)
  {
#ifdef BITBOARD_MULTIWORD
      for (Square s2 = SQ_MIN; s2 <= SQ_MAX; ++s2)
      {
          int df = file_of(s2) - file_of(s1);
          int dr = rank_of(s2) - rank_of(s1);
          int stepFile = (df > 0) - (df < 0);
          int stepRank = (dr > 0) - (dr < 0);

          if (s1 != s2 && (df == 0 || dr == 0 || std::abs(df) == std::abs(dr)))
          {
              int step = stepRank * FILE_NB + stepFile;
              int s = s1;
              while (is_ok(Square(s - step)) && distance(Square(s), Square(s - step)) <= 2)
                  s -= step;
              for (; is_ok(Square(s)); s += step)
              {
                  LineBB[s1][s2] |= Square(s);
                  if (!is_ok(Square(s + step)) || distance(Square(s), Square(s + step)) > 2)
                      break;
              }

              for (s = s1 + step; s != s2; s += step)
                  BetweenBB[s1][s2] |= Square(s);
          }
          BetweenBB[s1][s2] |= s2;
      }
#else
      for (PieceType pt : { BISHOP, ROOK })
          for (Square s2 = SQ_MIN; s2 <= SQ_MAX; ++s2)
          {
              if (PseudoAttacks[WHITE][pt][s1] & s2)
              {
                  LineBB[s1][s2]    = (attacks_bb(WHITE, pt, s1, 0) & attacks_bb(WHITE, pt, s2, 0)) | s1 | s2;
                  BetweenBB[s1][s2] = (attacks_bb(WHITE, pt, s1, square_bb(s2)) & attacks_bb(WHITE, pt, s2, square_bb(s1)));
              }
              BetweenBB[s1][s2] |= s2;
          }
#endif
  }
}

namespace {

  // init_magics() computes all rook and bishop attacks at startup. Magic
  // bitboards are used to look up attacks of sliding pieces. As a reference see
  // www.chessprogramming.org/Magic_Bitboards. In particular, here we use the so
  // called "fancy" approach.

#if defined(FSF_VARIANT_STRIDE) && (!defined(BITBOARD_MULTIWORD) || defined(USE_PEXT))
  template <MovementType MT, typename Entry>
  void init_magics(std::vector<Bitboard>& table, Entry magics[], const std::map<Direction, int>& directions) {
    std::array<size_t, SQUARE_NB> offsets;
    size_t total = 0;
    for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
    {
        const Bitboard edges = ((Rank1BB | rank_bb(RANK_MAX)) & ~rank_bb(s))
                             | ((FileABB | file_bb(FILE_MAX)) & ~file_bb(s));
        auto& entry = magics[s];
        entry.mask = (MT == LAME_LEAPER ? lame_leaper_path(directions, s)
                       : sliding_attack<MT == HOPPER ? HOPPER_RANGE : MT>(directions, s, 0)) & ~edges;
        offsets[s] = total;
        total += size_t(1) << popcount(entry.mask);
    }

    // Size the table before assigning pointers into it.
    std::vector<Bitboard>(total).swap(table);
    for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
    {
        auto& entry = magics[s];
        entry.attacks = table.data() + offsets[s];
        Bitboard blockers = 0;
        do {
            entry.attacks[pext(blockers, entry.mask)] = MT == LAME_LEAPER
                ? lame_leaper_attack(directions, s, blockers)
                : sliding_attack<MT>(directions, s, blockers);
            blockers = (blockers - entry.mask) & entry.mask;
        } while (blockers);
    }
  }
#elif !defined(BITBOARD_MULTIWORD)
  template <MovementType MT, size_t TableSize>
#ifdef PRECOMPUTED_MAGICS
  void init_magics(Bitboard (&table)[TableSize], Magic magics[], std::map<Direction, int> directions, const Bitboard magicsInit[]) {
#else
  void init_magics(Bitboard (&table)[TableSize], Magic magics[], std::map<Direction, int> directions) {
#endif

    // Optimal PRNG seeds to pick the correct magics in the shortest time
#ifndef PRECOMPUTED_MAGICS
#ifdef LARGEBOARDS
    int seeds[][16] = { { 734, 10316, 55013, 32803, 12281, 15100,  16645, 255, 346, 89123, 734, 10316, 55013, 32803, 12281, 15100 },
                        { 734, 10316, 55013, 32803, 12281, 15100,  16645, 255, 346, 89123, 734, 10316, 55013, 32803, 12281, 15100 } };
#else
    int seeds[][16] = { { 8977, 44560, 54343, 38998,  5731, 95205, 104912, 17020,  8977, 44560, 54343, 38998,  5731, 95205, 104912, 17020 },
                        {  728, 10316, 55013, 32803, 12281, 15100,  16645,   255,   728, 10316, 55013, 32803, 12281, 15100,  16645,   255 } };
#endif
#endif

    const size_t scratchSize = size_t(1) << (BOARD_FILES + BOARD_RANKS - 4);
    Bitboard* occupancy = new Bitboard[scratchSize];
    Bitboard* reference = new Bitboard[scratchSize];
    Bitboard edges, b;
    int* epoch = new int[scratchSize]();
    int cnt = 0, size = 0;

    for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
    {
        // Board edges are not considered in the relevant occupancies
        edges = ((Rank1BB | rank_bb(RANK_MAX)) & ~rank_bb(s)) | ((FileABB | file_bb(FILE_MAX)) & ~file_bb(s));

        // Given a square 's', the mask is the bitboard of sliding attacks from
        // 's' computed on an empty board. The index must be big enough to contain
        // all the attacks for each possible subset of the mask and so is 2 power
        // the number of 1s of the mask. Hence we deduce the size of the shift to
        // apply to the 64 or 32 bits word to get the index.
        Magic& m = magics[s];
        // The mask for hoppers is unlimited distance, even if the hopper is limited distance (e.g., grasshopper)
        m.mask  = (MT == LAME_LEAPER ? lame_leaper_path(directions, s) : sliding_attack<MT == HOPPER ? HOPPER_RANGE : MT>(directions, s, 0)) & ~edges;
#ifdef LARGEBOARDS
        m.shift = 128 - popcount(m.mask);
#else
        m.shift = (Is64Bit ? 64 : 32) - popcount(m.mask);
#endif

        // Set the offset for the attacks table of the square. We have individual
        // table sizes for each square with "Fancy Magic Bitboards".
        const size_t offset = s == SQ_MIN ? 0 : size_t(magics[s - 1].attacks - table) + size;
        const size_t entries = size_t(1) << popcount(m.mask);
        if (offset > TableSize || entries > TableSize - offset)
        {
            std::cerr << "Attack table capacity exceeded for file stride " << FILE_NB << std::endl;
            std::abort();
        }
        m.attacks = table + offset;

        // Use Carry-Rippler trick to enumerate all subsets of masks[s] and
        // store the corresponding sliding attack bitboard in reference[].
        b = size = 0;
        do {
            occupancy[size] = b;
            reference[size] = MT == LAME_LEAPER ? lame_leaper_attack(directions, s, b) : sliding_attack<MT>(directions, s, b);

            if (HasPext)
                m.attacks[pext(b, m.mask)] = reference[size];

            size++;
            b = (b - m.mask) & m.mask;
        } while (b);

        if (HasPext)
            continue;

#ifndef PRECOMPUTED_MAGICS
        PRNG rng(seeds[Is64Bit][rank_of(s)]);
#endif

        // Find a magic for square 's' picking up an (almost) random number
        // until we find the one that passes the verification test.
        for (int i = 0; i < size; )
        {
            for (m.magic = 0; popcount((m.magic * m.mask) >> (SQUARE_NB - FILE_NB)) < FILE_NB - 2; )
            {
#ifdef LARGEBOARDS
#ifdef PRECOMPUTED_MAGICS
                m.magic = magicsInit[s];
#else
                m.magic = (rng.sparse_rand<Bitboard>() << 64) ^ rng.sparse_rand<Bitboard>();
#endif
#else
                m.magic = rng.sparse_rand<Bitboard>();
#endif
            }

            // A good magic must map every possible occupancy to an index that
            // looks up the correct sliding attack in the attacks[s] database.
            // Note that we build up the database for square 's' as a side
            // effect of verifying the magic. Keep track of the attempt count
            // and save it in epoch[], little speed-up trick to avoid resetting
            // m.attacks[] after every failed attempt.
            for (++cnt, i = 0; i < size; ++i)
            {
                unsigned idx = m.index(occupancy[i]);

                if (epoch[idx] < cnt)
                {
                    epoch[idx] = cnt;
                    m.attacks[idx] = reference[i];
                }
                else if (m.attacks[idx] != reference[i])
                    break;
            }
        }
    }

    delete[] occupancy;
    delete[] reference;
    delete[] epoch;
  }
#endif
}

} // namespace Stockfish
