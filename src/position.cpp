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
#include <atomic>
#include <cassert>
#include <cstddef> // For offsetof()
#include <cstring> // For std::memset, std::memcmp
#include <iomanip>
#include <sstream>
#include <type_traits>
#include <vector>

#include "apiutil.h"
#include "bitboard.h"
#include "misc.h"
#include "movegen.h"
#include "position.h"
#include "thread.h"
#include "tt.h"
#include "uci.h"
#include "syzygy/tbprobe.h"

using std::string;

namespace Stockfish {

// Guard the byte-wise resets and prefix copies below as these types evolve.
static_assert(std::is_trivially_copyable_v<Position>);
static_assert(std::is_trivially_copyable_v<StateInfo>);
static_assert(std::is_standard_layout_v<StateInfo>);

namespace {
template<typename T>
void random_permute(std::vector<T>& values, PRNG& rng) {
  for (size_t i = values.size(); i > 1; --i)
      std::swap(values[i - 1], values[rng.rand<uint64_t>() % i]);
}
}

namespace Zobrist {

  Key psq[PIECE_NB][SQUARE_NB];
  Key enpassant[BOARD_FILES];
  Key castling[CASTLING_RIGHT_NB];
  Key side, noPawns;
  Key inHand[PIECE_NB][SQUARE_NB];
  Key checks[COLOR_NB][CHECKS_NB];
  Key wall[SQUARE_NB];
  Key endgame[EG_EVAL_NB];
  Key promoted[SQUARE_NB];
}

namespace {

  size_t find_piece_symbol(const Variant* v, const std::string& symbol) {
      for (Piece p = W_PAWN; p < PIECE_NB; ++p)
          if (v->pieceToSymbol[p] == symbol || v->pieceToSymbolSynonyms[p] == symbol)
              return p;
      return std::string::npos;
  }

  bool has_piece_symbol_prefix(const Variant* v, const std::string& symbol) {
      for (Piece p = W_PAWN; p < PIECE_NB; ++p)
          if (   (!v->pieceToSymbol[p].empty() && v->pieceToSymbol[p].rfind(symbol, 0) == 0)
              || (!v->pieceToSymbolSynonyms[p].empty() && v->pieceToSymbolSynonyms[p].rfind(symbol, 0) == 0))
              return true;
      return false;
  }

  bool uses_multi_character_piece_symbols(const Variant* v) {
      for (const std::string& symbol : v->pieceToSymbol)
          if (symbol.size() > 1)
              return true;
      return false;
  }

  size_t read_piece_symbol(std::istream& is, unsigned char first, const Variant* v) {
      std::string symbol(1, char(first));
      std::string consumed;
      size_t best = find_piece_symbol(v, symbol);
      size_t bestLen = best == std::string::npos ? 0 : symbol.size();

      while (isalpha(is.peek()))
      {
          char c = char(is.get());
          symbol += c;
          consumed += c;

          if (!has_piece_symbol_prefix(v, symbol))
          {
              is.putback(c);
              symbol.pop_back();
              consumed.pop_back();
              break;
          }

          size_t idx = find_piece_symbol(v, symbol);
          if (idx != std::string::npos)
          {
              best = idx;
              bestLen = symbol.size();
          }
      }

      while (symbol.size() > std::max<size_t>(bestLen, 1))
      {
          is.putback(symbol.back());
          symbol.pop_back();
      }

      return best;
  }

  size_t read_promoted_symbol(std::istream& is, const Variant* v, Piece& unpromoted) {
      const auto start = is.tellg();
      unsigned char base;
      if (is >> base)
      {
          const auto idx = read_piece_symbol(is, base, v);
          if (idx != std::string::npos && v->promotedPieceType[type_of(Piece(idx))])
          {
              unpromoted = Piece(idx);
              return make_piece(color_of(unpromoted), v->promotedPieceType[type_of(unpromoted)]);
          }
      }
      is.clear();
      is.seekg(start);
      unpromoted = NO_PIECE;
      return read_piece_symbol(is, '+', v);
  }

