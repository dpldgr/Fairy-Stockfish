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

#ifndef BITBOARD_H_INCLUDED
#define BITBOARD_H_INCLUDED

#include <string>
#include <vector>

#include "types.h"

namespace Stockfish {

namespace Bitbases {

void init();
bool probe(Square wksq, Square wpsq, Square bksq, Color us);

} // namespace Stockfish::Bitbases

namespace Bitboards {

void init_pieces();
#ifdef FSF_VARIANT_STRIDE
void set_board_geometry(int files, int ranks);
#endif
void init();
std::string pretty(Bitboard b);

} // namespace Stockfish::Bitboards

constexpr Bitboard square_bit(int s) {
  return s >= 0 && s < SQUARE_NB ? Bitboard(1) << s : Bitboard(0);
}

constexpr Bitboard make_board_mask(int files, int ranks) {
  Bitboard b = 0;
  for (int r = 0; r < ranks; ++r)
      for (int f = 0; f < files; ++f)
          b = b | square_bit(r * files + f);
  return b;
}

GEOMETRY_CONSTEXPR Bitboard make_file_mask(int file) {
#ifdef FSF_VARIANT_STRIDE
  if (file >= FILE_NB) return 0;
#endif
  Bitboard b = 0;
  for (int r = 0; r < RANK_NB; ++r)
      b = b | square_bit(r * FILE_NB + file);
  return b;
}

GEOMETRY_CONSTEXPR Bitboard make_dark_squares() {
  Bitboard b = 0;
  for (int r = 0; r < RANK_NB; ++r)
      for (int f = 0; f < FILE_NB; ++f)
          if ((r + f) & 1)
              b = b | square_bit(r * FILE_NB + f);
  return b;
}


GEOMETRY_CONSTEXPR Bitboard make_rank_mask(int rank) {
#ifdef FSF_VARIANT_STRIDE
  if (rank >= RANK_NB) return 0;
#endif
  Bitboard b = 0;
  for (int f = 0; f < FILE_NB; ++f)
      b = b | square_bit(rank * FILE_NB + f);
  return b;
}

#define FSF_GEOMETRY_MASKS(X) \
  X(AllSquares, make_board_mask(FILE_NB, RANK_NB)) \
  X(DarkSquares, make_dark_squares()) \
  X(FileABB, make_file_mask(FILE_A)) \
  X(FileBBB, make_file_mask(FILE_B)) \
  X(FileCBB, make_file_mask(FILE_C)) \
  X(FileDBB, make_file_mask(FILE_D)) \
  X(FileEBB, make_file_mask(FILE_E)) \
  X(FileFBB, make_file_mask(FILE_F)) \
  X(FileGBB, make_file_mask(FILE_G)) \
  X(FileHBB, make_file_mask(FILE_H)) \
  X(FileIBB, make_file_mask(FILE_I)) \
  X(FileJBB, make_file_mask(FILE_J)) \
  X(FileKBB, make_file_mask(FILE_K)) \
  X(FileLBB, make_file_mask(FILE_L)) \
  X(FileMBB, make_file_mask(FILE_M)) \
  X(FileNBB, make_file_mask(FILE_N)) \
  X(FileOBB, make_file_mask(FILE_O)) \
  X(FilePBB, make_file_mask(FILE_P)) \
  X(Rank1BB, make_rank_mask(RANK_1)) \
  X(Rank2BB, make_rank_mask(RANK_2)) \
  X(Rank3BB, make_rank_mask(RANK_3)) \
  X(Rank4BB, make_rank_mask(RANK_4)) \
  X(Rank5BB, make_rank_mask(RANK_5)) \
  X(Rank6BB, make_rank_mask(RANK_6)) \
  X(Rank7BB, make_rank_mask(RANK_7)) \
  X(Rank8BB, make_rank_mask(RANK_8)) \
  X(Rank9BB, make_rank_mask(RANK_9)) \
  X(Rank10BB, make_rank_mask(RANK_10)) \
  X(Rank11BB, make_rank_mask(RANK_11)) \
  X(Rank12BB, make_rank_mask(RANK_12)) \
  X(Rank13BB, make_rank_mask(RANK_13)) \
  X(Rank14BB, make_rank_mask(RANK_14)) \
  X(Rank15BB, make_rank_mask(RANK_15)) \
  X(Rank16BB, make_rank_mask(RANK_16)) \
  X(QueenSide, FileABB | FileBBB | FileCBB | FileDBB) \
  X(CenterFiles, FileCBB | FileDBB | FileEBB | FileFBB) \
  X(KingSide, FileEBB | FileFBB | FileGBB | FileHBB) \
  X(Center, (FileDBB | FileEBB) & (Rank4BB | Rank5BB))
#ifdef FSF_VARIANT_STRIDE
#define FSF_MASK(name, expr) inline Bitboard name = expr;
#else
#define FSF_MASK(name, expr) constexpr Bitboard name = expr;
#endif
FSF_GEOMETRY_MASKS(FSF_MASK)
#undef FSF_MASK

GEOMETRY_CONSTEXPR Bitboard make_king_flank(File f) {
  return f == FILE_A ? QueenSide ^ FileDBB
       : f <= FILE_C ? QueenSide
       : f <= FILE_E ? CenterFiles
       : f <= FILE_H ? KingSide
                     : KingSide ^ FileEBB;
}

#ifdef FSF_VARIANT_STRIDE
inline
#else
constexpr
#endif
Bitboard KingFlank[16] = {
  make_king_flank(FILE_A), make_king_flank(FILE_B), make_king_flank(FILE_C), make_king_flank(FILE_D),
  make_king_flank(FILE_E), make_king_flank(FILE_F), make_king_flank(FILE_G), make_king_flank(FILE_H),
  make_king_flank(FILE_I), make_king_flank(FILE_J), make_king_flank(FILE_K), make_king_flank(FILE_L),
  make_king_flank(FILE_M), make_king_flank(FILE_N), make_king_flank(FILE_O), make_king_flank(FILE_P)
};

extern uint8_t PopCnt16[1 << 16];
extern uint8_t SquareDistance[SQUARE_NB][SQUARE_NB];

extern Bitboard SquareBB[SQUARE_NB];
extern Bitboard BetweenBB[SQUARE_NB][SQUARE_NB];
extern Bitboard LineBB[SQUARE_NB][SQUARE_NB];
extern Bitboard PseudoAttacks[COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
extern Bitboard PseudoMoves[2][COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
extern Bitboard LeaperAttacks[COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
extern Bitboard LeaperMoves[2][COLOR_NB][PIECE_TYPE_NB][SQUARE_NB];
extern Bitboard SquareBB[SQUARE_NB];
extern uint64_t LionValidPathMask[SQUARE_NB];
extern Square LionVia[SQUARE_NB][64];
extern Square LionTo[SQUARE_NB][64];
extern Square LionDogSquares[SQUARE_NB][32][3];
extern uint32_t LionDogValidPathMask[SQUARE_NB];
constexpr int lion_dog_legs(int path) { return path % 4 < 2 ? 3 : 2; }
// Both Lion masks use N, NE, E, SE, S, SW, W, NW, relative to White.
constexpr int lion_dog_shared_path(int direction, int kind) {
  return direction * 8 + (kind == 0 ? direction : (direction + 4) % 8);
}
extern Bitboard BoardSizeBB[BOARD_FILES][BOARD_RANKS];
extern RiderType AttackRiderTypes[PIECE_TYPE_NB];
extern RiderType MoveRiderTypes[2][PIECE_TYPE_NB];

struct SkipRayProfile {
  unsigned skip, range;
  uint8_t directions;
  RiderType riders;
  Bitboard ignored[COLOR_NB][SQUARE_NB];
  Bitboard destinations[COLOR_NB][SQUARE_NB];
};
extern std::vector<SkipRayProfile> SkipRayProfiles;
extern std::vector<unsigned> SkipAttackProfiles[PIECE_TYPE_NB];
extern std::vector<unsigned> SkipMoveProfiles[2][PIECE_TYPE_NB];
struct CountedHopperProfile {
  uint64_t counts;
  unsigned range;
  uint8_t directions;
  RiderType riders = NO_RIDER;
  Bitboard destinations[COLOR_NB][SQUARE_NB];
};
extern std::vector<CountedHopperProfile> CountedHopperProfiles;
extern std::vector<unsigned> CountedAttackProfiles[PIECE_TYPE_NB];
extern std::vector<unsigned> CountedMoveProfiles[2][PIECE_TYPE_NB];
Bitboard counted_hopper_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                               Bitboard walls, bool quiet = false, bool initial = false);
Bitboard counted_hopper_potential(Color c, PieceType pt, Square from, Bitboard walls,
                                 bool initial = false);
Bitboard counted_piece_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                               Bitboard walls, bool quiet = false, bool initial = false);
Bitboard skip_ray_attacks(Color c, PieceType pt, Square from, Bitboard occupied,
                         Bitboard walls, bool quiet = false, bool initial = false);
Bitboard regular_pseudo_attacks(Color c, PieceType pt, Square from);
Bitboard regular_attacks_bb(Color c, PieceType pt, Square from, Bitboard occupied);
Bitboard skip_checking_squares(Color c, PieceType pt, Square target, Bitboard occupied, Bitboard walls);

#if defined(LARGEBOARDS) || defined(BITBOARD_MULTIWORD)
int popcount(Bitboard b); // required for multiword pext
#endif

/// Magic holds all magic bitboards relevant data for a single square
struct Magic {
  Bitboard  mask;
  Bitboard  magic;
  Bitboard* attacks;
  unsigned  shift;

  // Compute the attack's index using the 'magic bitboards' approach
  unsigned index(Bitboard occupied) const {

#ifdef FSF_GENERIC_BB64
    // Runtime tables use blocker extraction. Non-BMI2 builds extract in software.
    return unsigned(pext(occupied, mask));
#else
    if (HasPext)
        return unsigned(pext(occupied, mask));

#ifdef BITBOARD_MULTIWORD
    assert(false);
    return 0;
#elif defined(LARGEBOARDS)
    return unsigned(((occupied & mask) * magic) >> shift);
#else
    if (Is64Bit)
        return unsigned(((occupied & mask) * magic) >> shift);
#endif

    unsigned lo = unsigned(occupied) & unsigned(mask);
    unsigned hi = unsigned(occupied >> 32) & unsigned(mask >> 32);
    return (lo * unsigned(magic) ^ hi * unsigned(magic >> 32)) >> shift;
#endif
  }
};

extern Magic RookMagicsH[SQUARE_NB];
extern Magic RookMagicsV[SQUARE_NB];
extern Magic BishopMagics[SQUARE_NB];
extern Magic CannonMagicsH[SQUARE_NB];
extern Magic CannonMagicsV[SQUARE_NB];
extern Magic LameDabbabaMagics[SQUARE_NB];
extern Magic HorseMagics[SQUARE_NB];
extern Magic ElephantMagics[SQUARE_NB];
extern Magic JanggiElephantMagics[SQUARE_NB];
extern Magic CannonDiagMagics[SQUARE_NB];
extern Magic NightriderMagics[SQUARE_NB];
extern Magic GrasshopperMagicsH[SQUARE_NB];
extern Magic GrasshopperMagicsV[SQUARE_NB];
extern Magic GrasshopperMagicsD[SQUARE_NB];

extern Magic* magics[];


constexpr Bitboard invalid_bitboard_literal() {
#if defined(__GNUC__) || defined(__clang__)
  __builtin_unreachable();
#endif
  return Bitboard(0);
}


GEOMETRY_CONSTEXPR Bitboard bb_literal_square(std::string_view token) {
  size_t split = 0;

  while (split < token.size() && is_square_literal_file_char(token[split]))
      ++split;

  int f = file_index_from_string(token.substr(0, split));
  int r = rank_index_from_string(token.substr(split));

  return f >= FILE_A && f <= FILE_MAX && r >= RANK_1 && r <= RANK_MAX
       ? Bitboard(1) << SQ(File(f), Rank(r))
       : invalid_bitboard_literal();
}

GEOMETRY_CONSTEXPR Bitboard bb_literal_file(std::string_view token) {
  int f = file_index_from_string(token);

  return f >= FILE_A && f <= FILE_MAX ? make_file_mask(f) : invalid_bitboard_literal();
}

GEOMETRY_CONSTEXPR Bitboard bb_literal_rank(std::string_view token) {
  int r = rank_index_from_string(token);

  return r >= RANK_1 && r <= RANK_MAX ? make_rank_mask(r) : invalid_bitboard_literal();
}

GEOMETRY_CONSTEXPR Bitboard bb_literal_token(std::string_view token) {
  return token.empty() ? invalid_bitboard_literal()
       : token == "*" ? AllSquares
       : token.back() == '*' ? bb_literal_file(token.substr(0, token.size() - 1))
       : token.front() == '*' ? bb_literal_rank(token.substr(1))
       : bb_literal_square(token);
}

GEOMETRY_CONSTEXPR Bitboard bb_literal(std::string_view s) {
  Bitboard b = 0;
  size_t pos = 0;

  while (pos < s.size())
  {
      while (pos < s.size() && s[pos] == ' ')
          ++pos;

      if (pos == s.size())
          break;

      size_t end = pos;
      while (end < s.size() && s[end] != ' ')
          ++end;

      std::string_view token = s.substr(pos, end - pos);
      bool remove = token.front() == '-';

      if (remove)
          token.remove_prefix(1);

      Bitboard mask = bb_literal_token(token);
      b = remove ? b & ~mask : b | mask;
      pos = end;
  }

  return b;
}

GEOMETRY_CONSTEXPR Bitboard operator"" _bb(const char* s, size_t n) {
  return bb_literal(std::string_view(s, n));
}

constexpr Bitboard make_bitboard() { return 0; }

template<typename ...Squares>
constexpr Bitboard make_bitboard(Square s, Squares... squares) {
  return (Bitboard(1) << s) | make_bitboard(squares...);
}

#ifndef FSF_VARIANT_STRIDE
static_assert("a1"_bb == make_bitboard(SQ(FILE_A, RANK_1)), "bitboard literal failed for square a1");
static_assert("a*"_bb == make_file_mask(FILE_A), "bitboard literal failed for file a");
static_assert("*1"_bb == make_rank_mask(RANK_1), "bitboard literal failed for rank 1");
static_assert("a* h* *1 *8"_bb == (make_file_mask(FILE_A) | make_file_mask(FILE_H) | make_rank_mask(RANK_1) | make_rank_mask(RANK_8)), "bitboard literal failed for edge mask");
static_assert("* -*8"_bb == (AllSquares & ~make_rank_mask(RANK_8)), "bitboard literal failed for subtraction");
#if BOARD_FILES > 29 && BOARD_RANKS > 11
static_assert("ad12"_bb == make_bitboard(SQ(FILE_AD, RANK_12)), "bitboard literal failed for square ad12");
static_assert("ad* *12"_bb == (make_file_mask(FILE_AD) | make_rank_mask(RANK_12)), "bitboard literal failed for extended file/rank mask");
#endif

#endif

inline Bitboard square_bb(Square s) {
  assert(is_ok(s));
  return SquareBB[s];
}


/// Overloads of bitwise operators between a Bitboard and a Square for testing
/// whether a given bit is set in a bitboard, and for setting and clearing bits.

inline Bitboard  operator&( Bitboard  b, Square s) { return b &  square_bb(s); }
inline Bitboard  operator|( Bitboard  b, Square s) { return b |  square_bb(s); }
inline Bitboard  operator^( Bitboard  b, Square s) { return b ^  square_bb(s); }
inline Bitboard& operator|=(Bitboard& b, Square s) { return b |= square_bb(s); }
inline Bitboard& operator^=(Bitboard& b, Square s) { return b ^= square_bb(s); }

inline Bitboard  operator-( Bitboard  b, Square s) { return b & ~square_bb(s); }
inline Bitboard& operator-=(Bitboard& b, Square s) { return b &= ~square_bb(s); }

inline Bitboard  operator&(Square s, Bitboard b) { return b & s; }
inline Bitboard  operator|(Square s, Bitboard b) { return b | s; }
inline Bitboard  operator^(Square s, Bitboard b) { return b ^ s; }

inline Bitboard  operator|(Square s1, Square s2) { return square_bb(s1) | s2; }

constexpr bool more_than_one(Bitboard b) {
  return b & (b - 1);
}


inline Bitboard undo_move_board(Bitboard b, Move m) {
  return (from_sq(m) != SQ_NONE && (b & to_sq(m))) ? (b ^ to_sq(m)) | from_sq(m) : b;
}

/// board_size_bb() returns a bitboard representing all the squares
/// on a board with given size.

inline Bitboard board_size_bb(File f, Rank r) {
  return BoardSizeBB[f][r];
}

GEOMETRY_CONSTEXPR bool opposite_colors(Square s1, Square s2) {
  return (file_of(s1) + rank_of(s1) + file_of(s2) + rank_of(s2)) & 1;
}


/// rank_bb() and file_bb() return a bitboard representing all the squares on
/// the given file or rank.

GEOMETRY_CONSTEXPR Bitboard rank_bb(Rank r) {
#ifdef FSF_GENERIC_BB64
  if (r < RANK_1 || r > RANK_MAX)
      return 0;
#endif
  return Rank1BB << (FILE_NB * r);
}

GEOMETRY_CONSTEXPR Bitboard rank_bb(Square s) {
  return rank_bb(rank_of(s));
}

GEOMETRY_CONSTEXPR Bitboard file_bb(File f) {
#ifdef FSF_GENERIC_BB64
  if (f < FILE_A || f > FILE_MAX)
      return 0;
#endif
  return FileABB << f;
}

GEOMETRY_CONSTEXPR Bitboard file_bb(Square s) {
  return file_bb(file_of(s));
}


/// shift() moves a bitboard one or two steps as specified by the direction D

template<int Ranks, int Files = 0>
GEOMETRY_CONSTEXPR Bitboard shift_step(Bitboard b) {
  if constexpr (Files > 0)
      b &= ~file_bb(FILE_MAX);
  else if constexpr (Files < 0)
      b &= ~FileABB;
  if constexpr (Ranks > 0)
      return b << (Ranks * FILE_NB + Files);
  else if constexpr (Ranks < 0)
      return b >> (-Ranks * FILE_NB - Files);
  else if constexpr (Files > 0)
      return b << Files;
  else
      return b >> -Files;
}


/// shift() moves a bitboard one step along direction D (mainly for pawns)

GEOMETRY_CONSTEXPR Bitboard shift(Direction D, Bitboard b) {
  return  D == NORTH      ?  b                       << NORTH      : D == SOUTH      ?  b             >> NORTH
        : D == NORTH+NORTH?  b                       <<(2 * NORTH) : D == SOUTH+SOUTH?  b             >> (2 * NORTH)
        : D == EAST       ? (b & ~file_bb(FILE_MAX)) << EAST       : D == WEST       ? (b & ~FileABB) >> EAST
        : D == NORTH_EAST ? (b & ~file_bb(FILE_MAX)) << NORTH_EAST : D == NORTH_WEST ? (b & ~FileABB) << NORTH_WEST
        : D == SOUTH_EAST ? (b & ~file_bb(FILE_MAX)) >> NORTH_WEST : D == SOUTH_WEST ? (b & ~FileABB) >> NORTH_EAST
        : Bitboard(0);
}


/// pawn_attacks_bb() returns the squares attacked by pawns of the given color
/// from the squares in the given bitboard.

template<Color C>
GEOMETRY_CONSTEXPR Bitboard pawn_attacks_bb(Bitboard b) {
  return C == WHITE ? shift_step<1, -1>(b) | shift_step<1, 1>(b)
                    : shift_step<-1, -1>(b) | shift_step<-1, 1>(b);
}

inline Bitboard pawn_attacks_bb(Color c, Square s) {

  assert(is_ok(s));
  return PseudoAttacks[c][PAWN][s];
}


/// pawn_double_attacks_bb() returns the squares doubly attacked by pawns of the
/// given color from the squares in the given bitboard.

template<Color C>
GEOMETRY_CONSTEXPR Bitboard pawn_double_attacks_bb(Bitboard b) {
  return C == WHITE ? shift_step<1, -1>(b) & shift_step<1, 1>(b)
                    : shift_step<-1, -1>(b) & shift_step<-1, 1>(b);
}


/// adjacent_files_bb() returns a bitboard representing all the squares on the
/// adjacent files of a given square.

GEOMETRY_CONSTEXPR Bitboard adjacent_files_bb(Square s) {
  return shift_step<0, 1>(file_bb(s)) | shift_step<0, -1>(file_bb(s));
}


/// line_bb() returns a bitboard representing an entire line (from board edge
/// to board edge) that intersects the two given squares. If the given squares
/// are not on a same file/rank/diagonal, the function returns 0. For instance,
/// line_bb(SQ(FILE_C, RANK_4), SQ(FILE_F, RANK_7)) will return a bitboard with the A2-G8 diagonal.

inline Bitboard line_bb(Square s1, Square s2) {

  assert(is_ok(s1) && is_ok(s2));

  return LineBB[s1][s2];
}


/// between_bb(s1, s2) returns a bitboard representing the squares in the semi-open
/// segment between the squares s1 and s2 (excluding s1 but including s2). If the
/// given squares are not on a same file/rank/diagonal, it returns s2. For instance,
/// between_bb(SQ(FILE_C, RANK_4), SQ(FILE_F, RANK_7)) will return a bitboard with squares D5, E6 and F7, but
/// between_bb(SQ(FILE_E, RANK_6), SQ(FILE_F, RANK_8)) will return a bitboard with the square F8. This trick
/// allows to generate non-king evasion moves faster: the defending piece must either
/// interpose itself to cover the check or capture the checking piece.

inline Bitboard between_bb(Square s1, Square s2) {

  assert(is_ok(s1) && is_ok(s2));

  return BetweenBB[s1][s2];
}

inline Bitboard between_bb(Square s1, Square s2, PieceType pt) {
  if (pt == HORSE)
      return PseudoAttacks[WHITE][WAZIR][s2] & PseudoAttacks[WHITE][FERS][s1];
  else if (pt == JANGGI_ELEPHANT)
      return  (PseudoAttacks[WHITE][WAZIR][s2] & PseudoAttacks[WHITE][ALFIL][s1])
            | (PseudoAttacks[WHITE][KNIGHT][s2] & PseudoAttacks[WHITE][FERS][s1]);
  else
      return between_bb(s1, s2);
}


/// forward_ranks_bb() returns a bitboard representing the squares on the ranks in
/// front of the given one, from the point of view of the given color. For instance,
/// forward_ranks_bb(BLACK, SQ(FILE_D, RANK_3)) will return the 16 squares on ranks 1 and 2.

GEOMETRY_CONSTEXPR Bitboard forward_ranks_bb(Color c, Square s) {
  return c == WHITE ? (AllSquares ^ Rank1BB) << FILE_NB * relative_rank(WHITE, s, RANK_MAX)
                    : (AllSquares ^ rank_bb(RANK_MAX)) >> FILE_NB * relative_rank(BLACK, s, RANK_MAX);
}

GEOMETRY_CONSTEXPR Bitboard forward_ranks_bb(Color c, Rank r) {
  return c == WHITE ? (AllSquares ^ Rank1BB) << FILE_NB * (r - RANK_1)
                    : (AllSquares ^ rank_bb(RANK_MAX)) >> FILE_NB * (RANK_MAX - r);
}


/// zone_bb() returns a bitboard representing the squares on all the ranks
/// in front of and on the given relative rank, from the point of view of the given color.
/// For instance, zone_bb(BLACK, RANK_7) will return the 16 squares on ranks 1 and 2.

inline Bitboard zone_bb(Color c, Rank r, Rank maxRank) {
  return forward_ranks_bb(c, relative_rank(c, r, maxRank)) | rank_bb(relative_rank(c, r, maxRank));
}


/// forward_file_bb() returns a bitboard representing all the squares along the
/// line in front of the given one, from the point of view of the given color.

GEOMETRY_CONSTEXPR Bitboard forward_file_bb(Color c, Square s) {
  return forward_ranks_bb(c, s) & file_bb(s);
}


/// pawn_attack_span() returns a bitboard representing all the squares that can
/// be attacked by a pawn of the given color when it moves along its file, starting
/// from the given square.

GEOMETRY_CONSTEXPR Bitboard pawn_attack_span(Color c, Square s) {
  return forward_ranks_bb(c, s) & adjacent_files_bb(s);
}


/// passed_pawn_span() returns a bitboard which can be used to test if a pawn of
/// the given color and on the given square is a passed pawn.

GEOMETRY_CONSTEXPR Bitboard passed_pawn_span(Color c, Square s) {
  return pawn_attack_span(c, s) | forward_file_bb(c, s);
}


/// aligned() returns true if the squares s1, s2 and s3 are aligned either on a
/// straight or on a diagonal line.

inline bool aligned(Square s1, Square s2, Square s3) {
  return line_bb(s1, s2) & s3;
}


/// distance() functions return the distance between x and y, defined as the
/// number of steps for a king in x to reach y.

template<typename T1 = Square> inline int distance(Square x, Square y);
template<> inline int distance<File>(Square x, Square y) { return std::abs(file_of(x) - file_of(y)); }
template<> inline int distance<Rank>(Square x, Square y) { return std::abs(rank_of(x) - rank_of(y)); }
template<> inline int distance<Square>(Square x, Square y) { return SquareDistance[x][y]; }

inline int edge_distance(File f, File maxFile = FILE_H) { return std::min(f, File(maxFile - f)); }
inline int edge_distance(Rank r, Rank maxRank = RANK_8) { return std::min(r, Rank(maxRank - r)); }


#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
Bitboard slider_pext_attacks(RiderType r, Square s, Bitboard occupied);
#endif

template<RiderType R>
inline Bitboard rider_attacks_bb(Square s, Bitboard occupied) {

#ifdef BITBOARD_MULTIWORD
  extern Bitboard rider_attacks_bb_256(RiderType r, Square s, Bitboard occupied);
  return rider_attacks_bb_256(R, s, occupied);
#else
  static_assert(R != NO_RIDER && !(R & (R - 1))); // exactly one bit
#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
  if constexpr (R == RIDER_BISHOP || R == RIDER_ROOK_H || R == RIDER_ROOK_V)
      return slider_pext_attacks(R, s, occupied);
#endif
  const Magic& m =  R == RIDER_ROOK_H ? RookMagicsH[s]
                  : R == RIDER_ROOK_V ? RookMagicsV[s]
                  : R == RIDER_CANNON_H ? CannonMagicsH[s]
                  : R == RIDER_CANNON_V ? CannonMagicsV[s]
                  : R == RIDER_LAME_DABBABA ? LameDabbabaMagics[s]
                  : R == RIDER_HORSE ? HorseMagics[s]
                  : R == RIDER_ELEPHANT ? ElephantMagics[s]
                  : R == RIDER_JANGGI_ELEPHANT ? JanggiElephantMagics[s]
                  : R == RIDER_CANNON_DIAG ? CannonDiagMagics[s]
                  : R == RIDER_NIGHTRIDER ? NightriderMagics[s]
                  : R == RIDER_GRASSHOPPER_H ? GrasshopperMagicsH[s]
                  : R == RIDER_GRASSHOPPER_V ? GrasshopperMagicsV[s]
                  : R == RIDER_GRASSHOPPER_D ? GrasshopperMagicsD[s]
                  : BishopMagics[s];
  return m.attacks[m.index(occupied)];
#endif
}

inline Square lsb(Bitboard b);

inline Bitboard rider_attacks_bb(RiderType R, Square s, Bitboard occupied) {

  assert(R != NO_RIDER && !(R & (R - 1))); // exactly one bit
#ifdef BITBOARD_MULTIWORD
  extern Bitboard rider_attacks_bb_256(RiderType R, Square s, Bitboard occupied);
  return rider_attacks_bb_256(R, s, occupied);
#else
#if defined(FSF_VARIANT_STRIDE) && defined(USE_PEXT)
  if (R & (RIDER_BISHOP | RIDER_ROOK_H | RIDER_ROOK_V))
      return slider_pext_attacks(R, s, occupied);
#endif
  const Magic& m = magics[lsb(R)][s]; // re-use Bitboard lsb for riders
  return m.attacks[m.index(occupied)];
#endif
}


/// attacks_bb(Square) returns the pseudo attacks of the give piece type
/// assuming an empty board.

template<PieceType Pt>
inline Bitboard attacks_bb(Square s) {

  assert((Pt != PAWN) && (is_ok(s)));

  return PseudoAttacks[WHITE][Pt == KING_TYPE_TAG ? KING : Pt][s];
}


/// attacks_bb(Square, Bitboard) returns the attacks by the given piece
/// assuming the board is occupied according to the passed Bitboard.
/// Sliding piece attacks do not continue passed an occupied square.

template<PieceType Pt>
inline Bitboard attacks_bb(Square s, Bitboard occupied) {

  assert((Pt != PAWN) && (is_ok(s)));

  switch (Pt)
  {
  case BISHOP: return rider_attacks_bb<RIDER_BISHOP>(s, occupied);
  case ROOK  : return rider_attacks_bb<RIDER_ROOK_H>(s, occupied) | rider_attacks_bb<RIDER_ROOK_V>(s, occupied);
  case QUEEN : return attacks_bb<BISHOP>(s, occupied) | attacks_bb<ROOK>(s, occupied);
  default    : return PseudoAttacks[WHITE][Pt == KING_TYPE_TAG ? KING : Pt][s];
  }
}

/// pop_rider() finds and clears a rider in a (hybrid) rider type

inline RiderType pop_rider(RiderType* r) {
  assert(*r);
  const RiderType r2 = *r & ~(*r - 1);
  *r &= *r - 1;
  return r2;
}

inline Bitboard attacks_bb(Color c, PieceType pt, Square s, Bitboard occupied, Bitboard walls = 0) {
  Bitboard b = LeaperAttacks[c][pt][s];
  RiderType r = AttackRiderTypes[pt];
  if (r & SPECIAL_RIDERS)
  {
      if (r & RIDER_COUNTED) return counted_piece_attacks(c, pt, s, occupied, walls);
      if (r & RIDER_SKIP) b |= skip_ray_attacks(c, pt, s, occupied, walls);
      r &= ~SPECIAL_RIDERS;
  }
  while (r)
      b |= rider_attacks_bb(pop_rider(&r), s, occupied);
  return b & PseudoAttacks[c][pt][s];
}


template <bool Initial=false>
inline Bitboard moves_bb(Color c, PieceType pt, Square s, Bitboard occupied, Bitboard walls = 0) {
  Bitboard b = LeaperMoves[Initial][c][pt][s];
  RiderType r = MoveRiderTypes[Initial][pt];
  if (r & SPECIAL_RIDERS)
  {
      if (r & RIDER_COUNTED) return counted_piece_attacks(c, pt, s, occupied, walls, true, Initial);
      if (r & RIDER_SKIP) b |= skip_ray_attacks(c, pt, s, occupied, walls, true, Initial);
      r &= ~SPECIAL_RIDERS;
  }
  while (r)
      b |= rider_attacks_bb(pop_rider(&r), s, occupied);
  return b & PseudoMoves[Initial][c][pt][s];
}


/// popcount() counts the number of non-zero bits in a bitboard

inline int popcount(Bitboard b) {

#ifdef BITBOARD_MULTIWORD
  int count = 0;
  for (int i = 0; i < BITBOARD_WORDS; ++i)
  {
  #ifndef USE_POPCNT
      count += PopCnt16[b.b64[i] >> 48] + PopCnt16[(b.b64[i] >> 32) & 0xffff]
             + PopCnt16[(b.b64[i] >> 16) & 0xffff] + PopCnt16[b.b64[i] & 0xffff];
  #elif defined(_MSC_VER) || defined(__INTEL_COMPILER)
      count += (int)_mm_popcnt_u64(b.b64[i]);
  #else
      count += __builtin_popcountll(b.b64[i]);
  #endif
  }
  return count;
#else

#ifndef USE_POPCNT

#ifdef LARGEBOARDS
  union { Bitboard bb; uint16_t u[8]; } v = { b };
  return  PopCnt16[v.u[0]] + PopCnt16[v.u[1]] + PopCnt16[v.u[2]] + PopCnt16[v.u[3]]
        + PopCnt16[v.u[4]] + PopCnt16[v.u[5]] + PopCnt16[v.u[6]] + PopCnt16[v.u[7]];
#else
  union { Bitboard bb; uint16_t u[4]; } v = { b };
  return PopCnt16[v.u[0]] + PopCnt16[v.u[1]] + PopCnt16[v.u[2]] + PopCnt16[v.u[3]];
#endif

#elif defined(_MSC_VER) || defined(__INTEL_COMPILER)

#ifdef LARGEBOARDS
  return (int)_mm_popcnt_u64(uint64_t(b >> 64)) + (int)_mm_popcnt_u64(uint64_t(b));
#else
  return (int)_mm_popcnt_u64(b);
#endif

#else // Assumed gcc or compatible compiler

#ifdef LARGEBOARDS
  return __builtin_popcountll(b >> 64) + __builtin_popcountll(b);
#else
  return __builtin_popcountll(b);
#endif

#endif
#endif
}


/// lsb() and msb() return the least/most significant bit in a non-zero bitboard

#if defined(__GNUC__)  // GCC, Clang, ICC

inline Square lsb(Bitboard b) {
  assert(b);
#ifdef BITBOARD_MULTIWORD
  for (int i = BITBOARD_WORDS - 1; i >= 0; --i)
      if (b.b64[i])
          return Square(__builtin_ctzll(b.b64[i]) + 64 * (BITBOARD_WORDS - 1 - i));
#elif defined(LARGEBOARDS)
  if (!(b << 64))
      return Square(__builtin_ctzll(b >> 64) + 64);
#endif
  return Square(__builtin_ctzll(b));
}

inline Square msb(Bitboard b) {
  assert(b);
#ifdef BITBOARD_MULTIWORD
  for (int i = 0; i < BITBOARD_WORDS; ++i)
      if (b.b64[i])
          return Square(64 * (BITBOARD_WORDS - i) - 1 - __builtin_clzll(b.b64[i]));
  assert(false);
  return SQ_NONE;
#elif defined(LARGEBOARDS)
  if (b >> 64)
      return Square(int(SQUARE_BIT_MASK) ^ __builtin_clzll(b >> 64));
  return Square(int(SQUARE_BIT_MASK) ^ (__builtin_clzll(b) + 64));
#else
  return Square(int(SQUARE_BIT_MASK) ^ __builtin_clzll(b));
#endif
}

#elif defined(_MSC_VER)  // MSVC

#if defined(BITBOARD_MULTIWORD) && BOARD_SQUARES > 384
inline Square lsb(Bitboard b) {
  assert(b);
  for (int i = BITBOARD_WORDS - 1; i >= 0; --i)
      if (uint64_t word = b.b64[i])
      {
          unsigned long idx;
#ifdef _WIN64
          _BitScanForward64(&idx, word);
#else
          if (uint32_t(word)) _BitScanForward(&idx, uint32_t(word));
          else { _BitScanForward(&idx, uint32_t(word >> 32)); idx += 32; }
#endif
          return Square(idx + 64 * (BITBOARD_WORDS - 1 - i));
      }
  return SQ_NONE;
}

inline Square msb(Bitboard b) {
  assert(b);
  for (int i = 0; i < BITBOARD_WORDS; ++i)
      if (uint64_t word = b.b64[i])
      {
          unsigned long idx;
#ifdef _WIN64
          _BitScanReverse64(&idx, word);
#else
          if (word >> 32) { _BitScanReverse(&idx, uint32_t(word >> 32)); idx += 32; }
          else _BitScanReverse(&idx, uint32_t(word));
#endif
          return Square(idx + 64 * (BITBOARD_WORDS - 1 - i));
      }
  return SQ_NONE;
}

#elif defined(_WIN64)  // MSVC, WIN64

inline Square lsb(Bitboard b) {
  assert(b);
  unsigned long idx;
#ifdef LARGEBOARDS
  if (uint64_t(b))
  {
      _BitScanForward64(&idx, uint64_t(b));
      return Square(idx);
  }
  else
  {
      _BitScanForward64(&idx, uint64_t(b >> 64));
      return Square(idx + 64);
  }
#else
  _BitScanForward64(&idx, b);
  return (Square) idx;
#endif
}

inline Square msb(Bitboard b) {
  assert(b);
  unsigned long idx;
#ifdef LARGEBOARDS
  if (b >> 64)
  {
      _BitScanReverse64(&idx, uint64_t(b >> 64));
      return Square(idx + 64);
  }
  else
  {
      _BitScanReverse64(&idx, uint64_t(b));
      return Square(idx);
  }
#else
  _BitScanReverse64(&idx, b);
  return (Square) idx;
#endif
}

#else  // MSVC, WIN32

inline Square lsb(Bitboard b) {
  assert(b);
  unsigned long idx;

#ifdef LARGEBOARDS
  if (b << 96) {
      _BitScanForward(&idx, uint32_t(b));
      return Square(idx);
  } else if (b << 64) {
      _BitScanForward(&idx, uint32_t(b >> 32));
      return Square(idx + 32);
  } else if (b << 32) {
      _BitScanForward(&idx, uint32_t(b >> 64));
      return Square(idx + 64);
  } else {
      _BitScanForward(&idx, uint32_t(b >> 96));
      return Square(idx + 96);
  }
#else
  if (b & 0xffffffff) {
      _BitScanForward(&idx, uint32_t(b));
      return Square(idx);
  } else {
      _BitScanForward(&idx, uint32_t(b >> 32));
      return Square(idx + 32);
  }
#endif
}

inline Square msb(Bitboard b) {
  assert(b);
  unsigned long idx;

#ifdef LARGEBOARDS
  if (b >> 96) {
      _BitScanReverse(&idx, uint32_t(b >> 96));
      return Square(idx + 96);
  } else if (b >> 64) {
      _BitScanReverse(&idx, uint32_t(b >> 64));
      return Square(idx + 64);
  } else
#endif
  if (b >> 32) {
      _BitScanReverse(&idx, uint32_t(b >> 32));
      return Square(idx + 32);
  } else {
      _BitScanReverse(&idx, uint32_t(b));
      return Square(idx);
  }
}

#endif

#else  // Compiler is neither GCC nor MSVC compatible

#error "Compiler not supported."

#endif

/// least_significant_square_bb() returns the bitboard of the least significant
/// square of a non-zero bitboard. It is equivalent to square_bb(lsb(bb)).

inline Bitboard least_significant_square_bb(Bitboard b) {
  assert(b);
  return b & -b;
}

/// pop_lsb() finds and clears the least significant bit in a non-zero bitboard

inline Square pop_lsb(Bitboard& b) {
  assert(b);
  const Square s = lsb(b);
  b &= b - 1;
  return s;
}


/// frontmost_sq() returns the most advanced square for the given color,
/// requires a non-zero bitboard.
inline Square frontmost_sq(Color c, Bitboard b) {
  assert(b);
  return c == WHITE ? msb(b) : lsb(b);
}


/// popcount() counts the number of non-zero bits in a piece set

inline int popcount(PieceSet ps) {
  int result = 0;
  for (auto word : ps.words)
  {
#ifndef USE_POPCNT
      union { uint64_t bb; uint16_t u[4]; } v = { word };
      result += PopCnt16[v.u[0]] + PopCnt16[v.u[1]] + PopCnt16[v.u[2]] + PopCnt16[v.u[3]];
#elif defined(_MSC_VER) || defined(__INTEL_COMPILER)
      result += int(_mm_popcnt_u64(word));
#else
      result += __builtin_popcountll(word);
#endif
  }
  return result;
}

#if defined(__GNUC__)  // GCC, Clang, ICC

inline int lsb_piece_word(uint64_t ps) {
  assert(ps);
  return PieceType(__builtin_ctzll(ps));
}

inline int msb_piece_word(uint64_t ps) {
  assert(ps);
  return PieceType(63 ^ __builtin_clzll(ps));
}

#elif defined(_MSC_VER)  // MSVC

#ifdef _WIN64  // MSVC, WIN64

inline int lsb_piece_word(uint64_t ps) {
  assert(ps);
  unsigned long idx;
  _BitScanForward64(&idx, ps);
  return (PieceType) idx;
}

inline int msb_piece_word(uint64_t ps) {
  assert(ps);
  unsigned long idx;
  _BitScanReverse64(&idx, ps);
  return (PieceType) idx;
}

#else  // MSVC, WIN32

inline int lsb_piece_word(uint64_t ps) {
  assert(ps);
  unsigned long idx;

  if (ps & 0xffffffff) {
      _BitScanForward(&idx, uint32_t(ps));
      return PieceType(idx);
  } else {
      _BitScanForward(&idx, uint32_t(ps >> 32));
      return PieceType(idx + 32);
  }
}

inline int msb_piece_word(uint64_t ps) {
  assert(ps);
  unsigned long idx;
  if (ps >> 32) {
      _BitScanReverse(&idx, uint32_t(ps >> 32));
      return PieceType(idx + 32);
  } else {
      _BitScanReverse(&idx, uint32_t(ps));
      return PieceType(idx);
  }
}

#endif

#else  // Compiler is neither GCC nor MSVC compatible

#error "Compiler not supported."

#endif

inline PieceType lsb(const PieceSet& ps) {
  assert(ps);
  for (int i = 0; i < piece_set_words(); ++i)
      if (ps.words[i]) return PieceType(64 * i + lsb_piece_word(ps.words[i]));
  return NO_PIECE_TYPE;
}

inline PieceType msb(const PieceSet& ps) {
  assert(ps);
  for (int i = piece_set_words() - 1; i >= 0; --i)
      if (ps.words[i]) return PieceType(64 * i + msb_piece_word(ps.words[i]));
  return NO_PIECE_TYPE;
}

/// pop_lsb() and pop_msb() find and clear the least/most significant bit in a non-zero piece set

inline PieceType pop_lsb(PieceSet& ps) {
  assert(ps);
  const PieceType pt = lsb(ps);
  ps.words[int(pt) / 64] &= ps.words[int(pt) / 64] - 1;
  return pt;
}

inline PieceType pop_msb(PieceSet& ps) {
  assert(ps);
  const PieceType pt = msb(ps);
  ps &= ~piece_set(pt);
  return pt;
}

} // namespace Stockfish

#endif // #ifndef BITBOARD_H_INCLUDED
