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

#include <cassert>
#include <cstdint>
#include <memory>
#include <vector>

#include "movegen.h"
#include "position.h"

namespace Stockfish {

namespace {

  Bitboard range_jump_destinations(const Position& pos, Color us, PieceType pt, Square from, const RangeJumpContext* range) {
      const auto& spec = pos.variant()->rangeJump[pt];
      return pos.range_jump_targets(us, pt, from, range)
           & ((spec.capture ? pos.pieces(~us) & ~pos.prohibited_capture_targets(us, pt) : Bitboard(0))
              | (spec.quiet ? ~pos.pieces() : Bitboard(0)));
  }

  ExtMove* append_path_promotion(const Position& pos, ExtMove* list, Move m, PieceType pt);

  inline int pop_lsb64(uint64_t& b) {
    int idx = __builtin_ctzll(b);
    b &= b - 1;
    return idx;
  }

  constexpr int HookDf[8] = { 0, 1, 1, 1, 0,-1,-1,-1 };
  constexpr int HookDr[8] = { 1, 1, 0,-1,-1,-1, 0, 1 };

  inline Square hook_step(Square s, int dir, int distance) {
    int f = file_of(s) + HookDf[dir] * distance;
    int r = rank_of(s) + HookDr[dir] * distance;
    return f >= FILE_A && f <= FILE_MAX && r >= RANK_1 && r <= RANK_MAX ? make_square(File(f), Rank(r)) : SQ_NONE;
  }