  // Multi-character variants use complete comma-separated hand entries, just
  // like their board fields. Never split RR heuristically into R + R.
  template<typename Add>
  void read_hand(std::istream& is, const Variant* v, bool sfen, Add add) {
      std::string field;
      unsigned char token;
      while ((is >> token) && !isspace(token))
          if (token != ']') field += char(token);
      if (field.empty() || field == "-") return;

      const bool separated = uses_multi_character_piece_symbols(v) || field.find(',') != std::string::npos;
      for (size_t i = 0; i < field.size();)
      {
          unsigned count = 1;
          bool valid = true;
          if (sfen && isdigit(static_cast<unsigned char>(field[i])))
          {
              count = 0;
              do {
                  unsigned digit = field[i++] - '0';
                  if (count > (unsigned(SQUARE_NB - 1) - digit) / 10) valid = false;
                  else if (valid) count = 10 * count + digit;
              } while (i < field.size() && isdigit(static_cast<unsigned char>(field[i])));
          }
          if (i == field.size()) break;
          size_t begin = i;
          if (separated)
          {
              i = field.find(',', begin);
              if (i == std::string::npos) i = field.size();
          }
          else ++i;
          std::string symbol = field.substr(begin, i - begin);
          if (separated && i < field.size()) ++i;
          if (symbol.empty() || symbol == "-") continue;
          size_t pc = separated ? find_piece_symbol(v, symbol) : v->pieceToChar.find(symbol[0]);
          if (valid && count && pc != std::string::npos) add(Piece(pc), count);
      }
  }

}

int Variant::count_starting_pieces() const {
    std::istringstream fen(startFen);
    fen >> std::noskipws;
    int count = 0;
    unsigned char token;
    while ((fen >> token) && !isspace(token))
    {
        if (token == '[')
        {
            read_hand(fen, this, false, [&](Piece, unsigned quantity) { count += quantity; });
            break;
        }
        if (token == '+')
        {
            Piece unpromoted;
            count += read_promoted_symbol(fen, this, unpromoted) != std::string::npos;
        }
        else if (isalpha(token))
            count += read_piece_symbol(fen, token, this) != std::string::npos;
    }
    return count;
}


/// print_board() returns an ASCII representation of the board only

std::ostream& print_board(std::ostream& os, const Position& pos) {

  size_t width = 3;
  for (Rank r = pos.max_rank(); r >= RANK_1; --r)
      for (File f = FILE_A; f <= pos.max_file(); ++f)
      {
          Square s = make_square(f, r);
          if (pos.unpromoted_piece_on(s))
              width = std::max(width, pos.piece_symbol(pos.unpromoted_piece_on(s)).size() + 1);
          else if (pos.piece_on(s))
              width = std::max(width, pos.piece_symbol(pos.piece_on(s)).size() + (((pos.captures_to_hand() && !pos.drop_loop()) || pos.two_boards()) && pos.is_promoted(s)));
      }

  os << "\n ";
  for (File f = FILE_A; f <= pos.max_file(); ++f)
      os << "+" << std::string(width+1, '-');
  os << "+\n";

  for (Rank r = pos.max_rank(); r >= RANK_1; --r)
  {
      for (File f = FILE_A; f <= pos.max_file(); ++f)
      {
          std::string cell;
          if (pos.state()->wallSquares & make_square(f, r))
              cell = "*";
          else if (pos.unpromoted_piece_on(make_square(f, r)))
              cell = "+" + pos.piece_symbol(pos.unpromoted_piece_on(make_square(f, r)));
          else if (((pos.captures_to_hand() && !pos.drop_loop()) || pos.two_boards()) && pos.is_promoted(make_square(f, r)))
              cell = "~" + pos.piece_symbol(pos.piece_on(make_square(f, r)));
          else
              cell = pos.piece_symbol(pos.piece_on(make_square(f, r)));
          os << " |" << std::setw(width) << cell;
      }

#if defined(LARGEBOARDS) || defined(FSF_GENERIC_BB64)
      os << " |" << (pos.max_rank() == RANK_10 && CurrentProtocol != UCI_GENERAL ? r : 1 + r);
#else
      os << " |" << (1 + r);
#endif
      if (r == pos.max_rank() || r == RANK_1)
      {
          Color c = r == RANK_1 ? WHITE : BLACK;
          if (c == pos.side_to_move())
              os << " *";
          else
              os << "  ";
          if (!pos.free_drops() && (pos.piece_drops() || pos.seirawan_gating()))
          {
              os << " [";
              for (PieceType pt = KING; pt >= PAWN; --pt)
                  for (int i = 0; i < pos.count_in_hand(c, pt); ++i)
                      os << pos.piece_symbol(make_piece(c, pt));
              os << "]";
          }
      }
      os << "\n ";
      for (File f = FILE_A; f <= pos.max_file(); ++f)
          os << "+" << std::string(width+1, '-');
      os << "+\n";
  }

  for (File f = FILE_A; f <= pos.max_file(); ++f)
  {
#if BOARD_FILES > 32
      std::string label;
      for (int file = f; file >= 0; file = file / 26 - 1)
          label.insert(label.begin(), char('a' + file % 26));
      os << std::setw(width + 2) << label;
#else
      os << std::string(width+1, ' ') << char('a' + f);
#endif
  }
  os << "\n";

  return os;
}


/// operator<<(Position) returns an ASCII representation of the position

std::ostream& operator<<(std::ostream& os, const Position& pos) {

  print_board(os, pos);

  os << "\nFen: " << pos.fen() << "\nSfen: " << pos.fen(true) << "\nKey: " << std::hex << std::uppercase
     << std::setfill('0') << std::setw(16) << pos.key()
     << std::setfill(' ') << std::dec << "\nCheckers: ";

  for (Bitboard b = pos.checkers(); b; )
      os << UCI::square(pos, pop_lsb(b)) << " ";

  os << "\nChased: ";
  for (Bitboard b = pos.state()->chased; b; )
      os << UCI::square(pos, pop_lsb(b)) << " ";

  if (    int(Tablebases::MaxCardinality) >= popcount(pos.pieces())
      && Options["UCI_Variant"] == "chess"
      && !pos.can_castle(ANY_CASTLING))
  {
      StateInfo st;
      ASSERT_ALIGNED(&st, Eval::NNUE::CacheLineSize);

      Position p;
      p.set(pos.variant(), pos.fen(), pos.is_chess960(), &st, pos.this_thread());
      Tablebases::ProbeState s1, s2;
      Tablebases::WDLScore wdl = Tablebases::probe_wdl(p, &s1);
      int dtz = Tablebases::probe_dtz(p, &s2);
      os << "\nTablebases WDL: " << std::setw(4) << wdl << " (" << s1 << ")"
         << "\nTablebases DTZ: " << std::setw(4) << dtz << " (" << s2 << ")";
  }

  return os;
}

namespace {

bool evaluate_extinction_condition(const Position& pos, const ExtinctionCondition& condition,
                                   Color c, const std::array<int, PIECE_TYPE_CAPACITY>* adjustments) {
  switch (condition.type)
  {
  case EXTINCTION_CONDITION_PIECE_COUNT:
  {
      int count = pos.count_with_hand(c, condition.pieceType)
                + (adjustments ? (*adjustments)[condition.pieceType] : 0);
      return condition.comparison == EXTINCTION_COUNT_EQUAL ? count == condition.count
                                                            : count <= condition.count;
  }
  case EXTINCTION_CONDITION_AND:
      for (const ExtinctionCondition& child : condition.children)
          if (!evaluate_extinction_condition(pos, child, c, adjustments))
              return false;
      return true;
  case EXTINCTION_CONDITION_OR:
      for (const ExtinctionCondition& child : condition.children)
          if (evaluate_extinction_condition(pos, child, c, adjustments))
              return true;
      return false;
  default:
      return false;
  }
}

}

bool Position::extinction_condition(Color c) const {
  assert(has_extinction_condition());
  return evaluate_extinction_condition(*this, var->extinctionCondition, c, nullptr);
}

bool Position::extinction_condition(Color c, const std::array<int, PIECE_TYPE_CAPACITY>& adjustments) const {
  assert(has_extinction_condition());
  return evaluate_extinction_condition(*this, var->extinctionCondition, c, &adjustments);
}

PieceSet Position::extinction_critical_piece_types(Color c,
                                                   std::array<int, PIECE_TYPE_CAPACITY> adjustments) const {
  assert(has_extinction_condition());
  PieceSet critical = NO_PIECE_SET;
  if (extinction_condition(c, adjustments))
      return critical;

  PieceSet candidates = var->extinctionConditionPieceTypes;
  if (candidates & ALL_PIECES)
      candidates |= piece_types();
  for (PieceSet ps = candidates; ps;)
  {
      PieceType pt = pop_lsb(ps);
      if (pt == ALL_PIECES)
          continue;
      --adjustments[pt];
      if (var->extinctionConditionPieceTypes & ALL_PIECES)
          --adjustments[ALL_PIECES];
      if (extinction_condition(c, adjustments))
          critical |= pt;
      ++adjustments[pt];
      if (var->extinctionConditionPieceTypes & ALL_PIECES)
          ++adjustments[ALL_PIECES];
  }
  return critical;
}

Bitboard Position::extinction_pieces(Color c, PieceSet types) const {
  if (types & ALL_PIECES)
      return pieces(c);
  Bitboard result = 0;
  for (PieceSet ps = types; ps;)
      result |= pieces(c, pop_lsb(ps));
  return result;
}


// Marcel van Kervinck's cuckoo algorithm for fast detection of "upcoming repetition"
// situations. Description of the algorithm in the following paper:
// https://marcelk.net/2013-04-06/paper/upcoming-rep-v2.pdf

#if BOARD_SQUARES <= 640
// First and second hash functions for indexing the cuckoo tables
#ifdef BITBOARD_MULTIWORD
inline int H1(Key h) { return h & 0x3ffff; }
inline int H2(Key h) { return (h >> 20) & 0x3ffff; }
#elif defined(LARGEBOARDS)
inline int H1(Key h) { return h & 0x7fff; }
inline int H2(Key h) { return (h >> 16) & 0x7fff; }
#else
inline int H1(Key h) { return h & 0x1fff; }
inline int H2(Key h) { return (h >> 16) & 0x1fff; }
#endif

// Cuckoo tables with Zobrist hashes of valid reversible moves, and the moves themselves
#ifdef BITBOARD_MULTIWORD
Key cuckoo[524288];
Move cuckooMove[524288];
#elif defined(LARGEBOARDS)
Key cuckoo[65536];
Move cuckooMove[65536];
#else
Key cuckoo[8192];
Move cuckooMove[8192];
#endif


#endif

/// Position::init() initializes at startup the various arrays used to compute hash keys

void Position::init() {

  PRNG rng(1070372);

#ifdef FSF_GENERIC_BB64
  // The same table supplies material keys, which are indexed by piece count.
  constexpr Square psqMax = Square(SQUARE_NB - 1);
#else
  const Square psqMax = SQ_MAX;
#endif
  for (Color c : {WHITE, BLACK})
      for (PieceType pt = PAWN; pt <= KING; ++pt)
          for (Square s = SQ_MIN; s <= psqMax; ++s)
              Zobrist::psq[make_piece(c, pt)][s] = rng.rand<Key>();

  for (File f = FILE_A; f <= FILE_MAX; ++f)
      Zobrist::enpassant[f] = rng.rand<Key>();

  for (int cr = NO_CASTLING; cr <= ANY_CASTLING; ++cr)
      Zobrist::castling[cr] = rng.rand<Key>();

  Zobrist::side = rng.rand<Key>();
  Zobrist::noPawns = rng.rand<Key>();

  for (Color c : {WHITE, BLACK})
      for (int n = 0; n < CHECKS_NB; ++n)
          Zobrist::checks[c][n] = rng.rand<Key>();

  for (Color c : {WHITE, BLACK})
      for (PieceType pt = PAWN; pt <= KING; ++pt)
          for (int n = 0; n < SQUARE_NB; ++n)
              Zobrist::inHand[make_piece(c, pt)][n] = rng.rand<Key>();

  for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
      Zobrist::wall[s] = rng.rand<Key>();

  for (int i = NO_EG_EVAL; i < EG_EVAL_NB; ++i)
      Zobrist::endgame[i] = rng.rand<Key>();
  for (Square s = SQ_MIN; s <= SQ_MAX; ++s)
      Zobrist::promoted[s] = rng.rand<Key>();

#if BOARD_SQUARES <= 640
  // Prepare the cuckoo tables
  std::memset(cuckoo, 0, sizeof(cuckoo));
  std::memset(cuckooMove, 0, sizeof(cuckooMove));
  [[maybe_unused]] int count = 0;
  for (Color c : {WHITE, BLACK})
      for (PieceSet ps = chess_pieces() & ~piece_set(PAWN); ps;)
      {
      Piece pc = make_piece(c, pop_lsb(ps));
      for (Square s1 = SQ_MIN; s1 <= SQ_MAX; ++s1)
          for (Square s2 = Square(s1 + 1); s2 <= SQ_MAX; ++s2)
              if ((type_of(pc) != PAWN) && (attacks_bb(c, type_of(pc), s1, 0) & s2))
              {
                  Move move = make_move(s1, s2);
                  Key key = Zobrist::psq[pc][s1] ^ Zobrist::psq[pc][s2] ^ Zobrist::side;
                  int i = H1(key);
                  while (true)
                  {
                      std::swap(cuckoo[i], key);
                      std::swap(cuckooMove[i], move);
                      if (move == MOVE_NONE) // Arrived at empty slot?
                          break;
                      i = (i == H1(key)) ? H2(key) : H1(key); // Push victim to alternative slot
                  }
                  count++;
             }
      }
#ifdef FSF_VARIANT_STRIDE
  assert(count > 0);
#elif defined(BITBOARD_MULTIWORD)
  assert(count > 9344);
#elif defined(LARGEBOARDS)
  assert(count == 9344);
#else
  assert(count == 3668);
#endif
#endif
}

Key Position::material_key(EndgameEval e) const {
  return st->materialKey ^ Zobrist::endgame[e];
}

Key Position::material_count_key(Piece pc, int occurrence) {
  // The board and hand together can contain more copies than fit on the board.
  return occurrence < SQUARE_NB ? Zobrist::psq[pc][occurrence]
                                : make_key((uint64_t{pc} << 32) | uint32_t(occurrence));
}


/// Position::set() initializes the position object with the given FEN string.
/// This function is not very robust - make sure that input FENs are correct,
/// this is assumed to be the responsibility of the GUI.

Position& Position::set(const Variant* v, const string& fenStr, bool isChess960, StateInfo* si, Thread* th, bool sfen) {
/*
   A FEN string defines a particular position using only the ASCII character set.

   A FEN string contains six fields separated by a space. The fields are:

   1) Piece placement (from white's perspective). Each rank is described, starting
      with rank 8 and ending with rank 1. Within each rank, the contents of each
      square are described from file A through file H. Following the Standard
      Algebraic Notation (SAN), each piece is identified by a single letter taken
      from the standard English names. White pieces are designated using upper-case
      letters ("PNBRQK") whilst Black uses lowercase ("pnbrqk"). Blank squares are
      noted using digits 1 through 8 (the number of blank squares), and "/"
      separates ranks.

   2) Active color. "w" means white moves next, "b" means black.

   3) Castling availability. If neither side can castle, this is "-". Otherwise,
      this has one or more letters: "K" (White can castle kingside), "Q" (White
      can castle queenside), "k" (Black can castle kingside), and/or "q" (Black
      can castle queenside).

   4) En passant target square (in algebraic notation). If there's no en passant
      target square, this is "-". If a pawn has just made a 2-square move, this
      is the position "behind" the pawn. Following X-FEN standard, this is recorded only
      if there is a pawn in position to make an en passant capture, and if there really
      is a pawn that might have advanced two squares.

   5) Halfmove clock. This is the number of halfmoves since the last pawn advance
      or capture. This is used to determine if a draw can be claimed under the
      fifty-move rule.

   6) Fullmove number. The number of the full move. It starts at 1, and is
      incremented after Black's move.
*/

  unsigned char col, token;
#ifdef FSF_GENERIC_BB64
  int row;
#else
  unsigned char row;
#endif
  size_t idx;
  std::istringstream ss(fenStr);

  std::memset(static_cast<void*>(this), 0, sizeof(Position));
  std::memset(static_cast<void*>(si), 0, sizeof(StateInfo));
  st = si;

  var = v;

  ss >> std::noskipws;
  auto addHand = [&](Piece pc, unsigned count) {
      // Hand counts index fixed-size Zobrist tables, including on FEN reload.
      if (count <= unsigned(SQUARE_NB - 1 - count_in_hand(color_of(pc), type_of(pc))))
          while (count--) add_to_hand(pc);
  };

  Rank r = max_rank();
  Square sq = SQ(FILE_A, RANK_1) + r * NORTH;

  // 1. Piece placement
  while ((ss >> token) && !isspace(token))
  {
      if (isdigit(token))
      {
#if defined(LARGEBOARDS) || defined(FSF_GENERIC_BB64)
          if (isdigit(ss.peek()))
          {
              sq += 10 * (token - '0') * EAST;
              ss >> token;
          }
#endif
          sq += (token - '0') * EAST; // Advance the given number of files
      }

      else if (token == ',')
          continue;

      else if (token == '/')
      {
          sq = SQ(FILE_A, RANK_1) + --r * NORTH;
          if (!is_ok(sq))
              break;
      }

      // Stop before pieces in hand
      else if (token == '[')
          break;

      // Ignore pieces outside the board and wait for next / or [ to return to a valid state
      else if (!is_ok(sq) || file_of(sq) > max_file() || rank_of(sq) > r)
          continue;

      // Wall square
      else if (token == '*')
      {
          st->wallSquares |= sq;
          byTypeBB[ALL_PIECES] |= sq;
          ++sq;
      }

      // Resolve +base before looking up a configured +symbol alias, so FEN
      // reload preserves both the promoted flag and the original piece.
      else if (token == '+')
      {
          Piece unpromoted;
          if ((idx = read_promoted_symbol(ss, var, unpromoted)) != string::npos)
          {
              put_piece(Piece(idx), sq, true, unpromoted);
              ++sq;
          }
      }
      else if ((idx = read_piece_symbol(ss, token, var)) != string::npos)
      {
          if (ss.peek() == '~')
              ss >> token;
          put_piece(Piece(idx), sq, token == '~');
          ++sq;
      }

  }
  // Pieces in hand
  if (!isspace(token))
      read_hand(ss, var, false, addHand);

  // 2. Active color
  ss >> token;
  sideToMove = (token != (sfen ? 'w' : 'b') ? WHITE : BLACK);  // Invert colors for SFEN
  ss >> token;

  // 3-4. Skip parsing castling and en passant flags if not present
  st->epSquares = 0;
  st->castlingKingSquare[WHITE] = st->castlingKingSquare[BLACK] = SQ_NONE;
  if (!isdigit(ss.peek()) && !sfen)
  {
      // 3. Castling availability. Compatible with 3 standards: Normal FEN standard,
      // Shredder-FEN that uses the letters of the columns on which the rooks began
      // the game instead of KQkq and also X-FEN standard that, in case of Chess960,
      // if an inner rook is associated with the castling right, the castling tag is
      // replaced by the file letter of the involved rook, as for the Shredder-FEN.
      while ((ss >> token) && !isspace(token))
      {
          Square rsq;
          Color c = islower(token) ? BLACK : WHITE;

          token = char(toupper(token));

          if (castling_enabled() && token == 'K')
              for (rsq = make_square(var->castlingRookKingsideFile, castling_rank(c)); (!(castling_rook_pieces(c) & type_of(piece_on(rsq))) || color_of(piece_on(rsq)) != c) && file_of(rsq) > FILE_A; --rsq) {}

          else if (castling_enabled() && token == 'Q')
              for (rsq = make_square(var->castlingRookQueensideFile, castling_rank(c)); (!(castling_rook_pieces(c) & type_of(piece_on(rsq))) || color_of(piece_on(rsq)) != c) && file_of(rsq) < max_file(); ++rsq) {}

          else if (token >= 'A' && token <= 'A' + max_file())
              rsq = make_square(File(token - 'A'), castling_rank(c));

          else
              continue;

          // Determine castling "king" position
          if (castling_enabled() && st->castlingKingSquare[c] == SQ_NONE)
          {
              Bitboard castlingKings = pieces(c, castling_king_piece(c)) & rank_bb(castling_rank(c));
              // Ambiguity resolution for 960 variants with more than one "king"
              // e.g., EAH means that an e-file king can castle with a- and h-file rooks
              st->castlingKingSquare[c] =  isChess960 && piece_on(rsq) == make_piece(c, castling_king_piece(c)) ? rsq
                                         : castlingKings && (!more_than_one(castlingKings) || isChess960) ? lsb(castlingKings)
                                         : make_square(castling_king_file(), castling_rank(c));
              // Skip invalid castling rights
              if (!(castlingKings & st->castlingKingSquare[c]))
                  st->castlingKingSquare[c] = SQ_NONE;
          }

          // Set gates (and skip castling rights)
          if (gating())
          {
              // Only add gates for occupied squares
              if (pieces(c) & rsq)
                  st->gatesBB[c] |= rsq;
              if ((token == 'K' || token == 'Q') && st->castlingKingSquare[c] != SQ_NONE)
                  st->gatesBB[c] |= st->castlingKingSquare[c];
              // Do not set castling rights for gates unless there are no pieces in hand,
              // which means that the file is referring to a chess960 castling right.
              else if (!seirawan_gating() || count_in_hand(c, ALL_PIECES) > 0 || captures_to_hand())
                  continue;
          }

          // Only add castling right if both king and rook are on expected squares
          if (   castling_enabled()
              && st->castlingKingSquare[c] != SQ_NONE
              && (castling_rook_pieces(c) & type_of(piece_on(rsq))) && color_of(piece_on(rsq)) == c)
              set_castling_right(c, rsq);
      }

      // Set castling rights for 960 gating variants
      if (gating() && castling_enabled())
          for (Color c : {WHITE, BLACK})
              if ((gates(c) & pieces(castling_king_piece(c))) && !castling_rights(c) && (!seirawan_gating() || count_in_hand(c, ALL_PIECES) > 0 || captures_to_hand()))
              {
                  Bitboard castling_rooks = gates(c) & pieces(c);
                  while (castling_rooks)
                  {
                      Square s = pop_lsb(castling_rooks);
                      if (castling_rook_pieces(c) & type_of(piece_on(s)))
                          set_castling_right(c, s);
                  }
              }

      // counting limit
      if (counting_rule() && isdigit(ss.peek()))
          ss >> st->countingLimit;

      // 4. En passant square.
      // Ignore if square is invalid or not on side to move relative rank 6.
      else
          while (   ((ss >> col) && (col >= 'a' && col <= 'a' + max_file()))
#ifdef FSF_GENERIC_BB64
                 && ((ss >> row) && (row >= 1 && row <= ranks())))
          {
              Square epSquare = make_square(File(col - 'a'), Rank(row - 1));
#else
                 && ((ss >> row) && (row >= '1' && row <= '1' + max_rank())))
          {
              Square epSquare = make_square(File(col - 'a'), Rank(row - '1'));
#endif
#ifdef LARGEBOARDS
              // Consider different rank numbering in CECP
              if (max_rank() == RANK_10 && CurrentProtocol == XBOARD)
                  epSquare += NORTH;
#endif

              // En passant square will be considered only if
              // epSquare is within enPassantRegion and
              // 1) variant has non-standard rules
              // or
              // 2)
              // a) side to move have a pawn threatening epSquare
              // b) there is an enemy pawn one or two (for triple steps) squares in front of epSquare
              // c) there is no (non-wall) piece on epSquare or behind epSquare
              if (   (var->enPassantRegion[sideToMove] & epSquare)
                  && (   !var->fastAttacks
                      || (var->enPassantTypes[sideToMove] & ~piece_set(PAWN))
                      || (   pawn_attacks_bb(~sideToMove, epSquare) & pieces(sideToMove, PAWN)
                          && (   (pieces(~sideToMove, PAWN) & square_bit(epSquare + pawn_push(~sideToMove)))
                              || (pieces(~sideToMove, PAWN) & square_bit(epSquare + 2 * pawn_push(~sideToMove))))
                          && !((pieces(WHITE) | pieces(BLACK)) & (epSquare | square_bit(epSquare + pawn_push(sideToMove)))))))
                  st->epSquares |= epSquare;
          }
  }

  // Check counter for nCheck
  ss >> std::skipws >> token >> std::noskipws;

  if (check_counting())
  {
      if (ss.peek() == '+')
      {
          st->checksRemaining[WHITE] = CheckCount(std::max(token - '0', 0));
          ss >> token >> token;
          st->checksRemaining[BLACK] = CheckCount(std::max(token - '0', 0));
      }
      else
      {
          // If check count is not provided, assume that the next check wins
          st->checksRemaining[WHITE] = CheckCount(1);
          st->checksRemaining[BLACK] = CheckCount(1);
          ss.putback(token);
      }
  }
  else
      ss.putback(token);

  // 5-6. Halfmove clock and fullmove number
  if (sfen)
  {
      // Pieces in hand for SFEN
      read_hand(ss, var, true, addHand);
      // Move count is in ply for SFEN
      ss >> std::skipws >> gamePly;
      gamePly = std::max(gamePly - 1, 0);
  }
  else
  {
      ss >> std::skipws >> st->rule50 >> gamePly;

      // Convert from fullmove starting from 1 to gamePly starting from 0,
      // handle also common incorrect FEN with fullmove = 0.
      gamePly = std::max(2 * (gamePly - 1), 0) + (sideToMove == BLACK);
  }

  // counting rules
  if (st->countingLimit && st->rule50)
  {
      st->countingPly = st->rule50;
      st->rule50 = 0;
  }

  // Lichess-style counter for 3check
  if (check_counting())
  {
      if (ss >> token && token == '+')
      {
          ss >> token;
          st->checksRemaining[WHITE] = CheckCount(std::max(3 - (token - '0'), 0));
          ss >> token >> token;
          st->checksRemaining[BLACK] = CheckCount(std::max(3 - (token - '0'), 0));
      }
  }

  chess960 = isChess960 || v->chess960;
  tsumeMode = Options["TsumeMode"];
  thisThread = th;
  set_state(st);

  assert(pos_is_ok());

  return *this;
}


/// Position::set_castling_right() is a helper function used to set castling
/// rights given the corresponding color and the rook starting square.

void Position::set_castling_right(Color c, Square rfrom) {

  assert(st->castlingKingSquare[c] != SQ_NONE);
  Square kfrom = st->castlingKingSquare[c];
  CastlingRights cr = c & (kfrom < rfrom ? KING_SIDE: QUEEN_SIDE);

  st->castlingRights |= cr;
  castlingRightsMask[kfrom] |= cr;
  castlingRightsMask[rfrom] |= cr;
  castlingRookSquare[cr] = rfrom;

  Square kto = make_square(cr & KING_SIDE ? castling_kingside_file() : castling_queenside_file(), castling_rank(c));
  Square rto = kto + (cr & KING_SIDE ? WEST : EAST);

  castlingPath[cr] =   (between_bb(rfrom, rto) | between_bb(kfrom, kto))
                    & ~(kfrom | rfrom);
}


/// Position::set_check_info() sets king attacks to detect if a move gives check

void Position::set_check_info(StateInfo* si) const {

  si->blockersForKing[WHITE] = slider_blockers(pieces(BLACK), count<KING_TYPE_TAG>(WHITE) ? square<KING_TYPE_TAG>(WHITE) : SQ_NONE, si->pinners[BLACK], BLACK);
  si->blockersForKing[BLACK] = slider_blockers(pieces(WHITE), count<KING_TYPE_TAG>(BLACK) ? square<KING_TYPE_TAG>(BLACK) : SQ_NONE, si->pinners[WHITE], WHITE);

  Square ksq = count<KING_TYPE_TAG>(~sideToMove) ? square<KING_TYPE_TAG>(~sideToMove) : SQ_NONE;

  // For unused piece types, the check squares are left uninitialized
  si->nonSlidingRiders = 0;
  for (PieceSet ps = piece_types(); ps;)
  {
      PieceType pt = pop_lsb(ps);
      PieceType movePt = pt == KING ? king_type() : pt;
      si->checkSquares[pt] = ksq == SQ_NONE ? Bitboard(0)
                           : AttackRiderTypes[movePt] & SPECIAL_RIDERS
                           ? skip_checking_squares(sideToMove, movePt, ksq, pieces(), si->wallSquares)
                           : attacks_bb(~sideToMove, movePt, ksq, pieces());
      // Collect special piece types that require slower check and evasion detection
      if ((AttackRiderTypes[movePt] & NON_SLIDING_RIDERS) || (var->hasRangeJump && var->rangeJump[pt].geometry))
          si->nonSlidingRiders |= pieces(pt);
  }
  si->shak = si->checkersBB & (byTypeBB[KNIGHT] | byTypeBB[ROOK] | byTypeBB[BERS]);
  si->bikjang = var->bikjangRule && ksq != SQ_NONE ? bool(attacks_bb(sideToMove, ROOK, ksq, pieces()) & pieces(sideToMove, KING)) : false;
  si->chased = var->chasingRule ? chased() : Bitboard(0);
  si->legalCapture = NO_VALUE;
  if (var->extinctionPseudoRoyal)
  {
      si->pseudoRoyalCandidates = 0;
      si->pseudoRoyals = 0;
      if (has_extinction_condition())
      {
          si->pseudoRoyalCandidates = extinction_pieces(WHITE, extinction_piece_types())
                                    | extinction_pieces(BLACK, extinction_piece_types());
          si->pseudoRoyals = extinction_pieces(WHITE, extinction_critical_piece_types(WHITE))
                           | extinction_pieces(BLACK, extinction_critical_piece_types(BLACK));
      }
      else for (PieceSet ps = extinction_piece_types(); ps;)
      {
          PieceType pt = pop_lsb(ps);
          si->pseudoRoyalCandidates |= pieces(pt);
          if (count(sideToMove, pt) <= var->extinctionPieceCount + 1)
              si->pseudoRoyals |= pieces(sideToMove, pt);
          if (count(~sideToMove, pt) <= var->extinctionPieceCount + 1)
              si->pseudoRoyals |= pieces(~sideToMove, pt);
      }
  }
}


/// Position::set_state() computes the hash keys of the position, and other
/// data that once computed is updated incrementally as moves are made.
/// The function is only used when a new position is set up, and to verify
/// the correctness of the StateInfo data when running in debug mode.

void Position::set_state(StateInfo* si) const {

  si->key = si->materialKey = 0;
  si->pawnKey = Zobrist::noPawns;
  si->nonPawnMaterial[WHITE] = si->nonPawnMaterial[BLACK] = VALUE_ZERO;
  if (var->promotionVictimState)
      for (Bitboard b = promotedPieces; b;)
          si->key ^= Zobrist::promoted[pop_lsb(b)];
  si->checkersBB = count<KING_TYPE_TAG>(sideToMove) ? attackers_to(square<KING_TYPE_TAG>(sideToMove), ~sideToMove) : Bitboard(0);
  si->move = MOVE_NONE;

  set_check_info(si);

  for (Bitboard b = pieces(); b; )
  {
      Square s = pop_lsb(b);
      Piece pc = piece_on(s);
      si->key ^= Zobrist::psq[pc][s];

      if (!pc)
          si->key ^= Zobrist::wall[s];

      else if (type_of(pc) == PAWN)
          si->pawnKey ^= Zobrist::psq[pc][s];

      else if (type_of(pc) != KING)
          si->nonPawnMaterial[color_of(pc)] += PieceValue[MG][pc];
  }

  for (Bitboard b = si->epSquares; b; )
      si->key ^= Zobrist::enpassant[file_of(pop_lsb(b))];

  if (sideToMove == BLACK)
      si->key ^= Zobrist::side;

  si->key ^= Zobrist::castling[si->castlingRights];

  for (Color c : {WHITE, BLACK})
      for (PieceType pt = PAWN; pt <= KING; ++pt)
      {
          Piece pc = make_piece(c, pt);

          for (int cnt = 0; cnt < pieceCount[pc]; ++cnt)
              si->materialKey ^= Zobrist::psq[pc][cnt];

          if (piece_drops() || seirawan_gating())
              si->key ^= Zobrist::inHand[pc][pieceCountInHand[c][pt]];
      }

  if (check_counting())
      for (Color c : {WHITE, BLACK})
          si->key ^= Zobrist::checks[c][si->checksRemaining[c]];
}


/// Position::set() is an overload to initialize the position object with
/// the given endgame code string like "KBPKN". It is mainly a helper to
/// get the material key out of an endgame code.

Position& Position::set(const string& code, Color c, StateInfo* si) {

  string sides[] = { code.substr(code.find('v') != string::npos ? code.find('v') + 1 : code.find('K', 1)),      // Weak
                     code.substr(0, std::min(code.find('v'), code.find('K', 1))) }; // Strong

  assert(sides[0].length() > 0 && sides[0].length() < 8);
  assert(sides[1].length() > 0 && sides[1].length() < 8);

  std::transform(sides[c].begin(), sides[c].end(), sides[c].begin(), tolower);

  string n = std::to_string(8);
  string fenStr =  sides[0] + "///////" + sides[1] + " w - - 0 10";

  return set(variants.find("fairy")->second, fenStr, false, si, nullptr);
}


std::string Position::shuffle_start(uint64_t seed) {

  if (!seed || var->shuffleSquaresFenTemplate.empty())
      return "";

  PRNG rng(seed);
  CastlingRights originalRights = CastlingRights(st->castlingRights);

  auto squares = [&](Bitboard mask) {
      std::vector<Square> result;
      mask &= pieces();
      while (mask)
          result.push_back(pop_lsb(mask));
      return result;
  };

  auto place = [&](const std::vector<Square>& destinations, const std::vector<Piece>& entries) {
      for (Square s : destinations)
          remove_piece(s);
      for (size_t i = 0; i < destinations.size(); ++i)
          put_piece(entries[i], destinations[i]);
  };

  auto independent = [&](Color c, ShuffleSquaresMethod method) -> bool {
      std::vector<Square> destinations = squares(var->shuffleSquares[c]);
      std::vector<Piece> entries;
      for (Square s : destinations)
          entries.push_back(piece_on(s));

      if (method == SHUFFLE_PERMUTE)
          random_permute(entries, rng);
      else if (method == SHUFFLE_BB || method == SHUFFLE_BB_RKR)
      {
          size_t reserved = method == SHUFFLE_BB_RKR ? 3 : 0;
          if (entries.size() < 2 + reserved)
              return false;

          std::vector<Square> dark, light;
          for (Square s : destinations)
              ((file_of(s) + rank_of(s)) & 1 ? dark : light).push_back(s);
          if (dark.empty() || light.empty())
              return false;

          Square first = dark[rng.rand<uint64_t>() % dark.size()];
          Square second = light[rng.rand<uint64_t>() % light.size()];
          if (rng.rand<uint64_t>() & 1)
              std::swap(first, second);

          std::vector<Square> remaining;
          for (Square s : destinations)
              if (s != first && s != second)
                  remaining.push_back(s);
          random_permute(remaining, rng);

          std::vector<Square> result(entries.size());
          result[0] = first;
          result[1] = second;
          if (reserved)
          {
              std::vector<Square> trio(remaining.end() - 3, remaining.end());
              std::sort(trio.begin(), trio.end(), [](Square a, Square b) { return file_of(a) < file_of(b); });
              for (size_t i = 0; i < entries.size() - 5; ++i)
                  result[i + 2] = remaining[i];
              for (size_t i = 0; i < 3; ++i)
                  result[entries.size() - 3 + i] = trio[i];
          }
          else
              for (size_t i = 0; i < remaining.size(); ++i)
                  result[i + 2] = remaining[i];

          // result maps template entries to destinations; invert it for place().
          std::vector<Piece> placed(entries.size());
          for (size_t i = 0; i < entries.size(); ++i)
              placed[std::find(destinations.begin(), destinations.end(), result[i]) - destinations.begin()] = entries[i];
          entries = std::move(placed);
      }
      else
          return method == SHUFFLE_NONE;

      place(destinations, entries);
      return true;
  };

  ShuffleSquaresMethod white = var->shuffleSquaresMethod[WHITE];
  ShuffleSquaresMethod black = var->shuffleSquaresMethod[BLACK];
  if (white != SHUFFLE_NONE && !independent(WHITE, white))
      return "";

  if (black == SHUFFLE_MIRROR || black == SHUFFLE_ROTATE)
  {
      std::vector<Square> whiteSquares = squares(var->shuffleSquares[WHITE]);
      std::vector<Square> blackSquares = squares(var->shuffleSquares[BLACK]);
      if (whiteSquares.size() != blackSquares.size())
          return "";
      std::vector<Piece> entries(blackSquares.size(), NO_PIECE);
      for (Square s : whiteSquares)
      {
          File f = black == SHUFFLE_ROTATE ? File(var->maxFile - file_of(s)) : file_of(s);
          Square target = make_square(f, Rank(var->maxRank - rank_of(s)));
          auto it = std::find(blackSquares.begin(), blackSquares.end(), target);
          if (it == blackSquares.end())
              return "";
          entries[it - blackSquares.begin()] = make_piece(BLACK, type_of(piece_on(s)));
      }
      place(blackSquares, entries);
  }
  else if (black != SHUFFLE_NONE && !independent(BLACK, black))
      return "";

  set_state(st);
  std::string shuffled = fen();
  if (castling_enabled())
  {
      std::vector<std::string> fields;
      std::stringstream ss(shuffled);
      std::string field;
      while (ss >> field)
          fields.push_back(field);
      if (fields.size() >= 3)
      {
          std::string rights;
          if (originalRights & WHITE_OO)  rights += 'K';
          if (originalRights & WHITE_OOO) rights += 'Q';
          if (originalRights & BLACK_OO)  rights += 'k';
          if (originalRights & BLACK_OOO) rights += 'q';
          fields[2] = rights.empty() ? "-" : rights;
          shuffled.clear();
          for (const std::string& value : fields)
              shuffled += (shuffled.empty() ? "" : " ") + value;
          set(var, shuffled, true, st, thisThread);
      }
  }
  return fen();
}

std::string shuffle_position(const Variant* v, uint64_t seed, Thread* th) {
  if (!v || !seed || v->shuffleSquaresFenTemplate.empty())
      return "";
  Position pos;
  StateInfo state;
  pos.set(v, v->shuffleSquaresFenTemplate, v->chess960, &state, th);
  return pos.shuffle_start(seed);
}

uint64_t random_shuffle_seed() {
  static std::atomic<uint64_t> sequence{0};
  uint64_t seed = uint64_t(now()) ^ (++sequence * 0x9E3779B97F4A7C15ULL);
  return seed ? seed : 1;
}


/// Position::fen() returns a FEN representation of the position. In case of
/// Chess960 the Shredder-FEN notation is used. This is mainly a debugging function.

string Position::fen(bool sfen, bool showPromoted, int countStarted, std::string holdings, Bitboard fogArea) const {

  int emptyCnt;
  std::ostringstream ss;

  const bool commaSeparated = uses_multi_character_piece_symbols(var);

  for (Rank r = max_rank(); r >= RANK_1; --r)
  {
      bool tokenWritten = false;
      for (File f = FILE_A; f <= max_file(); ++f)
      {
          for (emptyCnt = 0; f <= max_file() && !(pieces() & make_square(f, r)) && !(fogArea & make_square(f, r)); ++f)
              ++emptyCnt;

          if (emptyCnt)
          {
              if (commaSeparated && tokenWritten)
                  ss << ',';
              ss << emptyCnt;
              tokenWritten = true;
          }

          if (f <= max_file())
          {
              if (commaSeparated && tokenWritten)
                  ss << ',';

              if (empty(make_square(f, r)) || fogArea & make_square(f, r))
                  // Wall square
                  ss << "*";
              else if (unpromoted_piece_on(make_square(f, r)))
                  // Promoted shogi pieces, e.g., +r for dragon
                  ss << "+" << piece_symbol(unpromoted_piece_on(make_square(f, r)));
              else
              {
                  ss << piece_symbol(piece_on(make_square(f, r)));

                  // Set promoted pieces
                  if (((captures_to_hand() && !drop_loop()) || two_boards() || showPromoted || var->promotionVictimState)
                      && is_promoted(make_square(f, r)))
                      ss << "~";
              }
              tokenWritten = true;
          }
      }

      if (r > RANK_1)
          ss << '/';
  }

  // SFEN
  if (sfen)
  {
      ss << (sideToMove == WHITE ? " b " : " w ");
      bool handWritten = false;
      for (Color c : {WHITE, BLACK})
          for (PieceType pt = KING; pt >= PAWN; --pt)
              if (pieceCountInHand[c][pt] > 0)
              {
                  if (commaSeparated && handWritten) ss << ',';
                  if (pieceCountInHand[c][pt] > 1)
                      ss << pieceCountInHand[c][pt];
                  ss << piece_symbol(make_piece(c, pt));
                  handWritten = true;
              }
      if (count_in_hand(ALL_PIECES) == 0)
          ss << '-';
      ss << " " << gamePly + 1;
      return ss.str();
  }

  // pieces in hand
  if (!free_drops() && (piece_drops() || seirawan_gating()))
  {
      ss << '[';
      if (holdings != "-")
          ss << holdings;
      else
      {
          bool handWritten = false;
          for (Color c : {WHITE, BLACK})
              for (PieceType pt = KING; pt >= PAWN; --pt)
              {
                  assert(pieceCountInHand[c][pt] >= 0);
                  for (int i = 0; i < pieceCountInHand[c][pt]; ++i)
                  {
                      if (commaSeparated && handWritten) ss << ',';
                      ss << piece_symbol(make_piece(c, pt));
                      handWritten = true;
                  }
              }
      }
      ss << ']';
  }

  ss << (sideToMove == WHITE ? " w " : " b ");

  // Disambiguation for chess960 "king" square
  if (chess960 && can_castle(WHITE_CASTLING) && popcount(pieces(WHITE, castling_king_piece(WHITE)) & rank_bb(castling_rank(WHITE))) > 1)
      ss << char('A' + castling_king_square(WHITE));

  if (can_castle(WHITE_OO))
      ss << (chess960 ? char('A' + file_of(castling_rook_square(WHITE_OO ))) : 'K');

  if (can_castle(WHITE_OOO))
      ss << (chess960 ? char('A' + file_of(castling_rook_square(WHITE_OOO))) : 'Q');

  if (gating() && gates(WHITE) && (!seirawan_gating() || count_in_hand(WHITE, ALL_PIECES) > 0 || captures_to_hand()))
      for (File f = FILE_A; f <= max_file(); ++f)
          if (   (gates(WHITE) & file_bb(f))
              // skip gating flags redundant with castling flags
              && !(!chess960 && can_castle(WHITE_CASTLING) && f == file_of(castling_king_square(WHITE)))
              && !(can_castle(WHITE_OO ) && f == file_of(castling_rook_square(WHITE_OO )))
              && !(can_castle(WHITE_OOO) && f == file_of(castling_rook_square(WHITE_OOO))))
              ss << char('A' + f);

  // Disambiguation for chess960 "king" square
  if (chess960 && can_castle(BLACK_CASTLING) && popcount(pieces(BLACK, castling_king_piece(BLACK)) & rank_bb(castling_rank(BLACK))) > 1)
      ss << char('a' + castling_king_square(BLACK));

  if (can_castle(BLACK_OO))
      ss << (chess960 ? char('a' + file_of(castling_rook_square(BLACK_OO ))) : 'k');

  if (can_castle(BLACK_OOO))
      ss << (chess960 ? char('a' + file_of(castling_rook_square(BLACK_OOO))) : 'q');

  if (gating() && gates(BLACK) && (!seirawan_gating() || count_in_hand(BLACK, ALL_PIECES) > 0 || captures_to_hand()))
      for (File f = FILE_A; f <= max_file(); ++f)
          if (   (gates(BLACK) & file_bb(f))
              // skip gating flags redundant with castling flags
              && !(!chess960 && can_castle(BLACK_CASTLING) && f == file_of(castling_king_square(BLACK)))
              && !(can_castle(BLACK_OO ) && f == file_of(castling_rook_square(BLACK_OO )))
              && !(can_castle(BLACK_OOO) && f == file_of(castling_rook_square(BLACK_OOO))))
              ss << char('a' + f);

  if (!can_castle(ANY_CASTLING) && !(gating() && (gates(WHITE) | gates(BLACK))))
      ss << '-';

  // Counting limit or ep-square
  if (st->countingLimit)
      ss << " " << counting_limit(countStarted) << " ";
  else if (!ep_squares())
      ss << " - ";
  else
  {
      ss << " ";
      for (Bitboard b = ep_squares(); b; )
          ss << UCI::square(*this, pop_lsb(b));
      ss << " ";
  }

  // Check count
  if (check_counting())
      ss << st->checksRemaining[WHITE] << "+" << st->checksRemaining[BLACK] << " ";

  // Counting ply or 50-move rule counter
  if (st->countingLimit)
      ss << counting_ply(countStarted);
  else
      ss << st->rule50;

  ss << " " << 1 + (gamePly - (sideToMove == BLACK)) / 2;

  return ss.str();
}


/// Position::slider_blockers() returns a bitboard of all the pieces (both colors)
/// that are blocking attacks on the square 's' from 'sliders'. A piece blocks a
/// slider if removing that piece from the board would result in a position where
/// square 's' is attacked. For example, a king-attack blocking piece can be either
/// a pinned or a discovered check piece, according if its color is the opposite
/// or the same of the color of the slider.

Bitboard Position::slider_blockers(Bitboard sliders, Square s, Bitboard& pinners, Color c) const {

  Bitboard blockers = 0;
  pinners = 0;

  if (s == SQ_NONE || !sliders)
      return blockers;

  if (var->hasFreeze) sliders &= ~frozen_pieces(c);
  Bitboard jumpBlockers = 0, jumpPinners = 0;
  if (var->hasRangeJumpCaptures || var->hasFreeEagle)
  {
      // Clearing can expose a royal even when the removed blocker lies beyond
      // it (opening a landing square). This rare rule needs the full overlay.
      AttackView view(*this);
      Bitboard before = attackers_to_view(s, c, view);
      for (Bitboard candidates = pieces() & ~square_bb(s); candidates;)
      {
          Square removed = pop_lsb(candidates);
          AttackView after(view);
          after.erase(removed);
          Bitboard exposed = attackers_to_view(s, c, after) & sliders & ~before;
          if (exposed)
          {
              jumpBlockers |= removed;
              if (pieces(color_of(piece_on(s))) & removed) jumpPinners |= exposed;
          }
      }
  }
  if (var->hasSkippedRays)
      for (PieceSet types = var->skippedRayTypes; types;)
      {
          PieceType pt = pop_lsb(types), movement = pt == KING ? king_type() : pt;
          if (!(board_bb(c, pt) & s) || (prohibited_capture_types(c, pt) & type_of(piece_on(s)))) continue;
          for (Bitboard sources = sliders & pieces(c, pt); sources;)
          {
              Square from = pop_lsb(sources);
              Bitboard between = between_bb(from, s) & ~square_bb(s);
              if (between & st->wallSquares) continue;
              for (unsigned index : SkipAttackProfiles[movement])
              {
                  const auto& profile = SkipRayProfiles[index];
                  if (!(profile.destinations[c][from] & s)) continue;
                  Bitboard b = between & pieces() & ~profile.ignored[c][from];
                  if (b && !more_than_one(b))
                  {
                      jumpBlockers |= b;
                      if (b & pieces(color_of(piece_on(s)))) jumpPinners |= from;
                  }
              }
          }
      }

  if (var->hasCountedHoppers)
      for (PieceSet types = var->countedHopperTypes; types;)
      {
          PieceType pt = pop_lsb(types), movement = pt == KING ? king_type() : pt;
          if (!(board_bb(c, pt) & s) || (prohibited_capture_types(c, pt) & type_of(piece_on(s)))) continue;
          for (Bitboard sources = sliders & pieces(c, pt); sources;)
          {
              Square from = pop_lsb(sources);
              if (counted_hopper_attacks(c, movement, from, pieces(), st->wallSquares) & s) continue;
              Bitboard candidates = between_bb(from, s) & pieces() & ~st->wallSquares & ~square_bb(s);
              while (candidates)
              {
                  Square removed = pop_lsb(candidates);
                  if (counted_hopper_attacks(c, movement, from, pieces() & ~square_bb(removed), st->wallSquares) & s)
                  {
                      jumpBlockers |= removed;
                      if (pieces(color_of(piece_on(s))) & removed) jumpPinners |= from;
                  }
              }
          }
      }

  if (var->hasRangeJump || var->hasFreeze)
  {
      AttackView view(*this);
      RangeJumpContext range(view);
      for (PieceSet ps = var->rangeJumpTypes; ps;)
      {
          PieceType pt = pop_lsb(ps);
          const auto& spec = var->rangeJump[pt];
          const auto& geometry = var->rangeJumpGeometries[spec.geometry - 1];
          if (!spec.capture) continue;
          if (prohibited_capture_types(c, pt) & type_of(piece_on(s)))
          { sliders &= ~pieces(c, pt); continue; }
          Bitboard candidates = sliders & pieces(c, pt) & geometry.rays[~c][s];
          while (candidates)
          {
              Square source = pop_lsb(candidates);
              sliders &= ~square_bb(source);
              Bitboard between = between_bb(s, source) & ~(square_bb(s) | source);
              Bitboard hard = between & range.blockers(spec.group - 1, c);
              if (hard && !more_than_one(hard) && (hard & pieces(color_of(piece_on(s)))))
              {
                  Bitboard occupied = pieces() & ~hard;
                  Bitboard jumps = geometry.attacks(c, source, range.blockers(spec.group - 1, c) & ~hard)
                                 & ~geometry.attacks(c, source, occupied);
                  if (var->hasRangeJumpProhibitions && range.prohibited_landing(pt, s)) jumps = 0;
                  PieceType moveType = pt == KING ? king_type() : pt;
                  // Removing the only intervening piece can also remove the
                  // screen required by a jump. Base sliding may still attack.
                  if ((jumps | attacks_bb(c, moveType, source, occupied, st->wallSquares)) & s)
                  { jumpBlockers |= hard; jumpPinners |= source; }
              }
          }
      }
  }

  // Snipers are sliders that attack 's' when a piece and other snipers are removed
  Bitboard snipers = 0;
  Bitboard slidingSnipers = 0;

  if (var->fastAttacks)
  {
      snipers = (  (attacks_bb<  ROOK>(s) & pieces(c, QUEEN, ROOK, CHANCELLOR))
                 | (attacks_bb<BISHOP>(s) & pieces(c, QUEEN, BISHOP, ARCHBISHOP))) & sliders;
      slidingSnipers = snipers;
  }
  else
  {
      for (PieceSet ps = piece_types(); ps;)
      {
          PieceType pt = pop_lsb(ps);
          bool skipped = AttackRiderTypes[pt] & SPECIAL_RIDERS;
          Bitboard pseudo = skipped ? regular_pseudo_attacks(~c, pt, s) : PseudoAttacks[~c][pt][s];
          Bitboard b = sliders & (pseudo ^ LeaperAttacks[~c][pt][s]) & pieces(c, pt);
          if (b)
          {
              // Consider asymmetrical moves (e.g., horse)
              if ((AttackRiderTypes[pt] & ~SPECIAL_RIDERS) & ASYMMETRICAL_RIDERS)
              {
                  Bitboard asymmetricals = pseudo & pieces(c, pt);
                  while (asymmetricals)
                  {
                      Square s2 = pop_lsb(asymmetricals);
                      if (!((skipped ? regular_attacks_bb(c, pt, s2, pieces()) : attacks_from(c, pt, s2)) & s))
                          snipers |= s2;
                  }
              }
              else
                  snipers |= b & ~(skipped ? regular_attacks_bb(~c, pt, s, pieces()) : attacks_bb(~c, pt, s, pieces()));
              if ((AttackRiderTypes[pt] & ~SPECIAL_RIDERS) & ~HOPPING_RIDERS)
                  slidingSnipers |= snipers & pieces(pt);
          }
      }
      // Diagonal rook pins in Janggi palace
      if (diagonal_lines() & s)
      {
          Bitboard diags = diagonal_lines() & PseudoAttacks[~c][BISHOP][s] & sliders & pieces(c, ROOK);
          while (diags)
          {
              Square s2 = pop_lsb(diags);
              if (!(attacks_from(c, ROOK, s2) & s))
              {
                  snipers |= s2;
                  slidingSnipers |= s2;
              }
          }
      }
  }
  Bitboard occupancy = pieces() ^ slidingSnipers;

  while (snipers)
  {
    Square sniperSq = pop_lsb(snipers);
    bool isHopper = AttackRiderTypes[type_of(piece_on(sniperSq))] & HOPPING_RIDERS;
    Bitboard b = between_bb(s, sniperSq, type_of(piece_on(sniperSq))) & (isHopper ? (pieces() ^ sniperSq) : occupancy);

    if (b && (!more_than_one(b) || (isHopper && popcount(b) == 2)))
    {
        // Janggi cannons block each other
        if ((pieces(JANGGI_CANNON) & sniperSq) && (pieces(JANGGI_CANNON) & b))
            b &= pieces(JANGGI_CANNON);
        blockers |= b;
        if (b & pieces(color_of(piece_on(s))))
            pinners |= sniperSq;
    }
  }
  pinners |= jumpPinners;
  return blockers | jumpBlockers;
}


Piece AttackView::piece_on(Square s) const {
    return added & s ? placements[s] : removed & s ? NO_PIECE : pos.piece_on(s);
}
Bitboard AttackView::pieces(PieceType pt) const {
    if (pt == ALL_PIECES) return occupied;
    Bitboard result = pos.pieces(pt) & occupied & ~removed;
    for (Bitboard b = added; b;) { Square s = pop_lsb(b); if (type_of(placements[s]) == pt) result |= s; }
    return result;
}
Bitboard AttackView::pieces(Color c) const {
    Bitboard result = pos.pieces(c) & occupied & ~removed;
    for (Bitboard b = added; b;) { Square s = pop_lsb(b); if (color_of(placements[s]) == c) result |= s; }
    return result;
}
Bitboard AttackView::board_bb(Color c, PieceType pt) const {
    Bitboard area = pos.variant()->mobilityRegion[c][pt];
    return board_size_bb(pos.max_file(), pos.max_rank()) & ~walls & (area ? area : AllSquares);
}
// Derive both sides together. Emitters retain their aura even when frozen,
// so this is a single geometric calculation, without recursive suppression.
Bitboard AttackView::frozen_pieces(Color c) const {
    if (!pos.variant()->hasFreeze) return 0;
    if (!freezeReady)
    {
        Bitboard aura[COLOR_NB] = {0, 0}, immune = 0;
        for (PieceType pt : pos.variant()->freezeImmuneTypes) immune |= pieces(pt);
        for (Color side : {WHITE, BLACK})
            for (PieceType pt : pos.variant()->freezeEmitterTypes)
                for (Bitboard b = pieces(side, pt); b;) aura[side] |= attacks_bb<KING_TYPE_TAG>(pop_lsb(b));
        frozen[WHITE] = pieces(WHITE) & aura[BLACK] & ~immune;
        frozen[BLACK] = pieces(BLACK) & aura[WHITE] & ~immune;
        freezeReady = true;
    }
    return frozen[c];
}
Bitboard Position::frozen_pieces(Color c) const {
    if (!var->hasFreeze) return 0;
    AttackView view(*this);
    return view.frozen_pieces(c);
}
bool Position::freezing_changed(Move m) const {
    if (!var->hasFreeze) return false;
    AttackView before(*this), after = move_attack_view(m);
    return before.frozen_pieces(WHITE) != after.frozen_pieces(WHITE)
        || before.frozen_pieces(BLACK) != after.frozen_pieces(BLACK);
}

RangeJumpContext::RangeJumpContext(const AttackView& board) : view(board) {
    const auto& groups = view.pos.variant()->rangeJumpGroups;
    for (size_t i = 0; i < groups.size(); ++i)
        for (Color c : {WHITE, BLACK})
        {
            Color cache = groups[i].colourSpecific ? c : WHITE;
            if (ready[cache][i / 64] & (uint64_t(1) << (i % 64))) continue;
            bool present = false;
            for (PieceType type : groups[i].sourceTypes)
                if (view.pieces(c, type)) { present = true; break; }
            if (present)
            {
                masks[cache][i] = blockers(i, c);
                ready[cache][i / 64] |= uint64_t(1) << (i % 64);
            }
        }
}
Bitboard RangeJumpContext::blockers(size_t group, Color c) const {
    const auto& spec = view.pos.variant()->rangeJumpGroups[group];
    Color cache = spec.colourSpecific ? c : WHITE;
    if (ready[cache][group / 64] & (uint64_t(1) << (group % 64))) return masks[cache][group];
    Bitboard result = view.walls;
    for (PieceType type : spec.blockerTypes) result |= view.pieces(type);
    for (PieceType type : spec.friendBlockerTypes) result |= view.pieces(c, type);
    for (PieceType type : spec.enemyBlockerTypes) result |= view.pieces(~c, type);
    return result;
}
Bitboard RangeJumpContext::attacks(Color c, PieceType pt, Square from, bool reverse) const {
    const Variant* v = view.pos.variant();
    const auto& spec = v->rangeJump[pt];
    if (!spec.geometry) return 0;
    const auto& geometry = v->rangeJumpGeometries[spec.geometry - 1];
    Color direction = reverse ? ~c : c;
    // Only destinations beyond the first occupied square are jumps. The
    // ordinary ray includes that square, so subtract it along with its prefix.
    Bitboard result = geometry.attacks(direction, from, blockers(spec.group - 1, c))
                    & ~geometry.attacks(direction, from, view.occupied);
    if (v->hasRangeJumpProhibitions)
    {
        if (reverse) { if (prohibited_landing(pt, from)) return 0; }
        else result &= ~prohibited_landings(pt);
    }
    return result;
}
bool RangeJumpContext::prohibited_landing(PieceType pt, Square target) const {
    const auto& forbidden = view.pos.variant()->rangeJumpCaptureRules[pt].prohibitedLanding;
    Piece victim = view.piece_on(target);
    return victim && ((forbidden & ALL_PIECES) || (forbidden & type_of(victim)));
}
Bitboard RangeJumpContext::prohibited_landings(PieceType pt) const {
    PieceSet forbidden = view.pos.variant()->rangeJumpCaptureRules[pt].prohibitedLanding;
    Bitboard result = 0;
    if (forbidden & ALL_PIECES) return view.pieces(WHITE) | view.pieces(BLACK);
    while (forbidden) result |= view.pieces(pop_lsb(forbidden));
    return result;
}
Bitboard Position::range_jump_attacks(Color c, PieceType pt, Square from, const RangeJumpContext* range) const {
    return var->rangeJump[pt].capture ? range_jump_targets(c, pt, from, range) : Bitboard(0);
}
Bitboard Position::range_jump_targets(Color c, PieceType pt, Square from, const RangeJumpContext* range) const {
    if (!var->rangeJump[pt].geometry) return 0;
    if (var->hasFreeze && ((range ? range->view.frozen_pieces(c) : frozen_pieces(c)) & from)) return 0;
    if (range) return range->attacks(c, pt, from) & range->view.board_bb(c, pt);
    AttackView view(*this);
    if (var->hasRangeJumpProhibitions)
    {
        RangeJumpContext context(view);
        return context.attacks(c, pt, from) & view.board_bb(c, pt);
    }
    // A standalone query needs only this type's blocker set.
    Bitboard blockers = view.walls;
    const auto& group = var->rangeJumpGroups[var->rangeJump[pt].group - 1];
    for (PieceType type : group.blockerTypes) blockers |= pieces(type);
    for (PieceType type : group.friendBlockerTypes) blockers |= pieces(c, type);
    for (PieceType type : group.enemyBlockerTypes) blockers |= pieces(~c, type);
    const auto& geometry = var->rangeJumpGeometries[var->rangeJump[pt].geometry - 1];
    return geometry.attacks(c, from, blockers) & ~geometry.attacks(c, from, view.occupied) & board_bb(c, pt);
}

Bitboard Position::range_jump_immune(Color c, PieceType pt, const AttackView& view) const {
    PieceSet types = prohibited_capture_types(c, pt);
    Bitboard immune = 0;
    if (types & ALL_PIECES) return view.pieces(WHITE) | view.pieces(BLACK);
    while (types) immune |= view.pieces(pop_lsb(types));
    if (mutually_immune_types() & pt) immune |= view.pieces(pt);
    return immune;
}

Bitboard Position::range_jump_removals(Move m) const {
    if (type_of(m) != NORMAL && type_of(m) != PROMOTION && type_of(m) != PIECE_PROMOTION
        && type_of(m) != PIECE_DEMOTION && type_of(m) != MISSILE) return 0;
    PieceType pt = type_of(moved_piece(m));
    if (!(var->rangeJumpCaptureTypes & pt)) return 0;
    Color us = sideToMove;
    Square from = from_sq(m), to = to_sq(m);
    const auto& spec = var->rangeJump[pt];
    if (!(empty(to) ? spec.quiet : spec.capture) || !(range_jump_targets(us, pt, from) & to)) return 0;
    auto policy = var->rangeJumpCaptureRules[pt].policy;
    Bitboard victims = (policy != RANGE_CAPTURE_FRIEND ? pieces(~us) : Bitboard(0))
                     | (policy != RANGE_CAPTURE_ENEMY ? pieces(us) : Bitboard(0));
    AttackView view(*this);
    return between_bb(from, to) & ~square_bb(to) & victims & ~range_jump_immune(us, pt, view);
}

bool Position::range_jump_effect_attacks(Color c, PieceType pt, Square from, Square target,
                                        const RangeJumpContext& range) const {
    auto policy = var->rangeJumpCaptureRules[pt].policy;
    if (policy != RANGE_CAPTURE_ENEMY && policy != RANGE_CAPTURE_ALL) return false;
    const AttackView& view = range.view;
    if (!view.piece_on(target) || (range_jump_immune(c, pt, view) & target)
        || (var->hasFreeze && (view.frozen_pieces(c) & from))) return false;
    const auto& spec = var->rangeJump[pt];
    const auto& geometry = var->rangeJumpGeometries[spec.geometry - 1];
    Bitboard prohibited = range_jump_immune(c, pt, view);
    Bitboard destinations = range.attacks(c, pt, from) & view.board_bb(c, pt)
                         & ((spec.capture ? view.pieces(~c) & ~prohibited : Bitboard(0))
                            | (spec.quiet ? ~view.occupied : Bitboard(0)));
    // A landing strictly beyond the victim removes it as an intermediate effect.
    return bool(destinations & ~geometry.attacks(c, from, square_bb(target)));
}

PieceSet Position::contagious_capture_types(Color c, PieceType pt, const Square* route, int n,
                                           const AttackView* view) const {
    PieceSet result = NO_PIECE_SET;
    if (!var->hasContagiousCaptures || (var->contagiousImmunePieces & pt)) return result;
    Bitboard visited = 0;
    for (int i = 0; i < n; ++i)
    {
        Square s = route[i];
        if (visited & s) continue;
        visited |= s;
        Piece victim = view ? view->piece_on(s) : piece_on(s);
        if (!victim || color_of(victim) == c) continue;
        PieceType target = var->contagiousCaptureType[type_of(victim)];
        if (!target) continue;
        if (var->contagiousCapturePolicy == CONTAGIOUS_FIRST) return piece_set(target);
        if (var->contagiousCapturePolicy == CONTAGIOUS_LAST) result = piece_set(target);
        else result |= target;
    }
    return result;
}

PieceSet Position::contagious_capture_types(Move m) const {
    if (!var->hasContagiousCaptures || type_of(m) == DROP || type_of(m) == CASTLING || type_of(m) == MISSILE)
        return NO_PIECE_SET;
    Square route[MAX_PATH_SQUARES];
    int n;
    if (is_multi_move(m)) n = move_path(m, route);
    else { route[0] = type_of(m) == EN_PASSANT ? capture_square(to_sq(m)) : to_sq(m); n = 1; }
    return contagious_capture_types(sideToMove, type_of(moved_piece(m)), route, n);
}

PieceType Position::contagious_promotion_type(Move m) const {
    if (!var->hasContagiousCaptures) return NO_PIECE_TYPE;
    PieceType target = type_of(m) == PROMOTION ? promotion_type(m)
                     : is_path_pawn_promotion(m) ? path_promotion_type(m)
                     : type_of(m) == EN_PASSANT ? gating_type(m) : NO_PIECE_TYPE;
    return target && (contagious_capture_types(m) & target) ? target : NO_PIECE_TYPE;
}

// Exact post-move geometry for legality, checking and recapture queries. Hashes,
// history, pockets and search counters remain untouched.
AttackView Position::move_attack_view(Move m) const {
    AttackView view(*this);
    Color us = sideToMove;
    Square from = from_sq(m), to = to_sq(m);
    Piece mover = moved_piece(m);
    bool directCapture = capture(m);
    Bitboard captures = is_multi_move(m) ? path_capture_squares(m)
                      : directCapture ? square_bb(type_of(m) == EN_PASSANT ? capture_square(to) : to) : Bitboard(0);
    for (Bitboard b = captures; b;) view.erase(pop_lsb(b));
    if (type_of(m) != DROP) view.erase(from);
    if (type_of(m) == CASTLING)
    {
        Piece rook = piece_on(to);
        view.erase(to);
        Square kingTo = make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
        Square rookTo = kingTo + (to > from ? WEST : EAST);
        view.put(rook, rookTo);
        to = kingTo;
    }
    view.put(mover, to);
    if (flip_enclosed_pieces())
    {
        Bitboard flipped = 0;
        if (flip_enclosed_pieces() == REVERSI)
        {
            Bitboard ends = attacks_bb(us, QUEEN, to, ~pieces(~us)) & ~PseudoAttacks[us][KING][to] & pieces(us);
            while (ends) flipped |= between_bb(pop_lsb(ends), to) ^ to;
        }
        else if (flip_enclosed_pieces() == ATAXX
                 || (flip_enclosed_pieces() == QUADWRANGLE && ((PseudoAttacks[us][KING][to] & pieces(us)) || type_of(m) == NORMAL)))
            flipped = PseudoAttacks[us][KING][to] & pieces(~us);
        while (flipped) { Square s = pop_lsb(flipped); view.put(~piece_on(s), s); }
    }
    Bitboard burned = var->hasArrivalEffects ? removal_squares(m) : Bitboard(0);
    for (Bitboard b = burned; b;) view.erase(pop_lsb(b));
    if (!(burned & to))
    {
        Piece result = mover;
        PieceType transformed = type_of(m) == EN_PASSANT ? contagious_promotion_type(m) : NO_PIECE_TYPE;
        if (transformed) result = make_piece(us, transformed);
        else if (type_of(m) == PROMOTION) result = make_piece(us, promotion_type(m));
        else if (type_of(m) == PIECE_PROMOTION) result = make_piece(us, promoted_piece_type(type_of(mover)));
        else if (is_path_promotion(m)) result = make_piece(us, path_promotion_type(m));
        else if (type_of(m) == PIECE_DEMOTION || is_path_demotion(m)) result = unpromoted_piece_on(from);
        bool promoted = transformed || type_of(m) == PROMOTION || type_of(m) == PIECE_PROMOTION || is_path_promotion(m)
                     || (type_of(m) == DROP ? type_of(mover) != in_hand_piece_type(m) : is_promoted(from));
        if (type_of(m) == PIECE_DEMOTION || is_path_demotion(m)) promoted = false;
        view.put(result, to, promoted);
    }
    if (is_gating(m)) view.put(make_piece(us, gating_type(m)), gating_square(m));
    if (directCapture && (blast_on_capture() || var->petrifyOnCaptureTypes))
    {
        Bitboard immune = 0;
        for (PieceSet ps = blast_immune_types(); ps;) immune |= view.pieces(pop_lsb(ps));
        Bitboard blast = blast_on_capture() ? ((attacks_bb<KING_TYPE_TAG>(to) & ~view.pieces(PAWN)) | to) & ~immune
                       : (var->petrifyOnCaptureTypes & type_of(mover)) ? square_bb(to) : Bitboard(0);
        blast &= view.pieces(WHITE) | view.pieces(BLACK);
        while (blast)
        {
            Square s = pop_lsb(blast);
            Piece pc = view.piece_on(s);
            view.erase(s);
            if (s == to ? bool(var->petrifyOnCaptureTypes & type_of(pc)) : var->petrifyBlastPieces)
            { view.walls |= s; view.occupied |= s; }
        }
    }
    if (walling() && (!var->wallOrMove || from == to))
    {
        if (walling_rule() == DUCK) { view.occupied &= ~view.walls; view.walls = 0; }
        view.walls |= gating_square(m);
        view.occupied |= gating_square(m);
    }
    return view;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static Bitboard free_eagle_attackers_to(const Position& pos, Square target, Color c, const AttackView& view) {
    Bitboard result = 0;
    for (PieceSet types = pos.variant()->taikyokuFreeEagleMultiCapturePieces; types;)
    {
        PieceType pt = pop_lsb(types);
        for (Bitboard sources = view.pieces(c, pt) & ~view.frozen_pieces(c); sources;)
        {
            Square from = pop_lsb(sources);
            Bitboard swept = 0;
            Bitboard destinations = pos.free_eagle_destinations(c, pt, from, view, target, &swept);
            if ((destinations | swept) & target) result |= from;
        }
    }
    return result;
}

Bitboard Position::attackers_to_view(Square target, Color c, const AttackView& view) const {
    RangeJumpContext range(view);
    Bitboard result = 0, cannons = view.pieces(JANGGI_CANNON);
    Piece victim = view.piece_on(target);
    for (PieceSet ps = piece_types(); ps;)
    {
        PieceType pt = pop_lsb(ps);
        PieceType moveType = pt == KING ? king_type() : pt;
        Bitboard sources = view.pieces(c, pt) & ~view.frozen_pieces(c);
        if (!sources) continue;
        bool directAllowed = bool(view.board_bb(c, pt) & target)
                          && !(victim && (prohibited_capture_types(c, pt) & type_of(victim)))
                          && !(victim && type_of(victim) == pt && (mutually_immune_types() & pt));
        Bitboard ordinary = 0;
        if (directAllowed && (AttackRiderTypes[moveType] & ASYMMETRICAL_RIDERS))
        {
            for (Bitboard b = sources; b;)
            {
                Square from = pop_lsb(b);
                if (attacks_bb(c, moveType, from, view.occupied, view.walls) & target) ordinary |= from;
            }
        }
        else if (directAllowed && pt == JANGGI_CANNON)
            ordinary = (cannons & target) ? Bitboard(0)
                     : attacks_bb(~c, pt, target, view.occupied) & attacks_bb(~c, pt, target, view.occupied & ~cannons) & sources;
        else if (directAllowed) ordinary = attacks_bb(~c, moveType, target, view.occupied) & sources;
        if (pt == SOLDIER && relative_rank(c, target, max_rank()) < var->soldierPromotionRank)
            ordinary &= PseudoAttacks[~c][SHOGI_PAWN][target];
        result |= ordinary;
        if (directAllowed && var->hasRangeJump && var->rangeJump[pt].geometry && var->rangeJump[pt].capture)
            result |= range.attacks(c, pt, target, true) & sources;
        if (var->hasRangeJumpCaptures && (var->rangeJumpCaptureTypes & pt))
            for (Bitboard b = sources; b;)
            {
                Square from = pop_lsb(b);
                if (range_jump_effect_attacks(c, pt, from, target, range)) result |= from;
            }
        if (directAllowed && (diagonal_lines() & target))
        {
            PieceType diagonal = moveType == WAZIR ? FERS : moveType == SOLDIER ? PAWN : moveType == ROOK ? BISHOP : NO_PIECE_TYPE;
            if (diagonal) result |= attacks_bb(~c, diagonal, target, view.occupied) & diagonal_lines() & sources;
            else if (pt == JANGGI_CANNON)
                result |= rider_attacks_bb<RIDER_CANNON_DIAG>(target, view.occupied)
                        & rider_attacks_bb<RIDER_CANNON_DIAG>(target, view.occupied & ~cannons) & diagonal_lines() & sources;
        }
        if (var->hasMissile && (var->missileEffectPieces & pt))
            for (Bitboard b = sources; b;)
            {
                Square from = pop_lsb(b);
                if (missile_attacks_square(c, pt, from, target, range)) result |= from;
            }
        bool special = directAllowed && (has_lion_move(c, pt) || var->lionDogMoveSpecified[pt] || (var->tenjikuTripleStepPieceTypes & pt));
        if (special || ((var->burnActivePieceTypes | var->burnOnPromotePieces) & pt))
            for (Bitboard b = sources; b;)
            {
                Square from = pop_lsb(b);
                if (special && (multi_attack_targets(c, pt, from, view.occupied, target, &view) & target)) result |= from;
                if (special && (var->tenjikuTripleStepPieceTypes & pt) && (area_attack_targets(c, pt, from, view.occupied, target, &view) & target)) result |= from;
                if (burn_attacks_square(c, pt, from, target, view.occupied, &view)) result |= from;
            }
    }
    if (var->hasFreeEagle) result |= free_eagle_attackers_to(*this, target, c, view);
    if (var->flyingGeneral && victim && type_of(victim) == KING)
        result |= attacks_bb<ROOK>(target, view.occupied) & (view.pieces(c, KING) & ~view.frozen_pieces(c));
    return result;
}

Bitboard Position::multi_attack_targets(Color c, PieceType pt, Square from, Bitboard occupied, Square defended, const AttackView* view) const {
    if (var->hasFreeze && ((view ? view->frozen_pieces(c) : frozen_pieces(c)) & from)) return 0;
    Bitboard result = 0;
    Bitboard friends = ((view ? view->pieces(c) : pieces(c)) & occupied) & ~square_bb(from);
    if (defended != SQ_NONE) friends &= ~square_bb(defended);
    auto add = [&](Move move) {
        Square path[3];
        int n = move_path(move, path);
        Bitboard visited = 0;
        for (int i = 0; i < n; ++i) visited |= path[i];
        if (!(visited & friends) && !(visited & ~(view ? view->board_bb(c, pt) : board_bb(c, pt))))
            result |= visited & ~square_bb(from);
    };
    uint64_t lion = lion_move_mask(c, pt, from, MODALITY_CAPTURE);
    while (lion) { int p = __builtin_ctzll(lion); lion &= lion - 1; add(make_lion(from, p, LionTo[from][p])); }
    uint64_t dog = lion_dog_mask(c, pt, from);
    while (dog) { int p = __builtin_ctzll(dog); dog &= dog - 1; add(make_lion_dog(from, p, LionDogSquares[from][p][lion_dog_legs(p)-1])); }
    return result;
}

// Capacity is positional: ordinary variants retain their existing allocation.
// Each area mover has at most 584 routes, each with at most one mapped
// promotion plus the configured pawn-style choices and an unpromoted move.
size_t Position::area_move_capacity() const {
    size_t extra = 0;
    for (PieceSet ps = var->tenjikuTripleStepPieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        int choices = (promotion_pawn_types(sideToMove) & pt) ? popcount(promotion_piece_types(sideToMove)) : 0;
        extra += size_t(count(sideToMove, pt)) * 584 * (choices + 2);
    }
    return extra;
}

int Position::free_eagle_path(Move m, Square* squares) const {
    Square from = from_sq(m), to = to_sq(m);
    int df = (file_of(to) > file_of(from)) - (file_of(to) < file_of(from));
    int dr = (rank_of(to) > rank_of(from)) - (rank_of(to) < rank_of(from));
    Color mover = empty(from) && st->move == m ? ~sideToMove : sideToMove;
    int prefix = df && dr == (mover == WHITE ? 1 : -1) ? 4 : 3;
    for (int i = 1; i <= prefix; ++i)
        squares[i - 1] = make_square(File(file_of(from) + df * i), Rank(rank_of(from) + dr * i));
    if (squares[prefix - 1] == to) return prefix;
    squares[prefix] = to;
    return prefix + 1;
}

size_t Position::free_eagle_move_capacity() const {
    size_t extra = 0;
    for (PieceSet types = var->taikyokuFreeEagleMultiCapturePieces; types;)
    {
        PieceType pt = pop_lsb(types);
        int choices = (promotion_pawn_types(sideToMove) & pt) ? popcount(promotion_piece_types(sideToMove)) : 0;
        extra += size_t(count(sideToMove, pt)) * 8 * std::max(int(FILE_NB), int(RANK_NB)) * (choices + 2);
    }
    return extra;
}

// Geometry of the dedicated Taikyoku sweep. Prefix steps are compulsory, and
// their victims are genuine captures; the tail is an ordinary slide.
Bitboard Position::free_eagle_destinations(Color c, PieceType pt, Square from, const AttackView& view,
                                          Square defended, Bitboard* swept) const {
    if (var->hasFreeze && (view.frozen_pieces(c) & from)) return 0;
    constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
    Bitboard region = view.board_bb(c, pt);
    Bitboard friends = view.pieces(c) & ~square_bb(from);
    if (defended != SQ_NONE) friends &= ~square_bb(defended);
    Bitboard prohibited = range_jump_immune(c, pt, view);
    Bitboard result = 0;
    for (int d = 0; d < 8; ++d)
    {
        int prefix = df[d] && dr[d] == (c == WHITE ? 1 : -1) ? 4 : 3;
        Bitboard crossed = 0;
        int f = file_of(from), r = rank_of(from);
        bool valid = true;
        for (int i = 0; i < prefix; ++i)
        {
            f += df[d]; r += dr[d];
            if (f < 0 || f > max_file() || r < 0 || r > max_rank()) { valid = false; break; }
            Square s = make_square(File(f), Rank(r));
            if (!(region & s) || ((friends | prohibited | view.walls) & s)) { valid = false; break; }
            crossed |= s;
        }
        if (!valid) continue;
        if (swept) *swept |= crossed;
        result |= make_square(File(f), Rank(r));
        // Occupancy in the prefix was consumed, including its final square.
        // Only the first occupant beyond it can be a terminal capture.
        while (true)
        {
            f += df[d]; r += dr[d];
            if (f < 0 || f > max_file() || r < 0 || r > max_rank()) break;
            Square s = make_square(File(f), Rank(r));
            if ((friends | view.walls) & s) break;
            if ((region & s) && !(prohibited & s)) result |= s;
            if (view.occupied & s) break;
        }
    }
    return result;
}

Bitboard Position::area_attack_targets(Color c, PieceType pt, Square from, Bitboard occupied, Square defended, const AttackView* view) const {
    if (var->hasFreeze && ((view ? view->frozen_pieces(c) : frozen_pieces(c)) & from)) return 0;
    Bitboard friends = (view ? view->pieces(c) : pieces(c)) & occupied & ~square_bb(from);
    if (defended != SQ_NONE) friends &= ~square_bb(defended);
    Bitboard frontier = square_bb(from), result = 0;
    occupied &= ~square_bb(from);
    for (int leg = 0; leg < 3; ++leg)
    {
        Bitboard next = 0;
        while (frontier) next |= attacks_bb<KING_TYPE_TAG>(pop_lsb(frontier));
        next &= (view ? view->board_bb(c, pt) : board_bb(c, pt)) & ~friends;
        result |= next;
        frontier = next & ~occupied;
    }
    return result;
}

// The original mover keeps its ordinary active burn. This is only an
// additional trigger for an actual promotion into an active-burning type.
PieceType Position::promotion_burn_type(Move m) const {
    if (!(var->burnOnPromotePieces & type_of(moved_piece(m)))) return NO_PIECE_TYPE;
    PieceType target = type_of(m) == PROMOTION ? promotion_type(m)
                     : type_of(m) == PIECE_PROMOTION ? promoted_piece_type(type_of(moved_piece(m)))
                     : is_path_promotion(m) ? path_promotion_type(m)
                     : type_of(m) == EN_PASSANT ? contagious_promotion_type(m) : NO_PIECE_TYPE;
    return var->burnActivePieceTypes & target ? target : NO_PIECE_TYPE;
}

bool Position::promotion_burn_possible(Color c, PieceType pt, Square from, Square to,
                                       Bitboard captures, const AttackView* view) const {
    if (!(var->burnOnPromotePieces & pt) || (view ? view->is_promoted(from) : is_promoted(from))) return false;
    uint8_t kinds = captures ? 0 : PROMO_CAPTURE_NONE;
    for (Bitboard b = captures; b;)
    {
        Square s = pop_lsb(b);
        kinds |= (view ? view->is_promoted(s) : is_promoted(s)) ? PROMO_CAPTURE_PROMOTED : PROMO_CAPTURE_UNPROMOTED;
    }
    auto available = [&](PieceType target) {
        return (var->burnActivePieceTypes & target)
            && (!promotion_limit(target) || (view ? popcount(view->pieces(c, target)) : count(c, target)) < promotion_limit(target));
    };
    // Burning variants cannot move/create terrain walls, so the geometric
    // last-move mask is shared with the current position. Capture facts and
    // target counts above come from the queried overlay.
    auto eligible = [&](bool mapped) {
        return promotion_targets(c, pt, from, square_bb(to), mapped, false, kinds)
             | promotion_targets(c, pt, from, square_bb(to), mapped, true, kinds);
    };
    if (available(promoted_piece_type(pt)) && eligible(true)) return true;
    if ((promotion_pawn_types(c) & pt) && eligible(false))
        for (PieceSet ps = promotion_piece_types(c); ps;)
            if (available(pop_lsb(ps))) return true;
    return false;
}

Bitboard Position::burn_squares(Move m) const {
    if (!var->hasBurn || is_pass(m)) return 0;
    Color us = sideToMove;
    Square to = to_sq(m);
    if (type_of(m) == CASTLING)
        to = make_square(to > from_sq(m) ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
    Bitboard direct = is_multi_move(m) ? path_capture_squares(m)
                    : type_of(m) == EN_PASSANT ? square_bb(capture_square(to))
                    : type_of(m) == CASTLING ? Bitboard(0) : square_bb(to);
    Bitboard enemies = pieces(~us) & ~direct;
    Bitboard neighbours = attacks_bb<KING_TYPE_TAG>(to);
    if (!(var->burnImmunePieces & type_of(moved_piece(m))))
        for (PieceSet ps = var->burnPassivePieceTypes; ps;)
            if (neighbours & enemies & pieces(pop_lsb(ps))) return square_bb(to);
    Bitboard immune = 0;
    for (PieceSet ps = var->burnImmunePieces; ps;) immune |= pieces(pop_lsb(ps));
    return ((var->burnActivePieceTypes & type_of(moved_piece(m))) || promotion_burn_type(m))
         ? neighbours & enemies & ~immune : Bitboard(0);
}

// Clearing and missile effects precede passive burning. Their victims use the
// same make/undo bookkeeping as burn bycatch, without becoming direct captures.
Bitboard Position::removal_squares(Move m) const {
    if (var->hasRangeJumpCaptures)
    {
        Bitboard cleared = range_jump_removals(m);
        if (type_of(m) == MISSILE)
            return cleared | ((((attacks_bb<KING_TYPE_TAG>(to_sq(m)) | to_sq(m)) & (pieces(WHITE) | pieces(BLACK)))
                            & ~square_bb(from_sq(m))) | to_sq(m));
        if (cleared && var->hasBurn)
        {
            // Crossed pieces disappear before arrival; a removed passive burner
            // cannot retaliate. Keep the ordinary burn function's fast path intact.
            Color us = sideToMove;
            Square to = to_sq(m);
            Bitboard enemies = pieces(~us) & ~square_bb(to) & ~cleared;
            Bitboard neighbours = attacks_bb<KING_TYPE_TAG>(to);
            if (!(var->burnImmunePieces & type_of(moved_piece(m))))
                for (PieceSet ps = var->burnPassivePieceTypes; ps;)
                    if (neighbours & enemies & pieces(pop_lsb(ps))) return cleared | to;
            Bitboard immune = 0;
            for (PieceSet ps = var->burnImmunePieces; ps;) immune |= pieces(pop_lsb(ps));
            return cleared | (((var->burnActivePieceTypes & type_of(moved_piece(m))) || promotion_burn_type(m))
                              ? neighbours & enemies & ~immune : Bitboard(0));
        }
        return cleared | (var->hasBurn ? burn_squares(m) : Bitboard(0));
    }
    if (type_of(m) == MISSILE)
        return (((attacks_bb<KING_TYPE_TAG>(to_sq(m)) | to_sq(m)) & (pieces(WHITE) | pieces(BLACK)))
                & ~square_bb(from_sq(m))) | to_sq(m);
    return var->hasBurn ? burn_squares(m) : Bitboard(0);
}

bool Position::missile_attacks_square(Color c, PieceType pt, Square from, Square target, const RangeJumpContext& range) const {
    if (!(var->missileEffectPieces & pt)) return false;
    const AttackView& view = range.view;
    Bitboard prohibited = 0;
    for (PieceSet ps = prohibited_capture_types(c, pt); ps;) prohibited |= view.pieces(pop_lsb(ps));
    if (mutually_immune_types() & pt) prohibited |= view.pieces(pt);
    const auto& spec = var->rangeJump[pt];
    Bitboard destinations = range.attacks(c, pt, from) & view.board_bb(c, pt)
                          & ((spec.capture ? view.pieces(~c) & ~prohibited : Bitboard(0))
                             | (spec.quiet ? ~view.occupied : Bitboard(0)));
    return bool(destinations & (attacks_bb<KING_TYPE_TAG>(target) | target));
}

Value Position::capture_value(Move m) const {
    Value value = VALUE_ZERO;
    Bitboard victims = is_multi_move(m) ? path_capture_squares(m)
                       : capture(m) ? square_bb(type_of(m) == EN_PASSANT ? capture_square(to_sq(m)) : to_sq(m)) : Bitboard(0);
    while (victims) value += PieceValue[MG][piece_on(pop_lsb(victims))];
    for (Bitboard burned = removal_squares(m); burned;)
    {
        Square sq = pop_lsb(burned);
        value += sq == to_sq(m) ? -PieceValue[MG][moved_piece(m)]
               : color_of(piece_on(sq)) == sideToMove ? -PieceValue[MG][piece_on(sq)] : PieceValue[MG][piece_on(sq)];
    }
    return value;
}

// Burning threatens a square only through a complete movement ending beside
// it. Passive burners can prevent that movement from producing an active burn.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static bool free_eagle_burn_attack(const Position& pos, Color c, PieceType pt, Square from, Square target,
                                   Bitboard occupied, const AttackView* view) {
    const Variant* v = pos.variant();
    AttackView actual(pos);
    if (!view)
        for (Bitboard removed = actual.pieces(WHITE) | actual.pieces(BLACK); removed;)
        {
            Square s = pop_lsb(removed);
            if (!(occupied & s)) actual.erase(s);
        }
    const AttackView& geometry = view ? *view : actual;
    Bitboard passive = 0;
    if (!(v->burnImmunePieces & pt))
        for (PieceSet types = v->burnPassivePieceTypes; types;)
            passive |= geometry.pieces(~c, pop_lsb(types));
    Bitboard targets = pos.free_eagle_destinations(c, pt, from, geometry, target) & attacks_bb<KING_TYPE_TAG>(target);
    while (targets)
    {
        Square to = pop_lsb(targets), route[MAX_PATH_SQUARES];
        int df = (file_of(to) > file_of(from)) - (file_of(to) < file_of(from));
        int dr = (rank_of(to) > rank_of(from)) - (rank_of(to) < rank_of(from));
        int prefix = df && dr == (c == WHITE ? 1 : -1) ? 4 : 3;
        Bitboard captures = 0;
        for (int i = 1; i <= prefix; ++i)
        {
            route[i - 1] = make_square(File(file_of(from) + i * df), Rank(rank_of(from) + i * dr));
            captures |= route[i - 1];
        }
        int n = prefix;
        if (route[n - 1] != to) { route[n++] = to; captures |= to; }
        captures &= geometry.pieces(~c);
        if (attacks_bb<KING_TYPE_TAG>(to) & passive & ~captures) continue;
        if (v->burnActivePieceTypes & pt) return true;
        if (v->hasContagiousCaptures)
        {
            PieceSet replacements = pos.contagious_capture_types(c, pt, route, n, &geometry);
            if (replacements)
            {
                while (replacements)
                {
                    PieceType type = pop_lsb(replacements);
                    if ((v->burnOnPromotePieces & pt) && (v->burnActivePieceTypes & type)
                        && (!pos.promotion_limit(type) || pt == type
                            || popcount(geometry.pieces(c, type)) < pos.promotion_limit(type))) return true;
                }
                continue;
            }
        }
        if (pos.promotion_burn_possible(c, pt, from, to, captures, &geometry)) return true;
    }
    return false;
}

bool Position::burn_attacks_square(Color c, PieceType pt, Square from, Square target, Bitboard occupied, const AttackView* view) const {
    if (!((var->burnActivePieceTypes | var->burnOnPromotePieces) & pt)) return false;
    Piece victim = view ? view->piece_on(target) : piece_on(target);
    if (victim && (var->burnImmunePieces & type_of(victim))) return false;
    if (var->hasFreeze && ((view ? view->frozen_pieces(c) : frozen_pieces(c)) & from)) return false;
    auto ofColor = [&](Color color) { return view ? view->pieces(color) : pieces(color); };
    auto ofType = [&](PieceType type) { return view ? view->pieces(type) : pieces(type); };
    auto geometry_board = [&](PieceType type) { return view ? view->board_bb(c, type) : board_bb(c, type); };
    bool result = false;
    Bitboard enemies = ofColor(~c) & occupied & ~square_bb(from);
    Bitboard friends = (ofColor(c) & occupied) & ~square_bb(target) & ~square_bb(from);
    Bitboard passive = 0;
    if (!(var->burnImmunePieces & pt))
        for (PieceSet ps = var->burnPassivePieceTypes; ps;) passive |= ofType(pop_lsb(ps)) & enemies;
    Bitboard prohibited = 0;
    for (PieceSet ps = prohibited_capture_types(c, pt); ps;) prohibited |= ofType(pop_lsb(ps)) & ofColor(~c);
    auto landing = [&](Square to, Bitboard captures, Square first = SQ_NONE, Square second = SQ_NONE, Bitboard cleared = 0) {
        captures &= enemies;
        if (!(attacks_bb<KING_TYPE_TAG>(target) & to) || (attacks_bb<KING_TYPE_TAG>(to) & passive & ~captures & ~cleared)) return;
        if (var->burnActivePieceTypes & pt) { result = true; return; }
        if (var->hasContagiousCaptures)
        {
            Square ordered[3]; int n = 0;
            if (first != SQ_NONE && (captures & first)) ordered[n++] = first;
            if (second != SQ_NONE && (captures & second)) ordered[n++] = second;
            if (captures & to) ordered[n++] = to;
            PieceSet targets = contagious_capture_types(c, pt, ordered, n, view);
            if (targets)
            {
                while (targets)
                {
                    PieceType transformed = pop_lsb(targets);
                    int count = view ? popcount(view->pieces(c, transformed)) : this->count(c, transformed);
                    if ((var->burnOnPromotePieces & pt) && (var->burnActivePieceTypes & transformed)
                        && (!promotion_limit(transformed) || pt == transformed || count < promotion_limit(transformed)))
                        result = true;
                }
                return;
            }
        }
        if (promotion_burn_possible(c, pt, from, to, captures, view)) result = true;
    };
    PieceType moveType = pt == KING ? king_type() : pt;
    Bitboard quiet = moves_bb(c, moveType, from, occupied, view ? view->walls : st->wallSquares);
    if (double_step_region(c) & from)
        quiet |= moves_bb<true>(c, moveType, from, occupied, view ? view->walls : st->wallSquares);
    if (pt == PAWN)
    {
        quiet = 0;
        Square next = from + pawn_push(c);
        if (is_ok(next) && !(occupied & next))
        {
            quiet |= next;
            next += pawn_push(c);
            if (is_ok(next) && !(occupied & next))
            {
                if (double_step_region(c) & from) quiet |= next;
                next += pawn_push(c);
                if ((triple_step_region(c) & from) && is_ok(next) && !(occupied & next)) quiet |= next;
            }
        }
    }
    Bitboard ordinary = ((quiet & ~occupied)
                        | (attacks_bb(c, moveType, from, occupied, view ? view->walls : st->wallSquares) & enemies & ~prohibited))
                       & geometry_board(pt) & ~friends;
    if (var->hasRangeJump && var->rangeJump[pt].geometry)
    {
        AttackView actual(*this);
        RangeJumpContext range(view ? *view : actual);
        const auto& spec = var->rangeJump[pt];
        if (!(var->missileEffectPieces & pt))
        {
            Bitboard jumps = range.attacks(c, pt, from) & geometry_board(pt)
                           & ((spec.capture ? enemies & ~prohibited : Bitboard(0))
                              | (spec.quiet ? ~occupied : Bitboard(0)));
            if (var->hasRangeJumpCaptures && (var->rangeJumpCaptureTypes & pt))
            {
                auto policy = var->rangeJumpCaptureRules[pt].policy;
                Bitboard victims = ((policy != RANGE_CAPTURE_FRIEND ? enemies : Bitboard(0))
                                  | (policy != RANGE_CAPTURE_ENEMY ? ofColor(c) : Bitboard(0)))
                                 & ~range_jump_immune(c, pt, range.view);
                ordinary &= ~jumps;
                while (jumps)
                {
                    Square to = pop_lsb(jumps);
                    landing(to, square_bb(to), SQ_NONE, SQ_NONE, between_bb(from, to) & ~square_bb(to) & victims);
                }
            }
            else ordinary |= jumps;
        }
    }
    while (ordinary) { Square to = pop_lsb(ordinary); landing(to, square_bb(to)); }
    if (var->hasFreeEagle && (var->taikyokuFreeEagleMultiCapturePieces & pt))
        result |= free_eagle_burn_attack(*this, c, pt, from, target, occupied, view);
    auto path = [&](Move m) {
        Square route[3]; int n = move_path(m, route);
        Bitboard visited = 0;
        for (int i = 0; i < n; ++i) visited |= route[i];
        Bitboard captures = visited & enemies;
        if (type_of(m) == LION && !(lion_move_mask(c, pt, from, captures ? MODALITY_CAPTURE : MODALITY_QUIET)
                                 & (1ULL << lion_path_index(m)))) return;
        if (!(visited & (friends | ~geometry_board(pt))) && !(captures & prohibited))
            landing(to_sq(m), captures, route[0], n == 3 ? route[1] : SQ_NONE);
    };
    uint64_t lion = lion_move_mask(c, pt, from);
    while (lion) { int p = __builtin_ctzll(lion); lion &= lion - 1; path(make_lion(from, p, LionTo[from][p])); }
    uint64_t dog = lion_dog_mask(c, pt, from);
    while (dog) { int p = __builtin_ctzll(dog); dog &= dog - 1; path(make_lion_dog(from, p, LionDogSquares[from][p][lion_dog_legs(p)-1])); }
    if (var->tenjikuTripleStepPieceTypes & pt)
    {
        Bitboard frontier = square_bb(from);
        for (int leg = 0; leg < 3; ++leg)
        {
            Bitboard next = 0;
            while (frontier) next |= attacks_bb<KING_TYPE_TAG>(pop_lsb(frontier));
            next &= geometry_board(pt) & ~friends;
            for (Bitboard b = next & ~(prohibited & enemies); b;) { Square to = pop_lsb(b); landing(to, square_bb(to)); }
            frontier = next & (~occupied | from);
        }
    }
    for (const DoubleMoveSpec& spec : double_move_specs(pt))
    {
        Bitboard first = ((moves_bb(c, spec.firstType, from, occupied, view ? view->walls : st->wallSquares) & ~occupied)
                         | (attacks_bb(c, spec.firstType, from, occupied, view ? view->walls : st->wallSquares) & enemies & ~prohibited))
                        & geometry_board(spec.firstType);
        while (first)
        {
            Square via = pop_lsb(first);
            Bitboard captures = enemies & via;
            Bitboard occ = occupied & ~square_bb(from) & ~captures;
            Bitboard second = ((moves_bb(c, spec.secondType, via, occ, view ? view->walls : st->wallSquares) & ~occ)
                              | (attacks_bb(c, spec.secondType, via, occ, view ? view->walls : st->wallSquares) & enemies & ~prohibited))
                             & geometry_board(spec.secondType) & ~friends & ~square_bb(from);
            while (second)
            {
                Square to = pop_lsb(second);
                int df1 = file_of(via) - file_of(from), dr1 = rank_of(via) - rank_of(from);
                int df2 = file_of(to) - file_of(via), dr2 = rank_of(to) - rank_of(via);
                if (spec.outwardOnly && df1 * df2 + dr1 * dr2 <= 0) continue;
                Bitboard victims = captures | (enemies & to);
                if (popcount(victims) <= spec.captureLimit) landing(to, victims, via);
            }
        }
    }
    constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
    auto step = [&](Square fromSquare, int direction) {
        int f = file_of(fromSquare) + df[direction], r = rank_of(fromSquare) + dr[direction];
        return f >= 0 && f <= FILE_MAX && r >= 0 && r <= RANK_MAX ? make_square(File(f), Rank(r)) : SQ_NONE;
    };
    for (const HookMoveSpec& spec : hook_move_specs(pt))
        for (uint64_t mask = spec.directionPairMask; mask;)
        {
            int p = __builtin_ctzll(mask); mask &= mask - 1;
            int first = (p / 8 + (c == BLACK ? 4 : 0)) % 8, second = (p % 8 + (c == BLACK ? 4 : 0)) % 8;
            Square via = from;
            for (int i = 0; i < (spec.firstRange ? spec.firstRange : SQUARE_NB); ++i)
            {
                via = step(via, first);
                if (via == SQ_NONE || !(board_bb() & via) || (friends & via)) break;
                Bitboard firstCapture = enemies & via;
                if (firstCapture && (spec.stopOnCapture || (prohibited & via))) break;
                Square to = via;
                for (int j = 0; j < (spec.secondRange ? spec.secondRange : SQUARE_NB); ++j)
                {
                    to = step(to, second);
                    if (to == SQ_NONE || !(board_bb() & to) || (friends & to) || (enemies & prohibited & to)) break;
                    Bitboard captures = firstCapture | (enemies & to);
                    if (popcount(captures) > spec.captureLimit) break;
                    landing(to, captures, via);
                    if (enemies & to) break;
                }
                if (firstCapture) break;
            }
        }
    return result;
}

Bitboard Position::burn_attackers_to(Square s, Bitboard occupied, Color c) const {
    Bitboard result = 0;
    for (PieceSet ps = var->burnActivePieceTypes | var->burnOnPromotePieces; ps;)
    {
        PieceType pt = pop_lsb(ps);
        for (Bitboard candidates = pieces(c, pt) & occupied; candidates;)
        {
            Square from = pop_lsb(candidates);
            if (burn_attacks_square(c, pt, from, s, occupied)) result |= from;
        }
    }
    return result;
}

/// Position::attackers_to() computes a bitboard of all pieces which attack a
/// given square. Slider attacks use the occupied bitboard to indicate occupancy.

Bitboard Position::attackers_to(Square s, Bitboard occupied, Color c, Bitboard janggiCannons) const {
  if (var->hasTypedAttacks)
  {
      AttackView view(*this);
      view.occupied = occupied;
      return attackers_to_view(s, c, view);
  }


  // Use a faster version for variants with moderate rule variations
  if (var->fastAttacks)
  {
      return  (pawn_attacks_bb(~c, s)          & pieces(c, PAWN))
            | (attacks_bb<KNIGHT>(s)           & pieces(c, KNIGHT, ARCHBISHOP, CHANCELLOR))
            | (attacks_bb<  ROOK>(s, occupied) & pieces(c, ROOK, QUEEN, CHANCELLOR))
            | (attacks_bb<BISHOP>(s, occupied) & pieces(c, BISHOP, QUEEN, ARCHBISHOP))
            | (attacks_bb<KING_TYPE_TAG>(s)             & pieces(c, KING, COMMONER));
  }

  // Use a faster version for selected fairy pieces
  if (var->fastAttacks2)
  {
      return  (pawn_attacks_bb(~c, s)             & pieces(c, PAWN, BREAKTHROUGH_PIECE, GOLD))
            | (attacks_bb<KNIGHT>(s)              & pieces(c, KNIGHT))
            | (attacks_bb<  ROOK>(s, occupied)    & (  pieces(c, ROOK, QUEEN, DRAGON)
                                                     | (pieces(c, LANCE) & PseudoAttacks[~c][LANCE][s])))
            | (attacks_bb<BISHOP>(s, occupied)    & pieces(c, BISHOP, QUEEN, DRAGON_HORSE))
            | (attacks_bb<KING_TYPE_TAG>(s)                & pieces(c, KING, COMMONER))
            | (attacks_bb<FERS>(s)                & pieces(c, FERS, DRAGON, SILVER))
            | (attacks_bb<WAZIR>(s)               & pieces(c, WAZIR, DRAGON_HORSE, GOLD))
            | (LeaperAttacks[~c][SHOGI_KNIGHT][s] & pieces(c, SHOGI_KNIGHT))
            | (LeaperAttacks[~c][SHOGI_PAWN][s]   & pieces(c, SHOGI_PAWN, SILVER));
  }

  Bitboard b = 0;
  for (PieceSet ps = piece_types(); ps;)
  {
      PieceType pt = pop_lsb(ps);
      if (board_bb(c, pt) & s)
      {
          PieceType move_pt = pt == KING ? king_type() : pt;
          // Consider asymmetrical moves (e.g., horse)
          if (AttackRiderTypes[move_pt] & ASYMMETRICAL_RIDERS)
          {
              Bitboard asymmetricals = PseudoAttacks[~c][move_pt][s] & pieces(c, pt);
              while (asymmetricals)
              {
                  Square s2 = pop_lsb(asymmetricals);
                  if (attacks_bb(c, move_pt, s2, occupied) & s)
                      b |= s2;
              }
          }
          else if (pt == JANGGI_CANNON)
              b |= attacks_bb(~c, move_pt, s, occupied) & attacks_bb(~c, move_pt, s, occupied & ~janggiCannons) & pieces(c, JANGGI_CANNON);
          else
              b |= attacks_bb(~c, move_pt, s, occupied) & pieces(c, pt);
      }
  }

  if (var->hasLionDog || var->tenjikuTripleStepPieceTypes)
      for (PieceSet ps = piece_types(); ps;)
      {
          PieceType pt = pop_lsb(ps);
          if (!var->lionDogMoveSpecified[pt] && !(var->tenjikuTripleStepPieceTypes & pt)) continue;
          for (Bitboard candidates = pieces(c, pt) & occupied; candidates;)
          {
              Square from = pop_lsb(candidates);
              if ((var->lionDogMoveSpecified[pt] && (multi_attack_targets(c, pt, from, occupied, s) & s))
                  || ((var->tenjikuTripleStepPieceTypes & pt) && !(prohibited_capture_types(c, pt) & type_of(piece_on(s)))
                      && (area_attack_targets(c, pt, from, occupied, s) & s))) b |= from;
          }
      }

  if (var->hasBurn) b |= burn_attackers_to(s, occupied, c);

  // Janggi palace moves
  if (diagonal_lines() & s)
  {
      Bitboard diags = 0;
      if (king_type() == WAZIR)
          diags |= attacks_bb(~c, FERS, s, occupied) & pieces(c, KING);
      diags |= attacks_bb(~c, FERS, s, occupied) & pieces(c, WAZIR);
      diags |= attacks_bb(~c, PAWN, s, occupied) & pieces(c, SOLDIER);
      diags |= rider_attacks_bb<RIDER_BISHOP>(s, occupied) & pieces(c, ROOK);
      diags |=  rider_attacks_bb<RIDER_CANNON_DIAG>(s, occupied)
              & rider_attacks_bb<RIDER_CANNON_DIAG>(s, occupied & ~janggiCannons)
              & pieces(c, JANGGI_CANNON);
      b |= diags & diagonal_lines();
  }

  // Unpromoted soldiers
  if (b & pieces(SOLDIER) && relative_rank(c, s, max_rank()) < var->soldierPromotionRank)
      b ^= b & pieces(SOLDIER) & ~PseudoAttacks[~c][SHOGI_PAWN][s];

  return b;
}


Bitboard Position::attackers_to(Square s, Bitboard occupied) const {
  return attackers_to(s, occupied, WHITE) | attackers_to(s, occupied, BLACK);
}

/// Position::checked_pseudo_royals computes a bitboard of
/// all pseudo-royal pieces of a particular color that are in check
Bitboard Position::checked_pseudo_royals(Color c) const {
  assert(extinction_pseudo_royal());
  Bitboard checked = 0;
  Bitboard pseudoRoyals = st->pseudoRoyals & pieces(c);
  Bitboard pseudoRoyalsTheirs = st->pseudoRoyals & pieces(~c);
  while (pseudoRoyals)
  {
      Square sr = pop_lsb(pseudoRoyals);
      // skip if capturing this piece would blast any of the attacker's pseudo-royal pieces
      if (!(blast_on_capture() && (pseudoRoyalsTheirs & attacks_bb<KING_TYPE_TAG>(sr)))
          && attackers_to(sr, ~c))
          checked |= sr;
  }
  // Look for duple check
  if (var->dupleCheck)
  {
      Bitboard allAttacked = 0;
      Bitboard pseudoRoyalCandidates = st->pseudoRoyalCandidates & pieces(c);
      while (pseudoRoyalCandidates)
      {
          Square sr = pop_lsb(pseudoRoyalCandidates);
          if (!(blast_on_capture() && (pseudoRoyalsTheirs & attacks_bb<KING_TYPE_TAG>(sr)))
              && attackers_to(sr, ~c))
              allAttacked |= sr;
          else
              // If at least one isn't attacked, it is not a duple check
              return checked;
      }
      checked |= allAttacked;
  }
  return checked;
}


Bitboard Position::promotion_last_squares(Color c, PieceType pt) const {
    // A movable duck is temporary occupancy, not permanent board geometry.
    if (!st->wallSquares || walling_rule() == DUCK)
        return var->promotionImmobility[c][pt];
    if (promotionWallGeometry != st->wallSquares)
    {
        promotionWallGeometry = st->wallSquares;
        for (Color color : {WHITE, BLACK})
            for (PieceSet ps = var->lastPromotionTypes[color]; ps;)
            {
                PieceType type = pop_lsb(ps);
                promotionWallImmobility[color][type] = var->promotion_immobility_mask(color, type, st->wallSquares);
            }
    }
    return promotionWallImmobility[c][pt];
}


/// Position::legal() tests whether a pseudo-legal move is legal

bool Position::legal(Move m) const {

  assert(is_ok(m));
  assert(type_of(m) != DROP || piece_drops());

  Color us = sideToMove;
  Square from = from_sq(m);
  Square to = to_sq(m);

  assert(color_of(moved_piece(m)) == us);
  assert(!count<KING_TYPE_TAG>(us) || piece_on(square<KING_TYPE_TAG>(us)) == make_piece(us, KING));
  assert(board_bb() & to);
  if (var->hasTypedAttacks && type_of(m) == CASTLING && checkers()) return false;
  if (var->hasFreeze && type_of(m) != DROP)
  {
      Bitboard frozen = frozen_pieces(us);
      if ((frozen & from) || (type_of(m) == CASTLING && (frozen & to))) return false;
  }
  if (type_of(m) == LION && !(lion_move_mask(us, type_of(moved_piece(m)), from, capture(m) ? MODALITY_CAPTURE : MODALITY_QUIET) & (1ULL << lion_path_index(m))))
      return false;

  if (type_of(m) == LION_DOG
      && !(lion_dog_mask(us, type_of(moved_piece(m)), from) & (uint32_t(1) << lion_dog_path_index(m))))
      return false;

  // Illegal checks
  if ((!checking_permitted() || (sittuyin_promotion() && type_of(m) == PROMOTION) || (!drop_checks() && type_of(m) == DROP)) && gives_check(m))
      return false;

  // Illegal quiet moves
  if (must_capture() && !capture(m) && has_capture())
      return false;

  // Illegal non-drop moves
  if (must_drop() && count_in_hand(us, var->mustDropType) > 0)
  {
      if (type_of(m) == DROP)
      {
          if (var->mustDropType != ALL_PIECES && var->mustDropType != in_hand_piece_type(m))
              return false;
      }
      else if (checkers())
      {
          for (const auto& mevasion : MoveList<EVASIONS>(*this))
              if (type_of(mevasion) == DROP && legal(mevasion))
                  return false;
      }
      else
      {
          for (const auto& mquiet : MoveList<QUIETS>(*this))
              if (type_of(mquiet) == DROP && legal(mquiet))
                  return false;
      }
  }

  // Illegal drop move
  if (drop_opposite_colored_bishop() && type_of(m) == DROP)
  {
      if (type_of(moved_piece(m)) != BISHOP)
      {
          Bitboard remaining = drop_region(us, BISHOP) & ~pieces() & ~square_bb(to);
          // Are enough squares available to drop bishops on opposite colors?
          if (   popcount( DarkSquares & (pieces(us, BISHOP) | remaining)) < count_with_hand(us, BISHOP) / 2
              || popcount(~DarkSquares & (pieces(us, BISHOP) | remaining)) < count_with_hand(us, BISHOP) / 2)
              return false;
      }
      else
          // Drop resulting in same-colored bishops
          if (popcount((DarkSquares & to ? DarkSquares : ~DarkSquares) & pieces(us, BISHOP)) + 1 > (count_with_hand(us, BISHOP) + 1) / 2)
              return false;
  }

  // No legal moves from target square
  if (immobility_illegal() && (type_of(m) == DROP || type_of(m) == NORMAL) && !(PseudoMoves[0][us][type_of(moved_piece(m))][to] & board_bb())
      && !((var->tenjikuTripleStepPieceTypes & type_of(moved_piece(m))) && (attacks_bb<KING_TYPE_TAG>(to) & board_bb(us, type_of(moved_piece(m)))))
      && !((var->hasRangeJump && var->rangeJump[type_of(moved_piece(m))].geometry)
            && (var->range_jump_potential(us, type_of(moved_piece(m)), to, st->wallSquares)
                & board_bb(us, type_of(moved_piece(m)))))
      && !((var->taikyokuFreeEagleMultiCapturePieces & type_of(moved_piece(m)))
            && var->free_eagle_potential(us, type_of(moved_piece(m)), to, st->wallSquares))
      && !(var->hasBurn && (burn_squares(m) & to)))
      return false;

  // Illegal king passing move
  if (pass_on_stalemate(us) && is_pass(m) && !checkers())
  {
      for (const auto& move : MoveList<NON_EVASIONS>(*this))
          if (!is_pass(move) && legal(move))
              return false;
  }

  if (var->extinctionPseudoRoyal && var->hasTypedAttacks)
  {
      AttackView view = move_attack_view(m);
      if (type_of(m) == CASTLING && (st->pseudoRoyals & from))
      {
          Square destination = make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
          Direction step = destination > from ? EAST : WEST;
          for (Square s = from;; s += step)
          {
              AttackView walk(*this);
              walk.erase(from); walk.put(moved_piece(m), s, is_promoted(from));
              if (attackers_to_view(s, ~us, walk)) return false;
              if (s == destination) break;
          }
      }
      auto adjustments = [&](Color c) {
          std::array<int, PIECE_TYPE_CAPACITY> delta = {};
          for (PieceSet ps = piece_types(); ps;)
          {
              PieceType pt = pop_lsb(ps);
              delta[pt] = popcount(view.pieces(c, pt)) - count(c, pt);
          }
          delta[ALL_PIECES] = popcount(view.pieces(c)) - count<ALL_PIECES>(c);
          return delta;
      };
      auto extinct = [&](Color c) {
          if (has_extinction_condition()) return extinction_condition(c, adjustments(c));
          for (PieceSet ps = extinction_piece_types(); ps;)
              if (popcount(view.pieces(c, pop_lsb(ps))) <= extinction_piece_count()) return true;
          return false;
      };
      if (extinct(us)) return false;
      if (!extinct(~us))
      {
          PieceSet targets = extinction_piece_types();
          if (targets & ALL_PIECES) targets = piece_types();
          auto critical_types = [&](Color c) {
              if (has_extinction_condition()) return extinction_critical_piece_types(c, adjustments(c));
              PieceSet critical = NO_PIECE_SET;
              for (PieceSet ps = targets; ps;)
              {
                  PieceType pt = pop_lsb(ps);
                  int count = (extinction_piece_types() & ALL_PIECES) ? popcount(view.pieces(c)) : popcount(view.pieces(c, pt));
                  if (count <= extinction_piece_count() + 1) critical |= pt;
              }
              return critical;
          };
          PieceSet critical = critical_types(us);
          Bitboard enemyRoyals = 0;
          for (PieceSet ps = critical_types(~us); ps;) enemyRoyals |= view.pieces(~us, pop_lsb(ps));
          Bitboard attackerCandidates = view.pieces(~us);
          PieceSet petrifyingRoyals = var->petrifyOnCaptureTypes;
          if (!(extinction_piece_types() & ALL_PIECES)) petrifyingRoyals &= extinction_piece_types();
          for (PieceSet ps = petrifyingRoyals; ps;) attackerCandidates &= ~view.pieces(~us, pop_lsb(ps));
          bool allAttacked = true, any = false;
          for (PieceSet ps = targets; ps;)
          {
              PieceType pt = pop_lsb(ps);
              bool royal = bool(critical & pt);
              for (Bitboard b = view.pieces(us, pt); b;)
              {
                  Square s = pop_lsb(b);
                  bool attacked = !(blast_on_capture() && (attacks_bb<KING_TYPE_TAG>(s) & enemyRoyals))
                               && bool(attackers_to_view(s, ~us, view) & attackerCandidates);
                  if (royal && attacked) return false;
                  allAttacked &= attacked; any = true;
              }
          }
          if (var->dupleCheck && any && allAttacked) return false;
      }
  }

  // Check for attacks to pseudo-royal pieces
  if (var->extinctionPseudoRoyal && !var->hasTypedAttacks)
  {
      Square kto = to;
      Bitboard occupied = (type_of(m) != DROP ? pieces() ^ from : pieces());
      if (walling_rule() == DUCK)
          occupied ^= st->wallSquares;
      if (walling() || is_gating(m))
          occupied |= gating_square(m);
      if (type_of(m) == CASTLING)
      {
          // After castling, the rook and king final positions are the same in
          // Chess960 as they would be in standard chess.
          kto = make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
          Direction step = kto > from ? EAST : WEST;
          Square rto = kto - (to > from ? EAST : WEST);
          // Pseudo-royal king
          if (st->pseudoRoyals & from)
              // Loop over squares between the king and its final position
              // Ensure to include the initial square if from == kto
              for (Square s = from; from != kto ? s != kto : s == from; s += step)
                  if (  !(blast_on_capture() && (attacks_bb<KING_TYPE_TAG>(s) & st->pseudoRoyals & pieces(~sideToMove)))
                      && attackers_to(s, occupied, ~us))
                      return false;
          // Move the rook
          occupied ^= to | rto;
      }
      if (is_multi_move(m)) occupied &= ~path_capture_squares(m);
      occupied |= kto;
      if (type_of(m) == EN_PASSANT)
          occupied &= ~square_bb(capture_square(kto));
      if (capture(m) && blast_on_capture())
          occupied &= ~((attacks_bb<KING_TYPE_TAG>(kto) & ((pieces(WHITE) | pieces(BLACK)) ^ pieces(PAWN))) | kto);
      Bitboard burned = removal_squares(m);
      if ((burned & kto) && (st->pseudoRoyals & from)) return false;
      occupied &= ~burned;
      // Petrifying a pseudo-royal piece is illegal
      if (capture(m) && (var->petrifyOnCaptureTypes & type_of(moved_piece(m))) && (st->pseudoRoyals & from))
          return false;
      Bitboard pseudoRoyals = st->pseudoRoyals & pieces(sideToMove);
      Bitboard pseudoRoyalCandidatesAfter = st->pseudoRoyalCandidates & pieces(sideToMove);
      if (has_extinction_condition() || var->hasBurn)
      {
          std::array<int, PIECE_TYPE_CAPACITY> adjustments = {};
          PieceType fromType = type_of(moved_piece(m));
          PieceType resultType = fromType;
          if (type_of(m) == PROMOTION)
              resultType = promotion_type(m);
          else if (type_of(m) == PIECE_PROMOTION)
              resultType = promoted_piece_type(fromType);
          else if (is_path_promotion(m))
              resultType = path_promotion_type(m);
          else if (type_of(m) == PIECE_DEMOTION || is_path_demotion(m))
              resultType = type_of(unpromoted_piece_on(from));
          if (burned & kto) resultType = NO_PIECE_TYPE;
          if (type_of(m) != DROP && resultType != fromType)
          {
              --adjustments[fromType];
              if (resultType != NO_PIECE_TYPE) ++adjustments[resultType];
              else if (var->extinctionConditionPieceTypes & ALL_PIECES) --adjustments[ALL_PIECES];
          }

          PieceSet criticalTypes = NO_PIECE_SET;
          if (has_extinction_condition()) criticalTypes = extinction_critical_piece_types(sideToMove, adjustments);
          else if (extinction_piece_types() & ALL_PIECES)
          {
              int after = count<ALL_PIECES>(us);
              for (PieceSet ps = piece_types(); ps;) after += adjustments[pop_lsb(ps)];
              if (after <= extinction_piece_count() + 1) criticalTypes = piece_types();
          }
          else
              for (PieceSet ps = extinction_piece_types(); ps;)
              {
                  PieceType pt = pop_lsb(ps);
                  if (count(us, pt) + adjustments[pt] <= extinction_piece_count() + 1) criticalTypes |= pt;
              }
          PieceSet boardTypes = extinction_piece_types();
          if (boardTypes & ALL_PIECES)
              boardTypes = piece_types();
          pseudoRoyals = 0;
          pseudoRoyalCandidatesAfter = 0;
          for (PieceSet ps = boardTypes; ps;)
          {
              PieceType pt = pop_lsb(ps);
              Bitboard b = pieces(sideToMove, pt);
              if (type_of(m) == DROP)
              {
                  if (pt == resultType)
                      b |= square_bb(to);
              }
              else
              {
                  if (pt == fromType)
                      b &= ~square_bb(from);
                  if (pt == resultType)
                      b |= kto;
              }
              pseudoRoyalCandidatesAfter |= b;
              if (criticalTypes & pt)
                  pseudoRoyals |= b;
          }
      }
      else
      {
          // Add dropped pseudo-royal
          if (type_of(m) == DROP && (extinction_piece_types() & type_of(moved_piece(m))))
              pseudoRoyals |= square_bb(to);
      }
      Bitboard pseudoRoyalsTheirs = st->pseudoRoyals & pieces(~sideToMove);
      if (!has_extinction_condition() && !var->hasBurn && is_ok(from) && (pseudoRoyals & from))
          pseudoRoyals ^= square_bb(from) ^ kto;
      if (!has_extinction_condition() && !var->hasBurn && type_of(m) == PROMOTION && (extinction_piece_types() & promotion_type(m)))
      {
          if (count(sideToMove, promotion_type(m)) > extinction_piece_count())
              // increase in count leads to loss of pseudo-royalty
              pseudoRoyals &= ~pieces(sideToMove, promotion_type(m));
          else
              // promoted piece is pseudo-royal
              pseudoRoyals |= kto;
      }
      // Self-explosions are illegal
      if (pseudoRoyals & ~occupied)
          return false;
      // Petrifiable pseudo-royals can't capture
      Bitboard attackerCandidatesTheirs = occupied & ~square_bb(kto);
      PieceSet petrifiableExtinctionTypes = var->petrifyOnCaptureTypes;
      if (!(extinction_piece_types() & ALL_PIECES))
          petrifiableExtinctionTypes &= extinction_piece_types();
      for (PieceSet ps = petrifiableExtinctionTypes; ps;)
          attackerCandidatesTheirs &= ~pieces(~us, pop_lsb(ps));
      // Check for legality unless we capture a pseudo-royal piece
      if (!(pseudoRoyalsTheirs & ~occupied))
          while (pseudoRoyals)
          {
              Square sr = pop_lsb(pseudoRoyals);
              // Touching pseudo-royal pieces are immune
              if (  !(blast_on_capture() && (pseudoRoyalsTheirs & attacks_bb<KING_TYPE_TAG>(sr)))
                  && (attackers_to(sr, occupied, ~us) & attackerCandidatesTheirs))
                  return false;
          }
      // Look for duple check
      if (var->dupleCheck)
      {
          Bitboard pseudoRoyalCandidates = pseudoRoyalCandidatesAfter;
          if (!has_extinction_condition() && !var->hasBurn && is_ok(from) && (pseudoRoyalCandidates & from))
              pseudoRoyalCandidates ^= square_bb(from) ^ kto;
          if (!has_extinction_condition() && !var->hasBurn && type_of(m) == PROMOTION && (extinction_piece_types() & promotion_type(m)))
              pseudoRoyalCandidates |= kto;
          bool allCheck = bool(pseudoRoyalCandidates);
          while (allCheck && pseudoRoyalCandidates)
          {
              Square sr = pop_lsb(pseudoRoyalCandidates);
              // Touching pseudo-royal pieces are immune
              if (!(  !(blast_on_capture() && (pseudoRoyalsTheirs & attacks_bb<KING_TYPE_TAG>(sr)))
                    && (attackers_to(sr, occupied, ~us) & attackerCandidatesTheirs)))
                  allCheck = false;
          }
          if (allCheck)
              return false;
      }
  }

  if (prohibited_capture(m))
      return false;

  if (var->hasTradingRules && !trading_rule_legal(m))
      return false;

  // mutuallyImmuneTypes (diplomacy in Atomar)-- In no-check Atomic, kings can be beside each other, but in Atomar, this prevents them from actually taking.
  // Generalized to allow a custom set of pieces that can't capture a piece of the same type.
  if (capture(m) && (mutually_immune_types() & type_of(moved_piece(m))))
  {
      Bitboard victims = is_multi_move(m) ? path_capture_squares(m) : square_bb(to);
      for (; victims;)
          if (type_of(piece_on(pop_lsb(victims))) == type_of(moved_piece(m))) return false;
  }

  if (!var->hasTypedAttacks && (var->hasBurn || var->tenjikuTripleStepPieceTypes) && count<KING_TYPE_TAG>(us) && type_of(m) != CASTLING)
  {
      Square king = type_of(moved_piece(m)) == KING ? to : square<KING_TYPE_TAG>(us);
      Bitboard occupied = type_of(m) == DROP ? pieces() : pieces() & ~square_bb(from);
      Bitboard captures = is_multi_move(m) ? path_capture_squares(m)
                        : type_of(m) == EN_PASSANT ? square_bb(capture_square(to)) : square_bb(to);
      Bitboard burned = removal_squares(m);
      if (type_of(moved_piece(m)) == KING && (burned & to)) return false;
      occupied = ((occupied & ~captures) | to) & ~burned;
      return !(attackers_to(king, occupied, ~us) & occupied & ~square_bb(to));
  }

  if (var->hasTypedAttacks && count<KING_TYPE_TAG>(us) && type_of(m) != CASTLING)
  {
      AttackView view = move_attack_view(m);
      Bitboard king = view.pieces(us, KING);
      return king && !attackers_to_view(lsb(king), ~us, view);
  }

  // En passant captures are a tricky special case. Because they are rather
  // uncommon, we do it simply by testing whether the king is attacked after
  // the move is made.
  if (type_of(m) == EN_PASSANT && count<KING_TYPE_TAG>(us))
  {
      Square ksq = square<KING_TYPE_TAG>(us);
      Square capsq = capture_square(to);
      Bitboard occupied = (pieces() ^ from ^ capsq) | to;

      assert(ep_squares() & to);
      assert(piece_on(to) == NO_PIECE);

      return !(attackers_to(ksq, occupied, ~us) & occupied);
  }

  if (type_of(m) == CASTLING && var->hasBurn)
  {
      Square destination = make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
      if ((burn_squares(m) & destination) && type_of(moved_piece(m)) == KING) return false;
  }

  // Castling moves generation does not check if the castling path is clear of
  // enemy attacks, it is delayed at a later time: now!
  if (type_of(m) == CASTLING)
  {
      // After castling, the rook and king final positions are the same in
      // Chess960 as they would be in standard chess.
      to = make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
      Direction step = to > from ? WEST : EAST;

      // Will the gate be blocked by king or rook?
      Square rto = to + (to_sq(m) > from_sq(m) ? WEST : EAST);
      if (is_gating(m) && (gating_square(m) == to || gating_square(m) == rto))
          return false;

      // Non-royal pieces can not be impeded from castling
      if (type_of(piece_on(from)) != KING)
          return true;

      if (var->hasTypedAttacks)
      {
          for (Square s = to; s != from; s += step)
          {
              AttackView walk(*this);
              walk.erase(from); walk.put(make_piece(us, KING), s);
              if (attackers_to_view(s, ~us, walk)) return false;
          }
          AttackView after = move_attack_view(m);
          return !attackers_to_view(to, ~us, after);
      }

      for (Square s = to; s != from; s += step)
          if (attackers_to(s, ~us)
              || (var->flyingGeneral && (attacks_bb(~us, ROOK, s, pieces() ^ from) & pieces(~us, KING))))
              return false;

      // In case of Chess960, verify if the Rook blocks some checks
      // For instance an enemy queen in SQ(FILE_A, RANK_1) when castling rook is in SQ(FILE_B, RANK_1).
      return !attackers_to(to, pieces() ^ to_sq(m), ~us);
  }

  if (is_multi_move(m) && count<KING_TYPE_TAG>(us))
  {
      Square ksq = type_of(moved_piece(m)) == KING ? to : square<KING_TYPE_TAG>(us);
      Bitboard occupied = (pieces() & ~square_bb(from) & ~path_capture_squares(m)) | to;
      return !(attackers_to(ksq, occupied, ~us) & occupied & ~square_bb(to));
  }

  Bitboard occupied = (type_of(m) != DROP ? pieces() ^ from : pieces()) | to;

  // Flying general rule and bikjang
  // In case of bikjang passing is always allowed, even when in check
  if (st->bikjang && is_pass(m))
      return true;
  if ((var->flyingGeneral && count<KING_TYPE_TAG>(us)) || st->bikjang)
  {
      Square s = type_of(moved_piece(m)) == KING ? to : square<KING_TYPE_TAG>(us);
      if (attacks_bb(~us, ROOK, s, occupied) & pieces(~us, KING) & ~square_bb(to))
          return false;
  }

  // Makpong rule
  if (var->makpongRule && checkers() && type_of(moved_piece(m)) == KING && (checkers() ^ to))
      return false;

  // If the moving piece is a king, check whether the destination square is
  // attacked by the opponent.
  if (type_of(moved_piece(m)) == KING)
      return !attackers_to(to, occupied, ~us);

  // Return early when without king
  if (!count<KING_TYPE_TAG>(us))
      return true;

  Bitboard janggiCannons = pieces(JANGGI_CANNON);
  if (type_of(moved_piece(m)) == JANGGI_CANNON)
      janggiCannons = (type_of(m) == DROP ? janggiCannons : janggiCannons ^ from) | to;
  else if (janggiCannons & to)
      janggiCannons ^= to;

  // A non-king move is legal if the king is not under attack after the move.
  return !(attackers_to(square<KING_TYPE_TAG>(us), occupied, ~us, janggiCannons) & ~SquareBB[to]);
}


/// Position::trading_rule_legal() classifies the complete move against each
/// configured target set and rejects it when a matching rule restricts it.

bool Position::trading_rule_legal(Move m) const {

  if (!capture(m))
      return true;

  PieceType attacker = type_of(moved_piece(m));
  uint16_t rowIndex = var->tradingRuleRowIndex[attacker];
  bool counterstrike = var->hasTradingCounterstrike && st->tradingCounterstrike
                    && !(var->tradingCounterstrikeTargets & st->tradingCounterstrikeAttacker)
                    && !(var->tradingCounterstrikeTargets & attacker);
  if (!rowIndex && !counterstrike)
      return true;

  Square from = from_sq(m);
  Square to = to_sq(m);

  struct TradingMoveFacts {
      PieceType firstCapture = NO_PIECE_TYPE;
      PieceType secondCapture = NO_PIECE_TYPE;
      Square firstCaptureSquare = SQ_NONE;
      Square secondCaptureSquare = SQ_NONE;
      PieceType thirdCapture = NO_PIECE_TYPE;
      Square thirdCaptureSquare = SQ_NONE;
      PieceType fourthCapture = NO_PIECE_TYPE, fifthCapture = NO_PIECE_TYPE;
      Square fourthCaptureSquare = SQ_NONE, fifthCaptureSquare = SQ_NONE;
      bool doubleMove = false;
      bool finalAdjacent = false;

      PieceSet captured_types() const {
          PieceSet captured = NO_PIECE_SET;
          if (firstCapture != NO_PIECE_TYPE)
              captured |= firstCapture;
          if (secondCapture != NO_PIECE_TYPE)
              captured |= secondCapture;
          if (thirdCapture != NO_PIECE_TYPE) captured |= thirdCapture;
          if (fourthCapture != NO_PIECE_TYPE) captured |= fourthCapture;
          if (fifthCapture != NO_PIECE_TYPE) captured |= fifthCapture;
          return captured;
      }

      Bitboard capture_squares(PieceSet targets, PieceSet allowCheckers, Bitboard checkingPieces) const {
          Bitboard squares = 0;
          if (firstCapture != NO_PIECE_TYPE && (targets & firstCapture)
              && !((allowCheckers & firstCapture) && (checkingPieces & firstCaptureSquare)))
              squares |= firstCaptureSquare;
          if (secondCapture != NO_PIECE_TYPE && (targets & secondCapture)
              && !((allowCheckers & secondCapture) && (checkingPieces & secondCaptureSquare)))
              squares |= secondCaptureSquare;
          if (thirdCapture != NO_PIECE_TYPE && (targets & thirdCapture)
              && !((allowCheckers & thirdCapture) && (checkingPieces & thirdCaptureSquare)))
              squares |= thirdCaptureSquare;
          if (fourthCapture != NO_PIECE_TYPE && (targets & fourthCapture)
              && !((allowCheckers & fourthCapture) && (checkingPieces & fourthCaptureSquare)))
              squares |= fourthCaptureSquare;
          if (fifthCapture != NO_PIECE_TYPE && (targets & fifthCapture)
              && !((allowCheckers & fifthCapture) && (checkingPieces & fifthCaptureSquare)))
              squares |= fifthCaptureSquare;
          return squares;
      }
  };

  TradingMoveFacts facts;
  facts.doubleMove = is_multi_move(m);
  facts.finalAdjacent = bool(attacks_bb<KING_TYPE_TAG>(from) & to);

  if (type_of(m) == LION_DOG || is_triple_move(m) || is_free_eagle_move(m))
  {
      Square path[MAX_PATH_SQUARES];
      int n = move_path(m, path), capture = 0;
      Bitboard seen = 0;
      for (int i = 0; i < n; ++i)
          if (!(seen & path[i]) && !empty(path[i]) && color_of(piece_on(path[i])) != sideToMove)
          {
              seen |= path[i];
              PieceType pt = type_of(piece_on(path[i]));
              if (capture == 0) { facts.firstCapture = pt; facts.firstCaptureSquare = path[i]; }
              else if (capture == 1) { facts.secondCapture = pt; facts.secondCaptureSquare = path[i]; }
              else if (capture == 2) { facts.thirdCapture = pt; facts.thirdCaptureSquare = path[i]; }
              else if (capture == 3) { facts.fourthCapture = pt; facts.fourthCaptureSquare = path[i]; }
              else { facts.fifthCapture = pt; facts.fifthCaptureSquare = path[i]; }
              ++capture;
          }
  }
  else if (facts.doubleMove)
  {
      Square via = type_of(m) == LION ? LionVia[from][lion_path_index(m)]
                 : is_hook(m) ? hook_sq(m) : double_move_sq(m);
      if (!empty(via) && color_of(piece_on(via)) != sideToMove)
      {
          facts.firstCapture = type_of(piece_on(via));
          facts.firstCaptureSquare = via;
      }
      if (to != from && !empty(to) && color_of(piece_on(to)) != sideToMove)
      {
          facts.secondCapture = type_of(piece_on(to));
          facts.secondCaptureSquare = to;
      }
  }
  else
  {
      Square victimSquare = type_of(m) == EN_PASSANT ? capture_square(to) : to;
      if (!empty(victimSquare) && color_of(piece_on(victimSquare)) != sideToMove)
      {
          facts.firstCapture = type_of(piece_on(victimSquare));
          facts.firstCaptureSquare = victimSquare;
      }
  }

  if (!(facts.captured_types()))
      return true;

  Bitboard checkingPieces = checkers();
  auto category_for = [&](PieceSet targets) {
      if (type_of(m) == LION_DOG || is_triple_move(m) || is_free_eagle_move(m))
      {
          PieceType types[] = {facts.firstCapture, facts.secondCapture, facts.thirdCapture, facts.fourthCapture, facts.fifthCapture};
          Square squares[] = {facts.firstCaptureSquare, facts.secondCaptureSquare, facts.thirdCaptureSquare, facts.fourthCaptureSquare, facts.fifthCaptureSquare};
          for (int i = 4; i >= 0; --i)
              if (types[i] && (targets & types[i])
                  && !((var->tradingRuleAllowCheckers & types[i]) && (checkingPieces & squares[i])))
              {
                  bool adjacent = bool(attacks_bb<KING_TYPE_TAG>(from) & squares[i]);
                  return i == 0 ? adjacent ? TRADING_ADJACENT : TRADING_DISTANT
                                : adjacent ? TRADING_ADJACENT_2_CAPTURE : TRADING_DISTANT_2_CAPTURE;
              }
          return TRADING_NONE;
      }
      bool firstTarget = facts.firstCapture != NO_PIECE_TYPE && (targets & facts.firstCapture)
                      && !((var->tradingRuleAllowCheckers & facts.firstCapture)
                           && (checkingPieces & facts.firstCaptureSquare));
      bool secondTarget = facts.secondCapture != NO_PIECE_TYPE && (targets & facts.secondCapture)
                       && !((var->tradingRuleAllowCheckers & facts.secondCapture)
                            && (checkingPieces & facts.secondCaptureSquare));

      if (!facts.doubleMove)
          return firstTarget ? facts.finalAdjacent ? TRADING_ADJACENT : TRADING_DISTANT
                             : TRADING_NONE;

      if (secondTarget)
          return facts.firstCapture == NO_PIECE_TYPE
               ? facts.finalAdjacent ? TRADING_ADJACENT : TRADING_DISTANT
               : facts.finalAdjacent ? TRADING_ADJACENT_2_CAPTURE : TRADING_DISTANT_2_CAPTURE;

      return firstTarget ? TRADING_ADJACENT : TRADING_NONE;
  };

  bool recapturable = false;
  bool recapturableKnown = false;
  if (rowIndex)
  for (const TradingRule& rule : var->tradingRuleRows[rowIndex - 1].rules)
  {
      TradingCategory category = category_for(rule.targets);
      if (category == TRADING_NONE
          || (rule.category != TRADING_ANY && rule.category != category)
          || (rule.restrictors && !(rule.restrictors & facts.firstCapture)))
          continue;

      if (rule.restriction == TRADING_IF_RECAPTURABLE)
      {
          // Under the JCSA whole-move interpretation, an ineligible connector
          // captured on the first leg still protects the target for this rule.
          bool connectorProtectsTarget = false;
          if (   var->tradingRuleJcsaConnector
              && rule.restrictors
              && facts.firstCaptureSquare != SQ_NONE
              && facts.secondCaptureSquare != SQ_NONE)
              connectorProtectsTarget = bool(attackers_to(facts.secondCaptureSquare,
                                                          pieces(), ~sideToMove)
                                             & facts.firstCaptureSquare);

          if (!recapturableKnown)
          {
              recapturable = geometrically_recapturable_after(m);
              recapturableKnown = true;
          }
          if (!recapturable && !connectorProtectsTarget)
              continue;
      }
      return false;
  }

  if (counterstrike)
  {
      Bitboard targetCaptures = facts.capture_squares(var->tradingCounterstrikeTargets,
                                                      var->tradingRuleAllowCheckers, checkingPieces);
      if (targetCaptures & ~st->tradingCounterstrikeSquares)
      {
          if (!recapturableKnown)
              recapturable = geometrically_recapturable_after(m);
          if (recapturable)
              return false;
      }
  }

  return true;
}


/// Position::geometrically_recapturable_after() tests whether the moving piece
/// is attacked on its destination in the resulting occupancy. Keeping this
/// policy separate allows variants to select legal recaptures in the future.

bool Position::geometrically_recapturable_after(Move m) const {

  if (var->hasTypedAttacks)
  {
      AttackView view = move_attack_view(m);
      Square to = to_sq(m);
      if (!view.piece_on(to) || color_of(view.piece_on(to)) != sideToMove) return false;
      if (attackers_to_view(to, ~sideToMove, view)) return true;
      if (!(var->burnImmunePieces & type_of(moved_piece(m))))
          for (PieceSet ps = var->burnPassivePieceTypes; ps;)
              if (attacks_bb<KING_TYPE_TAG>(to) & view.pieces(~sideToMove, pop_lsb(ps))) return true;
      return false;
  }

  Square from = from_sq(m);
  Square to = to_sq(m);
  Bitboard capturedSquares = 0;
  if (is_multi_move(m)) capturedSquares = path_capture_squares(m);
  else
      capturedSquares |= type_of(m) == EN_PASSANT ? capture_square(to) : to;

  Bitboard burned = removal_squares(m);
  if (burned & to) return false;
  capturedSquares |= burned;
  Bitboard occupied = (pieces() ^ from) & ~capturedSquares;
  occupied |= to;
  Bitboard recapturers = attackers_to(to, occupied, ~sideToMove)
                       & pieces(~sideToMove) & ~capturedSquares;
  if (!(var->burnImmunePieces & type_of(moved_piece(m))))
      for (PieceSet ps = var->burnPassivePieceTypes; ps;)
          if (attacks_bb<KING_TYPE_TAG>(to) & pieces(~sideToMove, pop_lsb(ps)) & ~capturedSquares) return true;
  return bool(recapturers);
}


/// Position::pseudo_legal() takes a random move and tests whether the move is
/// pseudo legal. It is used to validate moves from TT that can be corrupted
/// due to SMP concurrent access or hash position key aliasing.

bool Position::pseudo_legal(const Move m) const {

  Color us = sideToMove;
  Square from = from_sq(m);
  Square to = to_sq(m);
  // TT moves can contain unused encoded IDs or square padding. Validate
  // before any board, hand or type-indexed access.
  if (!is_ok(to) || (type_of(m) != DROP && !is_ok(from)))
      return false;
  if (type_of(m) == DROP
      && (dropped_piece_type(m) <= NO_PIECE_TYPE || dropped_piece_type(m) >= PIECE_TYPE_NB
          || in_hand_piece_type(m) <= NO_PIECE_TYPE || in_hand_piece_type(m) >= PIECE_TYPE_NB))
      return false;

  Piece pc = moved_piece(m);

  // Illegal moves to squares outside of board or to wall squares
  if (!(board_bb() & to))
      return false;

  // Use a fast check for piece drops
  if (type_of(m) == DROP)
      return   piece_drops()
            && pc != NO_PIECE
            && color_of(pc) == us
            && (can_drop(us, in_hand_piece_type(m)) || (two_boards() && allow_virtual_drop(us, type_of(pc))))
            && (drop_region(us, type_of(pc)) & ~pieces() & to)
            && (   type_of(pc) == in_hand_piece_type(m)
                || (drop_promoted() && type_of(pc) == promoted_piece_type(in_hand_piece_type(m))));

  // Use a slower but simpler function for uncommon cases
  // yet we skip the legality check of MoveList<LEGAL>().
  if (type_of(m) != NORMAL || is_gating(m) || var->hasBurn || var->tenjikuTripleStepPieceTypes || var->hasFreeze || var->hasMissile || var->hasContagiousCaptures)
      return checkers() ? MoveList<    EVASIONS>(*this).contains(m)
                        : MoveList<NON_EVASIONS>(*this).contains(m);

  //if walling, and walling is not optional, or they didn't move, do the checks.
  if (walling() && (!var->wallOrMove || (from==to)))
  {
      Bitboard wallsquares = st->wallSquares;

      // Illegal wall square placement
      if (!((board_bb() & ~((pieces() ^ from) | to)) & gating_square(m)))
          return false;
      if (!(var->wallingRegion[us] & gating_square(m)) || //putting a wall on disallowed square
          wallsquares & gating_square(m)) //or square already with a wall
          return false;
      if (walling_rule() == ARROW && !(moves_bb(us, type_of(pc), to, pieces() ^ from, st->wallSquares) & gating_square(m)))
          return false;
      if (walling_rule() == PAST && (from != gating_square(m)))
          return false;
      if (walling_rule() == EDGE)
      {
          Bitboard validsquares = board_bb() &
                  ((FileABB | file_bb(max_file()) | Rank1BB | rank_bb(max_rank())) |
                  ( shift_step<1>(wallsquares) | shift_step<-1>(wallsquares)
                  | shift_step<0, 1>(wallsquares) | shift_step<0, -1>(wallsquares)));
          if (!(validsquares & gating_square(m))) return false;
      };
  }

  // Ordinary moves must not decline a mandatory promotion, including when
  // all promotion targets are unavailable.
  PieceType pt = type_of(pc);
  PieceType rulePt = is_promoted(from) && unpromoted_piece_on(from)
                   ? type_of(unpromoted_piece_on(from)) : pt;
  if ((pt == PAWN || (promotion_pawn_types(us) & pt))
      && !sittuyin_promotion()
      && promotion_targets(us, pt, from, square_bb(to), false, true))
      return false;
  if ((is_promoted(from) ? piece_demotion() : promoted_piece_type(pt) != NO_PIECE_TYPE)
      && !sittuyin_promotion()
      && promotion_targets(us, rulePt, from, square_bb(to), true, true))
      return false;

  // Is not a promotion, so promotion piece must be empty
  if (promotion_type(m) != NO_PIECE_TYPE)
      return false;

  // If the 'from' square is not occupied by a piece belonging to the side to
  // move, the move is obviously not legal.
  if (pc == NO_PIECE || color_of(pc) != us)
      return false;

  // The destination square cannot be occupied by a friendly piece
  if (pieces(us) & to)
      return false;

  // Handle the special case of a pawn move
  if (type_of(pc) == PAWN && !(var->hasRangeJump && var->rangeJump[PAWN].geometry
      && (capture(m) ? var->rangeJump[PAWN].capture : var->rangeJump[PAWN].quiet)
      && (range_jump_targets(us, PAWN, from) & to)))
  {
      // We have already handled promotion moves, so destination
      // cannot be on the 8th/1st rank.

      if (   !(pawn_attacks_bb(us, from) & pieces(~us) & to)     // Not a capture
          && !((from + pawn_push(us) == to) && !(pieces() & to)) // Not a single push
          && !(   (from + 2 * pawn_push(us) == to)               // Not a double push
               && (double_step_region(us) & from)
               && !(pieces() & (to | (to - pawn_push(us)))))
          && !(   (from + 3 * pawn_push(us) == to)               // Not a triple push
               && (triple_step_region(us) & from)
               && !(pieces() & (to | (to - pawn_push(us)) | (to - 2 * pawn_push(us))))))
          return false;
  }
  else if (!((capture(m) ? attacks_from(us, type_of(pc), from) : moves_from(us, type_of(pc), from)) & to))
      return false;

  // Janggi cannon
  if (type_of(pc) == JANGGI_CANNON && (pieces(JANGGI_CANNON) & (between_bb(from, to) | to)))
       return false;

  // Evasions generator already takes care to avoid some kind of illegal moves
  // and legal() relies on this. We therefore have to take care that the same
  // kind of moves are filtered out here.
  if (!var->hasTypedAttacks && checkers() && !(checkers() & non_sliding_riders()))
  {
      if (type_of(pc) != KING)
      {
          // Double check? In this case a king move is required
          if (more_than_one(checkers()))
              return false;

          // Our move must be a blocking evasion or a capture of the checking piece
          Square checksq = lsb(checkers());
          if (  !(between_bb(square<KING_TYPE_TAG>(us), lsb(checkers())) & to)
              || ((LeaperAttacks[~us][type_of(piece_on(checksq))][checksq] & square<KING_TYPE_TAG>(us)) && !(checkers() & to)))
              return false;
      }
      // In case of king moves under check we have to remove king so as to catch
      // invalid moves like b1a1 when opposite queen is on c1.
      else if (attackers_to(to, pieces() ^ from, ~us))
          return false;
  }

  return true;
}


/// Position::gives_check() tests whether a pseudo-legal move gives a check

bool Position::gives_check(Move m) const {

  assert(is_ok(m));
  assert(color_of(moved_piece(m)) == sideToMove);

  Square from = from_sq(m);
  Square to = to_sq(m);

  // No check possible without king
  if (!count<KING_TYPE_TAG>(~sideToMove))
      return false;

  if (var->hasTypedAttacks)
  {
      AttackView view = move_attack_view(m);
      Bitboard king = view.pieces(~sideToMove, KING);
      return king && bool(attackers_to_view(lsb(king), sideToMove, view));
  }

  if ((var->hasLionDog || var->hasBurn || var->tenjikuTripleStepPieceTypes || is_path_promotion(m) || is_path_demotion(m)) && type_of(m) != CASTLING)
  {
      Bitboard occupied = (type_of(m) == DROP ? pieces() : pieces() & ~square_bb(from));
      if (is_multi_move(m)) occupied &= ~path_capture_squares(m);
      if (type_of(m) == EN_PASSANT) occupied &= ~square_bb(capture_square(to));
      occupied |= to;
      Bitboard burned = removal_squares(m);
      occupied &= ~burned;
      PieceType result = type_of(moved_piece(m));
      if (type_of(m) == PROMOTION) result = promotion_type(m);
      else if (is_path_promotion(m)) result = path_promotion_type(m);
      else if (type_of(m) == PIECE_PROMOTION) result = promoted_piece_type(result);
      else if (type_of(m) == PIECE_DEMOTION || is_path_demotion(m)) result = type_of(unpromoted_piece_on(from));
      Square king = square<KING_TYPE_TAG>(~sideToMove);
      bool direct = !(burned & to) && bool(attacks_bb(sideToMove, result == KING ? king_type() : result, to, occupied) & king);
      if (!(burned & to))
      {
          direct |= bool(multi_attack_targets(sideToMove, result, to, occupied) & king);
          if (var->tenjikuTripleStepPieceTypes & result)
              direct |= bool(area_attack_targets(sideToMove, result, to, occupied) & king);
          direct |= burn_attacks_square(sideToMove, result, to, king, occupied);
      }
      return direct || (attackers_to(king, occupied, sideToMove) & occupied & ~square_bb(to));
  }

  Bitboard occupied = (type_of(m) != DROP ? pieces() ^ from : pieces()) | to;
  Bitboard janggiCannons = pieces(JANGGI_CANNON);
  if (type_of(moved_piece(m)) == JANGGI_CANNON)
      janggiCannons = (type_of(m) == DROP ? janggiCannons : janggiCannons ^ from) | to;
  else if (janggiCannons & to)
      janggiCannons ^= to;

  // Is there a direct check?
  if (type_of(m) != PROMOTION && type_of(m) != PIECE_PROMOTION && type_of(m) != PIECE_DEMOTION && type_of(m) != CASTLING
      && !((var->petrifyOnCaptureTypes & type_of(moved_piece(m))) && capture(m)))
  {
      PieceType pt = type_of(moved_piece(m));
      if (pt == JANGGI_CANNON)
      {
          if (attacks_bb(sideToMove, pt, to, occupied) & attacks_bb(sideToMove, pt, to, occupied & ~janggiCannons) & square<KING_TYPE_TAG>(~sideToMove))
              return true;
      }
      else if (AttackRiderTypes[pt] & (HOPPING_RIDERS | ASYMMETRICAL_RIDERS))
      {
          if (attacks_bb(sideToMove, pt, to, occupied) & square<KING_TYPE_TAG>(~sideToMove))
              return true;
      }
      else if (check_squares(pt) & to)
          return true;
  }

  // Is there a discovered check?
  if (  ((type_of(m) != DROP && (blockers_for_king(~sideToMove) & from)) || (non_sliding_riders() & pieces(sideToMove)))
      && attackers_to(square<KING_TYPE_TAG>(~sideToMove), occupied, sideToMove, janggiCannons) & occupied)
      return true;

  // Is there a check by gated pieces?
  if (    is_gating(m)
      && attacks_bb(sideToMove, gating_type(m), gating_square(m), (pieces() ^ from) | to) & square<KING_TYPE_TAG>(~sideToMove))
      return true;

  // Petrified piece can't give check
  if ((var->petrifyOnCaptureTypes & type_of(moved_piece(m))) && capture(m))
      return false;

  // Is there a check by special diagonal moves?
  if (more_than_one(diagonal_lines() & (to | square<KING_TYPE_TAG>(~sideToMove))))
  {
      PieceType pt = type_of(moved_piece(m));
      PieceType diagType = pt == WAZIR ? FERS : pt == SOLDIER ? PAWN : pt == ROOK ? BISHOP : NO_PIECE_TYPE;
      if (diagType && (attacks_bb(sideToMove, diagType, to, occupied) & square<KING_TYPE_TAG>(~sideToMove)))
          return true;
      else if (pt == JANGGI_CANNON && (  rider_attacks_bb<RIDER_CANNON_DIAG>(to, occupied)
                                       & rider_attacks_bb<RIDER_CANNON_DIAG>(to, occupied & ~janggiCannons)
                                       & square<KING_TYPE_TAG>(~sideToMove)))
          return true;
  }

  switch (type_of(m))
  {
  case NORMAL:
  case DROP:
  case SPECIAL:
      return false;

  case PROMOTION:
      return attacks_bb(sideToMove, promotion_type(m), to, pieces() ^ from) & square<KING_TYPE_TAG>(~sideToMove);

  case PIECE_PROMOTION:
      return attacks_bb(sideToMove, promoted_piece_type(type_of(moved_piece(m))), to, pieces() ^ from) & square<KING_TYPE_TAG>(~sideToMove);

  case PIECE_DEMOTION:
      return attacks_bb(sideToMove, type_of(unpromoted_piece_on(from)), to, pieces() ^ from) & square<KING_TYPE_TAG>(~sideToMove);

  // En passant capture with check? We have already handled the case
  // of direct checks and ordinary discovered check, so the only case we
  // need to handle is the unusual case of a discovered check through
  // the captured pawn.
  case EN_PASSANT:
  {
      Square capsq = capture_square(to);
      Bitboard b = (pieces() ^ from ^ capsq) | to;

      return attackers_to(square<KING_TYPE_TAG>(~sideToMove), b) & pieces(sideToMove) & b;
  }
  default: //CASTLING
  {
      // Castling is encoded as 'king captures the rook'
      Square kfrom = from;
      Square rfrom = to;
      Square kto = make_square(rfrom > kfrom ? castling_kingside_file() : castling_queenside_file(), castling_rank(sideToMove));
      Square rto = kto + (rfrom > kfrom ? WEST : EAST);

      // Is there a discovered check?
      if (   castling_rank(WHITE) > RANK_1
          && ((blockers_for_king(~sideToMove) & rfrom) || (non_sliding_riders() & pieces(sideToMove)))
          && attackers_to(square<KING_TYPE_TAG>(~sideToMove), (pieces() ^ kfrom ^ rfrom) | rto | kto, sideToMove))
          return true;

      return   (PseudoAttacks[sideToMove][type_of(piece_on(rfrom))][rto] & square<KING_TYPE_TAG>(~sideToMove))
            && (attacks_bb(sideToMove, type_of(piece_on(rfrom)), rto, (pieces() ^ kfrom ^ rfrom) | rto | kto) & square<KING_TYPE_TAG>(~sideToMove));
  }
  }
}

/// Position::do_move() makes a move, and saves all information necessary
/// to a StateInfo object. The move is assumed to be legal. Pseudo-legal
/// moves should be filtered out before this function is called.

void Position::do_move(Move m, StateInfo& newSt, bool givesCheck) {

  assert(is_ok(m));
  assert(&newSt != st);

#ifndef NO_THREADS
  if (thisThread)
    thisThread->nodes.fetch_add(1, std::memory_order_relaxed);
#endif
  Key k = st->key ^ Zobrist::side;
  Bitboard oldPromoted = var->promotionVictimState ? promotedPieces : Bitboard(0);

  // Copy some fields of the old state to our new StateInfo object except the
  // ones which are going to be recalculated from scratch anyway and then switch
  // our state pointer to point to the new (ready to be updated) state.
  std::memcpy(static_cast<void*>(&newSt), static_cast<void*>(st), offsetof(StateInfo, key));
  newSt.previous = st;
  st = &newSt;
  st->move = m;

  // Increment ply counters. In particular, rule50 will be reset to zero later on
  // in case of a capture or a pawn move.
  ++gamePly;
  ++st->rule50;
  ++st->pliesFromNull;
  if (st->countingLimit)
      ++st->countingPly;

  // Used by NNUE
  st->accumulator.computed[WHITE] = false;
  st->accumulator.computed[BLACK] = false;
  auto& dp = st->dirtyPiece;
  dp.dirty_num = 1;

  Color us = sideToMove;
  Color them = ~us;
  Square from = from_sq(m);
  Square to = to_sq(m);
  Piece pc = moved_piece(m);
  PieceType contagiousTarget = var->hasContagiousCaptures ? contagious_promotion_type(m) : NO_PIECE_TYPE;
  if (var->hasContagiousCaptures)
  {
      st->contagiousTransformation = false;
      st->contagiousSourcePromoted = type_of(m) != DROP && is_promoted(from);
      st->contagiousUnpromotedSource = type_of(m) != DROP ? unpromoted_piece_on(from) : NO_PIECE;
  }
  Bitboard allPathCaptures = is_multi_move(m) ? path_capture_squares(m) : Bitboard(0);
  Piece captured = (is_multi_move(m)) && to == from ? NO_PIECE : piece_on(type_of(m) == EN_PASSANT ? capture_square(to) : to);
  bool jumpForEp = false;
  if (var->hasRangeJump && type_of(m) == NORMAL && var->rangeJump[type_of(pc)].geometry
      && ((type_of(pc) == PAWN && (std::abs(int(to) - int(from)) == 2 * NORTH
                               || std::abs(int(to) - int(from)) == 3 * NORTH))
          || ((PseudoMoves[1][us][type_of(pc)][from] & ~PseudoMoves[0][us][type_of(pc)][from]) & to)))
  {
      // A screened jump is not an ordinary initial advance. Determine this
      // before moving or burning pieces, while its screen is still present.
      const auto& spec = var->rangeJump[type_of(pc)];
      jumpForEp = (captured ? spec.capture : spec.quiet)
               && bool(range_jump_targets(us, type_of(pc), from) & to);
  }
  Square lionCapsq = SQ_NONE, secondLionCapsq = SQ_NONE;
  Piece lionCaptured = NO_PIECE, secondLionCaptured = NO_PIECE;
  if (is_multi_move(m) && !is_free_eagle_move(m))
  {
      Square path[3];
      int n = move_path(m, path);
      lionCapsq = path[0];
      lionCaptured = (allPathCaptures & lionCapsq) ? piece_on(lionCapsq) : NO_PIECE;
      if (n == 3)
      {
          secondLionCapsq = path[1];
          secondLionCaptured = secondLionCapsq != lionCapsq && (allPathCaptures & secondLionCapsq) ? piece_on(secondLionCapsq) : NO_PIECE;
      }
      if (to == lionCapsq || to == secondLionCapsq) captured = NO_PIECE;
  }
  Bitboard burned = var->hasArrivalEffects ? removal_squares(m) : Bitboard(0);
  Bitboard sweepCaptures = is_free_eagle_move(m) ? allPathCaptures & ~square_bb(to) : Bitboard(0);
  Bitboard sweepCounterstrike = 0;
  if (sweepCaptures && var->hasTradingCounterstrike)
      for (Bitboard b = sweepCaptures; b;)
      {
          Square s = pop_lsb(b);
          PieceType pt = type_of(piece_on(s));
          if ((var->tradingCounterstrikeTargets & pt)
              && !((var->tradingRuleAllowCheckers & pt) && (st->previous->checkersBB & s)))
              sweepCounterstrike |= s;
      }
  st->burnedPieces = burned | sweepCaptures;
  if (st->burnedPieces) st->promotedBycatch = st->demotedBycatch = 0;
  bool moverBurned = bool(burned & (type_of(m) == CASTLING
                           ? make_square(to > from ? castling_kingside_file() : castling_queenside_file(), castling_rank(us)) : to));
  st->lionSecondCaptureSquare = secondLionCapsq;
  st->lionSecondCapturedPiece = secondLionCaptured;
  st->lionSecondCapturedPromoted = secondLionCaptured && is_promoted(secondLionCapsq);
  st->lionSecondUnpromotedCapturedPiece = secondLionCaptured ? unpromoted_piece_on(secondLionCapsq) : NO_PIECE;
  if (to == from)
  {
      assert(is_multi_move(m) || (type_of(m) == PROMOTION && sittuyin_promotion()) || (is_pass(m) && (pass(us) || var->wallOrMove )));
      captured = NO_PIECE;
  }
  st->capturedpromoted = captured && is_promoted(to);
  st->unpromotedCapturedPiece = captured ? unpromoted_piece_on(to) : NO_PIECE;
  st->lionCapturedPiece = lionCaptured;
  st->lionCaptureSquare = lionCapsq;
  st->lionCapturedPromoted = lionCaptured && is_promoted(lionCapsq);
  st->lionUnpromotedCapturedPiece = lionCaptured ? unpromoted_piece_on(lionCapsq) : NO_PIECE;
  st->pass = is_pass(m);

  assert(color_of(pc) == us);
  assert(captured == NO_PIECE || color_of(captured) == (type_of(m) != CASTLING ? them : us));
  assert(type_of(captured) != KING);

  if (check_counting() && givesCheck)
      k ^= Zobrist::checks[us][st->checksRemaining[us]] ^ Zobrist::checks[us][--(st->checksRemaining[us])];

  if (type_of(m) == CASTLING)
  {
      assert(type_of(pc) != NO_PIECE_TYPE);
      assert(castling_rook_pieces(us) & type_of(captured));

      Square rfrom, rto;
      do_castling<true>(us, from, to, rfrom, rto);

      k ^= Zobrist::psq[captured][rfrom] ^ Zobrist::psq[captured][rto];
      captured = NO_PIECE;
  }

  if (captured)
  {
      Square capsq = to;

      if (type_of(m) == EN_PASSANT)
      {
          capsq = capture_square(to);
          st->captureSquare = capsq;

          assert(st->epSquares & to);
          assert(var->enPassantRegion[us] & to);
          assert(piece_on(to) == NO_PIECE);
      }

      // If the captured piece is a pawn, update pawn hash key, otherwise
      // update non-pawn material.
      if (type_of(captured) == PAWN)
          st->pawnKey ^= Zobrist::psq[captured][capsq];
      else
          st->nonPawnMaterial[them] -= PieceValue[MG][captured];

      if (Eval::useNNUE)
      {
          dp.dirty_num = 2;  // 1 piece moved, 1 piece captured
          dp.piece[1] = captured;
          dp.from[1] = capsq;
          dp.to[1] = SQ_NONE;
      }

      // Update board and piece lists
      bool capturedPromoted = is_promoted(capsq);
      Piece unpromotedCaptured = unpromoted_piece_on(capsq);
      remove_piece(capsq);

      if (type_of(m) == EN_PASSANT)
          board[capsq] = NO_PIECE;
      if (captures_to_hand())
      {
          Piece pieceToHand = !capturedPromoted || drop_loop() ? ~captured
                             : unpromotedCaptured ? ~unpromotedCaptured
                                                  : make_piece(~color_of(captured), main_promotion_pawn_type(color_of(captured)));
          add_to_hand(pieceToHand);
          k ^=  Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)] - 1]
              ^ Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)]];

          if (Eval::useNNUE)
          {
              dp.handPiece[1] = pieceToHand;
              dp.handCount[1] = pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)];
          }
      }
      else if (Eval::useNNUE)
          dp.handPiece[1] = NO_PIECE;

      // Update material hash key and prefetch access to materialTable
      k ^= Zobrist::psq[captured][capsq];
      st->materialKey ^= Zobrist::psq[captured][pieceCount[captured]];
