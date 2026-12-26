#pragma once

#include "binz_replay_wire.h"
#include "engine_profile.h"

namespace Stockfish::Tools {

struct ReplayMoveFields {
    unsigned tag = 0, from = 0, to = 0, piece = 0, extra = 0;
};

// The portable stream uses playable square IDs. Native moves use the engine
// stride and bit fields of this specialization.
template<class Profile>
class ReplayMoveLayout {
    unsigned files, ranks, stride;

public:
    ReplayMoveLayout(unsigned files, unsigned ranks, unsigned stride)
        : files(files), ranks(ranks), stride(stride) {}

    unsigned squares() const { return files * ranks; }

    unsigned square_id(unsigned native) const {
        const unsigned file = native % stride;
        const unsigned rank = native / stride;
        return file < files && rank < ranks ? rank * files + file : squares();
    }

    unsigned native_square(unsigned id) const {
        return (id / files) * stride + id % files;
    }

    bool read(binz_wire::Reader& reader, binz_wire::Widths widths,
              unsigned pieceCount, ReplayMoveFields& move) const {
        using namespace binz_wire;
        if (!reader.get(8, move.tag) || !valid_tag(move.tag))
            return false;

        const unsigned kind = move.tag & kind_mask;
        if (kind == pass)
            return true;

        return (square_fields(kind) != 2 || (reader.get(widths.square, move.from) && move.from < squares()))
            && reader.get(widths.square, move.to) && move.to < squares()
            && (!(move.tag & piece_flag) || (reader.get(widths.piece, move.piece) && move.piece < pieceCount))
            && (!(move.tag & auxiliary_flag)
                || (reader.get(kind == drop ? widths.piece : widths.square, move.extra)
                    && move.extra < (kind == drop ? pieceCount : squares())));
    }

    typename Profile::MoveStorage pack_move(unsigned from, unsigned to, unsigned kind,
                                            unsigned piece, unsigned auxiliary) const {
        return Profile::pack_move(from, to, kind, piece, auxiliary);
    }
};

} // namespace Stockfish::Tools
