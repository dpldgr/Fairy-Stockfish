#include "sfen_packer.h"

#include "packed_sfen.h"

#include "misc.h"
#include "position.h"

#include "uci.h"

#include <sstream>
#include <fstream>
#include <cstring> // std::memset()

using namespace std;

namespace Stockfish::Tools {

    // Class that handles bitstream
    // useful when doing aspect encoding
    struct BitStream
    {
        // Set the memory to store the data in advance.
        // Assume that memory is cleared to 0.
        void set_data(std::uint8_t* data_) { data = data_; reset(); }

        // Get the pointer passed in set_data().
        uint8_t* get_data() const { return data; }

        // Get the cursor.
        int get_cursor() const { return bit_cursor; }

        // reset the cursor
        void reset() { bit_cursor = 0; }

        // Write 1bit to the stream.
        // If b is non-zero, write out 1. If 0, write 0.
        void write_one_bit(int b)
        {
            if (b && bit_cursor < DATA_SIZE)
                data[bit_cursor / 8] |= 1 << (bit_cursor & 7);

            ++bit_cursor;
        }

        // write n bits of data
        // Data shall be written out from the lower order of d.
        void write_n_bit(int d, int n)
        {
            for (int i = 0; i <n; ++i)
                write_one_bit(d & (1 << i));
        }

    private:
        // Next bit position to read/write.
        int bit_cursor;

        // data entity
        std::uint8_t* data;
    };

    // Class for compressing/decompressing sfen
    // sfen can be packed to 256bit (32bytes) by Huffman coding.
    // This is proven by mini. The above is Huffman coding.
    //
    // Internal format = 1-bit turn + 7-bit king position *2 + piece on board (Huffman coding) + hand piece (Huffman coding)
    // Side to move (White = 0, Black = 1) (1bit)
    // White King Position (6 bits)
    // Black King Position (6 bits)
    // Huffman Encoding of the board
    // Castling availability (1 bit x 4)
    // En passant square (1 or 1 + 6 bits)
    // Rule 50 (6 bits)
    // Game play (8 bits)
    //
    // TODO(someone): Rename SFEN to FEN.
    //
    struct SfenPacker
    {
        void pack(const Position& pos);

        // sfen packed by pack() (256bit = 32bytes)
        // Or sfen to decode with unpack()
        uint8_t *data; // uint8_t[32];

        BitStream stream;

        // Output the board pieces to stream.
        void write_board_piece_to_stream(const Position& pos, Piece pc);

    };


    // Huffman coding
    // * is simplified from mini encoding to make conversion easier.
    //
    // Huffman Encoding
    //
    // Empty  xxxxxxx0
    // Pawn   xxxxx001 + 1 bit (Color)
    // Knight xxxxx011 + 1 bit (Color)
    // Bishop xxxxx101 + 1 bit (Color)
    // Rook   xxxxx111 + 1 bit (Color)
    // Queen   xxxx1001 + 1 bit (Color)
    //
    // Worst case:
    // - 80 empty squares    80 bits
    // - 40 pieces           240 bits
    // - 20 pockets          100 bits
    // - 2 kings             14 bits
    // - castling rights     4 bits
    // - ep square           8 bits
    // - rule50              7 bits
    // - game ply            16 bits
    // - TOTAL               469 bits < 512 bits

    struct HuffmanedPiece
    {
        int code; // how it will be coded
        int bits; // How many bits do you have
    };

    constexpr HuffmanedPiece huffman_table[] =
    {
        {0b00000,1}, // NO_PIECE
        {0b00001,5}, // PAWN
        {0b00011,5}, // KNIGHT
        {0b00101,5}, // BISHOP
        {0b00111,5}, // ROOK
        {0b01001,5}, // QUEEN
        {0b01011,5}, //
        {0b01101,5}, //
        {0b01111,5}, //
        {0b10001,5}, //
        {0b10011,5}, //
        {0b10101,5}, //
        {0b10111,5}, //
        {0b11001,5}, //
        {0b11011,5}, //
        {0b11101,5}, //
        {0b11111,5}, //
    };

    inline Square to_variant_square(Square s, const Position& pos) {
        return Square(s - rank_of(s) * (FILE_MAX - pos.max_file()));
    }

    // Pack sfen and store in data[64].
    void SfenPacker::pack(const Position& pos)
    {
        memset(data, 0, DATA_SIZE / 8 /* 512bit */);
        stream.set_data(data);

        // turn
        // Side to move.
        stream.write_one_bit((int)(pos.side_to_move()));

        // 7-bit positions for leading and trailing balls
        // White king and black king, 6 bits for each.
        for (Color c : {WHITE, BLACK})
            stream.write_n_bit(pos.nnue_king() ? to_variant_square(pos.nnue_king_square(c), pos) : (pos.max_file() + 1) * (pos.max_rank() + 1), 7);

        // Write the pieces on the board other than the kings.
        for (Rank r = pos.max_rank(); r >= RANK_1; --r)
        {
            for (File f = FILE_A; f <= pos.max_file(); ++f)
            {
                Piece pc = pos.piece_on(make_square(f, r));
                if (pos.nnue_king() && type_of(pc) == pos.nnue_king())
                    continue;
                write_board_piece_to_stream(pos, pc);
            }
        }

        for (Color c : {WHITE, BLACK})
            for (PieceSet ps = pos.piece_types(); ps;)
                stream.write_n_bit(pos.count_in_hand(c, pop_lsb(ps)), DATA_SIZE > 512 ? 7 : 5);

        // TODO(someone): Support chess960.
        stream.write_one_bit(pos.can_castle(WHITE_OO));
        stream.write_one_bit(pos.can_castle(WHITE_OOO));
        stream.write_one_bit(pos.can_castle(BLACK_OO));
        stream.write_one_bit(pos.can_castle(BLACK_OOO));

        if (!pos.ep_squares()) {
            stream.write_one_bit(0);
        }
        else {
            stream.write_one_bit(1);
            // Additional ep squares (e.g., for berolina) are not encoded
            stream.write_n_bit(static_cast<int>(to_variant_square(lsb(pos.ep_squares()), pos)), 7);
        }

        stream.write_n_bit(pos.state()->rule50, 6);

        const int fm = 1 + (pos.game_ply()-(pos.side_to_move() == BLACK)) / 2;
        stream.write_n_bit(fm, 8);

        // Write high bits of half move. This is a fix for the
        // limited range of half move counter.
        // This is backwards compatible.
        stream.write_n_bit(fm >> 8, 8);

        // Write the highest bit of rule50 at the end. This is a backwards
        // compatible fix for rule50 having only 6 bits stored.
        // This bit is just ignored by the old parsers.
        stream.write_n_bit(pos.state()->rule50 >> 6, 1);

    }

    // Output the board pieces to stream.
    void SfenPacker::write_board_piece_to_stream(const Position& pos, Piece pc)
    {
        // piece type
        PieceType pr = PieceType(pc == NO_PIECE ? NO_PIECE_TYPE : pos.variant()->nnue_piece_index(type_of(pc)) + 1);
        auto c = huffman_table[pr];
        stream.write_n_bit(c.code, c.bits);

        if (pc == NO_PIECE)
            return;

        // first and second flag
        stream.write_one_bit(color_of(pc));
    }

    bool sfen_pack(const Position& pos, PackedSfen& sfen)
    {
        SfenPacker packer;
        packer.data = sfen.data;
        packer.pack(pos);
        return packer.stream.get_cursor() <= DATA_SIZE;
    }
}