#ifndef NO_THREADS
      if (thisThread)
        prefetch(thisThread->materialTable[material_key(var->endgameEval)]);
#endif
      // Reset rule 50 counter
      st->rule50 = 0;
  }

  auto remove_path_capture = [&](Piece pathVictim, Square pathSquare) {
      if (!pathVictim) return;
      // If the captured piece is a pawn, update pawn hash key, otherwise
      // update non-pawn material.
      if (type_of(pathVictim) == PAWN)
          st->pawnKey ^= Zobrist::psq[pathVictim][pathSquare];
      else
          st->nonPawnMaterial[them] -= PieceValue[MG][pathVictim];

      if (Eval::useNNUE)
      {
          dp.piece[dp.dirty_num] = pathVictim;
          dp.from[dp.dirty_num] = pathSquare;
          dp.to[dp.dirty_num] = SQ_NONE;
      }

      bool capturedPromoted = is_promoted(pathSquare);
      Piece unpromotedCaptured = unpromoted_piece_on(pathSquare);
      remove_piece(pathSquare);

      if (captures_to_hand())
      {
          Piece pieceToHand = !capturedPromoted || drop_loop() ? ~pathVictim
                             : unpromotedCaptured ? ~unpromotedCaptured
                                                  : make_piece(~color_of(pathVictim), main_promotion_pawn_type(color_of(pathVictim)));
          add_to_hand(pieceToHand);
          k ^=  Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)] - 1]
              ^ Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)]];

          if (Eval::useNNUE)
          {
              dp.handPiece[dp.dirty_num] = pieceToHand;
              dp.handCount[dp.dirty_num] = pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)];
          }
      }
      else if (Eval::useNNUE)
          dp.handPiece[dp.dirty_num] = NO_PIECE;

      if (Eval::useNNUE)
          dp.dirty_num++;

      // Update material hash key and prefetch access to materialTable
      k ^= Zobrist::psq[pathVictim][pathSquare];
      st->materialKey ^= Zobrist::psq[pathVictim][pieceCount[pathVictim]];