  inline bool is_outward_double_move(Square from, Square intermediate, Square to) {
    int firstDf = file_of(intermediate) - file_of(from);
    int firstDr = rank_of(intermediate) - rank_of(from);
    int secondDf = file_of(to) - file_of(intermediate);
    int secondDr = rank_of(to) - rank_of(intermediate);
    return firstDf * secondDf + firstDr * secondDr > 0;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_double_moves(const Position& pos, ExtMove* moveList, Square from, PieceType pt, Bitboard target) {
    if (Type == QUIET_CHECKS || !pos.has_double_move(pt))
        return moveList;

    PieceSet prohibited = pos.prohibited_capture_types(Us, pt);
    Bitboard occupied = pos.pieces();
    Bitboard enemies = pos.pieces(~Us);
    Bitboard friends = pos.pieces(Us) ^ from;

    for (const DoubleMoveSpec& spec : pos.double_move_specs(pt))
    {
        Bitboard firstTargets = (  (moves_bb(Us, spec.firstType, from, occupied, pos.state()->wallSquares) & ~occupied)
                                 | (attacks_bb(Us, spec.firstType, from, occupied, pos.state()->wallSquares) & enemies))
                              & pos.board_bb(Us, spec.firstType);
        while (firstTargets)
        {
            Square intermediate = pop_lsb(firstTargets);
            bool firstCapture = bool(enemies & intermediate);
            if (   firstCapture
                && prohibited
                && (prohibited & type_of(pos.piece_on(intermediate))))
                continue;

            Bitboard occupiedAfterFirst = occupied ^ from;
            if (firstCapture)
                occupiedAfterFirst ^= intermediate;

            Bitboard secondTargets = (  (moves_bb(Us, spec.secondType, intermediate, occupiedAfterFirst, pos.state()->wallSquares) & ~occupiedAfterFirst)
                                      | (attacks_bb(Us, spec.secondType, intermediate, occupiedAfterFirst, pos.state()->wallSquares) & enemies))
                                   & pos.board_bb(Us, spec.secondType)
                                   & ~friends
                                   & ~square_bb(from);
            while (secondTargets)
            {
                Square to = pop_lsb(secondTargets);
                if (spec.outwardOnly && !is_outward_double_move(from, intermediate, to))
                    continue;

                bool secondCapture = bool(enemies & to);
                if (   secondCapture
                    && prohibited
                    && (prohibited & type_of(pos.piece_on(to))))
                    continue;
                if (firstCapture && secondCapture && spec.captureLimit < 2)
                    continue;

                bool isCapture = firstCapture || secondCapture;
                Bitboard pathSquares = square_bb(intermediate) | to;
                bool include = Type == NON_EVASIONS
                            || (Type == CAPTURES && isCapture)
                            || (Type == QUIETS && !isCapture)
                            || (Type == EVASIONS && ((target & to) || (pathSquares & pos.checkers())));
                if (include)
                    moveList = append_path_promotion(pos, moveList, make_double_move(from, intermediate, to), pt);
            }
        }
    }

    return moveList;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_hook_moves(const Position& pos, ExtMove* moveList, Square from, PieceType pt, Bitboard target) {
    if (Type == QUIET_CHECKS || !pos.has_hook_move(pt))
        return moveList;

    PieceSet prohibited = pos.prohibited_capture_types(Us, pt);
    Bitboard enemies = pos.pieces(~Us);
    Bitboard friends = pos.pieces(Us) ^ from;

    for (const HookMoveSpec& spec : pos.hook_move_specs(pt))
    {
        uint64_t mask = spec.directionPairMask;
        while (mask)
        {
            int path = pop_lsb64(mask);
            int first = path / 8;
            int second = path % 8;
            if (Us == BLACK)
            {
                first = (first + 4) & 7;
                second = (second + 4) & 7;
            }

            int firstRange = spec.firstRange ? spec.firstRange : SQUARE_NB;
            int secondRange = spec.secondRange ? spec.secondRange : SQUARE_NB;

            for (int d1 = 1; d1 <= firstRange; ++d1)
            {
                Square hook = hook_step(from, first, d1);
                if (hook == SQ_NONE || !(pos.board_bb() & hook))
                    break;
                if (friends & hook)
                    break;

                bool firstCapture = bool(enemies & hook);
                // Single-leg moves are supplied by the regular piece definition.
                // A capture at the turn ends a stop-on-capture move immediately.
                if (firstCapture && spec.stopOnCapture)
                    break;
                if (   firstCapture
                    && prohibited
                    && (prohibited & type_of(pos.piece_on(hook))))
                    break;

                for (int d2 = 1; d2 <= secondRange; ++d2)
                {
                    Square to = hook_step(hook, second, d2);
                    if (to == SQ_NONE || !(pos.board_bb() & to))
                        break;
                    if (friends & to)
                        break;

                    bool secondCapture = bool(enemies & to);
                    if (   secondCapture
                        && prohibited
                        && (prohibited & type_of(pos.piece_on(to))))
                        break;
                    if (firstCapture && secondCapture && spec.captureLimit < 2)
                        break;

                    bool isCapture = firstCapture || secondCapture;
                    Bitboard pathSquares = square_bb(hook) | to;
                    bool include = Type == NON_EVASIONS
                                || (Type == CAPTURES && isCapture)
                                || (Type == QUIETS && !isCapture)
                                || (Type == EVASIONS && ((target & to) || (pathSquares & pos.checkers())));
                    if (include)
                        moveList = append_path_promotion(pos, moveList, make_hook(from, hook, to), pt);

                    if (secondCapture)
                        break;
                }

                if (firstCapture)
                    break;
            }
        }
    }

    return moveList;
  }

  template<MoveType T>
  ExtMove* make_move_and_gating(const Position& pos, ExtMove* moveList, Color us, Square from, Square to, PieceType pt = NO_PIECE_TYPE) {

    // Wall placing moves
    //if it's "wall or move", and they chose non-null move, skip even generating wall move
    if (pos.walling() && !(pos.wall_or_move() && (from!=to)))
    {
        Bitboard b = pos.board_bb() & ~((pos.pieces() ^ from) | to);
        if (T == CASTLING)
        {
            Square kto = make_square(to > from ? pos.castling_kingside_file() : pos.castling_queenside_file(), pos.castling_rank(us));
            Direction step = kto > from ? EAST : WEST;
            Square rto = kto - step;
            b ^= square_bb(to) ^ kto ^ rto;
        }
        if (T == EN_PASSANT)
            b ^= pos.capture_square(to);

        if (pos.walling_rule() == ARROW)
            b &= moves_bb(us, type_of(pos.piece_on(from)), to, pos.pieces() ^ from, pos.state()->wallSquares);

        //Any current or future wall variant must follow the walling region rule if set:
        b &= pos.walling_region(us);

        if (pos.walling_rule() == PAST)
            b &= square_bb(from);
        if (pos.walling_rule() == EDGE)
        {
            Bitboard wallsquares = pos.state()->wallSquares;

            b &= (FileABB | file_bb(pos.max_file()) | Rank1BB | rank_bb(pos.max_rank())) |
               ( shift_step<1>(wallsquares) | shift_step<-1>(wallsquares)
               | shift_step<0, 1>(wallsquares) | shift_step<0, -1>(wallsquares));
        }
        while (b)
            *moveList++ = make_gating<T>(from, to, pt, pop_lsb(b));
        return moveList;
    }

    *moveList++ = make<T>(from, to, pt);

    // Gating moves
    if (pos.seirawan_gating() && (pos.gates(us) & from))
        for (PieceSet ps = pos.piece_types(); ps;)
        {
            PieceType pt_gating = pop_lsb(ps);
            if (pos.can_drop(us, pt_gating) && (pos.drop_region(us, pt_gating) & from))
                *moveList++ = make_gating<T>(from, to, pt_gating, from);
        }
    if (pos.seirawan_gating() && T == CASTLING && (pos.gates(us) & to))
        for (PieceSet ps = pos.piece_types(); ps;)
        {
            PieceType pt_gating = pop_lsb(ps);
            if (pos.can_drop(us, pt_gating) && (pos.drop_region(us, pt_gating) & to))
                *moveList++ = make_gating<T>(from, to, pt_gating, to);
        }

    return moveList;
  }

  template<Color c, GenType Type>
  ExtMove* make_promotions(const Position& pos, ExtMove* moveList, Square to, Direction D) {

    if (Type == CAPTURES || Type == EVASIONS || Type == NON_EVASIONS)
    {
        for (PieceSet promotions = pos.promotion_piece_types(c); promotions;)
        {
            PieceType pt = pop_msb(promotions);
            if ((!pos.promotion_limit(pt) || pos.promotion_limit(pt) > pos.count(c, pt))
                && (pos.promotion_targets(c, PAWN, to - D, square_bb(to), false)
                    | pos.promotion_targets(c, PAWN, to - D, square_bb(to), false, true)))
                moveList = make_move_and_gating<PROMOTION>(pos, moveList, pos.side_to_move(), to - D, to, pt);
        }
        PieceType pt = pos.promoted_piece_type(PAWN);
        if (pt && (!pos.promotion_limit(pt) || pos.promotion_limit(pt) > pos.count(c, pt))
            && (pos.promotion_targets(c, PAWN, to - D, square_bb(to), true)
                | pos.promotion_targets(c, PAWN, to - D, square_bb(to), true, true)))
            moveList = make_move_and_gating<PIECE_PROMOTION>(pos, moveList, pos.side_to_move(), to - D, to);
    }

    return moveList;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_drops(const Position& pos, ExtMove* moveList, PieceType pt, Bitboard b) {
    assert(Type != CAPTURES);
    // Do not generate virtual drops for perft and at root
    if (pos.can_drop(Us, pt) || (Type != NON_EVASIONS && pos.two_boards() && pos.allow_virtual_drop(Us, pt)))
    {
        // Add to move list
        if (pos.drop_promoted() && pos.promoted_piece_type(pt))
        {
            Bitboard b2 = b & pos.drop_region(Us, pos.promoted_piece_type(pt));
            if (Type == QUIET_CHECKS)
                b2 &= pos.check_squares(pos.promoted_piece_type(pt));
            while (b2)
                *moveList++ = make_drop(pop_lsb(b2), pt, pos.promoted_piece_type(pt));
        }
        // Regions and mobility restrictions belong to the form placed on board.
        b &= pos.drop_region(Us, pt);
        if (Type == QUIET_CHECKS || !pos.can_drop(Us, pt))
            b &= pos.check_squares(pt);
        while (b)
            *moveList++ = make_drop(pop_lsb(b), pt, pt);
    }

    return moveList;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_pawn_moves(const Position& pos, ExtMove* moveList, Bitboard target) {

    if (!pos.pieces(Us, PAWN))
        return moveList;

    constexpr Color     Them     = ~Us;
    const Direction Up       = pawn_push(Us);
    const Direction UpRight  = (Us == WHITE ? NORTH_EAST : SOUTH_WEST);
    const Direction UpLeft   = (Us == WHITE ? NORTH_WEST : SOUTH_EAST);

    const Bitboard promotionZone = pos.promotion_zone(Us, PAWN);
    const Bitboard doubleStepRegion = pos.double_step_region(Us);
    const Bitboard tripleStepRegion = pos.triple_step_region(Us);

    const Bitboard pawns      = pos.pieces(Us, PAWN);
    const Bitboard movable    = pos.board_bb(Us, PAWN) & ~pos.pieces();
    const Bitboard capturable = pos.board_bb(Us, PAWN) &  pos.pieces(Them) & ~pos.prohibited_capture_targets(Us, PAWN);

    target = Type == EVASIONS ? target : AllSquares;

    // Define single and double push, left and right capture, as well as respective promotion moves
    Bitboard b1 = shift_step<(Us == WHITE ? 1 : -1)>(pawns) & movable & target;
    Bitboard b2 = shift_step<(Us == WHITE ? 1 : -1)>(shift_step<(Us == WHITE ? 1 : -1)>(pawns & doubleStepRegion) & movable) & movable & target;
    Bitboard b3 = shift_step<(Us == WHITE ? 1 : -1)>(shift_step<(Us == WHITE ? 1 : -1)>(shift_step<(Us == WHITE ? 1 : -1)>(pawns & tripleStepRegion) & movable) & movable) & movable & target;
    Bitboard brc = shift_step<(Us == WHITE ? 1 : -1), (Us == WHITE ? 1 : -1)>(pawns) & capturable & target;
    Bitboard blc = shift_step<(Us == WHITE ? 1 : -1), (Us == WHITE ? -1 : 1)>(pawns) & capturable & target;

    // Resolve each source independently; non-rank regions and last triggers
    // cannot be represented by a single destination rank filter.
    auto promotions = [&](Bitboard destinations, Direction direction, bool mandatory) {
        Bitboard result = 0;
        if (pos.sittuyin_promotion())
            return result;
        destinations &= pos.variant()->promotionCandidates[Us][PAWN];
        while (destinations)
        {
            Square to = pop_lsb(destinations);
            Square from = to - direction;
            result |= pos.promotion_targets(Us, PAWN, from, square_bb(to), false, mandatory);
            if (pos.promoted_piece_type(PAWN))
                result |= pos.promotion_targets(Us, PAWN, from, square_bb(to), true, mandatory);
        }
        return result;
    };
    Bitboard b1p = promotions(b1, Up, false) | promotions(b1, Up, true);
    Bitboard b2p = promotions(b2, Up + Up, false) | promotions(b2, Up + Up, true);
    Bitboard b3p = promotions(b3, Up + Up + Up, false) | promotions(b3, Up + Up + Up, true);
    Bitboard brcp = promotions(brc, UpRight, false) | promotions(brc, UpRight, true);
    Bitboard blcp = promotions(blc, UpLeft, false) | promotions(blc, UpLeft, true);
    b1 &= ~promotions(b1, Up, true);
    b2 &= ~promotions(b2, Up + Up, true);
    b3 &= ~promotions(b3, Up + Up + Up, true);
    brc &= ~promotions(brc, UpRight, true);
    blc &= ~promotions(blc, UpLeft, true);

    if (Type == QUIET_CHECKS && pos.count<KING_TYPE_TAG>(Them))
    {
        // To make a quiet check, you either make a direct check by pushing a pawn
        // or push a blocker pawn that is not on the same file as the enemy king.
        // Discovered check promotion has been already generated amongst the captures.
        Square ksq = pos.square<KING_TYPE_TAG>(Them);
        Bitboard dcCandidatePawns = pos.blockers_for_king(Them) & ~file_bb(ksq);
        b1 &= pawn_attacks_bb(Them, ksq) | shift_step<(Us == WHITE ? 1 : -1)>(dcCandidatePawns);
        b2 &= pawn_attacks_bb(Them, ksq) | shift_step<(Us == WHITE ? 2 : -2)>(dcCandidatePawns);
    }

    // Single and double pawn pushes, no promotions
    if (Type != CAPTURES)
    {
        while (b1)
        {
            Square to = pop_lsb(b1);
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, to - Up, to);
        }

        while (b2)
        {
            Square to = pop_lsb(b2);
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, to - Up - Up, to);
        }

        while (b3)
        {
            Square to = pop_lsb(b3);
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, to - Up - Up - Up, to);
        }
    }

    // Promotions and underpromotions
    while (brcp)
        moveList = make_promotions<Us, Type>(pos, moveList, pop_lsb(brcp), UpRight);

    while (blcp)
        moveList = make_promotions<Us, Type>(pos, moveList, pop_lsb(blcp), UpLeft );

    while (b1p)
        moveList = make_promotions<Us, Type>(pos, moveList, pop_lsb(b1p), Up     );

    while (b2p)
        moveList = make_promotions<Us, Type>(pos, moveList, pop_lsb(b2p), Up+Up  );

    while (b3p)
        moveList = make_promotions<Us, Type>(pos, moveList, pop_lsb(b3p), Up+Up+Up);

    // Sittuyin promotions
    if (pos.sittuyin_promotion() && (Type == CAPTURES || Type == EVASIONS || Type == NON_EVASIONS))
    {
        // Pawns need to be in promotion zone if there is more than one pawn
        Bitboard promotionPawns = pos.count<PAWN>(Us) > 1 ? pawns & promotionZone : pawns;
        while (promotionPawns)
        {
            Square from = pop_lsb(promotionPawns);
            for (PieceSet ps = pos.promotion_piece_types(Us); ps;)
            {
                PieceType pt = pop_msb(ps);
                if (pos.promotion_limit(pt) && pos.promotion_limit(pt) <= pos.count(Us, pt))
                    continue;
                Bitboard b = ((pos.attacks_from(Us, pt, from) & ~pos.pieces()) | from) & target;
                while (b)
                {
                    Square to = pop_lsb(b);
                    if (!(attacks_bb(Us, pt, to, pos.pieces() ^ from, pos.state()->wallSquares) & pos.pieces(Them)))
                        *moveList++ = make<PROMOTION>(from, to, pt);
                }
            }
        }
    }

    // Standard and en passant captures
    if (Type == CAPTURES || Type == EVASIONS || Type == NON_EVASIONS)
    {
        while (brc)
        {
            Square to = pop_lsb(brc);
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, to - UpRight, to);
        }

        while (blc)
        {
            Square to = pop_lsb(blc);
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, to - UpLeft, to);
        }

        for (Bitboard epSquares = pos.ep_squares() & ~pos.pieces(); epSquares; )
        {
            Square epSquare = pop_lsb(epSquares);

            // An en passant capture cannot resolve a discovered check (unless there non-sliding riders)
            if (Type == EVASIONS && (target & (epSquare + Up)) && !pos.non_sliding_riders())
                return moveList;

            Bitboard b = (pos.prohibited_capture_types(Us, PAWN) & type_of(pos.piece_on(pos.capture_square(epSquare))))
                       ? Bitboard(0) : pawns & pawn_attacks_bb(Them, epSquare);

            // En passant square is already disabled for non-fairy variants if there is no attacker
            assert(b || !pos.fast_attacks());

            while (b)
                moveList = make_move_and_gating<EN_PASSANT>(pos, moveList, Us, pop_lsb(b), epSquare);
        }
    }

