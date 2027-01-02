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

// Code for calculating NNUE evaluation function

#include <iostream>
#include <set>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <array>

#include "../evaluate.h"
#include "../position.h"
#include "../misc.h"
#include "../uci.h"
#include "../types.h"

#include "evaluate_nnue.h"

namespace Stockfish::Eval::NNUE {

  // Input feature converter
  LargePagePtr<FeatureTransformer> featureTransformer;

  // Evaluation function
  AlignedPtr<Network> network[LayerStacks];

  // Quick Starter shares a transformer across its direct output heads.
  constexpr std::uint32_t QuickSCReLU = 0xa2561001u;
  constexpr std::uint32_t QuickCReLU = 0xa2561002u;
  constexpr std::uint32_t QuickDual = 0xa2561003u;
  constexpr std::uint32_t Quick8SCReLU = 0xa2568001u;
  constexpr std::uint32_t Quick8CReLU = 0xa2568002u;
  constexpr std::uint32_t Quick8Dual = 0xa2568003u;
  constexpr IndexType QuickHeadInputs = 2 * QuickWidth;
  struct QuickHead {
    std::int32_t bias;
    std::int16_t weights[2 * QuickHeadInputs];
  };
  LargePagePtr<QuickFeatureTransformer> quickTransformer;
  std::uint32_t quickHeadHash;
  std::array<QuickHead, LayerStacks> quickHeads;

  static std::size_t quick_head_count(std::uint32_t hash) {
    if (hash == QuickSCReLU || hash == QuickCReLU || hash == QuickDual)
      return 1;
    return hash == Quick8SCReLU || hash == Quick8CReLU || hash == Quick8Dual ? LayerStacks : 0;
  }

  static bool quick_dual_activation(std::uint32_t hash) {
    return hash == QuickDual || hash == Quick8Dual;
  }

  static IndexType quick_head_weight_count(std::uint32_t hash) {
    return QuickHeadInputs * (quick_dual_activation(hash) ? 2 : 1);
  }

  static std::size_t piece_count_bucket(const Position& pos) {
    return std::min((pos.count<ALL_PIECES>() - 1) * 8 / currentNnueVariant->nnueMaxPieces, 7);
  }

  // Evaluation function file name
  std::string fileName;
  std::string netDescription;

  namespace Detail {

  // Initialize the evaluation function parameters
  template <typename T>
  void initialize(AlignedPtr<T>& pointer) {

    pointer.reset(reinterpret_cast<T*>(std_aligned_alloc(alignof(T), sizeof(T))));
    std::memset(pointer.get(), 0, sizeof(T));
  }

  template <typename T>
  void initialize(LargePagePtr<T>& pointer) {

    static_assert(alignof(T) <= 4096, "aligned_large_pages_alloc() may fail for such a big alignment requirement of T");
    pointer.reset(reinterpret_cast<T*>(aligned_large_pages_alloc(sizeof(T))));
    std::memset(pointer.get(), 0, sizeof(T));
  }

  // Read evaluation function parameters
  template <typename T>
  bool read_parameters(std::istream& stream, T& reference) {

    std::uint32_t header;
    header = read_little_endian<std::uint32_t>(stream);
    if (!stream || header != T::get_hash_value()) return false;
    return reference.read_parameters(stream);
  }

  // Write evaluation function parameters
  template <typename T>
  bool write_parameters(std::ostream& stream, const T& reference) {

    write_little_endian<std::uint32_t>(stream, T::get_hash_value());
    return reference.write_parameters(stream);
  }

  }  // namespace Detail

  // Initialize the evaluation function parameters
  void initialize() {

    Detail::initialize(featureTransformer);
    for (std::size_t i = 0; i < LayerStacks; ++i)
      Detail::initialize(network[i]);
  }

  // Read network header
  bool read_header(std::istream& stream, std::uint32_t* hashValue, std::string* desc)
  {
    std::uint32_t version, size;

    version     = read_little_endian<std::uint32_t>(stream);
    *hashValue  = read_little_endian<std::uint32_t>(stream);
    size        = read_little_endian<std::uint32_t>(stream);
    if (!stream || version != Version) return false;
    desc->resize(size);
    stream.read(&(*desc)[0], size);
    return !stream.fail();
  }

