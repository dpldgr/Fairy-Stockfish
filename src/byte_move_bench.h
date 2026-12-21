#pragma once

#include "variant.h"
#include "bitboard.h"

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace Stockfish::Tools {

// Experimental move payload only. The benchmark pairs files with their decoder
// explicitly. Variant-local square and piece numbering are shared by both sides.
class ByteMoveBench {
    static constexpr unsigned piece_shift = 2 * SQUARE_BITS + MOVE_TYPE_BITS;
    static constexpr unsigned extra_shift = piece_shift + PIECE_TYPE_BITS;
    static constexpr unsigned native_type_mask = (1u << PIECE_TYPE_BITS) - 1;
    static constexpr std::uint16_t missing = std::numeric_limits<std::uint16_t>::max();
    std::array<std::uint16_t, SQUARE_NB> square_to_byte{};
    std::array<std::uint16_t, PIECE_TYPE_NB> piece_to_byte{};
    std::array<std::uint64_t, 256> native_square{};
    std::array<std::uint64_t, 256> native_piece{};
    unsigned square_count = 0;
    unsigned type_count = 1; // zero is absent

public:
    explicit ByteMoveBench(const Variant &variant) {
        square_to_byte.fill(missing);
        piece_to_byte.fill(missing);
        piece_to_byte[0] = 0;
        for (int rank = 0; rank <= variant.maxRank; ++rank)
            for (int file = 0; file <= variant.maxFile; ++file) {
                const auto square = make_square(File(file), Rank(rank));
                if (square_count == native_square.size()) return;
                square_to_byte[square] = square_count;
                native_square[square_count++] = square;
            }
        for (auto types = variant.pieceTypes; types;) {
            const auto type = pop_lsb(types);
            if (type_count == native_piece.size()) return;
            piece_to_byte[type] = type_count;
            native_piece[type_count++] = type;
        }
    }

    bool encode(Move move, std::vector<std::uint8_t> &out) const {
        const auto word = std::uint64_t(move);
        const auto kind = (word >> (2 * SQUARE_BITS)) & 15u;
        const auto from = (word >> SQUARE_BITS) & std::uint64_t(SQUARE_BIT_MASK);
        const auto to = word & std::uint64_t(SQUARE_BIT_MASK);
        const auto piece = (word >> piece_shift) & native_type_mask;
        const auto extra = word >> extra_shift;
        const bool drop = type_of(move) == DROP;
        if (to >= square_to_byte.size() || square_to_byte[to] == missing ||
            (drop ? from != 0 : from >= square_to_byte.size() || square_to_byte[from] == missing) ||
            piece_to_byte[piece] == missing)
            return false;
        const auto &extra_ids = drop ? piece_to_byte.data() : square_to_byte.data();
        if (extra && (extra >= (drop ? piece_to_byte.size() : square_to_byte.size()) ||
                      extra_ids[extra] == missing))
            return false;
        out.push_back(kind | (piece ? 0x10u : 0u) | (extra ? 0x20u : 0u));
        out.push_back(square_to_byte[to]);
        if (!drop) out.push_back(square_to_byte[from]);
        if (piece) out.push_back(piece_to_byte[piece]);
        if (extra) out.push_back(extra_ids[extra]);
        return true;
    }

    bool decode(const std::uint8_t *&in, Move &move) const {
        const auto tag = *in++;
        const auto kind = tag & 15u;
        const bool drop = kind == (std::uint64_t(DROP) >> (2 * SQUARE_BITS));
        const auto to = *in++;
        const auto from = drop ? 0u : *in++;
        const auto piece = tag & 0x10u ? *in++ : 0u;
        const auto extra = tag & 0x20u ? *in++ : 0u;
        if (to >= square_count || (!drop && from >= square_count) || piece >= type_count ||
            (extra >= (drop ? type_count : square_count)))
            return false;
        move = Move(native_square[to] | (drop ? 0u : native_square[from] << SQUARE_BITS) |
                    (std::uint64_t(kind) << (2 * SQUARE_BITS)) | (native_piece[piece] << piece_shift) |
                    ((tag & 0x20u ? (drop ? native_piece[extra] : native_square[extra]) : 0u) << extra_shift));
        return true;
    }
};
}