#ifndef NO_THREADS
      if (thisThread)
        prefetch(thisThread->materialTable[material_key(var->endgameEval)]);
#endif
      // Reset rule 50 counter
      st->rule50 = 0;
  };
  remove_path_capture(lionCaptured, lionCapsq);
  remove_path_capture(secondLionCaptured, secondLionCapsq);

  // Update hash key
  if (type_of(m) == DROP)
  {
      Piece pc_hand = make_piece(us, in_hand_piece_type(m));
      k ^=  Zobrist::psq[pc][to]
          ^ Zobrist::inHand[pc_hand][pieceCountInHand[color_of(pc_hand)][type_of(pc_hand)] - 1]
          ^ Zobrist::inHand[pc_hand][pieceCountInHand[color_of(pc_hand)][type_of(pc_hand)]];

      // Reset rule 50 counter for irreversible drops
      st->rule50 = 0;
  }
  else
  {
      k ^= Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to];

      // Reset rule 50 draw counter for irreversible moves
      // - irreversible pawn/piece promotions
      // - irreversible pawn moves
      if (    type_of(m) == PROMOTION
          || (type_of(m) == PIECE_PROMOTION && !piece_demotion())
          || (    (var->nMoveRuleTypes[us] & type_of(pc))
              && !(PseudoMoves[0][us][type_of(pc)][to] & from)))
          st->rule50 = 0;
  }

  // Reset en passant squares
  while (st->epSquares)
      k ^= Zobrist::enpassant[file_of(pop_lsb(st->epSquares))];

  // Capturing a rook on an intermediate landing also removes its rights.
  int lostRights = type_of(m) == DROP ? 0 : castlingRightsMask[from] | castlingRightsMask[to];
  for (Bitboard b = allPathCaptures; b;) lostRights |= castlingRightsMask[pop_lsb(b)];
  // Update castling rights if needed
  if (type_of(m) != DROP && !is_pass(m) && st->castlingRights && lostRights)
  {
      k ^= Zobrist::castling[st->castlingRights];
      st->castlingRights &= ~lostRights;

      // Remove castling rights from opponent on the same side if oppositeCastling
      if ((var->oppositeCastling) && (type_of(m) == CASTLING))
      {
        bool kingSide = to > from;
        st->castlingRights &= ~(~us & (kingSide ? KING_SIDE : QUEEN_SIDE));
      }
      k ^= Zobrist::castling[st->castlingRights];
  }

  // Flip enclosed pieces
  st->flippedPieces = 0;
  if (flip_enclosed_pieces() && !is_pass(m))
  {
      // Find end of rows to be flipped
      if (flip_enclosed_pieces() == REVERSI)
      {
          Bitboard b = attacks_bb(us, QUEEN, to, ~pieces(~us)) & ~PseudoAttacks[us][KING][to] & pieces(us);
          while(b)
              st->flippedPieces |= between_bb(pop_lsb(b), to) ^ to;
      }
      else
      {
          assert((flip_enclosed_pieces() == ATAXX) || (flip_enclosed_pieces() == QUADWRANGLE));
          if ((flip_enclosed_pieces() == ATAXX) || (flip_enclosed_pieces() == QUADWRANGLE && (PseudoAttacks[us][KING][to] & pieces(us) || type_of(m) == NORMAL)))
          {
              st->flippedPieces = PseudoAttacks[us][KING][to] & pieces(~us);
          }
      }

      // Flip pieces
      Bitboard to_flip = st->flippedPieces;
      while(to_flip)
      {
          Square s = pop_lsb(to_flip);
          Piece flipped = piece_on(s);
          Piece resulting = ~flipped;

          // remove opponent's piece
          remove_piece(s);
          k ^= Zobrist::psq[flipped][s];
          st->materialKey ^= Zobrist::psq[flipped][pieceCount[flipped]];
          st->nonPawnMaterial[them] -= PieceValue[MG][flipped];

          // add our piece
          put_piece(resulting, s);
          k ^= Zobrist::psq[resulting][s];
          st->materialKey ^= Zobrist::psq[resulting][pieceCount[resulting]-1];
          st->nonPawnMaterial[us] += PieceValue[MG][resulting];
      }
  }

  // Move the piece. The tricky Chess960 castling is handled earlier
  if (type_of(m) == DROP)
  {
      if (Eval::useNNUE)
      {
          // Add drop piece
          dp.piece[0] = pc;
          dp.handPiece[0] = make_piece(us, in_hand_piece_type(m));
          dp.handCount[0] = pieceCountInHand[us][in_hand_piece_type(m)];
          dp.from[0] = SQ_NONE;
          dp.to[0] = to;
      }

      drop_piece(make_piece(us, in_hand_piece_type(m)), pc, to);
      st->materialKey ^= Zobrist::psq[pc][pieceCount[pc]-1];
      if (type_of(pc) != PAWN)
          st->nonPawnMaterial[us] += PieceValue[MG][pc];
      // Set castling rights for dropped king or rook
      if (castling_dropped_piece() && rank_of(to) == castling_rank(us))
      {
          if (type_of(pc) == castling_king_piece(us) && file_of(to) == castling_king_file())
          {
              st->castlingKingSquare[us] = to;
              Bitboard castling_rooks =  pieces(us)
                                       & rank_bb(castling_rank(us))
                                       & (file_bb(FILE_A) | file_bb(max_file()));
              while (castling_rooks)
              {
                  Square s = pop_lsb(castling_rooks);
                  if (castling_rook_pieces(us) & type_of(piece_on(s)))
                      set_castling_right(us, s);
              }
          }
          else if (castling_rook_pieces(us) & type_of(pc))
          {
              if (   (file_of(to) == FILE_A || file_of(to) == max_file())
                  && piece_on(make_square(castling_king_file(), castling_rank(us))) == make_piece(us, castling_king_piece(us)))
              {
                  st->castlingKingSquare[us] = make_square(castling_king_file(), castling_rank(us));
                  set_castling_right(us, to);
              }
          }
      }
  }
  else if (type_of(m) != CASTLING)
  {
      if (Eval::useNNUE)
      {
          dp.piece[0] = pc;
          dp.from[0] = from;
          dp.to[0] = to;
      }

      move_piece(from, to);
  }

  // Arrival effects normally use the original type, with an explicit bonus
  // burn for selected promotion moves. A dead mover cannot
  // burn back or promote. Burn victims never enter a hand and never trigger
  // capture-based promotion; those policies were decided from direct captures.
  for (Bitboard b = burned | sweepCaptures; b;)
  {
      Square sq = pop_lsb(b);
      Piece victim = piece_on(sq);
      assert(victim);
      Piece unpromoted = unpromoted_piece_on(sq);
      bool promoted = is_promoted(sq);
      st->unpromotedBycatch[sq] = unpromoted ? unpromoted : victim;
      if (unpromoted) st->demotedBycatch |= sq;
      else if (is_promoted(sq)) st->promotedBycatch |= sq;
      remove_piece(sq);
      board[sq] = NO_PIECE;
      k ^= Zobrist::psq[victim][sq];
      st->materialKey ^= Zobrist::psq[victim][pieceCount[victim]];
      if (type_of(victim) == PAWN) st->pawnKey ^= Zobrist::psq[victim][sq];
      else st->nonPawnMaterial[color_of(victim)] -= PieceValue[MG][victim];
      if ((sweepCaptures & sq) && captures_to_hand())
      {
          Piece pieceToHand = !promoted || drop_loop() ? ~victim
                             : unpromoted ? ~unpromoted
                                          : make_piece(us, main_promotion_pawn_type(them));
          add_to_hand(pieceToHand);
          k ^= Zobrist::inHand[pieceToHand][count_in_hand(us, type_of(pieceToHand)) - 1]
             ^ Zobrist::inHand[pieceToHand][count_in_hand(us, type_of(pieceToHand))];
      }
      st->rule50 = 0;
      if (st->castlingRights & castlingRightsMask[sq])
      {
          k ^= Zobrist::castling[st->castlingRights];
          st->castlingRights &= ~castlingRightsMask[sq];
          k ^= Zobrist::castling[st->castlingRights];
      }
  }

  // Substitution replaces ordinary promotion, even for an already-promoted
  // source. Keep its original provenance only for undo; the replacement uses
  // the existing variable-promotion FEN form (target~).
  if (contagiousTarget && !moverBurned)
  {
      Piece replacement = make_piece(us, contagiousTarget);
      st->contagiousTransformation = true;
      st->promotionPawn = pc;
      remove_piece(to);
      put_piece(replacement, to, true);
      k ^= Zobrist::psq[pc][to] ^ Zobrist::psq[replacement][to];
      if (replacement != pc)
          st->materialKey ^= Zobrist::psq[replacement][pieceCount[replacement]-1]
                           ^ Zobrist::psq[pc][pieceCount[pc]];
      if (type_of(pc) == PAWN) st->pawnKey ^= Zobrist::psq[pc][to];
      else st->nonPawnMaterial[us] -= PieceValue[MG][pc];
      if (contagiousTarget == PAWN) st->pawnKey ^= Zobrist::psq[replacement][to];
      else if (contagiousTarget != KING) st->nonPawnMaterial[us] += PieceValue[MG][replacement];
      st->rule50 = 0;
  }

  // If the moving piece is a pawn do some special extra work
  if (type_of(pc) == PAWN)
  {
      if (!contagiousTarget && !moverBurned && (type_of(m) == PROMOTION || type_of(m) == PIECE_PROMOTION || is_path_promotion(m)))
      {
          Piece promotion = make_piece(us, is_path_promotion(m) ? path_promotion_type(m) : type_of(m) == PROMOTION ? promotion_type(m) : promoted_piece_type(PAWN));

          assert((promotion_zone(us, PAWN) & (square_bb(from) | to)) || sittuyin_promotion());
          assert(type_of(promotion) >= KNIGHT && type_of(promotion) < KING);

          st->promotionPawn = piece_on(to);
          remove_piece(to);
          put_piece(promotion, to, true, (type_of(m) == PIECE_PROMOTION || (is_path_promotion(m) && !is_path_pawn_promotion(m))) ? pc : NO_PIECE);

          if (Eval::useNNUE)
          {
              // Promoting pawn to SQ_NONE, promoted piece from SQ_NONE
              dp.to[0] = SQ_NONE;
              dp.handPiece[0] = NO_PIECE;
              dp.piece[dp.dirty_num] = promotion;
              dp.handPiece[dp.dirty_num] = NO_PIECE;
              dp.from[dp.dirty_num] = SQ_NONE;
              dp.to[dp.dirty_num] = to;
              dp.dirty_num++;
          }

          // Update hash keys
          k ^= Zobrist::psq[pc][to] ^ Zobrist::psq[promotion][to];
          st->pawnKey ^= Zobrist::psq[pc][to];
          st->materialKey ^=  Zobrist::psq[promotion][pieceCount[promotion]-1]
                            ^ Zobrist::psq[pc][pieceCount[pc]];

          // Update material
          st->nonPawnMaterial[us] += PieceValue[MG][promotion];
      }

      // Set en passant square(s) if the moved pawn can be captured
      else if (   !contagiousTarget && !moverBurned && !jumpForEp && type_of(m) != DROP
          && (   std::abs(int(to) - int(from)) == 2 * NORTH
              || std::abs(int(to) - int(from)) == 3 * NORTH))
      {
          if (   (var->enPassantRegion[them] & (to - pawn_push(us)))
              && ((pawn_attacks_bb(us, to - pawn_push(us)) & pieces(them, PAWN)) || var->enPassantTypes[them] & ~piece_set(PAWN))
              && !(walling() && gating_square(m) == to - pawn_push(us)))
          {
              st->epSquares |= to - pawn_push(us);
              k ^= Zobrist::enpassant[file_of(to)];
          }
          if (   std::abs(int(to) - int(from)) == 3 * NORTH
              && (var->enPassantRegion[them] & (to - 2 * pawn_push(us)))
              && ((pawn_attacks_bb(us, to - 2 * pawn_push(us)) & pieces(them, PAWN)) || var->enPassantTypes[them] & ~piece_set(PAWN))
              && !(walling() && gating_square(m) == to - 2 * pawn_push(us)))
          {
              st->epSquares |= to - 2 * pawn_push(us);
              k ^= Zobrist::enpassant[file_of(to)];
          }
      }

      // Update pawn hash key
      st->pawnKey ^= (type_of(m) != DROP ? Zobrist::psq[pc][from] : 0) ^ Zobrist::psq[pc][to];
  }
  else if (!contagiousTarget && !moverBurned && (type_of(m) == PROMOTION || type_of(m) == PIECE_PROMOTION || is_path_promotion(m)))
  {
      Piece promotion = make_piece(us, is_path_promotion(m) ? path_promotion_type(m) : type_of(m) == PROMOTION ? promotion_type(m) : promoted_piece_type(type_of(pc)));

      st->promotionPawn = piece_on(to);
      remove_piece(to);
      put_piece(promotion, to, true, (type_of(m) == PIECE_PROMOTION || (is_path_promotion(m) && !is_path_pawn_promotion(m))) ? pc : NO_PIECE);

      if (Eval::useNNUE)
      {
          // Promoting piece to SQ_NONE, promoted piece from SQ_NONE
          dp.to[0] = SQ_NONE;
          dp.handPiece[0] = NO_PIECE;
          dp.piece[dp.dirty_num] = promotion;
          dp.handPiece[dp.dirty_num] = NO_PIECE;
          dp.from[dp.dirty_num] = SQ_NONE;
          dp.to[dp.dirty_num] = to;
          dp.dirty_num++;
      }

      // Update hash keys
      k ^= Zobrist::psq[pc][to] ^ Zobrist::psq[promotion][to];
      st->materialKey ^=  Zobrist::psq[promotion][pieceCount[promotion]-1]
                        ^ Zobrist::psq[pc][pieceCount[pc]];

      // Update material
      st->nonPawnMaterial[us] += PieceValue[MG][promotion] - PieceValue[MG][pc];
  }
  else if (!contagiousTarget && !moverBurned && (type_of(m) == PIECE_DEMOTION || is_path_demotion(m)))
  {
      Piece demotion = unpromoted_piece_on(to);

      remove_piece(to);
      put_piece(demotion, to);

      if (Eval::useNNUE)
      {
          // Demoting piece to SQ_NONE, demoted piece from SQ_NONE
          dp.to[0] = SQ_NONE;
          dp.handPiece[0] = NO_PIECE;
          dp.piece[dp.dirty_num] = demotion;
          dp.handPiece[dp.dirty_num] = NO_PIECE;
          dp.from[dp.dirty_num] = SQ_NONE;
          dp.to[dp.dirty_num] = to;
          dp.dirty_num++;
      }

      // Update hash keys
      k ^= Zobrist::psq[pc][to] ^ Zobrist::psq[demotion][to];
      st->materialKey ^=  Zobrist::psq[demotion][pieceCount[demotion]-1]
                        ^ Zobrist::psq[pc][pieceCount[pc]];

      // Update material
      st->nonPawnMaterial[us] += PieceValue[MG][demotion] - PieceValue[MG][pc];
  }
  // Set en passant square(s) if the moved piece can be captured
  else if (   !moverBurned && !jumpForEp && type_of(m) != DROP
           && ((PseudoMoves[1][us][type_of(pc)][from] & ~PseudoMoves[0][us][type_of(pc)][from]) & to))
  {
      assert(type_of(pc) != PAWN);
      st->epSquares = between_bb(from, to) & var->enPassantRegion[them];
      for (Bitboard b = st->epSquares; b; )
          k ^= Zobrist::enpassant[file_of(pop_lsb(b))];
  }

  // Set capture piece
  st->capturedPiece = captured;

  // Record the one-ply counter-strike event. The attacker is the type before
  // promotion, and all configured target capture squares belong to this move.
  st->tradingCounterstrike = false;
  st->tradingCounterstrikeAttacker = NO_PIECE_TYPE;
  st->tradingCounterstrikeSquares = 0;
  if (var->hasTradingCounterstrike)
  {
      st->tradingCounterstrikeSquares |= sweepCounterstrike;
      Bitboard previousCheckers = st->previous->checkersBB;
      Square capturedSquare = type_of(m) == EN_PASSANT ? st->captureSquare : to;
      if (captured && (var->tradingCounterstrikeTargets & type_of(captured))
          && !((var->tradingRuleAllowCheckers & type_of(captured))
               && (previousCheckers & capturedSquare)))
          st->tradingCounterstrikeSquares |= capturedSquare;
      if (lionCaptured && (var->tradingCounterstrikeTargets & type_of(lionCaptured))
          && !((var->tradingRuleAllowCheckers & type_of(lionCaptured))
               && (previousCheckers & lionCapsq)))
          st->tradingCounterstrikeSquares |= lionCapsq;
      if (secondLionCaptured && (var->tradingCounterstrikeTargets & type_of(secondLionCaptured))
          && !((var->tradingRuleAllowCheckers & type_of(secondLionCaptured)) && (previousCheckers & secondLionCapsq)))
          st->tradingCounterstrikeSquares |= secondLionCapsq;
      if (st->tradingCounterstrikeSquares)
      {
          st->tradingCounterstrike = true;
          st->tradingCounterstrikeAttacker = type_of(pc);
      }
  }

  // Add gating piece
  if (is_gating(m))
  {
      Square gate = gating_square(m);
      Piece gating_piece = make_piece(us, gating_type(m));

      if (Eval::useNNUE)
      {
          // Add gating piece
          dp.piece[dp.dirty_num] = gating_piece;
          dp.handPiece[dp.dirty_num] = gating_piece;
          dp.handCount[dp.dirty_num] = pieceCountInHand[us][gating_type(m)];
          dp.from[dp.dirty_num] = SQ_NONE;
          dp.to[dp.dirty_num] = gate;
          dp.dirty_num++;
      }

      put_piece(gating_piece, gate);
      remove_from_hand(gating_piece);

      st->gatesBB[us] ^= gate;
      k ^= Zobrist::psq[gating_piece][gate];
      st->materialKey ^= Zobrist::psq[gating_piece][pieceCount[gating_piece]];
      st->nonPawnMaterial[us] += PieceValue[MG][gating_piece];
  }

  // Remove gates
  if (gating())
  {
      if (is_ok(from) && (gates(us) & from))
          st->gatesBB[us] ^= from;
      if (type_of(m) == CASTLING && (gates(us) & to_sq(m)))
          st->gatesBB[us] ^= to_sq(m);
      if (gates(them) & to)
          st->gatesBB[them] ^= to;
      if (seirawan_gating() && count_in_hand(us, ALL_PIECES) == 0 && !captures_to_hand())
          st->gatesBB[us] = 0;
  }

  // Remove king leaping right when aimed by a rook
  if (cambodian_moves() && type_of(pc) == ROOK && (square<KING_TYPE_TAG>(them) & gates(them) & attacks_bb<ROOK>(to)))
      st->gatesBB[them] ^= square<KING_TYPE_TAG>(them);


  // Remove the blast pieces
  if (captured && (blast_on_capture() || var->petrifyOnCaptureTypes))
  {
      std::memset(st->unpromotedBycatch, 0, sizeof(st->unpromotedBycatch));
      st->demotedBycatch = st->promotedBycatch = 0;
      Bitboard blastImmune = 0;
      for (PieceSet ps = blast_immune_types(); ps;){
          PieceType pt = pop_lsb(ps);
          blastImmune |= pieces(pt);
      };
      Bitboard blast = blast_on_capture() ? ((attacks_bb<KING_TYPE_TAG>(to) & ((pieces(WHITE) | pieces(BLACK)) ^ pieces(PAWN))) | to)
                       & (pieces() ^ blastImmune) : var->petrifyOnCaptureTypes & type_of(pc) ? square_bb(to) : Bitboard(0);
      while (blast)
      {
          Square bsq = pop_lsb(blast);
          Piece bpc = piece_on(bsq);
          Color bc = color_of(bpc);
          if (type_of(bpc) != PAWN)
              st->nonPawnMaterial[bc] -= PieceValue[MG][bpc];

          if (Eval::useNNUE)
          {
              dp.piece[dp.dirty_num] = bpc;
              dp.handPiece[dp.dirty_num] = NO_PIECE;
              dp.from[dp.dirty_num] = bsq;
              dp.to[dp.dirty_num] = SQ_NONE;
              dp.dirty_num++;
          }

          // Update board and piece lists
          // In order to not have to store the values of both board and unpromotedBoard,
          // demote promoted pieces, but keep promoted pawns as promoted,
          // and store demotion/promotion bitboards to disambiguate the piece state
          bool capturedPromoted = is_promoted(bsq);
          Piece unpromotedCaptured = unpromoted_piece_on(bsq);
          st->unpromotedBycatch[bsq] = unpromotedCaptured ? unpromotedCaptured : bpc;
          if (unpromotedCaptured)
              st->demotedBycatch |= bsq;
          else if (capturedPromoted)
              st->promotedBycatch |= bsq;
          remove_piece(bsq);
          board[bsq] = NO_PIECE;
          if (captures_to_hand())
          {
              Piece pieceToHand = !capturedPromoted || drop_loop() ? ~bpc
                                 : unpromotedCaptured ? ~unpromotedCaptured
                                                      : make_piece(~color_of(bpc), PAWN);
              add_to_hand(pieceToHand);
              k ^=  Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)] - 1]
                  ^ Zobrist::inHand[pieceToHand][pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)]];

              if (Eval::useNNUE)
              {
                  dp.handPiece[dp.dirty_num - 1] = pieceToHand;
                  dp.handCount[dp.dirty_num - 1] = pieceCountInHand[color_of(pieceToHand)][type_of(pieceToHand)];
              }
          }

          // Update material hash key
          k ^= Zobrist::psq[bpc][bsq];
          st->materialKey ^= Zobrist::psq[bpc][pieceCount[bpc]];
          if (type_of(bpc) == PAWN)
              st->pawnKey ^= Zobrist::psq[bpc][bsq];

          // Update castling rights if needed
          if (st->castlingRights && castlingRightsMask[bsq])
          {
             k ^= Zobrist::castling[st->castlingRights];
             st->castlingRights &= ~castlingRightsMask[bsq];
             k ^= Zobrist::castling[st->castlingRights];
          }

          // Make a wall square where the piece was
          if (bsq == to ? bool(var->petrifyOnCaptureTypes & type_of(bpc)) : var->petrifyBlastPieces)
          {
              st->wallSquares |= bsq;
              byTypeBB[ALL_PIECES] |= bsq;
              k ^= Zobrist::wall[bsq];
          }
      }
  }

  // Add gated wall square
  // if wallOrMove, only actually place the wall if they gave up their move
  if (walling() && (!var->wallOrMove || (from==to)))
  {
      // Reset wall squares for duck walling
      if (walling_rule() == DUCK)
      {
          Bitboard b = st->previous->wallSquares;
          byTypeBB[ALL_PIECES] ^= b;
          while (b)
              k ^= Zobrist::wall[pop_lsb(b)];
          st->wallSquares = 0;
      }
      st->wallSquares |= gating_square(m);
      byTypeBB[ALL_PIECES] |= gating_square(m);
      k ^= Zobrist::wall[gating_square(m)];
  }

  // Update the key with the final value
  if (var->promotionVictimState)
      for (Bitboard b = oldPromoted ^ promotedPieces; b;)
          k ^= Zobrist::promoted[pop_lsb(b)];
  st->key = k;
  // Calculate checkers bitboard (if move gives check)
  if (var->hasBurn || var->tenjikuTripleStepPieceTypes || var->hasTypedAttacks)
      givesCheck = count<KING_TYPE_TAG>(them) && bool(attackers_to(square<KING_TYPE_TAG>(them), us) & pieces(us));
  st->checkersBB = givesCheck ? attackers_to(square<KING_TYPE_TAG>(them), us) & pieces(us) : Bitboard(0);
  assert(givesCheck == bool(st->checkersBB));

  sideToMove = ~sideToMove;

  if (counting_rule())
  {
      if (counting_rule() != ASEAN_COUNTING && type_of(captured) == PAWN && count<ALL_PIECES>(~sideToMove) == 1 && !count<PAWN>() && count_limit(~sideToMove))
      {
          st->countingLimit = 2 * count_limit(~sideToMove);
          st->countingPly = 2 * count<ALL_PIECES>() - 1;
      }

      if ((!st->countingLimit || ((captured || type_of(m) == PROMOTION) && count<ALL_PIECES>(sideToMove) == 1)) && count_limit(sideToMove))
      {
          st->countingLimit = 2 * count_limit(sideToMove);
          st->countingPly = counting_rule() == ASEAN_COUNTING || count<ALL_PIECES>(sideToMove) > 1 ? 0 : 2 * count<ALL_PIECES>();
      }
  }

  // Update king attacks used for fast check detection
  set_check_info(st);

  // Calculate the repetition info. It is the ply distance from the previous
  // occurrence of the same position, negative in the 3-fold case, or zero
  // if the position was not repeated.
  st->repetition = 0;
  int end = captures_to_hand() ? st->pliesFromNull : std::min(st->rule50, st->pliesFromNull);
  if (end >= 4)
  {
      StateInfo* stp = st->previous->previous;
      for (int i = 4; i <= end; i += 2)
      {
          stp = stp->previous->previous;
          if (stp->key == st->key)
          {
              st->repetition = stp->repetition ? -i : i;
              break;
          }
      }
  }

  assert(pos_is_ok());
}