  // Write network header
  bool write_header(std::ostream& stream, std::uint32_t hashValue, const std::string& desc)
  {
    write_little_endian<std::uint32_t>(stream, Version);
    write_little_endian<std::uint32_t>(stream, hashValue);
    write_little_endian<std::uint32_t>(stream, desc.size());
    stream.write(&desc[0], desc.size());
    return !stream.fail();
  }

  // Read network parameters
  bool read_parameters(std::istream& stream) {

    std::uint32_t hashValue;
    if (!read_header(stream, &hashValue, &netDescription)) return false;
    const auto head = hashValue ^ QuickFeatureTransformer::get_hash_value();
    if (const auto count = quick_head_count(head))
    {
      if (Features::A::get_dimensions() > QuickFeatureTransformer::InputDimensions)
        return false;
      LargePagePtr<QuickFeatureTransformer> transformer;
      Detail::initialize(transformer);
      if (!Detail::read_parameters(stream, *transformer)
          || read_little_endian<std::uint32_t>(stream) != head)
        return false;
      std::array<QuickHead, LayerStacks> heads{};
      for (std::size_t bucket = 0; bucket < count; ++bucket)
      {
        heads[bucket].bias = read_little_endian<std::int32_t>(stream);
        read_little_endian<std::int16_t>(stream, heads[bucket].weights, quick_head_weight_count(head));
      }
      if (!stream || stream.peek() != std::ios::traits_type::eof())
        return false;
      quickHeadHash = head;
      quickHeads = heads;
      quickTransformer = std::move(transformer);
      featureTransformer.reset();
      for (auto& layer : network)
        layer.reset();
      return true;
    }
    if (hashValue != HashValue) return false;
    initialize();
    if (!Detail::read_parameters(stream, *featureTransformer)) return false;
    for (std::size_t i = 0; i < LayerStacks; ++i)
      if (!Detail::read_parameters(stream, *(network[i]))) return false;
    return stream && stream.peek() == std::ios::traits_type::eof();
  }

  // Write network parameters
  bool write_parameters(std::ostream& stream) {

    if (quickTransformer)
    {
      if (!write_header(stream, quickHeadHash ^ QuickFeatureTransformer::get_hash_value(), netDescription)
          || !Detail::write_parameters(stream, *quickTransformer))
        return false;
      write_little_endian<std::uint32_t>(stream, quickHeadHash);
      const auto count = quick_head_count(quickHeadHash);
      for (std::size_t bucket = 0; bucket < count; ++bucket)
      {
        write_little_endian<std::int32_t>(stream, quickHeads[bucket].bias);
        for (IndexType i = 0; i < quick_head_weight_count(quickHeadHash); ++i)
          write_little_endian<std::int16_t>(stream, quickHeads[bucket].weights[i]);
      }
      return bool(stream);
    }
    if (!write_header(stream, HashValue, netDescription)) return false;
    if (!Detail::write_parameters(stream, *featureTransformer)) return false;
    for (std::size_t i = 0; i < LayerStacks; ++i)
      if (!Detail::write_parameters(stream, *(network[i]))) return false;
    return (bool)stream;
  }

  template<bool Squared, bool Dual = false>
  static Value evaluate_quick_head(const TransformedFeatureType* input, const QuickHead& head) {
    constexpr int Scale = Squared ? 127 * 127 : 127;
    std::int64_t sum = std::int64_t(head.bias) * Scale;
    for (IndexType i = 0; i < QuickHeadInputs; ++i)
    {
      const int x = input[i];
      sum += (Squared ? x * x : x) * head.weights[i];
      if constexpr (Dual)
        sum += (x * 127) * head.weights[i + QuickHeadInputs];
    }
    return Value(sum / (Scale * OutputScale));
  }

  static Value evaluate_quick_head(const TransformedFeatureType* input, std::size_t bucket) {
    const bool squared = quickHeadHash == QuickSCReLU || quickHeadHash == Quick8SCReLU;
    const auto& head = quickHeads[bucket];
    if (quick_dual_activation(quickHeadHash))
      return evaluate_quick_head<true, true>(input, head);
    return squared ? evaluate_quick_head<true>(input, head) : evaluate_quick_head<false>(input, head);
  }

