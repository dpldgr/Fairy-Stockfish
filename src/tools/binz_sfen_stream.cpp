#include "sfen_stream.h"
#include "binz_replay_move.h"

#include "misc.h"
#include "position.h"
#include "thread.h"
#include "variant.h"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <limits>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Stockfish::Tools {

namespace {

namespace fs = std::filesystem;
constexpr size_t RecordBytes = sizeof(PackedSfenValue);
static_assert(RecordBytes <= 255);
constexpr std::array<std::uint8_t, 4> HeaderMagic{0xFD, 0x08, 0x79, 0x93};
constexpr std::array<std::uint8_t, 4> TrailerMagic{0xEB, 0x69, 0xB8, 0x7E};
constexpr size_t HeaderBytes = 20;
constexpr std::uint16_t PackedSfenType = 0x0001;
constexpr std::uint16_t ReplayType = 0x0002;

constexpr auto crc32c_table()
{
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < table.size(); ++i)
    {
        auto crc = i;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0x82F63B78u : 0);
        table[i] = crc;
    }
    return table;
}

std::uint32_t crc32c(std::uint32_t crc, const std::uint8_t* data, size_t size)
{
    static constexpr auto table = crc32c_table();
    for (size_t i = 0; i < size; ++i)
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

void put_le(std::uint8_t* output, std::uint64_t value, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        output[i] = std::uint8_t(value >> (8 * i));
}

class BinzFile
{
public:
    BinzFile(const std::string& filename, BinzOptions options, std::uint16_t type, std::uint8_t width)
        : destination(has_extension(filename, "binz") ? filename : filename + ".binz"),
          expected_records(options.records), block_size(options.block_size),
          level(options.zstd_level ? options.zstd_level : ZSTD_CLEVEL_DEFAULT),
          record_type(type), record_width(width), codec(ZSTD_createCCtx(), ZSTD_freeCCtx)
    {
        if (!block_size || !codec)
        {
            fail("Invalid block size or unable to create Zstd compression context");
            return;
        }
        if (!check_zstd(ZSTD_CCtx_setParameter(codec.get(), ZSTD_c_compressionLevel, level))
            || !check_zstd(ZSTD_CCtx_setParameter(codec.get(), ZSTD_c_checksumFlag, 1))
            || !check_zstd(ZSTD_CCtx_setParameter(codec.get(), ZSTD_c_contentSizeFlag, 1)))
            return;
        const auto blocks = expected_records / block_size + (expected_records % block_size != 0);
        if (blocks > (std::uint64_t(std::numeric_limits<std::int64_t>::max()) - HeaderBytes - 12) / 8)
        {
            fail("Block index is too large");
            return;
        }
        offsets.push_back(HeaderBytes + (blocks + 1) * 8 + 4);

        std::error_code error;
        if (fs::exists(destination, error) || error)
        {
            fail(error ? error.message() : "Output file already exists");
            return;
        }

        open_temporary();
        if (good())
            seek(offsets.front());
    }

    ~BinzFile()
    {
        if (file)
            std::fclose(file);
        if (owns_temporary)
        {
            std::error_code ignored;
            fs::remove(temporary, ignored);
        }
    }

    bool good() const { return !failed; }
    std::uint64_t remaining() const { return expected_records - records; }

    bool write_block(const void* data, size_t decoded, size_t count)
    {
        if (!good())
            return false;
        if (!count || count != std::min<std::uint64_t>(block_size, remaining()))
            return fail("Unexpected number of records in block");
        const auto bound = ZSTD_compressBound(decoded);
        if (!check_zstd(bound))
            return false;
        frame.resize(bound);
        const auto size = ZSTD_compress2(codec.get(), frame.data(), frame.size(), data, decoded);
        if (!check_zstd(size) || !write_bytes(frame.data(), size))
            return false;

        offsets.push_back(offsets.back() + size);
        records += count;
        return true;
    }

    bool finish()
    {
        if (!good())
            return false;
        if (remaining() || offsets.front() != HeaderBytes + offsets.size() * 8 + 4)
            return fail("Output does not contain the expected number of records");

        if (!write_bytes(TrailerMagic.data(), TrailerMagic.size()) || !seek(0))
            return false;
        std::array<std::uint8_t, HeaderBytes> header{};
        std::copy(HeaderMagic.begin(), HeaderMagic.end(), header.begin());
        put_le(header.data() + 4, record_type, 2);
        put_le(header.data() + 6, records, 8);
        put_le(header.data() + 14, block_size, 4);
        header[18] = record_width;
        header[19] = std::uint8_t(level);
        auto crc = crc32c(0xFFFFFFFFu, header.data(), header.size());
        if (!write_bytes(header.data(), header.size()))
            return false;
        for (const auto offset : offsets)
        {
            std::array<std::uint8_t, 8> entry;
            put_le(entry.data(), offset, entry.size());
            crc = crc32c(crc, entry.data(), entry.size());
            if (!write_bytes(entry.data(), entry.size()))
                return false;
        }
        std::array<std::uint8_t, 4> checksum;
        put_le(checksum.data(), crc ^ 0xFFFFFFFFu, checksum.size());
        if (!write_bytes(checksum.data(), checksum.size()))
            return false;

        const int close_status = std::fclose(file);
        file = nullptr;
        if (close_status)
            return fail("Cannot close output file");

#ifdef _WIN32
        if (!MoveFileW(temporary.c_str(), destination.c_str()))
            return fail(std::error_code(int(GetLastError()), std::system_category()).message());
        owns_temporary = false;
#else
        // Publish without replacing a destination created while datagen was running.
        std::error_code error;
        fs::create_hard_link(temporary, destination, error);
        if (error)
            return fail(error.message());
        fs::remove(temporary, error);
        owns_temporary = bool(error);
#endif
        return true;
    }

private:
    void open_temporary()
    {
        // Leave collision files alone. They can belong to another run or to an interrupted one.
        for (unsigned suffix = 0; ; ++suffix)
        {
            temporary = destination;
            temporary += ".tmp";
            if (suffix)
                temporary += "." + std::to_string(suffix);

#ifdef _WIN32
            const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                              FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                const auto code = GetLastError();
                if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS)
                    continue;
                temporary_error(std::error_code(int(code), std::system_category()));
                return;
            }

            owns_temporary = true;
            const int descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(handle), _O_WRONLY | _O_BINARY);
            if (descriptor < 0)
            {
                const std::error_code error(errno, std::generic_category());
                CloseHandle(handle);
                temporary_error(error);
                return;
            }
            file = _fdopen(descriptor, "wb");
            if (!file)
            {
                const std::error_code error(errno, std::generic_category());
                _close(descriptor);
                temporary_error(error);
            }
#else
            file = std::fopen(temporary.c_str(), "wbx");
            if (!file)
            {
                const int code = errno;
                if (code == EEXIST)
                    continue;
                temporary_error(std::error_code(code, std::generic_category()));
                return;
            }
            owns_temporary = true;
#endif
            return;
        }
    }

    void temporary_error(const std::error_code& error)
    {
        fail("Cannot create temporary output file " + temporary.string() + ": " + error.message());
    }

    bool seek(std::uint64_t offset)
    {
#ifdef _WIN32
        return _fseeki64(file, offset, SEEK_SET) == 0 || fail("Cannot seek in output file");
#else
        return offset <= std::uint64_t(std::numeric_limits<off_t>::max())
            && fseeko(file, static_cast<off_t>(offset), SEEK_SET) == 0
            ? true : fail("Cannot seek in output file");
#endif
    }

    bool write_bytes(const void* data, size_t size)
    {
        return std::fwrite(data, 1, size, file) == size || fail("Cannot write output file");
    }

    bool check_zstd(size_t result)
    {
        return !ZSTD_isError(result) || fail(ZSTD_getErrorName(result));
    }

    bool fail(const std::string& message)
    {
        sync_cout << "ERROR (binz): " << destination.string() << ": " << message << sync_endl;
        failed = true;
        return false;
    }

    fs::path destination, temporary;
    const std::uint64_t expected_records;
    const size_t block_size;
    const int level;
    const std::uint16_t record_type;
    const std::uint8_t record_width;
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> codec;
    std::FILE* file = nullptr;
    bool failed = false, owns_temporary = false;
    std::vector<std::uint8_t> frame;
    std::vector<std::uint64_t> offsets;
    std::uint64_t records = 0;
};