/// Position::undo_move() unmakes a move. When it returns, the position should
/// be restored to exactly the same state as before the move was made.

void Position::undo_move(Move m) {

  assert(is_ok(m));

  sideToMove = ~sideToMove;

  Color us = sideToMove;
  Square from = from_sq(m);
  Square to = to_sq(m);
  Piece pc = piece_on(to);

  assert(type_of(m) == DROP || empty(from) || type_of(m) == CASTLING || is_gating(m) || is_multi_move(m)
         || (type_of(m) == PROMOTION && sittuyin_promotion())
         || (is_pass(m) && (pass(us) || var->wallOrMove)));
  assert(type_of(st->capturedPiece) != KING);
  assert(type_of(st->lionCapturedPiece) != KING);

  // Reset wall squares
  byTypeBB[ALL_PIECES] ^= st->wallSquares ^ st->previous->wallSquares;

  // Add the blast pieces
  if (st->capturedPiece && (blast_on_capture() || var->petrifyOnCaptureTypes))
  {
      Bitboard blast = attacks_bb<KING_TYPE_TAG>(to) | to;
      while (blast)
      {
          Square bsq = pop_lsb(blast);
          Piece unpromotedBpc = st->unpromotedBycatch[bsq];
          Piece bpc = st->demotedBycatch & bsq ? make_piece(color_of(unpromotedBpc), promoted_piece_type(type_of(unpromotedBpc)))
                                               : unpromotedBpc;
          bool isPromoted = (st->promotedBycatch | st->demotedBycatch) & bsq;

          // Update board and piece lists
          if (bpc)
          {
              put_piece(bpc, bsq, isPromoted, st->demotedBycatch & bsq ? unpromotedBpc : NO_PIECE);
              if (captures_to_hand())
                  remove_from_hand(!drop_loop() && (st->promotedBycatch & bsq) ? make_piece(~color_of(unpromotedBpc), PAWN)
                                                                               : ~unpromotedBpc);
          }
      }
      // Reset piece since it exploded itself
      pc = piece_on(to);
  }

  // Burning and blast rules are mutually exclusive. Reuse the existing
  // bycatch provenance storage, while the burn mask identifies exact victims.
  for (Bitboard b = st->burnedPieces; b;)
  {
      Square sq = pop_lsb(b);
      Piece unpromoted = st->unpromotedBycatch[sq];
      bool mapped = bool(st->demotedBycatch & sq);
      Piece victim = mapped ? make_piece(color_of(unpromoted), promoted_piece_type(type_of(unpromoted))) : unpromoted;
      put_piece(victim, sq, bool((st->promotedBycatch | st->demotedBycatch) & sq), mapped ? unpromoted : NO_PIECE);
      if (is_free_eagle_move(m) && (between_bb(from, to) & ~square_bb(to) & sq) && captures_to_hand())
      {
          bool promoted = bool((st->promotedBycatch | st->demotedBycatch) & sq);
          Piece pieceInHand = !promoted || drop_loop() ? ~victim
                             : mapped ? ~unpromoted
                                      : make_piece(us, main_promotion_pawn_type(color_of(victim)));
          remove_from_hand(pieceInHand);
      }
  }
  bool moverBurned = bool(st->burnedPieces & to);
  pc = piece_on(to);

  // Remove gated piece
  if (is_gating(m))
  {
      Piece gating_piece = make_piece(us, gating_type(m));
      remove_piece(gating_square(m));
      board[gating_square(m)] = NO_PIECE;
      add_to_hand(gating_piece);
      st->gatesBB[us] |= gating_square(m);
  }

  if (var->hasContagiousCaptures && st->contagiousTransformation)
  {
      remove_piece(to);
      pc = st->promotionPawn;
      put_piece(pc, to, st->contagiousSourcePromoted, st->contagiousUnpromotedSource);
  }
  else if (!moverBurned && (type_of(m) == PROMOTION || is_path_pawn_promotion(m)))
  {
      assert((promotion_zone(us, is_path_pawn_promotion(m) ? type_of(st->promotionPawn) : PAWN)
              & (square_bb(from) | to)) || sittuyin_promotion());
      assert(type_of(pc) == (is_path_promotion(m) ? path_promotion_type(m) : promotion_type(m)));
      assert(type_of(pc) >= KNIGHT && type_of(pc) < KING);
      assert(is_path_pawn_promotion(m) || type_of(st->promotionPawn) == main_promotion_pawn_type(us) || !captures_to_hand());

      remove_piece(to);
      pc = st->promotionPawn;
      put_piece(pc, to);
  }
  else if (!moverBurned && (type_of(m) == PIECE_PROMOTION || is_path_promotion(m)))
  {
      Piece unpromotedPiece = unpromoted_piece_on(to);
      remove_piece(to);
      pc = unpromotedPiece;
      put_piece(pc, to);
  }
  else if (!moverBurned && (type_of(m) == PIECE_DEMOTION || is_path_demotion(m)))
  {
      remove_piece(to);
      Piece unpromotedPc = pc;
      pc = make_piece(us, promoted_piece_type(type_of(pc)));
      put_piece(pc, to, true, unpromotedPc);
  }

  if (type_of(m) == CASTLING)
  {
      Square rfrom, rto;
      do_castling<false>(us, from, to, rfrom, rto);
  }
  else
  {
      if (type_of(m) == DROP)
          undrop_piece(make_piece(us, in_hand_piece_type(m)), to); // Remove the dropped piece
      else
          move_piece(to, from); // Put the piece back at the source square

      if (st->capturedPiece)
      {
          Square capsq = to;

          if (type_of(m) == EN_PASSANT)
          {
              capsq = st->captureSquare;

              assert(st->previous->epSquares & to);
              assert(var->enPassantRegion[sideToMove] & to);
              assert(piece_on(capsq) == NO_PIECE);
          }

          put_piece(st->capturedPiece, capsq, st->capturedpromoted, st->unpromotedCapturedPiece); // Restore the captured piece
          if (captures_to_hand())
              remove_from_hand(!drop_loop() && st->capturedpromoted ? (st->unpromotedCapturedPiece ? ~st->unpromotedCapturedPiece
                                                                                                   : make_piece(~color_of(st->capturedPiece), main_promotion_pawn_type(us)))
                                                                    : ~st->capturedPiece);
      }
      if (st->lionCapturedPiece)
      {
          put_piece(st->lionCapturedPiece, st->lionCaptureSquare, st->lionCapturedPromoted, st->lionUnpromotedCapturedPiece);
          if (captures_to_hand())
              remove_from_hand(!drop_loop() && st->lionCapturedPromoted ? (st->lionUnpromotedCapturedPiece ? ~st->lionUnpromotedCapturedPiece
                                                                                                            : make_piece(~color_of(st->lionCapturedPiece), main_promotion_pawn_type(us)))
                                                                         : ~st->lionCapturedPiece);
      }
      if (st->lionSecondCapturedPiece)
      {
          put_piece(st->lionSecondCapturedPiece, st->lionSecondCaptureSquare, st->lionSecondCapturedPromoted, st->lionSecondUnpromotedCapturedPiece);
          if (captures_to_hand())
              remove_from_hand(!drop_loop() && st->lionSecondCapturedPromoted ? (st->lionSecondUnpromotedCapturedPiece ? ~st->lionSecondUnpromotedCapturedPiece
                                                                                                            : make_piece(~color_of(st->lionSecondCapturedPiece), main_promotion_pawn_type(us)))
                                                                         : ~st->lionSecondCapturedPiece);
      }
  }

  if (flip_enclosed_pieces())
  {
      // Flip pieces
      Bitboard to_flip = st->flippedPieces;
      while(to_flip)
      {
          Square s = pop_lsb(to_flip);
          Piece resulting = ~piece_on(s);
          remove_piece(s);
          put_piece(resulting, s);
      }
  }

  // Finally point our state pointer back to the previous state
  st = st->previous;
  --gamePly;

  assert(pos_is_ok());
}