    return moveList;
  }


  ExtMove* append_path_promotion(const Position& pos, ExtMove* list, Move m, PieceType pt) {
    Color us = pos.side_to_move();
    if (pos.variant()->hasContagiousCaptures && pos.contagious_capture_types(m))
    {
        *list++ = m;
        return list;
    }
    if ((pos.variant()->hasBurn && (pos.burn_squares(m) & to_sq(m)))
        || (!pos.promoted_piece_type(pt) && !pos.piece_demotion() && !(pos.promotion_pawn_types(us) & pt)))
    {
        *list++ = m;
        return list;
    }
    Square from = from_sq(m), to = to_sq(m);
    PieceType rulePt = pos.is_promoted(from) && pos.unpromoted_piece_on(from)
                     ? type_of(pos.unpromoted_piece_on(from)) : pt;
    PieceType promotion = pos.is_promoted(from) ? NO_PIECE_TYPE : pos.promoted_piece_type(pt);
    bool demote = pos.piece_demotion() && pos.is_promoted(from)
               && (!pos.variant()->hasContagiousCaptures || pos.unpromoted_piece_on(from));
    Bitboard victims = is_multi_move(m) ? pos.path_capture_squares(m)
                      : pos.capture(m) ? square_bb(to) : Bitboard(0);
    uint8_t captures = victims ? 0 : PROMO_CAPTURE_NONE;
    while (victims)
        captures |= pos.is_promoted(pop_lsb(victims)) ? PROMO_CAPTURE_PROMOTED : PROMO_CAPTURE_UNPROMOTED;
    auto promote = [&](PieceType p, bool mapped) {
        return is_multi_move(m) ? with_path_promotion(m, p, mapped)
             : !mapped ? make<PROMOTION>(from, to, p)
             : p ? make<PIECE_PROMOTION>(from, to) : make<PIECE_DEMOTION>(from, to);
    };
    Bitboard target = square_bb(to);
    if ((promotion || demote) && (pos.promotion_targets(us, rulePt, from, target, true, false, captures)
                                || pos.promotion_targets(us, rulePt, from, target, true, true, captures)))
    {
        if (promotion && (!pos.promotion_limit(promotion) || pos.count(us, promotion) < pos.promotion_limit(promotion)))
            *list++ = promote(promotion, true);
        if (demote) *list++ = promote(NO_PIECE_TYPE, true);
    }
    bool pawnStyle = bool(pos.promotion_pawn_types(us) & pt);
    if (pawnStyle && (pos.promotion_targets(us, pt, from, target, false, false, captures)
                     || pos.promotion_targets(us, pt, from, target, false, true, captures)))
        for (PieceSet ps = pos.promotion_piece_types(us); ps;)
        {
            PieceType p = pop_lsb(ps);
            if (!pos.promotion_limit(p) || pos.count(us, p) < pos.promotion_limit(p))
                *list++ = promote(p, false);
        }
    bool mandatory = (promotion || demote) && bool(pos.promotion_targets(us, rulePt, from, target, true, true, captures));
    mandatory |= pawnStyle && bool(pos.promotion_targets(us, pt, from, target, false, true, captures));
    if (!mandatory) *list++ = m;
    return list;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_lion_paths(const Position& pos, ExtMove* list, Square from, PieceType pt, Bitboard target) {
    if (Type == QUIET_CHECKS) return list;
    auto append = [&](Move m) {
        Square squares[3];
        int n = pos.move_path(m, squares);
        Bitboard visited = 0;
        for (int i = 0; i < n; ++i) visited |= squares[i];
        if (visited & (pos.pieces(Us) - from)) return;
        if (visited & ~pos.board_bb(Us, pt)) return;
        if (pos.prohibited_capture(m)) return;
        bool capture = pos.capture(m);
        if (type_of(m) == LION && !(pos.lion_move_mask(Us, pt, from, capture ? MODALITY_CAPTURE : MODALITY_QUIET)
                                 & (1ULL << lion_path_index(m)))) return;
        if (Type == NON_EVASIONS || (Type == CAPTURES && capture) || (Type == QUIETS && !capture)
            || (Type == EVASIONS && ((target & to_sq(m)) || (visited & pos.checkers()))))
            list = append_path_promotion(pos, list, m, pt);
    };
    uint64_t lion = pos.lion_move_mask(Us, pt, from);
    while (lion)
    {
        int path = pop_lsb64(lion);
        append(make_lion(from, path, LionTo[from][path]));
    }
    uint64_t dog = pos.lion_dog_mask(Us, pt, from);
    while (dog)
    {
        int path = pop_lsb64(dog);
        append(make_lion_dog(from, path, LionDogSquares[from][path][lion_dog_legs(path)-1]));
    }
    return list;
  }

  // Free Eagle sweeps are separate from base moves and retain their full path.
  template<Color Us>
#if defined(__GNUC__) || defined(__clang__)
  __attribute__((noinline))
#endif
  ExtMove* generate_free_eagle_moves(const Position& pos, ExtMove* list, ExtMove* ordinaryBegin, ExtMove* ordinaryEnd) {
    AttackView view(pos);
    for (PieceSet types = pos.variant()->taikyokuFreeEagleMultiCapturePieces; types;)
    {
        PieceType pt = pop_lsb(types);
        auto promotion = [&](Move m) {
            if (is_path_promotion(m)) return std::make_pair(path_promotion_type(m), path_mapped_flag(m) ? 1 : 2);
            if (type_of(m) == PIECE_PROMOTION) return std::make_pair(pos.promoted_piece_type(pt), 1);
            if (type_of(m) == PROMOTION) return std::make_pair(promotion_type(m), 2);
            return std::make_pair(NO_PIECE_TYPE, type_of(m) == PIECE_DEMOTION || is_path_demotion(m) ? 3 : 0);
        };
        for (Bitboard sources = pos.pieces(Us, pt); sources;)
        {
            Square from = pop_lsb(sources);
            Bitboard destinations = pos.free_eagle_destinations(Us, pt, from, view);
            while (destinations)
            {
                Square to = pop_lsb(destinations);
                Move sweep = make_free_eagle(from, to);
                ExtMove alternatives[PIECE_TYPE_CAPACITY + 2];
                ExtMove* end = append_path_promotion(pos, alternatives, sweep, pt);
                Bitboard victims = pos.path_capture_squares(sweep);
                for (ExtMove* a = alternatives; a != end; ++a)
                {
                    bool duplicate = false;
                    for (ExtMove* other = ordinaryBegin; other != ordinaryEnd; ++other)
                    {
                        Move m = *other;
                        if (type_of(m) == DROP || type_of(m) == CASTLING || type_of(m) == MISSILE
                            || type_of(m) == EN_PASSANT || is_gating(m) || from_sq(m) != from || to_sq(m) != to
                            || promotion(m) != promotion(*a)) continue;
                        Bitboard captures = is_multi_move(m) ? pos.path_capture_squares(m)
                                          : pos.capture(m) ? square_bb(to) : Bitboard(0);
                        if (captures != victims) continue;
                        if (!is_multi_move(m)) duplicate = true;
                        else
                        {
                            Square first[MAX_PATH_SQUARES], second[MAX_PATH_SQUARES];
                            int n = pos.move_path(m, first), count = pos.move_path(sweep, second);
                            duplicate = n == count && std::equal(first, first + n, second);
                        }
                        if (duplicate) break;
                    }
                    if (!duplicate) *list++ = Move(*a);
                }
            }
        }
    }
    return list;
  }

  // Area routes end at the first capture. Vacated squares (including the
  // origin) may be revisited; the full route, rather than its endpoint, is kept.
  template<Color Us>
  ExtMove* generate_area_moves(const Position& pos, ExtMove* list, ExtMove* ordinaryBegin, ExtMove* ordinaryEnd) {
    for (PieceSet ps = pos.variant()->tenjikuTripleStepPieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        for (Bitboard pieces = pos.pieces(Us, pt); pieces;)
        {
            Square from = pop_lsb(pieces), route[3];
            Bitboard friends = pos.pieces(Us) & ~square_bb(from);
            Bitboard region = pos.board_bb(Us, pt);
            auto visit = [&](auto&& self, Square current, int leg) -> void {
                Bitboard next = attacks_bb<KING_TYPE_TAG>(current) & region & ~friends;
                while (next)
                {
                    Square to = pop_lsb(next);
                    route[leg] = to;
                    Move m = leg == 0 ? make_move(from, to)
                           : leg == 1 ? make_double_move(from, route[0], to)
                                      : make_triple_move(from, route[0], route[1], to);
                    if (pos.prohibited_capture(m)) continue;
                    ExtMove alternatives[PIECE_TYPE_CAPACITY + 2];
                    ExtMove* end = append_path_promotion(pos, alternatives, m, pt);
                    for (ExtMove* a = alternatives; a != end; ++a)
                        // Ordinary definitions may already supply a one-step
                        // move, or a configured DOUBLE_MOVE the same route.
                        if (leg == 2 || std::find(ordinaryBegin, ordinaryEnd, Move(*a)) == ordinaryEnd)
                            *list++ = Move(*a);
                    if (leg < 2 && !pos.capture(m)) self(self, to, leg + 1);
                }
            };
            visit(visit, from, 0);
        }
    }
    return list;
  }

  template<Color Us, GenType Type>
  ExtMove* generate_moves(const Position& pos, ExtMove* moveList, PieceType Pt, Bitboard target, const RangeJumpContext* range) {

    assert(Pt != KING && Pt != PAWN);

    Bitboard bb = pos.pieces(Us, Pt);

    while (bb)
    {
        Square from = pop_lsb(bb);

        Bitboard attacks = pos.attacks_from(Us, Pt, from, range, !(pos.variant()->missileEffectPieces & Pt)) & ~pos.prohibited_capture_targets(Us, Pt);
        Bitboard quiets = pos.moves_from(Us, Pt, from, range, !(pos.variant()->missileEffectPieces & Pt));
        Bitboard b = (  (attacks & pos.pieces())
                       | (quiets & ~pos.pieces()));
        // A single-leg base ability may itself leap. A destination which also
        // qualifies as a missile jump detonates, and must be emitted only once.
        if (range && (pos.variant()->missileEffectPieces & Pt))
            b &= ~range_jump_destinations(pos, Us, Pt, from, range);
        Bitboard b1 = b & target;
        PieceType promPt = pos.is_promoted(from) ? NO_PIECE_TYPE : pos.promoted_piece_type(Pt);
        PieceType rulePt = pos.is_promoted(from) && pos.unpromoted_piece_on(from)
                         ? type_of(pos.unpromoted_piece_on(from)) : Pt;
        Bitboard mappedTargets = 0;
        bool demote = pos.piece_demotion() && pos.is_promoted(from)
                   && (!pos.variant()->hasContagiousCaptures || pos.unpromoted_piece_on(from));
        if (promPt || demote)
            mappedTargets = pos.promotion_targets(Us, rulePt, from, b1, true)
                          | pos.promotion_targets(Us, rulePt, from, b1, true, true);
        Bitboard b2 = promPt && (!pos.promotion_limit(promPt) || pos.promotion_limit(promPt) > pos.count(Us, promPt))
                    ? mappedTargets : Bitboard(0);
        Bitboard b3 = demote ? mappedTargets : Bitboard(0);
        Bitboard pawnPromotions = (pos.promotion_pawn_types(Us) & Pt)
                               ? pos.promotion_targets(Us, Pt, from, b & (Type == EVASIONS ? target : ~pos.pieces(Us)), false)
                                 | pos.promotion_targets(Us, Pt, from, b & (Type == EVASIONS ? target : ~pos.pieces(Us)), false, true)
                               : Bitboard(0);
        Bitboard epSquares = (pos.en_passant_types(Us) & Pt) ? (attacks & ~quiets & pos.ep_squares() & ~pos.pieces()) : Bitboard(0);

        if (pos.promotion_pawn_types(Us) & Pt)
            b1 &= ~pos.promotion_targets(Us, Pt, from, b1, false, true);
        // Availability of the target must not permit declining mandatory promotion.
        if (promPt || (pos.piece_demotion() && pos.is_promoted(from)))
            b1 &= ~pos.promotion_targets(Us, rulePt, from, b1, true, true);

        if (Type == QUIET_CHECKS)
        {
            b1 &= pos.check_squares(Pt);
            if (b2)
                b2 &= pos.check_squares(promPt);
            if (b3)
                b3 &= pos.check_squares(type_of(pos.unpromoted_piece_on(from)));
        }

        while (b1)
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, from, pop_lsb(b1));

        // Shogi-style piece promotions
        while (b2)
            *moveList++ = make<PIECE_PROMOTION>(from, pop_lsb(b2));

        // Piece demotions
        while (b3)
            *moveList++ = make<PIECE_DEMOTION>(from, pop_lsb(b3));

        // Pawn-style promotions
        if ((Type == CAPTURES || Type == EVASIONS || Type == NON_EVASIONS) && pawnPromotions)
            for (PieceSet ps = pos.promotion_piece_types(Us); ps;)
            {
                PieceType ptP = pop_msb(ps);
                if (!pos.promotion_limit(ptP) || pos.promotion_limit(ptP) > pos.count(Us, ptP))
                    for (Bitboard promotions = pawnPromotions; promotions; )
                        moveList = make_move_and_gating<PROMOTION>(pos, moveList, pos.side_to_move(), from, pop_lsb(promotions), ptP);
            }

        // En passant captures
        if (Type == CAPTURES || Type == EVASIONS || Type == NON_EVASIONS)
            while (epSquares)
                moveList = make_move_and_gating<EN_PASSANT>(pos, moveList, Us, from, pop_lsb(epSquares));

        moveList = generate_double_moves<Us, Type>(pos, moveList, from, Pt, target);
        moveList = generate_hook_moves<Us, Type>(pos, moveList, from, Pt, target);

        if (!pos.variant()->lionDogMoveSpecified[Pt])
            moveList = generate_lion_paths<Us, Type>(pos, moveList, from, Pt, target);
    }

    return moveList;
  }