  // Evaluation function. Perform differential calculation.
  Value evaluate(const Position& pos, bool adjusted) {

    if (quickTransformer)
    {
      alignas(CacheLineSize) TransformedFeatureType input[2 * QuickWidth];
      quickTransformer->transform(pos, input, 0);
      return evaluate_quick_head(input, quick_head_count(quickHeadHash) == 1 ? 0 : piece_count_bucket(pos));
    }

    // We manually align the arrays on the stack because with gcc < 9.3
    // overaligning stack variables with alignas() doesn't work correctly.

    constexpr uint64_t alignment = CacheLineSize;

#if defined(ALIGNAS_ON_STACK_VARIABLES_BROKEN)
    TransformedFeatureType transformedFeaturesUnaligned[
      FeatureTransformer::BufferSize + alignment / sizeof(TransformedFeatureType)];
    char bufferUnaligned[Network::BufferSize + alignment];

    auto* transformedFeatures = align_ptr_up<alignment>(&transformedFeaturesUnaligned[0]);
    auto* buffer = align_ptr_up<alignment>(&bufferUnaligned[0]);
#else
    alignas(alignment)
      TransformedFeatureType transformedFeatures[FeatureTransformer::BufferSize];
    alignas(alignment) char buffer[Network::BufferSize];
#endif

    ASSERT_ALIGNED(transformedFeatures, alignment);
    ASSERT_ALIGNED(buffer, alignment);

    const std::size_t bucket = piece_count_bucket(pos);
    const auto psqt = featureTransformer->transform(pos, transformedFeatures, bucket);
    const auto output = network[bucket]->propagate(transformedFeatures, buffer);

    int materialist = psqt;
    int positional  = output[0];

    int delta_npm = abs(pos.non_pawn_material(WHITE) - pos.non_pawn_material(BLACK));
    int entertainment = (adjusted && delta_npm <= BishopValueMg - KnightValueMg ? 7 : 0);

    int A = 128 - entertainment;
    int B = 128 + entertainment;

    int sum = (A * materialist + B * positional) / 128;

    return static_cast<Value>( sum / OutputScale );
  }

  struct NnueEvalTrace {
    static_assert(LayerStacks == PSQTBuckets);

    Value psqt[LayerStacks];
    Value positional[LayerStacks];
    std::size_t correctBucket;
  };

  static NnueEvalTrace trace_evaluate(const Position& pos) {

    if (quickTransformer)
    {
      NnueEvalTrace result{};
      alignas(CacheLineSize) TransformedFeatureType input[2 * QuickWidth];
      quickTransformer->transform(pos, input, 0);
      const auto count = quick_head_count(quickHeadHash);
      result.correctBucket = count == 1 ? 0 : piece_count_bucket(pos);
      for (std::size_t bucket = 0; bucket < count; ++bucket)
        result.positional[bucket] = evaluate_quick_head(input, bucket);
      return result;
    }

    // We manually align the arrays on the stack because with gcc < 9.3
    // overaligning stack variables with alignas() doesn't work correctly.

    constexpr uint64_t alignment = CacheLineSize;

#if defined(ALIGNAS_ON_STACK_VARIABLES_BROKEN)
    TransformedFeatureType transformedFeaturesUnaligned[
      FeatureTransformer::BufferSize + alignment / sizeof(TransformedFeatureType)];
    char bufferUnaligned[Network::BufferSize + alignment];

    auto* transformedFeatures = align_ptr_up<alignment>(&transformedFeaturesUnaligned[0]);
    auto* buffer = align_ptr_up<alignment>(&bufferUnaligned[0]);
#else
    alignas(alignment)
      TransformedFeatureType transformedFeatures[FeatureTransformer::BufferSize];
    alignas(alignment) char buffer[Network::BufferSize];
#endif

    ASSERT_ALIGNED(transformedFeatures, alignment);
    ASSERT_ALIGNED(buffer, alignment);

    NnueEvalTrace t{};
    t.correctBucket = piece_count_bucket(pos);
    for (std::size_t bucket = 0; bucket < LayerStacks; ++bucket) {
      const auto psqt = featureTransformer->transform(pos, transformedFeatures, bucket);
      const auto output = network[bucket]->propagate(transformedFeatures, buffer);

      int materialist = psqt;
      int positional  = output[0];

      t.psqt[bucket] = static_cast<Value>( materialist / OutputScale );
      t.positional[bucket] = static_cast<Value>( positional / OutputScale );
    }

    return t;
  }

