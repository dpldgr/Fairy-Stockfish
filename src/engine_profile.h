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

#pragma once

#include <array>
#include <cstdint>
#include <type_traits>

namespace Stockfish {

template<int Words>
struct MultiwordBitboard {
    uint64_t b64[Words];

    constexpr MultiwordBitboard() : b64 {} {}
    constexpr MultiwordBitboard(uint64_t i) : b64 {} { b64[Words - 1] = i; }

    template<typename... T>
    constexpr MultiwordBitboard(uint64_t first, T... rest) : b64 {} {
        static_assert(1 + sizeof...(rest) <= Words, "Too many words for MultiwordBitboard");
        const uint64_t words[] = { first, uint64_t(rest)... };
        constexpr int count = 1 + sizeof...(rest);
        for (int i = 0; i < count; ++i)
            b64[Words - count + i] = words[i];
    }

    constexpr operator bool() const {
        for (int i = 0; i < Words; ++i)
            if (b64[i])
                return true;
        return false;
    }
    constexpr operator long long unsigned () const { return b64[Words - 1]; }
    constexpr operator unsigned() const { return unsigned(b64[Words - 1]); }

    constexpr MultiwordBitboard operator << (const unsigned int bits) const {
        MultiwordBitboard out;
        if (bits >= Words * 64)
            return out;
        const unsigned word = bits / 64;
        const unsigned rem = bits % 64;
        for (int i = 0; i < Words; ++i)
        {
            const int src = i + word;
            if (src < Words)
                out.b64[i] |= b64[src] << rem;
            if (rem && src + 1 < Words)
                out.b64[i] |= b64[src + 1] >> (64 - rem);
        }
        return out;
    }

    constexpr MultiwordBitboard operator >> (const unsigned int bits) const {
        MultiwordBitboard out;
        if (bits >= Words * 64)
            return out;
        const unsigned word = bits / 64;
        const unsigned rem = bits % 64;
        for (int i = Words - 1; i >= 0; --i)
        {
            const int src = i - word;
            if (src >= 0)
                out.b64[i] |= b64[src] >> rem;
            if (rem && src - 1 >= 0)
                out.b64[i] |= b64[src - 1] << (64 - rem);
        }
        return out;
    }

    constexpr MultiwordBitboard operator << (const int bits) const { return *this << unsigned(bits); }
    constexpr MultiwordBitboard operator >> (const int bits) const { return *this >> unsigned(bits); }
    constexpr bool operator == (const MultiwordBitboard y) const {
        for (int i = 0; i < Words; ++i)
            if (b64[i] != y.b64[i])
                return false;
        return true;
    }
    constexpr bool operator != (const MultiwordBitboard y) const { return !(*this == y); }
    inline MultiwordBitboard& operator |=(const MultiwordBitboard x) { for (int i = 0; i < Words; ++i) b64[i] |= x.b64[i]; return *this; }
    inline MultiwordBitboard& operator &=(const MultiwordBitboard x) { for (int i = 0; i < Words; ++i) b64[i] &= x.b64[i]; return *this; }
    inline MultiwordBitboard& operator ^=(const MultiwordBitboard x) { for (int i = 0; i < Words; ++i) b64[i] ^= x.b64[i]; return *this; }
    constexpr MultiwordBitboard operator ~ () const {
        MultiwordBitboard out;
        for (int i = 0; i < Words; ++i)
            out.b64[i] = ~b64[i];
        return out;
    }
    constexpr MultiwordBitboard operator - () const { return MultiwordBitboard(0) - *this; }
    constexpr MultiwordBitboard operator | (const MultiwordBitboard x) const {
        MultiwordBitboard out;
        for (int i = 0; i < Words; ++i)
            out.b64[i] = b64[i] | x.b64[i];
        return out;
    }
    constexpr MultiwordBitboard operator & (const MultiwordBitboard x) const {
        MultiwordBitboard out;
        for (int i = 0; i < Words; ++i)
            out.b64[i] = b64[i] & x.b64[i];
        return out;
    }
    constexpr MultiwordBitboard operator ^ (const MultiwordBitboard x) const {
        MultiwordBitboard out;
        for (int i = 0; i < Words; ++i)
            out.b64[i] = b64[i] ^ x.b64[i];
        return out;
    }
    constexpr MultiwordBitboard operator + (const MultiwordBitboard x) const {
        MultiwordBitboard out;
        uint64_t carry = 0;
        for (int i = Words - 1; i >= 0; --i)
        {
            const uint64_t sum = b64[i] + x.b64[i];
            out.b64[i] = sum + carry;
            carry = (sum < b64[i]) || (carry && out.b64[i] == 0);
        }
        return out;
    }
    constexpr MultiwordBitboard operator - (const MultiwordBitboard x) const {
        MultiwordBitboard out;
        uint64_t borrow = 0;
        for (int i = Words - 1; i >= 0; --i)
        {
            const uint64_t sub = x.b64[i] + borrow;
            out.b64[i] = b64[i] - sub;
            borrow = (b64[i] < x.b64[i]) || (borrow && b64[i] == x.b64[i]);
        }
        return out;
    }
    constexpr MultiwordBitboard operator - (const int x) const { return *this - MultiwordBitboard(x); }
    constexpr MultiwordBitboard operator * (const MultiwordBitboard) const { return MultiwordBitboard(0); }
};

struct PortableBitboard128 {
    uint64_t b64[2];