  template<Color Us, GenType Type>
  ExtMove* generate_all(const Position& pos, ExtMove* moveList, const RangeJumpContext* range = nullptr) {

    static_assert(Type != LEGAL, "Unsupported type in generate_all()");

    ExtMove* ordinaryBegin = moveList;
    constexpr bool Checks = Type == QUIET_CHECKS; // Reduce template instantiations
    const Square ksq = pos.count<KING_TYPE_TAG>(Us) ? pos.square<KING_TYPE_TAG>(Us) : SQ_NONE;
    Bitboard target;

    // Skip generating non-king moves when in double check
    if (Type != EVASIONS || !more_than_one(pos.checkers() & ~pos.non_sliding_riders()))
    {
        target = Type == EVASIONS     ?  between_bb(ksq, lsb(pos.checkers()))
               : Type == NON_EVASIONS ? ~pos.pieces( Us)
               : Type == CAPTURES     ?  pos.pieces(~Us)
                                      : ~pos.pieces(   ); // QUIETS || QUIET_CHECKS

        if (Type == EVASIONS)
        {
            if (pos.checkers() & pos.non_sliding_riders())
                target = ~pos.pieces(Us);
            // Leaper attacks can not be blocked
            Square checksq = lsb(pos.checkers());
            if (LeaperAttacks[~Us][type_of(pos.piece_on(checksq))][checksq] & pos.square<KING_TYPE_TAG>(Us))
                target = pos.checkers();
        }

        // Remove inaccessible squares (outside board + wall squares)
        target &= pos.board_bb();

        moveList = generate_pawn_moves<Us, Type>(pos, moveList, target);
        for (PieceType pt : pos.variant()->ordinaryMoveTypes)
            moveList = generate_moves<Us, Type>(pos, moveList, pt, target, range);
        // generate drops
        if (pos.piece_drops() && Type != CAPTURES && (pos.can_drop(Us, ALL_PIECES) || pos.two_boards()))
            for (PieceSet ps = pos.piece_types(); ps;)
                moveList = generate_drops<Us, Type>(pos, moveList, pop_lsb(ps), target & ~pos.pieces(~Us));

        // Castling with non-king piece
        if (!pos.count<KING_TYPE_TAG>(Us) && Type != CAPTURES && pos.can_castle(Us & ANY_CASTLING))
        {
            Square from = pos.castling_king_square(Us);
            for(CastlingRights cr : { Us & KING_SIDE, Us & QUEEN_SIDE } )
                if (!pos.castling_impeded(cr) && pos.can_castle(cr))
                    moveList = make_move_and_gating<CASTLING>(pos, moveList, Us, from, pos.castling_rook_square(cr));
        }

        // Special moves
        if (pos.cambodian_moves() && pos.gates(Us) && Type != CAPTURES)
        {
            if (Type != EVASIONS && (pos.pieces(Us, KING) & pos.gates(Us)))
            {
                Square from = pos.square<KING_TYPE_TAG>(Us);
                Bitboard b = PseudoAttacks[WHITE][KNIGHT][from] & rank_bb(rank_of(from + (Us == WHITE ? NORTH : SOUTH)))
                    & target & ~pos.pieces();
                while (b)
                    moveList = make_move_and_gating<SPECIAL>(pos, moveList, Us, from, pop_lsb(b));
            }

            Bitboard b = pos.pieces(Us, FERS) & pos.gates(Us);
            while (b)
            {
                Square from = pop_lsb(b);
                Square to = from + 2 * (Us == WHITE ? NORTH : SOUTH);
                if (is_ok(to) && (target & to & ~pos.pieces()))
                    moveList = make_move_and_gating<SPECIAL>(pos, moveList, Us, from, to);
            }
        }

        // Workaround for passing: Execute a non-move with any piece
        if (pos.pass(Us) && !pos.count<KING_TYPE_TAG>(Us) && pos.pieces(Us))
            *moveList++ = make<SPECIAL>(lsb(pos.pieces(Us)), lsb(pos.pieces(Us)));

        //if "wall or move", generate walling action with null move
        if (pos.wall_or_move())
        {
            moveList = make_move_and_gating<SPECIAL>(pos, moveList, Us, lsb(pos.pieces(Us)), lsb(pos.pieces(Us)));
        }
    }

    // King moves
    if (pos.count<KING_TYPE_TAG>(Us) && (!Checks || pos.blockers_for_king(~Us) & ksq))
    {
        Bitboard b = (  ((pos.attacks_from(Us, KING, ksq, range, !(pos.variant()->missileEffectPieces & KING)) & ~pos.prohibited_capture_targets(Us, KING)) & pos.pieces())
                      | (pos.moves_from(Us, KING, ksq, range, !(pos.variant()->missileEffectPieces & KING)) & ~pos.pieces())) & (Type == EVASIONS ? ~pos.pieces(Us) : target);
        if (range && (pos.variant()->missileEffectPieces & KING))
            b &= ~range_jump_destinations(pos, Us, KING, ksq, range);
        while (b)
            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, ksq, pop_lsb(b));

        // Passing move by king
        if (pos.pass(Us))
            *moveList++ = make<SPECIAL>(ksq, ksq);

        if ((Type == QUIETS || Type == NON_EVASIONS) && pos.can_castle(Us & ANY_CASTLING))
            for (CastlingRights cr : { Us & KING_SIDE, Us & QUEEN_SIDE } )
                if (!pos.castling_impeded(cr) && pos.can_castle(cr))
                    moveList = make_move_and_gating<CASTLING>(pos, moveList, Us,ksq, pos.castling_rook_square(cr));
    }

