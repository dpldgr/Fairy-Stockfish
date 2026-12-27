#ifndef _SFEN_STREAM_H_
#define _SFEN_STREAM_H_

#include "packed_sfen.h"
#include "types.h"

#include <algorithm>

#include <cassert>
#include <fstream>
#include <string>
#include <memory>

namespace Stockfish {
    struct Variant;
    class Thread;
}

namespace Stockfish::Tools {

    enum struct SfenOutputType
    {
        Bin,
        Binz
    };

    struct BinzOptions
    {
        std::uint32_t block_size = 16384;
        int zstd_level = 3;
        std::uint64_t records = 0;
    };

    static bool ends_with(const std::string& lhs, const std::string& end)
    {
        if (end.size() > lhs.size()) return false;

        return std::equal(end.rbegin(), end.rend(), lhs.rbegin());
    }

    static bool has_extension(const std::string& filename, const std::string& extension)
    {
        return ends_with(filename, "." + extension);
    }

    static std::string filename_with_extension(const std::string& filename, const std::string& ext)
    {
        if (ends_with(filename, ext))
        {
            return filename;
        }
        else
        {
            return filename + "." + ext;
        }
    }

    struct BasicSfenOutputStream
    {
        virtual void write(const PSVector& sfens) = 0;
        virtual bool good() const { return true; }
        virtual bool finish() { return true; }
        virtual ~BasicSfenOutputStream() {}
    };

    struct BinSfenOutputStream : BasicSfenOutputStream
    {
        static constexpr auto openmode = std::ios::out | std::ios::binary | std::ios::app;
        static inline const std::string extension = "bin";

        BinSfenOutputStream(std::string filename) :
            m_stream(filename_with_extension(filename, extension), openmode)
        {
        }

        void write(const PSVector& sfens) override
        {
            m_stream.write(reinterpret_cast<const char*>(sfens.data()), sizeof(PackedSfenValue) * sfens.size());
        }

        ~BinSfenOutputStream() override {}

    private:
        std::fstream m_stream;
    };

    struct ReplayPly
    {
        Move move;
        std::int16_t score;
        bool excluded;
        unsigned kind;
        bool wall;
    };

    struct BinzReplayOutput
    {
        virtual bool good() const = 0;
        virtual bool write_game(const std::vector<ReplayPly>& moves, size_t retained,
                                std::int8_t white_result, Thread& thread) = 0;
        virtual bool finish() = 0;
        virtual ~BinzReplayOutput() = default;
    };

    std::unique_ptr<BinzReplayOutput> create_binz_replay_output(const std::string& filename,
                                                               BinzOptions options,
                                                               const Variant& variant,
                                                               std::uint64_t save_every);
    bool valid_binz_level(int level);
    std::unique_ptr<BasicSfenOutputStream> create_binz_sfen_output(const std::string& filename,
                                                                 BinzOptions options);

    inline std::unique_ptr<BasicSfenOutputStream> create_new_sfen_output(const std::string& filename,
                                                                       SfenOutputType sfen_output_type,
                                                                       BinzOptions binz_options = {})
    {
        switch(sfen_output_type)
        {
            case SfenOutputType::Bin:
                return std::make_unique<BinSfenOutputStream>(filename);
            case SfenOutputType::Binz:
                return create_binz_sfen_output(filename, binz_options);
        }

        assert(false);
        return nullptr;
    }

}

#endif