class BinzSfenOutputStream : public BasicSfenOutputStream
{
public:
    BinzSfenOutputStream(const std::string& filename, BinzOptions options)
        : file(filename, options, PackedSfenType, RecordBytes), block_size(options.block_size) {}

    bool good() const override { return file.good(); }

    void write(const PSVector& sfens) override
    {
        auto first = sfens.begin();
        while (first != sfens.end() && good())
        {
            const auto count = std::min(size_t(sfens.end() - first), block_size - block.size());
            block.insert(block.end(), first, first + count);
            first += count;
            if (block.size() == block_size && !write_block())
                return;
        }
    }

    bool finish() override
    {
        return (block.empty() || write_block()) && file.finish();
    }

private:
    bool write_block()
    {
        if (!file.write_block(block.data(), block.size() * RecordBytes, block.size()))
            return false;
        block.clear();
        return true;
    }

    BinzFile file;
    const size_t block_size;
    PSVector block;
};

class ReplayOutput : public BinzReplayOutput
{
public:
    ReplayOutput(const std::string& name, BinzOptions settings, const Variant& rules, std::uint64_t part_size)
        : filename(name), options(settings), variant(rules), save_every(part_size), move_codec(rules, 8)
    {
        open_part();
    }

    bool good() const override { return !failed; }