    if (pos.variant()->hasLionDog)
        for (PieceSet ps = pos.piece_types(); ps;)
        {
            PieceType pt = pop_lsb(ps);
            if (!pos.variant()->lionDogMoveSpecified[pt]) continue;
            for (Bitboard b = pos.pieces(Us, pt); b;)
                moveList = generate_lion_paths<Us, Type>(pos, moveList, pop_lsb(b), pt,
                                                         Type == EVASIONS ? pos.board_bb() : target);
        }

    // Native pawns have a specialised generator; add their extra jump rays
    // here and reuse the ordinary promotion pipeline. Other types merged the
    // additional targets into their move bitboards above.
    if constexpr (Type == NON_EVASIONS)
        if (range && pos.variant()->rangeJump[PAWN].geometry && !(pos.variant()->missileEffectPieces & PAWN))
            for (Bitboard pawns = pos.pieces(Us, PAWN); pawns;)
            {
                Square from = pop_lsb(pawns);
                Bitboard targets = range_jump_destinations(pos, Us, PAWN, from, range);
                while (targets)
                {
                    Square to = pop_lsb(targets);
                    ExtMove alternatives[PIECE_TYPE_NB + 3];
                    ExtMove* end = append_path_promotion(pos, alternatives, make_move(from, to), PAWN);
                    for (ExtMove* cur = alternatives; cur != end; ++cur)
                        switch (type_of(*cur))
                        {
                        case PROMOTION:
                            moveList = make_move_and_gating<PROMOTION>(pos, moveList, Us, from, to, promotion_type(*cur)); break;
                        case PIECE_PROMOTION:
                            moveList = make_move_and_gating<PIECE_PROMOTION>(pos, moveList, Us, from, to); break;
                        case PIECE_DEMOTION:
                            moveList = make_move_and_gating<PIECE_DEMOTION>(pos, moveList, Us, from, to); break;
                        default:
                            moveList = make_move_and_gating<NORMAL>(pos, moveList, Us, from, to); break;
                        }
                }
            }

