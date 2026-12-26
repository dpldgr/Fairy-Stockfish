#include "binz_replay_api.h"

#include <cstdio>
#include <memory>
#include <new>
#include <type_traits>

// Each engine is compiled with its own configuration and namespace. Only
// the dispatcher exports the trainer ABI.
#define DECLARE_REPLAY_BACKEND(capacity)                                      \
    namespace StockfishReplay##capacity::ReplayAPI {                         \
    std::remove_pointer_t<training_data::ReplayOpen> binz_replay_open;          \
    std::remove_pointer_t<training_data::ReplayClose> binz_replay_close;        \
    std::remove_pointer_t<training_data::ReplayDecode> binz_replay_decode;     \
    }

DECLARE_REPLAY_BACKEND(64)
DECLARE_REPLAY_BACKEND(128)
DECLARE_REPLAY_BACKEND(192)
DECLARE_REPLAY_BACKEND(256)
#undef DECLARE_REPLAY_BACKEND

namespace {
using namespace training_data;

struct Backend {
    unsigned cells, maxDimension, slots;
    ReplayOpen open;
    ReplayClose close;
    ReplayDecode decode;

    bool supports(unsigned files, unsigned ranks, unsigned types) const {
        return files && ranks && types && files <= maxDimension && ranks <= maxDimension
            && files * ranks <= cells && types <= slots;
    }
};

template<unsigned Capacity, unsigned Slots>
constexpr Backend make_backend(ReplayOpen open, ReplayClose close, ReplayDecode decode) {
    return {Capacity, Capacity == 64 ? 8u : 16u, Slots, open, close, decode};
}

#define REPLAY_BACKEND(capacity, slots) make_backend<capacity, slots>(       \
    StockfishReplay##capacity::ReplayAPI::binz_replay_open,                  \
    StockfishReplay##capacity::ReplayAPI::binz_replay_close,                 \
    StockfishReplay##capacity::ReplayAPI::binz_replay_decode)

constexpr Backend backends[] = {
    REPLAY_BACKEND(64, 64), REPLAY_BACKEND(128, 128),
    REPLAY_BACKEND(192, 192), REPLAY_BACKEND(256, 256),
};
#undef REPLAY_BACKEND

struct ReplayContext {
    const Backend* backend;
    void* context;
};
}

#ifdef _WIN32
#define REPLAY_EXPORT __declspec(dllexport)
#else
#define REPLAY_EXPORT __attribute__((visibility("default")))
#endif

extern "C" {
REPLAY_EXPORT unsigned binz_replay_abi() { return training_data::replay_abi; }

REPLAY_EXPORT void* binz_replay_open(const char* name, const char* path, unsigned files, unsigned ranks,
                                     unsigned types, unsigned kings, char* error, std::size_t capacity) {
    std::unique_ptr<ReplayContext> result(new (std::nothrow) ReplayContext);
    if (!result) {
        std::snprintf(error, capacity, "Cannot allocate an FSF replay context");
        return nullptr;
    }

    std::snprintf(error, capacity, "No FSF replay backend fits the board and piece counts");
    for (const auto& backend : backends) {
        if (!backend.supports(files, ranks, types))
            continue;
        if (auto* context = backend.open(name, path, files, ranks, types, kings, error, capacity)) {
            *result = {&backend, context};
            if (capacity)
                error[0] = '\0';
            return result.release();
        }
    }
    return nullptr;
}

REPLAY_EXPORT void binz_replay_close(void* ctx) {
    std::unique_ptr<ReplayContext> replay(static_cast<ReplayContext*>(ctx));
    if (replay)
        replay->backend->close(replay->context);
}

REPLAY_EXPORT bool binz_replay_decode(void* ctx, const char* fen, unsigned descriptor,
    const std::uint8_t* moves, std::size_t size, std::size_t count, const std::uint8_t* excluded,
    const std::uint8_t* starts, std::uint16_t* rows, std::size_t expected,
    char* error, std::size_t capacity) {
    const auto* replay = static_cast<ReplayContext*>(ctx);
    return replay->backend->decode(replay->context, fen, descriptor, moves, size, count, excluded,
                                   starts, rows, expected, error, capacity);
}
}