/// Position::do_castling() is a helper used to do/undo a castling move. This
/// is a bit tricky in Chess960 where from/to squares can overlap.
template<bool Do>
void Position::do_castling(Color us, Square from, Square& to, Square& rfrom, Square& rto) {

  bool kingSide = to > from;
  rfrom = to; // Castling is encoded as "king captures friendly rook"
  to = make_square(kingSide ? castling_kingside_file() : castling_queenside_file(), castling_rank(us));
  rto = to + (kingSide ? WEST : EAST);

  Piece castlingKingPiece = piece_on(Do ? from : to);
  Piece castlingRookPiece = piece_on(Do ? rfrom : rto);

  if (Do && Eval::useNNUE)
  {
      auto& dp = st->dirtyPiece;
      dp.piece[0] = castlingKingPiece;
      dp.from[0] = from;
      dp.to[0] = to;
      dp.piece[1] = castlingRookPiece;
      dp.from[1] = rfrom;
      dp.to[1] = rto;
      dp.dirty_num = 2;
  }

  // Remove both pieces first since squares could overlap in Chess960
  remove_piece(Do ? from : to);
  remove_piece(Do ? rfrom : rto);
  board[Do ? from : to] = board[Do ? rfrom : rto] = NO_PIECE; // Since remove_piece doesn't do it for us
  put_piece(castlingKingPiece, Do ? to : from);
  put_piece(castlingRookPiece, Do ? rto : rfrom);
}