    if constexpr (Type == NON_EVASIONS)
        if (range && pos.variant()->hasMissile)
            for (PieceSet ps = pos.variant()->missileEffectPieces; ps;)
            {
                PieceType pt = pop_lsb(ps);
                for (Bitboard sources = pos.pieces(Us, pt) & ~range->view.frozen_pieces(Us); sources;)
                {
                    Square from = pop_lsb(sources);
                    Bitboard targets = range_jump_destinations(pos, Us, pt, from, range);
                    while (targets) *moveList++ = make<MISSILE>(from, pop_lsb(targets));
                }
            }

    if constexpr (Type == NON_EVASIONS)
        if (pos.variant()->tenjikuTripleStepPieceTypes)
            moveList = generate_area_moves<Us>(pos, moveList, ordinaryBegin, moveList);

    if constexpr (Type == NON_EVASIONS)
        if (pos.variant()->hasFreeEagle)
            moveList = generate_free_eagle_moves<Us>(pos, moveList, ordinaryBegin, moveList);

    return moveList;
  }

  template<Color Us>
  ExtMove* generate_range_moves(const Position& pos, ExtMove* list) {
    AttackView view(pos);
    RangeJumpContext range(view);
    return generate_all<Us, NON_EVASIONS>(pos, list, &range);
  }

  ExtMove* apply_capture_transformations(const Position& pos, ExtMove* begin, ExtMove* end) {
    ExtMove* out = begin;
    ExtMove* extra = end;
    // Explicit routes directly capture at most five distinct victims.
    // Compact originals while appending extra choices beyond the original list.
    for (ExtMove* cur = begin; cur != end; ++cur)
    {
        Move move = *cur;
        PieceSet targets = pos.contagious_capture_types(move);
        if (!targets || (pos.variant()->hasBurn && (pos.burn_squares(move) & to_sq(move))))
        {
            *out++ = move;
            continue;
        }
        bool first = true;
        PieceType source = type_of(pos.moved_piece(move));
        while (targets)
        {
            PieceType target = pop_lsb(targets);
            if (pos.promotion_limit(target) && source != target
                && pos.count(pos.side_to_move(), target) >= pos.promotion_limit(target))
                continue;
            Move result = is_multi_move(move) ? with_path_promotion(move, target, false)
                        : type_of(move) == EN_PASSANT ? make<EN_PASSANT>(from_sq(move), to_sq(move), target)
                        : make<PROMOTION>(from_sq(move), to_sq(move), target);
            if (first) { *out++ = result; first = false; }
            else
            {
                assert(size_t(extra - begin) < pos.move_capacity());
                *extra++ = result;
            }
        }
    }
    for (ExtMove* cur = end; cur != extra; ++cur) *out++ = Move(*cur);
    return out;
  }

} // namespace


