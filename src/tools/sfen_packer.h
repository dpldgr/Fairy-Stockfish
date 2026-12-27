#ifndef SFEN_PACKER_H_INCLUDED
#define SFEN_PACKER_H_INCLUDED

namespace Stockfish {
    class Position;

    namespace Tools {
        struct PackedSfen;
        bool sfen_pack(const Position& pos, PackedSfen& sfen);
    }
}

#endif