/// Position::do_null_move() is used to do a "null move": it flips
/// the side to move without executing any move on the board.

void Position::do_null_move(StateInfo& newSt) {

  assert(!checkers());
  assert(&newSt != st);

  std::memcpy(static_cast<void*>(&newSt), st, offsetof(StateInfo, accumulator));

  newSt.previous = st;
  st = &newSt;

  st->dirtyPiece.dirty_num = 0;
  st->tradingCounterstrike = false;
  st->tradingCounterstrikeAttacker = NO_PIECE_TYPE;
  st->tradingCounterstrikeSquares = 0;
  st->dirtyPiece.piece[0] = NO_PIECE; // Avoid checks in UpdateAccumulator()
  st->accumulator.computed[WHITE] = false;
  st->accumulator.computed[BLACK] = false;

  while (st->epSquares)
      st->key ^= Zobrist::enpassant[file_of(pop_lsb(st->epSquares))];

  st->key ^= Zobrist::side;
  prefetch(TT.first_entry(key()));

  ++st->rule50;
  st->pliesFromNull = 0;

  sideToMove = ~sideToMove;

  set_check_info(st);

  st->repetition = 0;

  assert(pos_is_ok());
}


/// Position::undo_null_move() must be used to undo a "null move"

void Position::undo_null_move() {

  assert(!checkers());

  st = st->previous;
  sideToMove = ~sideToMove;
}


/// Position::key_after() computes the new hash key after the given move. Needed
/// for speculative prefetch. It doesn't recognize special moves like castling,
/// en passant and promotions.

Key Position::key_after(Move m) const {

  Square from = from_sq(m);
  Square to = to_sq(m);
  Piece pc = moved_piece(m);
  Piece captured = piece_on(to);
  Key k = st->key ^ Zobrist::side;

  if (captured)
  {
      k ^= Zobrist::psq[captured][to];
      if (captures_to_hand())
      {
          Piece removeFromHand = !drop_loop() && is_promoted(to) ? make_piece(~color_of(captured), main_promotion_pawn_type(color_of(captured))) : ~captured;
          k ^= Zobrist::inHand[removeFromHand][pieceCountInHand[color_of(removeFromHand)][type_of(removeFromHand)] + 1]
              ^ Zobrist::inHand[removeFromHand][pieceCountInHand[color_of(removeFromHand)][type_of(removeFromHand)]];
      }
  }
  if (type_of(m) == DROP)
  {
      Piece pc_hand = make_piece(sideToMove, in_hand_piece_type(m));
      return k ^ Zobrist::psq[pc][to] ^ Zobrist::inHand[pc_hand][pieceCountInHand[color_of(pc_hand)][type_of(pc_hand)]]
            ^ Zobrist::inHand[pc_hand][pieceCountInHand[color_of(pc_hand)][type_of(pc_hand)] - 1];
  }

  return k ^ Zobrist::psq[pc][to] ^ Zobrist::psq[pc][from];
}


Value Position::blast_see(Move m) const {
  assert(is_ok(m));

  Square from = from_sq(m);
  Square to = to_sq(m);
  Color us = color_of(moved_piece(m));
  Bitboard fromto = type_of(m) == DROP ? square_bb(to) : from | to;
  Bitboard blast = ((attacks_bb<KING_TYPE_TAG>(to) & ~pieces(PAWN)) | fromto) & (pieces(WHITE) | pieces(BLACK));

  Value result = VALUE_ZERO;

  // Add the least valuable attacker for quiet moves
  if (!capture(m))
  {
      Bitboard attackers = attackers_to(to, pieces() ^ fromto, ~us);
      Value minAttacker = VALUE_INFINITE;

      while (attackers)
      {
          Square s = pop_lsb(attackers);
          if (   !(extinction_piece_types() & ALL_PIECES)
              && !(extinction_piece_types() & type_of(piece_on(s))))
              minAttacker = std::min(minAttacker, blast & s ? VALUE_ZERO : CapturePieceValue[MG][piece_on(s)]);
      }

      if (minAttacker == VALUE_INFINITE)
          return VALUE_ZERO;

      result += minAttacker;
      if (type_of(m) == DROP)
          result -= CapturePieceValue[MG][dropped_piece_type(m)];
  }

  // Sum up blast piece values
  bool extinctsUs = false;
  bool extinctsThem = false;
  std::array<int, PIECE_TYPE_CAPACITY> blastAdjustmentsUs = {};
  std::array<int, PIECE_TYPE_CAPACITY> blastAdjustmentsThem = {};
  while (blast)
  {
      Piece bpc = piece_on(pop_lsb(blast));
      if (has_extinction_condition())
      {
          std::array<int, PIECE_TYPE_CAPACITY>& adjustments = color_of(bpc) == us
                                                               ? blastAdjustmentsUs : blastAdjustmentsThem;
          --adjustments[type_of(bpc)];
          if (extinction_piece_types() & ALL_PIECES)
              --adjustments[ALL_PIECES];
      }
      else if (extinction_piece_types() & type_of(bpc))
      {
          if (color_of(bpc) == us)
              extinctsUs = true;
          else
              extinctsThem = true;
      }
      result += color_of(bpc) == us ? -CapturePieceValue[MG][bpc] : CapturePieceValue[MG][bpc];
  }

  if (has_extinction_condition())
  {
      extinctsUs = extinction_condition(us, blastAdjustmentsUs);
      extinctsThem = extinction_condition(~us, blastAdjustmentsThem);
  }

  // Evaluate extinctions
  if (!capture(m))
  {
      // For quiet moves, the opponent can decide whether to capture or not
      // so they can pick the better of the two
      if (extinctsThem && extinctsUs)
          return VALUE_ZERO;
      if (extinctsThem)
          return std::min(-extinction_value(), VALUE_ZERO);
      if (extinctsUs)
          return std::min(extinction_value(), VALUE_ZERO);
  }
  else
  {
      if (extinctsUs)
          return extinction_value();
      if (extinctsThem)
          return -extinction_value();
  }

  return capture(m) || must_capture() ? result - 1 : std::min(result, VALUE_ZERO);
}


/// Position::see_ge (Static Exchange Evaluation Greater or Equal) tests if the
/// SEE value of move is greater or equal to the given threshold. We'll use an
/// algorithm similar to alpha-beta pruning with a null window.

bool Position::see_ge(Move m, Value threshold) const {

  assert(is_ok(m));

  // Material alone cannot value royal capture or counter-baring, especially
  // when the variant reverses the outcome of remaining bare.
  if (baring_rule() || var->hasBurn || var->hasTypedAttacks)
      // Conventional SEE does not model burn bycatch or typed range-jump
      // blockers changing on each exchange. Search these moves instead.
      return true;

  // Only deal with normal moves, assume others pass a simple SEE
  if (type_of(m) != NORMAL && type_of(m) != DROP && type_of(m) != PIECE_PROMOTION)
      return VALUE_ZERO >= threshold;

  Square from = from_sq(m), to = to_sq(m);

  // nCheck
  if (check_counting() && color_of(moved_piece(m)) == sideToMove && gives_check(m))
      return true;

  // Atomic explosion SEE
  if (blast_on_capture())
      return blast_see(m) >= threshold;

  // Extinction
  if (extinction_value() != VALUE_NONE && piece_on(to))
  {
      if (has_extinction_condition())
      {
          std::array<int, PIECE_TYPE_CAPACITY> adjustments = {};
          --adjustments[type_of(piece_on(to))];
          if (extinction_piece_types() & ALL_PIECES)
              --adjustments[ALL_PIECES];
          if (extinction_condition(~sideToMove, adjustments))
              return extinction_value() < VALUE_ZERO;
      }
      else if (   (   (extinction_piece_types() & type_of(piece_on(to)))
                   && pieceCount[piece_on(to)] == extinction_piece_count() + 1)
               || (   (extinction_piece_types() & ALL_PIECES)
                   && count<ALL_PIECES>(~sideToMove) == extinction_piece_count() + 1))
          return extinction_value() < VALUE_ZERO;
  }

  // Do not evaluate SEE if value would be unreliable
  if (must_capture() || !checking_permitted() || is_gating(m) || count<CLOBBER_PIECE>() == count<ALL_PIECES>())
      return VALUE_ZERO >= threshold;

  int swap = PieceValue[MG][piece_on(to)] - threshold;
  if (swap < 0)
      return false;

  swap = PieceValue[MG][moved_piece(m)] - swap;
  if (swap <= 0)
      return true;

  // Petrification ends SEE
  if (var->petrifyOnCaptureTypes & type_of(moved_piece(m)) && capture(m))
      return false;

  Bitboard occupied = (type_of(m) != DROP ? pieces() ^ from : pieces()) ^ to;
  Color stm = color_of(moved_piece(m));
  Bitboard attackers = attackers_to(to, occupied);
  Bitboard stmAttackers, bb;
  int res = 1;

  // Flying general rule
  if (var->flyingGeneral)
  {
      if (attackers & pieces(stm, KING))
          attackers |= attacks_bb(stm, ROOK, to, occupied & ~pieces(ROOK)) & pieces(~stm, KING);
      if (attackers & pieces(~stm, KING))
          attackers |= attacks_bb(~stm, ROOK, to, occupied & ~pieces(ROOK)) & pieces(stm, KING);
  }

  // Janggi cannons can not capture each other
  if (type_of(moved_piece(m)) == JANGGI_CANNON && !(attackers & pieces(~stm) & ~pieces(JANGGI_CANNON)))
      attackers &= ~pieces(~stm, JANGGI_CANNON);

  while (true)
  {
      stm = ~stm;
      attackers &= occupied;

      // If stm has no more attackers then give up: stm loses
      if (!(stmAttackers = attackers & pieces(stm)))
          break;

      // Don't allow pinned pieces to attack as long as there are
      // pinners on their original square.
      if (pinners(~stm) & occupied)
          stmAttackers &= ~blockers_for_king(stm);

      // Ignore distant sliders
      if (walling_rule() == DUCK)
          stmAttackers &= attacks_bb<KING_TYPE_TAG>(to) | ~(pieces(BISHOP, ROOK) | pieces(QUEEN));

      if (!stmAttackers)
          break;

      res ^= 1;

      // Locate and remove the next least valuable attacker, and add to
      // the bitboard 'attackers' any X-ray attackers behind it.
      if ((bb = stmAttackers & pieces(PAWN)))
      {
          if ((swap = PawnValueMg - swap) < res)
              break;

          occupied ^= least_significant_square_bb(bb);
          attackers |= attacks_bb<BISHOP>(to, occupied) & pieces(BISHOP, QUEEN);
      }

      else if ((bb = stmAttackers & pieces(KNIGHT)))
      {
          if ((swap = KnightValueMg - swap) < res)
              break;

          occupied ^= least_significant_square_bb(bb);
      }

      else if ((bb = stmAttackers & pieces(BISHOP)))
      {
          if ((swap = BishopValueMg - swap) < res)
              break;

          occupied ^= least_significant_square_bb(bb);
          attackers |= attacks_bb<BISHOP>(to, occupied) & pieces(BISHOP, QUEEN);
      }

      else if ((bb = stmAttackers & pieces(ROOK)))
      {
          if ((swap = RookValueMg - swap) < res)
              break;

          occupied ^= least_significant_square_bb(bb);
          attackers |= attacks_bb<ROOK>(to, occupied) & pieces(ROOK, QUEEN);
      }

      else if ((bb = stmAttackers & pieces(QUEEN)))
      {
          if ((swap = QueenValueMg - swap) < res)
              break;

          occupied ^= least_significant_square_bb(bb);
          attackers |=  (attacks_bb<BISHOP>(to, occupied) & pieces(BISHOP, QUEEN))
                      | (attacks_bb<ROOK  >(to, occupied) & pieces(ROOK  , QUEEN));
      }

      // fairy pieces
      // pick next piece without considering value
      else if ((bb = stmAttackers & ~pieces(KING)))
      {
          if ((swap = PieceValue[MG][piece_on(lsb(bb))] - swap) < res)
              break;

          occupied ^= lsb(bb);
      }

      else // KING
           // If we "capture" with the king but opponent still has attackers,
           // reverse the result.
          return (attackers & ~pieces(stm)) ? res ^ 1 : res;
  }

  return bool(res);
}

/// Position::is_optional_game_end() tests whether the position may end the game by
/// 50-move rule, by repetition, or a variant rule that allows a player to claim a game result.

bool Position::is_optional_game_end(Value& result, int ply, int countStarted) const {
  return is_rule_game_end(result, ply, countStarted, false, 0);
}

bool Position::is_mandatory_game_end(Value& result, int repetitionCount) const {
  if (is_insufficient_material_draw())
  {
      result = VALUE_DRAW;
      return true;
  }
  if (game_ply_limit_reached())
  {
      result = var->gamePlyLimitValue;
      return true;
  }
  return is_rule_game_end(result, 0, 0, true, repetitionCount);
}