namespace {

  struct PooledMoveBuffer {
    std::unique_ptr<ExtMove[]> moves;
    size_t capacity = 0;
  };

  // Growing the pool moves only the owners. Earlier lists keep their buffers
  // while a nested search or move generator uses a later entry.
  thread_local std::vector<PooledMoveBuffer> moveBuffers;
  thread_local size_t usedMoveBuffers = 0;

} // namespace

MoveBuffer::MoveBuffer(const Position& pos) {
  const size_t capacity = pos.move_capacity();
  if (usedMoveBuffers == moveBuffers.size())
      moveBuffers.emplace_back();

  auto& entry = moveBuffers[usedMoveBuffers];
  if (entry.capacity < capacity)
  {
      entry.moves.reset(new ExtMove[capacity]);
      entry.capacity = capacity;
  }
  moves = entry.moves.get();
  ++usedMoveBuffers;
}

MoveBuffer::~MoveBuffer() {
  assert(usedMoveBuffers > 0 && moveBuffers[usedMoveBuffers - 1].moves.get() == moves);
  --usedMoveBuffers;
}

/// <CAPTURES>     Generates all pseudo-legal captures plus queen promotions
/// <QUIETS>       Generates all pseudo-legal non-captures and underpromotions
/// <EVASIONS>     Generates all pseudo-legal check evasions when the side to move is in check
/// <QUIET_CHECKS> Generates all pseudo-legal non-captures giving check, except castling and promotions
/// <NON_EVASIONS> Generates all pseudo-legal captures and non-captures
///
/// Returns a pointer to the end of the move list.