    bool write_game(const std::vector<ReplayPly>& game, size_t retained,
                    std::int8_t white_result, Thread& thread) override
    {
        // Rebuild a game only when this game needs a checkpoint. The reconstruction
        // lives outside the search position and never changes the exported move stream.
        Position replay;
        std::vector<StateInfo> states;
        size_t replayed = 0;
        for (size_t i = 0; i < game.size(); ++i)
        {
            const auto& ply = game[i];
            const bool keep = !ply.excluded && retained != 0;
            if (scores.size() == std::min<std::uint64_t>(options.block_size, file->remaining()) && (i == 0 || keep))
            {
                if (!write_block())
                    return false;
                if (!file->remaining())
                {
                    if (!file->finish())
                        return mark_failed();
                    open_part();
                    if (!good())
                        return false;
                }
            }
            if (!move_count && i != 0)
            {
                if (states.empty())
                {
                    states.resize(game.size() + 1);
                    replay.set(&variant, variant.startFen, false, &states[0], &thread);
                }
                const auto nodes = thread.nodes.load(std::memory_order_relaxed);
                for (; replayed < i; ++replayed)
                    replay.do_move(Move(game[replayed].move), states[replayed + 1]);
                thread.nodes.store(nodes, std::memory_order_relaxed);
                checkpoint = replay.fen();
            }
            if (!move_count || i == 0)
                outcomes.push_back(white_result);

            const auto bit = move_count % 8;
            if (!bit)
            {
                excluded.push_back(0);
                starts.push_back(0);
            }
            if (!move_codec.encode(Move(ply.move), ply.kind, ply.wall, move_stream))
            {
                sync_cout << "ERROR (binz): Cannot encode portable replay move" << std::endl;
                return mark_failed();
            }
            ++move_count;
            if (i == 0)
                starts.back() |= 1u << bit;
            if (keep)
            {
                scores.push_back(ply.score);
                --retained;
            }
            else
                excluded.back() |= 1u << bit;
        }
        if (retained)
        {
            sync_cout << "ERROR (binz): Replay game is missing retained positions" << sync_endl;
            return mark_failed();
        }
        return true;
    }

    bool finish() override
    {
        return good() && (!move_count || write_block()) && file->finish();
    }

private:
    void open_part()
    {
        auto part = options;
        part.records = std::min(save_every, options.records - written);
        const auto path = written ? filename + "_" + std::to_string(written / save_every) : filename;
        file = std::make_unique<BinzFile>(path, part, ReplayType, move_codec.widths());
        if (!file->good())
            mark_failed();
    }

    bool write_block()
    {
        if (move_count > std::numeric_limits<std::uint32_t>::max())
        {
            sync_cout << "ERROR (binz): Replay block has too many moves" << sync_endl;
            return mark_failed();
        }
        bytes.resize(4);
        put_le(bytes.data(), move_count, 4);
        const auto& encoded = move_stream.bytes();
        bytes.insert(bytes.end(), encoded.begin(), encoded.end());
        bytes.insert(bytes.end(), excluded.begin(), excluded.end());
        bytes.insert(bytes.end(), starts.begin(), starts.end());
        const auto first_score = bytes.size();
        bytes.resize(first_score + 2 * scores.size());
        for (size_t i = 0; i < scores.size(); ++i)
            put_le(bytes.data() + first_score + 2 * i, std::uint16_t(scores[i]), 2);
        bytes.insert(bytes.end(), outcomes.begin(), outcomes.end());
        bytes.insert(bytes.end(), checkpoint.begin(), checkpoint.end());

        if (!file->write_block(bytes.data(), bytes.size(), scores.size()))
            return mark_failed();
        written += scores.size();
        move_count = 0;
        move_stream.clear();
        scores.clear();
        excluded.clear();
        starts.clear();
        outcomes.clear();
        checkpoint.clear();
        return true;
    }

    bool mark_failed()
    {
        failed = true;
        return false;
    }

    const std::string filename;
    const BinzOptions options;
    const Variant& variant;
    const std::uint64_t save_every;
    std::unique_ptr<BinzFile> file;
    std::atomic<bool> failed{false};
    std::uint64_t written = 0;
    const ReplayMoveCodec move_codec;
    binz_wire::Writer move_stream;
    size_t move_count = 0;
    std::vector<std::int16_t> scores;
    std::vector<std::uint8_t> excluded, starts, bytes;
    std::vector<std::int8_t> outcomes;
    std::string checkpoint;
};

} // namespace

bool valid_binz_level(int level)
{
    return level >= std::max(-128, ZSTD_minCLevel()) && level <= std::min(127, ZSTD_maxCLevel());
}

std::unique_ptr<BasicSfenOutputStream> create_binz_sfen_output(const std::string& filename, BinzOptions options)
{
    return std::make_unique<BinzSfenOutputStream>(filename, options);
}

std::unique_ptr<BinzReplayOutput> create_binz_replay_output(const std::string& filename,
                                                           BinzOptions options,
                                                           const Variant& variant,
                                                           std::uint64_t save_every)
{
    return std::make_unique<ReplayOutput>(filename, options, variant, save_every);
}

} // namespace Stockfish::Tools