bool Position::is_insufficient_material_draw() const {
  if (var->orthodoxInsufficientMaterial)
      return !pieces(PAWN, ROOK) && !pieces(QUEEN)
          && has_insufficient_material(WHITE, *this) && has_insufficient_material(BLACK, *this);

  if (!var->uses_material_combo_draws())
      return false;

  const auto& combos = var->insufficientMaterialCombos;
  const int handPieces = count_in_hand(ALL_PIECES);
  const int totalPieces = count<ALL_PIECES>() + handPieces;
  if (std::none_of(combos.begin(), combos.end(),
                   [totalPieces](const auto& combo) { return combo.totalPieces == totalPieces; }))
      return false;

  Key key = st->materialKey;
  if (handPieces)
      for (Color color : {WHITE, BLACK})
          for (PieceSet types = piece_types(); types;)
          {
              PieceType pt = pop_lsb(types);
              for (int occurrence = count(color, pt); occurrence < count_with_hand(color, pt); ++occurrence)
                  key ^= material_count_key(make_piece(color, pt), occurrence);
          }

  for (const auto& combo : combos)
      if (combo.totalPieces == totalPieces && combo.key == key
          && std::all_of(combo.counts.begin(), combo.counts.end(), [this](const auto& entry) {
                 return count_with_hand(color_of(entry.first), type_of(entry.first)) == entry.second;
             }))
          return true;
  return false;
}

bool Position::is_rule_game_end(Value& result, int ply, int countStarted,
                                bool mandatory, int repetitionCount) const {

  const int moveLimit = mandatory ? var->mandatory_n_move_rule() : n_move_rule();
  const int foldLimit = mandatory ? var->mandatory_n_fold_rule() : n_fold_rule();

  // n-move rule
  if (moveLimit && st->rule50 / 2 >= moveLimit
      && (mandatory || !checkers() || MoveList<LEGAL>(*this).size()))
  {
      int offset = 0;
      if (var->chasingRule == AXF_CHASING && st->pliesFromNull >= 20)
      {
          int end = std::min(st->rule50, st->pliesFromNull);
          StateInfo* stp = st;
          int checkThem = bool(stp->checkersBB);
          int checkUs = bool(stp->previous->checkersBB);
          for (int i = 2; i < end; i += 2)
          {
              stp = stp->previous->previous;
              checkThem += bool(stp->checkersBB);
              checkUs += bool(stp->previous->checkersBB);
          }
          offset = 2 * std::max(std::max(checkThem, checkUs) - 10, 0) + 20 * (CurrentProtocol == UCCI || CurrentProtocol == UCI_CYCLONE);
      }
      if ((st->rule50 - offset) / 2 >= moveLimit)
      {
          result = var->materialCounting ? convert_mate_value(material_counting_result(), ply) : VALUE_DRAW;
          return true;
      }
  }

  // n-fold repetition
  if (foldLimit && (!repetitionCount || repetitionCount >= foldLimit))
  {
      const Value foldValue = var->nFoldValueAbsolute && sideToMove == BLACK ? -var->nFoldValue
                                                                           : var->nFoldValue;
      // With an exact replay count, only sequence-sensitive variants need the history walk.
      if (mandatory && (foldLimit == 1
          || (repetitionCount && !var->perpetualCheckIllegal && var->chasingRule == NO_CHASING)))
      {
          result = foldValue == VALUE_DRAW && var->materialCounting ? material_counting_result() : foldValue;
          return true;
      }

      int end = mandatory || captures_to_hand() ? st->pliesFromNull
                                                : std::min(st->rule50, st->pliesFromNull);

      const int firstDistance = mandatory ? 2 : 4; // Passes can repeat a position in two plies.
      if (end >= firstDistance)
      {
          StateInfo* stp = st->previous->previous;
          int cnt = 0;
          bool perpetualThem = var->perpetualCheckIllegal && st->checkersBB && stp->checkersBB;
          bool perpetualUs = var->perpetualCheckIllegal && st->previous->checkersBB && stp->previous->checkersBB;
          Bitboard chaseThem = undo_move_board(st->chased, st->previous->move) & stp->chased;
          Bitboard chaseUs = undo_move_board(st->previous->chased, stp->move) & stp->previous->chased;
          int moveRepetition = !mandatory && var->moveRepetitionIllegal
                               && type_of(st->move) == NORMAL
                               && !st->previous->checkersBB && !stp->previous->checkersBB
                               && (board_bb(~side_to_move(), type_of(piece_on(to_sq(st->move)))) & board_bb(side_to_move(), KING))
                               ? (stp->move == reverse_move(st->move) ? 2 : is_pass(stp->move) ? 1 : 0) : 0;

          for (int i = firstDistance; i <= end; i += 2)
          {
              // Janggi repetition rule
              if (moveRepetition > 0)
              {
                  if (i + 1 <= end && stp->previous->previous->previous->checkersBB)
                      moveRepetition = 0;
                  else if (moveRepetition < 4)
                  {
                      if (stp->previous->previous->move == reverse_move((moveRepetition == 1 ? st : stp)->move))
                          moveRepetition++;
                      else
                          moveRepetition = 0;
                  }
                  else
                  {
                      assert(moveRepetition == 4);
                      if (!stp->previous->previous->capturedPiece && from_sq(stp->move) == to_sq(stp->previous->previous->move))
                      {
                          result = VALUE_MATE;
                          return true;
                      }
                      else
                          moveRepetition = 0;
                  }
              }
              if (i > 2)
              {
                  // Chased pieces are empty when there is no previous move.
                  if (i != st->pliesFromNull)
                      chaseThem = undo_move_board(chaseThem, stp->previous->move) & stp->previous->previous->chased;
                  stp = stp->previous->previous;
                  perpetualThem &= bool(stp->checkersBB);
              }

              // Return a draw score if a position repeats once earlier but strictly
              // after the root, or repeats twice before or at the root.
              if (   stp->key == st->key
                  && ++cnt + 1 >= (ply > i && !moveRepetition && !chaseUs && !chaseThem && !perpetualUs && !perpetualThem ? 2 : foldLimit))
              {
                  result = convert_mate_value(  (perpetualThem || perpetualUs) ? (!perpetualUs ? VALUE_MATE : !perpetualThem ? -VALUE_MATE : VALUE_DRAW)
                                              : (chaseThem || chaseUs) ? (!chaseUs ? VALUE_MATE : !chaseThem ? -VALUE_MATE : VALUE_DRAW)
                                              : foldValue, ply);
                  if (result == VALUE_DRAW && var->materialCounting)
                      result = convert_mate_value(material_counting_result(), ply);
                  return true;
              }

              if (i + 1 <= end)
              {
                  perpetualUs &= bool(stp->previous->checkersBB);
                  chaseUs = undo_move_board(chaseUs, stp->move) & stp->previous->chased;
              }
          }
      }
  }

  if (mandatory)
      return false;

  // counting rules
  if (   counting_rule()
      && st->countingLimit
      && counting_ply(countStarted) > counting_limit(countStarted)
      && (!checkers() || MoveList<LEGAL>(*this).size()))
  {
      result = VALUE_DRAW;
      return true;
  }

  // sittuyin stalemate due to optional promotion (3.9 c.7)
  if (   sittuyin_promotion()
      && count<ALL_PIECES>(sideToMove) == 2
      && count<PAWN>(sideToMove) == 1
      && !checkers())
  {
      bool promotionsOnly = true;
      for (const auto& m : MoveList<LEGAL>(*this))
          if (type_of(m) != PROMOTION)
          {
              promotionsOnly = false;
              break;
          }
      if (promotionsOnly)
      {
          result = VALUE_DRAW;
          return true;
      }
  }

  return false;
}

/// Position::is_immediate_game_end() tests whether the position ends the game
/// immediately by a variant rule, i.e., there are no more legal moves.
/// Candidate baring outcomes also resolve checkmate/stalemate precedence.

bool Position::is_immediate_game_end(Value& result, int ply) const {

  // Baring is relative to the previous mover (~sideToMove). Royal capture
  // takes precedence over mutual baring and overlapping extinction rules.
  bool baring = baring_rule();
  int royalCountUs = 0, royalCountThem = 0;
  if (baring)
  {
      for (PieceSet ps = var->baringRoyalTypes; ps;)
      {
          PieceType pt = pop_lsb(ps);
          royalCountUs += count_with_hand(sideToMove, pt);
          royalCountThem += count_with_hand(~sideToMove, pt);
      }
      if (!royalCountUs)
      {
          result = convert_mate_value(var->baringValue, ply);
          return true;
      }
  }

  // Extinction
  // Extinction does not apply for pseudo-royal pieces, because they can not be captured
  if (extinction_value() != VALUE_NONE && (!var->extinctionPseudoRoyal || blast_on_capture()))
  {
      for (Color c : { ~sideToMove, sideToMove })
      {
          if (has_extinction_condition())
          {
              if (extinction_condition(c) && (!extinction_claim() || c != sideToMove))
              {
                  result = c == sideToMove ? extinction_value(ply) : -extinction_value(ply);
                  return true;
              }
          }
          else for (PieceSet ps = extinction_piece_types(); ps;)
          {
              PieceType pt = pop_lsb(ps);
              if (   count_with_hand( c, pt) <= var->extinctionPieceCount
                  && count_with_hand(~c, pt) >= var->extinctionOpponentPieceCount + (extinction_claim() && c == sideToMove))
              {
                  result = c == sideToMove ? extinction_value(ply) : -extinction_value(ply);
                  return true;
              }
          }
      }
  }
  // A bare player gets one reply. After that reply, counter-baring draws and
  // remaining bare has the configured result. Unrelated extinction objectives
  // (e.g. treasure) above retain their own result.
  if (baring && royalCountThem == 1 && count_with_hand(~sideToMove, ALL_PIECES) == 1)
  {
      // Probe underlying moves: MoveList<LEGAL> calls this method recursively.
      // Checkmate and stalemate retain precedence over a baring result.
      auto findReply = [&](const auto& moves) {
          for (const auto& m : moves)
              if (legal(m) && !virtual_drop(m))
                  return true;
          return false;
      };
      bool hasReply = checkers() ? findReply(MoveList<EVASIONS>(*this))
                                : findReply(MoveList<NON_EVASIONS>(*this));
      result = !hasReply ? (checkers() ? checkmate_value(ply) : stalemate_value(ply))
             : royalCountUs == 1 && count_with_hand(sideToMove, ALL_PIECES) == 1 ? VALUE_DRAW
             : convert_mate_value(-var->baringValue, ply);
      return true;
  }

  // capture the flag
  // A flag win by the side to move is only possible if flagMove or flagPieceSafe are enabled
  // and they already reached the flag region the move before.
  // In the case both colors reached it, it is a draw for flagPieceSafe or if white's king was first (special case for racing kings).
  if ((flag_move() || var->flagPieceSafe) && flag_reached(sideToMove))
  {
      result = ((flag_move() && sideToMove == WHITE && flag_piece(~sideToMove) == KING)
                 || (var->flagPieceSafe && !flag_move())) && flag_reached(~sideToMove) ? VALUE_DRAW : mate_in(ply);
      return true;
  }
  // A direct flag win is possible if the opponent does not get an extra flag move
  // or we can detect early for kings that they won't be able to reach the flag region
  // Note: This condition has to be after the above, since both might be true e.g. in racing kings.
  if (   (!flag_move() || var->flagPieceSafe || flag_piece(sideToMove) == KING) // we can do early win detection only for the king
       && flag_reached(~sideToMove))
  {
      bool gameEnd = true;
      // Check whether king can move to CTF zone (racing kings) to draw
      if (   flag_move() && flag_piece(sideToMove) == KING && sideToMove == BLACK && !checkers() && count<KING_TYPE_TAG>(sideToMove)
          && (flag_region(sideToMove) & attacks_from(sideToMove, KING, square<KING_TYPE_TAG>(sideToMove))))
      {
          assert(flag_piece(sideToMove) == KING);
          for (const auto& m : MoveList<NON_EVASIONS>(*this))
              if (type_of(moved_piece(m)) == KING && (flag_region(sideToMove) & to_sq(m)) && legal(m))
              {
                  gameEnd = false;
                  break;
              }
      }
      if (gameEnd)
      {
          result = mated_in(ply);
          return true;
      }
  }

  // Castle chess
  if (var->castlingWins)
  {
      if (st->pliesFromNull > 0 && type_of(st->move) == CASTLING)
      {
          // check for victory first, because castling also removes castling rights.
          CastlingRights justCastled = ~sideToMove & ((from_sq(st->move) < to_sq(st->move)) ? KING_SIDE : QUEEN_SIDE);
          if (var->castlingWins & justCastled)
          {
              result = mated_in(ply);
              return true;
          }
      }
      // We check the opponent side first, because a rook capturing a rook could remove both sides castling rights,
      // which should likely be seen as losing, analogous to extinction rules.
      for (Color c : { ~sideToMove, sideToMove })
          if ((c & var->castlingWins) && !(c & var->castlingWins & st->castlingRights))
          {
              // player permanently losing castling rights. either through moving a castling piece,
              // or having their rook captured.
              result = c == sideToMove ? mated_in(ply) : mate_in(ply);
              return true;
          }
  }

  // nCheck
  if (check_counting() && checks_remaining(~sideToMove) == 0)
  {
      result = mated_in(ply);
      return true;
  }

  //Calculate eligible pieces for connection once.
  Bitboard connectPieces = 0;
  for (PieceSet ps = connect_piece_types(); ps;){
      PieceType pt = pop_lsb(ps);
      connectPieces |= pieces(pt);
  };
  connectPieces &= pieces(~sideToMove);

  // Connect-n
  if (connect_n() > 0)
  {
      Bitboard b;

      for (Direction d : var->connectDirections)
      {
          b = connectPieces;
          for (int i = 1; i < connect_n() && b; i++)
              b &= shift(d, b);
          if (b)
          {
              result = convert_mate_value(-var->connectValue, ply);
              return true;
          }
      }
  }

  if ((var->connectRegion1[~sideToMove] & connectPieces) && (var->connectRegion2[~sideToMove] & connectPieces))
  {
      Bitboard target = var->connectRegion2[~sideToMove];
      Bitboard current = var->connectRegion1[~sideToMove] & connectPieces;

      while (true) {
          Bitboard newBitboard = 0;
          for (Direction d : var->connectDirections) {
              newBitboard |= shift(d, current | newBitboard) & connectPieces; // the "| newBitboard" here probably saves a few loops
          }

          if (newBitboard & target) {
              // A connection has been made
              result = convert_mate_value(-var->connectValue, ply);
              return true;
          }

          if (!(newBitboard & ~current)) {
              // The expansion got stuck; no further squares to explore
              break;
          }

          current |= newBitboard;
      }
  }

  if (connect_nxn())
  {
      Bitboard connectors = connectPieces;
      for (int i = 1; i < connect_nxn() && connectors; i++)
          connectors &= shift_step<-1>(connectors) & shift_step<0, 1>(connectors) & shift_step<-1, 1>(connectors);
      if (connectors)
      {
          result = convert_mate_value(-var->connectValue, ply);
          return true;
      }
  }

  // Collinear-n
  if (collinear_n() > 0) {
      Bitboard allPieces = connectPieces;
      for (Direction d : var->connectDirections) {
          Bitboard b = allPieces;
          while (b) {
              Square s = pop_lsb(b);

              int total_count = 1; // Start with the current piece

              // Check in both directions
              for (int sign : {-1, 1}) {
                  Bitboard shifted = shift(sign * d, square_bb(s));
                  while (shifted) {
                      if (shifted & b) {
                          total_count++;
                          b &= ~shifted; // Remove this piece from further consideration
                      }
                      shifted = shift(sign * d, shifted);
                  }
              }

              if (total_count >= collinear_n()) {
                  result = convert_mate_value(-var->connectValue, ply);
                  return true;
              }
          }
      }
  }

  // Check for bikjang rule (Janggi), double passing, or board running full
  if (   (st->pliesFromNull > 0 && ((st->bikjang && st->previous->bikjang) || ((st->pass && st->previous->pass)&&!var->wallOrMove)))
      || (var->adjudicateFullBoard && !(~pieces() & board_bb())))
  {
      result = var->materialCounting ? convert_mate_value(material_counting_result(), ply) : VALUE_DRAW;
      return true;
  }

  // Tsume mode: Assume that side with king wins when not in check
  if (tsumeMode && !count<KING_TYPE_TAG>(~sideToMove) && count<KING_TYPE_TAG>(sideToMove) && !checkers())
  {
      result = mate_in(ply);
      return true;
  }

  // Failing to checkmate with virtual pieces is a loss
  if (two_boards() && !checkers())
  {
      int virtualCount = 0;
      for (PieceSet ps = piece_types(); ps;)
          virtualCount += std::max(-count_in_hand(~sideToMove, pop_lsb(ps)), 0);

      if (virtualCount > 0)
      {
          result = mate_in(ply);
          return true;
      }
  }

  return false;
}

// Position::chased() tests whether the last move was a chase.

Bitboard Position::chased() const {
  Bitboard b = 0;
  if (st->move == MOVE_NONE)
      return b;

  Bitboard pins = blockers_for_king(sideToMove);
  if (var->flyingGeneral)
  {
      Bitboard kingFilePieces = file_bb(file_of(square<KING_TYPE_TAG>(~sideToMove))) & pieces(sideToMove);
      if ((kingFilePieces & pieces(sideToMove, KING)) && !more_than_one(kingFilePieces & ~pieces(KING)))
          pins |= kingFilePieces & ~pieces(KING);
  }
  auto addChased = [&](Square attackerSq, PieceType attackerType, Bitboard attacks) {
      if (attacks & ~b)
      {
          // Exclude attacks on unpromoted soldiers and checks
          attacks &= ~(pieces(sideToMove, KING, SOLDIER) ^ promoted_soldiers(sideToMove));
          // Attacks against stronger pieces
          if (attackerType == HORSE || attackerType == CANNON)
              b |= attacks & pieces(sideToMove, ROOK);
          if (attackerType == ELEPHANT || attackerType == FERS)
              b |= attacks & pieces(sideToMove, ROOK, CANNON, HORSE);
          // Exclude mutual/symmetric attacks
          // Exceptions:
          // - asymmetric pieces ("impaired horse")
          // - pins
          if (attackerType == HORSE && (PseudoAttacks[WHITE][FERS][attackerSq] & pieces()))
          {
              Bitboard horses = attacks & pieces(sideToMove, attackerType);
              while (horses)
              {
                  Square s = pop_lsb(horses);
                  if (attacks_bb(sideToMove, attackerType, s, pieces()) & attackerSq)
                      attacks ^= s;
              }
          }
          else
              attacks &= ~pieces(sideToMove, attackerType) | pins;
          // Attacks against potentially unprotected pieces
          while (attacks)
          {
              Square s = pop_lsb(attacks);
              Bitboard roots = attackers_to(s, pieces() ^ attackerSq, sideToMove) & ~pins;
              if (!roots || (var->flyingGeneral && roots == pieces(sideToMove, KING) && (attacks_bb(sideToMove, ROOK, square<KING_TYPE_TAG>(~sideToMove), pieces() ^ attackerSq) & s)))
                  b |= s;
          }
      }
  };

  // Direct attacks
  Square from = from_sq(st->move);
  Square to = to_sq(st->move);
  PieceType movedPiece = type_of(piece_on(to));
  if (movedPiece != KING && movedPiece != SOLDIER)
  {
      Bitboard directAttacks = attacks_from(~sideToMove, movedPiece, to) & pieces(sideToMove);
      // Only new attacks count. This avoids expensive comparison of previous and new attacks.
      if (movedPiece == ROOK || movedPiece == CANNON)
          directAttacks &= ~line_bb(from, to);
      addChased(to, movedPiece, directAttacks);
  }

  // Discovered attacks
  Bitboard discoveryCandidates =  (PseudoAttacks[WHITE][WAZIR][from] & pieces(~sideToMove, HORSE))
                                | (PseudoAttacks[WHITE][FERS][from] & pieces(~sideToMove, ELEPHANT))
                                | (PseudoAttacks[WHITE][ROOK][from] & pieces(~sideToMove, CANNON, ROOK))
                                | (PseudoAttacks[WHITE][ROOK][to] & pieces(~sideToMove, CANNON));
  while (discoveryCandidates)
  {
      Square s = pop_lsb(discoveryCandidates);
      PieceType discoveryPiece = type_of(piece_on(s));
      Bitboard discoveries =   pieces(sideToMove)
                            &  attacks_bb(~sideToMove, discoveryPiece, s, pieces())
                            & ~attacks_bb(~sideToMove, discoveryPiece, s, (captured_piece() ? pieces() : pieces() ^ to) ^ from);
      addChased(s, discoveryPiece, discoveries);
  }

  // Changes in real roots and discovered checks
  if (st->pliesFromNull > 0)
  {
      // Fake roots
      Bitboard newPins = st->blockersForKing[sideToMove] & ~st->previous->blockersForKing[sideToMove] & pieces(sideToMove);
      while (newPins)
      {
          Square s = pop_lsb(newPins);
          PieceType pinnedPiece = type_of(piece_on(s));
          Bitboard fakeRooted =  pieces(sideToMove)
                               & ~(pieces(sideToMove, KING, SOLDIER) ^ promoted_soldiers(sideToMove))
                               & attacks_bb(sideToMove, pinnedPiece, s, pieces());
          while (fakeRooted)
          {
              Square s2 = pop_lsb(fakeRooted);
              if (attackers_to(s2, ~sideToMove) & ~blockers_for_king(~sideToMove))
                  b |= s2;
          }
      }
      // Discovered checks
      Bitboard newDiscoverers = st->blockersForKing[sideToMove] & ~st->previous->blockersForKing[sideToMove] & pieces(~sideToMove);
      while (newDiscoverers)
      {
          Square s = pop_lsb(newDiscoverers);
          PieceType discoveryPiece = type_of(piece_on(s));
          Bitboard discoveryAttacks = attacks_from(~sideToMove, discoveryPiece, s) & pieces(sideToMove);
          // Include all captures except where the king can pseudo-legally recapture
          b |= discoveryAttacks & ~attacks_from(sideToMove, KING, square<KING_TYPE_TAG>(sideToMove));
          // Include captures where king can not legally recapture
          discoveryAttacks &= attacks_from(sideToMove, KING, square<KING_TYPE_TAG>(sideToMove));
          while (discoveryAttacks)
          {
              Square s2 = pop_lsb(discoveryAttacks);
              if (attackers_to(s2, pieces() ^ s ^ square<KING_TYPE_TAG>(sideToMove), ~sideToMove) & ~square_bb(s))
                  b |= s2;
          }
      }
  }

  return b;
}

// Position::has_repeated() tests whether there has been at least one repetition
// of positions since the last capture or pawn move.

bool Position::has_repeated() const {

    StateInfo* stc = st;
    int end = captures_to_hand() ? st->pliesFromNull : std::min(st->rule50, st->pliesFromNull);
    while (end-- >= 4)
    {
        if (stc->repetition)
            return true;

        stc = stc->previous;
    }
    return false;
}


/// Position::has_game_cycle() tests if the position has a move which draws by repetition,
/// or an earlier position has a move that directly reaches the current position.

bool Position::has_game_cycle(int ply) const {
#if BOARD_SQUARES > 640
  // Only the speculative cycle shortcut is disabled; state-key repetition
  // adjudication in is_optional_game_end() remains available.
  (void)ply;
  return false;
#else

  int j;

  int end = captures_to_hand() ? st->pliesFromNull : std::min(st->rule50, st->pliesFromNull);

  if (end < 3 || var->hasFreeze || var->nFoldValue != VALUE_DRAW || var->perpetualCheckIllegal || var->materialCounting || var->moveRepetitionIllegal || walling_rule() == DUCK)
    return false;

  Key originalKey = st->key;
  StateInfo* stp = st->previous;

  for (int i = 3; i <= end; i += 2)
  {
      stp = stp->previous->previous;

      Key moveKey = originalKey ^ stp->key;
      if (   (j = H1(moveKey), cuckoo[j] == moveKey)
          || (j = H2(moveKey), cuckoo[j] == moveKey))
      {
          Move move = cuckooMove[j];
          Square s1 = from_sq(move);
          Square s2 = to_sq(move);

          if (!((between_bb(s1, s2) ^ s2) & pieces()))
          {
              if (ply > i)
                  return true;

              // For nodes before or at the root, check that the move is a
              // repetition rather than a move to the current position.
              // In the cuckoo table, both moves Rc1c5 and Rc5c1 are stored in
              // the same location, so we have to select which square to check.
              if (color_of(piece_on(empty(s1) ? s2 : s1)) != side_to_move())
                  continue;

              // For repetitions before or at the root, require one more
              if (stp->repetition)
                  return true;
          }
      }
  }
  return false;
#endif
}


/// Position::count_limit() returns the counting limit in full moves.

int Position::count_limit(Color sideToCount) const {

  assert(counting_rule());

  switch (counting_rule())
  {
  case MAKRUK_COUNTING:
      // No counting for side to move
      if (count<PAWN>() || count<ALL_PIECES>(~sideToCount) == 1)
          return 0;
      // Board's honor rule
      if (count<ALL_PIECES>(sideToCount) > 1)
          return 64;
      // Pieces' honor rule
      if (count<ROOK>(~sideToCount) > 1)
          return 8;
      if (count<ROOK>(~sideToCount) == 1)
          return 16;
      if (count<KHON>(~sideToCount) > 1)
          return 22;
      if (count<KNIGHT>(~sideToCount) > 1)
          return 32;
      if (count<KHON>(~sideToCount) == 1)
          return 44;

      return 64;

  case CAMBODIAN_COUNTING:
      // No counting for side to move
      if (count<ALL_PIECES>(sideToCount) > 3 || count<ALL_PIECES>(~sideToCount) == 1)
          return 0;
      // Board's honor rule
      if (count<ALL_PIECES>(sideToCount) > 1)
          return 63;
      // Pieces' honor rule
      if (count<PAWN>())
          return 0;
      if (count<ROOK>(~sideToCount) > 1)
          return 7;
      if (count<ROOK>(~sideToCount) == 1)
          return 15;
      if (count<KHON>(~sideToCount) > 1)
          return 21;
      if (count<KNIGHT>(~sideToCount) > 1)
          return 31;
      if (count<KHON>(~sideToCount) == 1)
          return 43;

      return 63;

  case ASEAN_COUNTING:
      if (count<PAWN>() || count<ALL_PIECES>(sideToCount) > 1)
          return 0;
      if (count<ROOK>(~sideToCount))
          return 16;
      if (count<KHON>(~sideToCount))
          return 44;
      if (count<KNIGHT>(~sideToCount))
          return 64;

      return 0;

  default:
      assert(false);
      return 0;
  }

}


/// Position::flip() flips position with the white and black sides reversed. This
/// is only useful for debugging e.g. for finding evaluation symmetry bugs.

void Position::flip() {

  string f, token;
  std::stringstream ss(fen());

  for (Rank r = max_rank(); r >= RANK_1; --r) // Piece placement
  {
      std::getline(ss, token, r > RANK_1 ? '/' : ' ');
      size_t bracketPos = token.find('[');
      if (bracketPos != string::npos)
      {
          f.insert(0, token.substr(0, bracketPos) + (f.empty() ? "" : "/"));
          f += token.substr(bracketPos);
      }
      else
          f.insert(0, token + (f.empty() ? "" : "/"));
  }
  f += " ";

  ss >> token; // Active color
  f += (token == "w" ? "B " : "W "); // Will be lowercased later

  ss >> token; // Castling availability
  f += token + " ";

  std::transform(f.begin(), f.end(), f.begin(),
                 [](char c) { return char(islower(c) ? toupper(c) : tolower(c)); });

  ss >> token; // En passant square
  f += (token == "-" ? token : token.replace(1, 1, token[1] == '3' ? "6" : "3"));

  std::getline(ss, token); // Half and full moves
  f += token;

  set(variant(), f, is_chess960(), st, this_thread());

  assert(pos_is_ok());
}


/// Position::pos_is_ok() performs some consistency checks for the
/// position object and raises an asserts if something wrong is detected.
/// This is meant to be helpful when debugging.

bool Position::pos_is_ok() const {

  constexpr bool Fast = true; // Quick (default) or full check?

  if (   (sideToMove != WHITE && sideToMove != BLACK)
      || (count<KING_TYPE_TAG>(WHITE) && piece_on(square<KING_TYPE_TAG>(WHITE)) != make_piece(WHITE, KING))
      || (count<KING_TYPE_TAG>(BLACK) && piece_on(square<KING_TYPE_TAG>(BLACK)) != make_piece(BLACK, KING))
      || (ep_squares() & ~(var->enPassantRegion[WHITE] | var->enPassantRegion[BLACK])))
      assert(0 && "pos_is_ok: Default");

  if (Fast)
      return true;

  if (   pieceCount[make_piece(~sideToMove, KING)]
      && (attackers_to(square<KING_TYPE_TAG>(~sideToMove)) & pieces(sideToMove)))
      assert(0 && "pos_is_ok: Kings");

  if (   pieceCount[make_piece(WHITE, PAWN)] > 64
      || pieceCount[make_piece(BLACK, PAWN)] > 64)
      assert(0 && "pos_is_ok: Pawns");

  if (   (pieces(WHITE) & pieces(BLACK))
      || (pieces(WHITE) | pieces(BLACK)) != pieces()
      || popcount(pieces(WHITE)) > 64
      || popcount(pieces(BLACK)) > 64)
      assert(0 && "pos_is_ok: Bitboards");

  for (PieceType p1 = PAWN; p1 <= KING; ++p1)
      for (PieceType p2 = PAWN; p2 <= KING; ++p2)
          if (p1 != p2 && (pieces(p1) & pieces(p2)))
              assert(0 && "pos_is_ok: Bitboards");

  StateInfo si = *st;
  ASSERT_ALIGNED(&si, Eval::NNUE::CacheLineSize);

  set_state(&si);
  if (std::memcmp(&si, st, sizeof(StateInfo)))
      assert(0 && "pos_is_ok: State");

  for (Color c : {WHITE, BLACK})
      for (PieceType pt = PAWN; pt <= KING; ++pt)
      {
          Piece pc = make_piece(c, pt);
          if (   pieceCount[pc] != popcount(pieces(c, pt))
              || pieceCount[pc] != std::count(board, board + SQUARE_NB, pc))
              assert(0 && "pos_is_ok: Pieces");
      }

  for (Color c : { WHITE, BLACK })
      for (CastlingRights cr : {c & KING_SIDE, c & QUEEN_SIDE})
      {
          if (!can_castle(cr))
              continue;

          if (   !(castling_rook_pieces(c) & type_of(piece_on(castlingRookSquare[cr])))
              || castlingRightsMask[castlingRookSquare[cr]] != cr
              || (count<KING_TYPE_TAG>(c) && (castlingRightsMask[square<KING_TYPE_TAG>(c)] & cr) != cr))
              assert(0 && "pos_is_ok: Castling");
      }

  return true;
}

} // namespace Stockfish
