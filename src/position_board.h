#pragma once

#include "engine_profile.h"

namespace Stockfish {

// Board and occupancy state shared by position implementations. Piece values
// use the profile's type field and colour stride. The zero type is also the
// aggregate occupancy and per-colour piece count.
template<class Profile, class Piece>
struct PositionBoard {
    using Bitboard = typename Profile::Bitboard;

    Piece board[Profile::cells];
    Piece unpromotedBoard[Profile::cells];
    Bitboard byTypeBB[Profile::slots];
    Bitboard byColorBB[2];
    int pieceCount[2 * Profile::colorStride];

    void put_on_board(Piece pc, unsigned square, Bitboard bit, Piece unpromoted) {
        const unsigned type = unsigned(pc) & Profile::pieceMask;
        const unsigned color = unsigned(pc) >> Profile::pieceBits;
        board[square] = pc;
        unpromotedBoard[square] = unpromoted;
        byTypeBB[0] |= byTypeBB[type] |= bit;
        byColorBB[color] |= bit;
        ++pieceCount[pc];
        ++pieceCount[color * Profile::colorStride];
    }

    void remove_from_board(unsigned square, Bitboard bit) {
        const Piece pc = board[square];
        const unsigned type = unsigned(pc) & Profile::pieceMask;
        const unsigned color = unsigned(pc) >> Profile::pieceBits;
        byTypeBB[0] ^= bit;
        byTypeBB[type] ^= bit;
        byColorBB[color] ^= bit;
        board[square] = Piece(0);
        unpromotedBoard[square] = Piece(0);
        --pieceCount[pc];
        --pieceCount[color * Profile::colorStride];
    }

    void move_on_board(unsigned from, unsigned to, Bitboard fromTo) {
        const Piece pc = board[from];
        const unsigned type = unsigned(pc) & Profile::pieceMask;
        const unsigned color = unsigned(pc) >> Profile::pieceBits;
        byTypeBB[0] ^= fromTo;
        byTypeBB[type] ^= fromTo;
        byColorBB[color] ^= fromTo;
        board[from] = Piece(0);
        board[to] = pc;
        unpromotedBoard[to] = unpromotedBoard[from];
        if (from != to)
            unpromotedBoard[from] = Piece(0);
    }
};

} // namespace Stockfish