    constexpr PortableBitboard128() : b64 {0, 0} {}
    constexpr PortableBitboard128(uint64_t i) : b64 {0, i} {}
    constexpr PortableBitboard128(uint64_t hi, uint64_t lo) : b64 {hi, lo} {};

    constexpr operator bool() const {
        return b64[0] || b64[1];
    }

    constexpr operator long long unsigned () const {
        return b64[1];
    }

    constexpr operator unsigned() const {
        return b64[1];
    }

    constexpr PortableBitboard128 operator << (const unsigned int bits) const {
        return PortableBitboard128(  bits >= 64 ? b64[1] << (bits - 64)
                        : bits == 0  ? b64[0]
                        : ((b64[0] << bits) | (b64[1] >> (64 - bits))),
                        bits >= 64 ? 0 : b64[1] << bits);
    }

    constexpr PortableBitboard128 operator >> (const unsigned int bits) const {
        return PortableBitboard128(bits >= 64 ? 0 : b64[0] >> bits,
                          bits >= 64 ? b64[0] >> (bits - 64)
                        : bits == 0  ? b64[1]
                        : ((b64[1] >> bits) | (b64[0] << (64 - bits))));
    }

    constexpr PortableBitboard128 operator << (const int bits) const {
        return *this << unsigned(bits);
    }

    constexpr PortableBitboard128 operator >> (const int bits) const {
        return *this >> unsigned(bits);
    }

    constexpr bool operator == (const PortableBitboard128 y) const {
        return (b64[0] == y.b64[0]) && (b64[1] == y.b64[1]);
    }

    constexpr bool operator != (const PortableBitboard128 y) const {
        return !(*this == y);
    }

    inline PortableBitboard128& operator |=(const PortableBitboard128 x) {
        b64[0] |= x.b64[0];
        b64[1] |= x.b64[1];
        return *this;
    }
    inline PortableBitboard128& operator &=(const PortableBitboard128 x) {
        b64[0] &= x.b64[0];
        b64[1] &= x.b64[1];
        return *this;
    }
    inline PortableBitboard128& operator ^=(const PortableBitboard128 x) {
        b64[0] ^= x.b64[0];
        b64[1] ^= x.b64[1];
        return *this;
    }

    constexpr PortableBitboard128 operator ~ () const {
        return PortableBitboard128(~b64[0], ~b64[1]);
    }

    constexpr PortableBitboard128 operator - () const {
        return PortableBitboard128(-b64[0] - (b64[1] > 0), -b64[1]);
    }

    constexpr PortableBitboard128 operator | (const PortableBitboard128 x) const {
        return PortableBitboard128(b64[0] | x.b64[0], b64[1] | x.b64[1]);
    }

    constexpr PortableBitboard128 operator & (const PortableBitboard128 x) const {
        return PortableBitboard128(b64[0] & x.b64[0], b64[1] & x.b64[1]);
    }

    constexpr PortableBitboard128 operator ^ (const PortableBitboard128 x) const {
        return PortableBitboard128(b64[0] ^ x.b64[0], b64[1] ^ x.b64[1]);
    }

    constexpr PortableBitboard128 operator - (const PortableBitboard128 x) const {
        return PortableBitboard128(b64[0] - x.b64[0] - (b64[1] < x.b64[1]), b64[1] - x.b64[1]);
    }

    constexpr PortableBitboard128 operator - (const int x) const {
        return *this - PortableBitboard128(x);
    }