  // Requires the buffer to have capacity for at least 5 values
  static void format_cp_compact(Value v, char* buffer) {

    buffer[0] = (v < 0 ? '-' : v > 0 ? '+' : ' ');

    int cp = std::abs(100 * v / PawnValueEg);

    if (cp >= 10000)
    {
      buffer[1] = '0' + cp / 10000; cp %= 10000;
      buffer[2] = '0' + cp / 1000; cp %= 1000;
      buffer[3] = '0' + cp / 100; cp %= 100;
      buffer[4] = ' ';
    }
    else if (cp >= 1000)
    {
      buffer[1] = '0' + cp / 1000; cp %= 1000;
      buffer[2] = '0' + cp / 100; cp %= 100;
      buffer[3] = '.';
      buffer[4] = '0' + cp / 10;
    }
    else
    {
      buffer[1] = '0' + cp / 100; cp %= 100;
      buffer[2] = '.';
      buffer[3] = '0' + cp / 10; cp %= 10;
      buffer[4] = '0' + cp / 1;
    }
  }

  // Requires the buffer to have capacity for at least 7 values
  static void format_cp_aligned_dot(Value v, char* buffer) {
    buffer[0] = (v < 0 ? '-' : v > 0 ? '+' : ' ');

    int cp = std::abs(100 * v / PawnValueEg);

    if (cp >= 10000)
    {
      buffer[1] = '0' + cp / 10000; cp %= 10000;
      buffer[2] = '0' + cp / 1000; cp %= 1000;
      buffer[3] = '0' + cp / 100; cp %= 100;
      buffer[4] = '.';
      buffer[5] = '0' + cp / 10; cp %= 10;
      buffer[6] = '0' + cp;
    }
    else if (cp >= 1000)
    {
      buffer[1] = ' ';
      buffer[2] = '0' + cp / 1000; cp %= 1000;
      buffer[3] = '0' + cp / 100; cp %= 100;
      buffer[4] = '.';
      buffer[5] = '0' + cp / 10; cp %= 10;
      buffer[6] = '0' + cp;
    }
    else
    {
      buffer[1] = ' ';
      buffer[2] = ' ';
      buffer[3] = '0' + cp / 100; cp %= 100;
      buffer[4] = '.';
      buffer[5] = '0' + cp / 10; cp %= 10;
      buffer[6] = '0' + cp / 1;
    }
  }


  // trace() returns a string with the value of each piece on a board,
  // and a table for (PSQT, Layers) values bucket by bucket.

