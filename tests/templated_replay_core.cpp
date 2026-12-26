// Compile once to exercise four profiles in the same translation unit.
// c++ -std=c++17 -O2 -DIS_64BIT tests/templated_replay_core.cpp -o /tmp/templated_replay_core
#include "../src/board_rays.h"
#include "../src/position_board.h"
#include "../src/replay_move_layout.h"

#include <cassert>
#include <iostream>

using namespace Stockfish;

template<int Cells, int Slots>
struct Case {
    using Profile = EngineProfile<Cells, Slots>;
    using Bitboard = typename Profile::Bitboard;
    static_assert(sizeof(Bitboard) == Cells / 8);
    static_assert(sizeof(typename Profile::PieceSet) == Slots / 8);

    PositionBoard<Profile, uint16_t> position{};
    BoardRays<Profile> rays;
    Tools::ReplayMoveLayout<Profile> layout;
    unsigned last;

    Case(unsigned files, unsigned ranks, unsigned stride)
        : layout(files, ranks, stride), last(layout.native_square(layout.squares() - 1)) {
        rays.init(stride, ranks);
        constexpr unsigned black = Profile::colorStride + Slots - 1;
        position.put_on_board(1, 0, Bitboard(1), 0);
        position.put_on_board(black, last, Bitboard(1) << last, 0);
    }

    void replay(unsigned from, unsigned to) {
        const unsigned bits = std::max(2u, binz_wire::bit_width(layout.squares() - 1));
        binz_wire::Writer wire;
        wire.put(binz_wire::normal, 8);
        wire.put(from, bits);
        wire.put(to, bits);
        binz_wire::Reader reader(wire.bytes().data(), wire.bytes().size());
        Tools::ReplayMoveFields move;
        assert(layout.read(reader, binz_wire::Widths((bits - 1) << 4), 1, move));
        assert(reader.end() == wire.bytes().data() + wire.bytes().size());
        const unsigned origin = layout.native_square(move.from);
        const unsigned target = layout.native_square(move.to);
        assert(layout.square_id(origin) == from && layout.square_id(target) == to);
        const auto word = layout.pack_move(origin, target, move.tag, 0, 0);
        const auto mask = (1u << Profile::squareBits) - 1;
        assert((word & mask) == target && ((word >> Profile::squareBits) & mask) == origin);

        const Bitboard bit = Bitboard(1) << target;
        const auto north = rays.attacks(RAY_NORTH, origin, position.byTypeBB[0],
            [](BoardRay, Bitboard blockers) {
                unsigned first = 0;
                while (!(blockers & Bitboard(1))) {
                    blockers = blockers >> 1;
                    ++first;
                }
                return first;
            });
        assert(north & bit);
        const auto shortRay = rays.attacks(RAY_NORTH, origin, bit,
            [target](BoardRay, Bitboard) { return target; });
        assert(shortRay == (rays.ray(RAY_NORTH, origin) ^ rays.ray(RAY_NORTH, target)));
        if (position.board[target])
            position.remove_from_board(target, bit);
        position.move_on_board(origin, target, (Bitboard(1) << origin) ^ bit);

        assert(position.board[origin] == 0 && position.board[target] == 1);
        assert(position.byTypeBB[0] == (position.byColorBB[0] | position.byColorBB[1]));
        assert(position.byColorBB[0] == bit);
    }
};

int main() {
    Case<64, 64> small(1, 8, 8);
    Case<128, 128> medium(8, 16, 8);
    Case<192, 192> large(12, 16, 12);
    Case<256, 256> full(16, 16, 16);

    full.replay(0, 240);
    small.replay(0, 7);
    large.replay(0, 180);
    medium.replay(0, 120);
    assert(full.position.board[255] == (1 << 8) + 255);
    assert(large.position.board[191] == (1 << 8) + 191);
    assert(medium.position.board[127] == (1 << 7) + 127);
    assert(small.position.pieceCount[(1 << 6) + 63] == 0);
    std::cout << "Four templated profiles packed and applied replay moves with independent board and ray state\n";
}