template<GenType Type>
ExtMove* generate(const Position& pos, ExtMove* moveList) {

  static_assert(Type != LEGAL, "Unsupported type in generate()");
  assert((Type == EVASIONS) == (bool)pos.checkers());

  Color us = pos.side_to_move();

  if (pos.variant()->hasBurn || pos.variant()->tenjikuTripleStepPieceTypes || pos.variant()->hasTypedAttacks)
  {
      ExtMove* end = (pos.variant()->hasRangeJump || pos.variant()->hasFreeze)
                   ? (us == WHITE ? generate_range_moves<WHITE>(pos, moveList) : generate_range_moves<BLACK>(pos, moveList))
                   : (us == WHITE ? generate_all<WHITE, NON_EVASIONS>(pos, moveList) : generate_all<BLACK, NON_EVASIONS>(pos, moveList));
      if (pos.variant()->hasContagiousCaptures)
          end = apply_capture_transformations(pos, moveList, end);
      if (pos.variant()->hasFreeze)
      {
          Bitboard frozen = pos.frozen_pieces(us);
          ExtMove* out = moveList;
          for (ExtMove* cur = moveList; cur != end; ++cur)
              if (type_of(*cur) == DROP || (!(frozen & from_sq(*cur))
                  && !(type_of(*cur) == CASTLING && (frozen & to_sq(*cur)))))
                  *out++ = Move(*cur);
          end = out;
      }
      if constexpr (Type == CAPTURES || Type == QUIETS || Type == QUIET_CHECKS)
      {
          ExtMove* out = moveList;
          for (ExtMove* cur = moveList; cur != end; ++cur)
          {
              bool tactical = pos.capture_or_promotion(*cur);
              if ((Type == CAPTURES && tactical) || (Type == QUIETS && !tactical)
                  || (Type == QUIET_CHECKS && !tactical && (pos.gives_check(*cur) || pos.freezing_changed(*cur))))
                  *out++ = Move(*cur);
          }
          return out;
      }
      return end;
  }

  return us == WHITE ? generate_all<WHITE, Type>(pos, moveList)
                     : generate_all<BLACK, Type>(pos, moveList);
}

// Explicit template instantiations
template ExtMove* generate<CAPTURES>(const Position&, ExtMove*);
template ExtMove* generate<QUIETS>(const Position&, ExtMove*);
template ExtMove* generate<EVASIONS>(const Position&, ExtMove*);
template ExtMove* generate<QUIET_CHECKS>(const Position&, ExtMove*);
template ExtMove* generate<NON_EVASIONS>(const Position&, ExtMove*);


/// generate<LEGAL> generates all the legal moves in the given position

template<>
ExtMove* generate<LEGAL>(const Position& pos, ExtMove* moveList) {

  if (pos.is_immediate_game_end())
      return moveList;

  ExtMove* cur = moveList;

  moveList = pos.checkers() ? generate<EVASIONS    >(pos, moveList)
                            : generate<NON_EVASIONS>(pos, moveList);
  while (cur != moveList)
      if (!pos.legal(*cur) || pos.virtual_drop(*cur))
          *cur = (--moveList)->move;
      else
          ++cur;

  return moveList;
}

} // namespace Stockfish