    inline PortableBitboard128 operator * (const PortableBitboard128 x) const {
        uint64_t a_lo = (uint32_t)b64[1];
        uint64_t a_hi = b64[1] >> 32;
        uint64_t b_lo = (uint32_t)x.b64[1];
        uint64_t b_hi = x.b64[1] >> 32;

        uint64_t t1 = (a_hi * b_lo) + ((a_lo * b_lo) >> 32);
        uint64_t t2 = (a_lo * b_hi) + (t1 & 0xFFFFFFFF);

        return PortableBitboard128(b64[0] * x.b64[1] + b64[1] * x.b64[0] + (a_hi * b_hi) + (t1 >> 32) + (t2 >> 32),
                        (t2 << 32) + (a_lo * b_lo & 0xFFFFFFFF));
   }
};


template<int Slots>
struct PieceSetStorage {
  static_assert(Slots > 0 && Slots % 64 == 0, "Piece slots must fill whole words");
  static constexpr int WordCount = Slots / 64;
  std::array<uint64_t, WordCount> words;

  constexpr explicit operator bool() const {
    for (auto word : words)
        if (word) return true;
    return false;
  }
  constexpr int count() const {
    int result = 0;
    for (auto word : words)
    {
#if defined(__GNUC__)
        result += __builtin_popcountll(word);
#else
        word -= (word >> 1) & 0x5555555555555555ULL;
        word = (word & 0x3333333333333333ULL) + ((word >> 2) & 0x3333333333333333ULL);
        word = (word + (word >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
        result += int((word * 0x0101010101010101ULL) >> 56);
#endif
    }
    return result;
  }
  friend constexpr bool operator==(PieceSetStorage a, PieceSetStorage b) {
    for (int i = 0; i < WordCount; ++i)
        if (a.words[i] != b.words[i]) return false;
    return true;
  }
  friend constexpr bool operator!=(PieceSetStorage a, PieceSetStorage b) { return !(a == b); }
  friend constexpr PieceSetStorage operator~(PieceSetStorage a) {
    for (auto& word : a.words) word = ~word;
    return a;
  }
  constexpr PieceSetStorage& operator|=(PieceSetStorage b) {
    for (int i = 0; i < WordCount; ++i) words[i] |= b.words[i];
    return *this;
  }
  constexpr PieceSetStorage& operator&=(PieceSetStorage b) {
    for (int i = 0; i < WordCount; ++i) words[i] &= b.words[i];
    return *this;
  }
  constexpr PieceSetStorage& operator^=(PieceSetStorage b) {
    for (int i = 0; i < WordCount; ++i) words[i] ^= b.words[i];
    return *this;
  }
  friend constexpr PieceSetStorage operator|(PieceSetStorage a, PieceSetStorage b) { return a |= b; }
  friend constexpr PieceSetStorage operator&(PieceSetStorage a, PieceSetStorage b) { return a &= b; }
  friend constexpr PieceSetStorage operator^(PieceSetStorage a, PieceSetStorage b) { return a ^= b; }
};


template<int Cells, int Slots>
struct EngineProfile {
    static constexpr int cells = Cells;
    static constexpr int slots = Slots;
    static constexpr unsigned squareBits = Cells <= 64 ? 6 : Cells <= 128 ? 7 : Cells <= 256 ? 8
                                         : Cells <= 512 ? 9 : Cells <= 1024 ? 10 : 11;
    static constexpr unsigned pieceBits = Slots <= 64 ? 6 : Slots <= 128 ? 7 : Slots <= 256 ? 8 : 9;
    static constexpr unsigned colorStride = 1u << pieceBits;
    static constexpr unsigned pieceMask = colorStride - 1;
    static constexpr unsigned moveTypeBits = 4;
    static constexpr bool wideMoves = 3 * squareBits + moveTypeBits + pieceBits > 32
                                   || 2 * squareBits + moveTypeBits + 2 * pieceBits > 32;
    using MoveStorage = std::conditional_t<wideMoves, uint64_t, uint32_t>;
    using PieceSet = PieceSetStorage<Slots>;

#if defined(__GNUC__) && defined(IS_64BIT)
    using Bitboard128 = unsigned __int128;
#else
    using Bitboard128 = PortableBitboard128;
#endif
    using Bitboard = std::conditional_t<Cells <= 64, uint64_t,
                     std::conditional_t<Cells <= 128, Bitboard128, MultiwordBitboard<(Cells + 63) / 64>>>;

    static constexpr MoveStorage pack_move(unsigned from, unsigned to, unsigned kind,
                                          unsigned piece, unsigned auxiliary) {
        return MoveStorage((uint64_t(auxiliary) << (2 * squareBits + moveTypeBits + pieceBits))
                        | (uint64_t(piece) << (2 * squareBits + moveTypeBits))
                        | (uint64_t(kind) << (2 * squareBits))
                        | (uint64_t(from) << squareBits) | to);
    }
};

} // namespace Stockfish