  std::string trace(Position& pos) {

    std::stringstream ss;

    char board[3*BOARD_RANKS+1][8*BOARD_FILES+2];
    std::memset(board, ' ', sizeof(board));
    for (int row = 0; row < 3*pos.ranks()+1; ++row)
      board[row][8*FILE_NB+1] = '\0';

    // A lambda to output one box of the board
    auto writeSquare = [&board, &pos](File file, Rank rank, Piece pc, Value value) {

      const int x = ((int)file) * 8;
      const int y = (pos.max_rank() - (int)rank) * 3;
      for (int i = 1; i < 8; ++i)
         board[y][x+i] = board[y+3][x+i] = '-';
      for (int i = 1; i < 3; ++i)
         board[y+i][x] = board[y+i][x+8] = '|';
      board[y][x] = board[y][x+8] = board[y+3][x+8] = board[y+3][x] = '+';
      if (pc != NO_PIECE)
        board[y+1][x+4] = pos.piece_to_char()[pc];
      if (value != VALUE_NONE)
        format_cp_compact(value, &board[y+2][x+2]);
    };

    // We estimate the value of each piece by doing a differential evaluation from
    // the current base eval, simulating the removal of the piece from its square.
    Value base = evaluate(pos);
    base = pos.side_to_move() == WHITE ? base : -base;

    for (File f = FILE_A; f <= pos.max_file(); ++f)
      for (Rank r = RANK_1; r <= pos.max_rank(); ++r)
      {
        Square sq = make_square(f, r);
        Piece pc = pos.piece_on(sq);
        Piece unpromotedPc = pos.unpromoted_piece_on(sq);
        bool isPromoted = pos.is_promoted(sq);
        Value v = VALUE_NONE;

        if (pc != NO_PIECE && type_of(pc) != pos.nnue_king())
        {
          auto st = pos.state();

          pos.remove_piece(sq);
          st->accumulator.computed[WHITE] = false;
          st->accumulator.computed[BLACK] = false;

          Value eval = evaluate(pos);
          eval = pos.side_to_move() == WHITE ? eval : -eval;
          v = base - eval;

          pos.put_piece(pc, sq, isPromoted, unpromotedPc);
          st->accumulator.computed[WHITE] = false;
          st->accumulator.computed[BLACK] = false;
        }

        writeSquare(f, r, pc, v);
      }

    ss << " NNUE derived piece values:\n";
    for (int row = 0; row < 3*pos.ranks()+1; ++row)
        ss << board[row] << '\n';
    ss << '\n';

    auto t = trace_evaluate(pos);

    ss << " NNUE network contributions "
       << (pos.side_to_move() == WHITE ? "(White to move)" : "(Black to move)") << std::endl
       << "+------------+------------+------------+------------+\n"
       << "|   Bucket   |  Material  | Positional |   Total    |\n"
       << "|            |   (PSQT)   |  (Layers)  |            |\n"
       << "+------------+------------+------------+------------+\n";

    for (std::size_t bucket = 0; bucket < (quickTransformer ? quick_head_count(quickHeadHash) : LayerStacks); ++bucket)
    {
      char buffer[3][8];
      std::memset(buffer, '\0', sizeof(buffer));

      format_cp_aligned_dot(t.psqt[bucket], buffer[0]);
      format_cp_aligned_dot(t.positional[bucket], buffer[1]);
      format_cp_aligned_dot(t.psqt[bucket] + t.positional[bucket], buffer[2]);

      ss <<  "|  " << bucket    << "        "
         << " |  " << buffer[0] << "  "
         << " |  " << buffer[1] << "  "
         << " |  " << buffer[2] << "  "
         << " |";
      if (bucket == t.correctBucket)
          ss << " <-- this bucket is used";
      ss << '\n';
    }

    ss << "+------------+------------+------------+------------+\n";

    return ss.str();
  }


  // Load eval, from a file stream or a memory stream
  bool load_eval(std::string name, std::istream& stream) {

    quickTransformer.reset();
    fileName.clear();
    if (!read_parameters(stream))
      return false;
    ++accumulatorNetworkGeneration;
    fileName = std::move(name);
    return true;
  }

  // Save eval, to a file stream or a memory stream
  bool save_eval(std::ostream& stream) {

    if (fileName.empty())
      return false;

    return write_parameters(stream);
  }

  /// Save eval, to a file given by its name
  bool save_eval(const std::optional<std::string>& filename) {

    std::string actualFilename;
    std::string msg;

    if (filename.has_value())
        actualFilename = filename.value();
    else
    {
        if (eval_file_loaded != EvalFileDefaultName)
        {
             msg = "Failed to export a net. A non-embedded net can only be saved if the filename is specified";

             sync_cout << msg << sync_endl;
             return false;
        }
        actualFilename = EvalFileDefaultName;
    }

    std::ofstream stream(actualFilename, std::ios_base::binary);
    bool saved = save_eval(stream);

    msg = saved ? "Network saved successfully to " + actualFilename
                : "Failed to export a net";

    sync_cout << msg << sync_endl;
    return saved;
  }


} // namespace Stockfish::Eval::NNUE
