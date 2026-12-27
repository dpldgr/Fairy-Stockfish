#ifndef DATAGEN_RANDOM_H_INCLUDED
#define DATAGEN_RANDOM_H_INCLUDED

#include "misc.h"

#include <charconv>
#include <ctime>
#include <iomanip>
#include <ostream>
#include <string>

namespace Stockfish::Tools {

class DatagenRandom {
public:
    explicit DatagenRandom(const std::string& text) : DatagenRandom(parse_seed(text)) {}

    uint64_t rand(uint64_t limit) { return rng.rand<uint64_t>() % limit; }
    uint64_t next() { return rng.rand<uint64_t>(); }

    DatagenRandom next_worker() {
        uint64_t next = 0;
        for (int i = 0; i < 64; ++i)
        {
            const auto bit = rand(64);
            next |= (rng.rand<uint64_t>() >> bit) & 1;
            next <<= 1;
        }
        return DatagenRandom(next);
    }

    friend std::ostream& operator<<(std::ostream& out, const DatagenRandom& random) {
        return out << "PRNG::seed = " << std::hex << random.seed << std::dec;
    }

private:
    explicit DatagenRandom(uint64_t value) : seed(value ? value : 1), rng(seed) {}

    static uint64_t parse_seed(const std::string& seed) {
        if (seed.empty())
            return std::chrono::system_clock::now().time_since_epoch().count();

        uint64_t numeric = 0;
        const auto end = seed.data() + seed.size();
        const auto parsed = std::from_chars(seed.data(), end, numeric);
        if (parsed.ec == std::errc{} && parsed.ptr == end)
            return numeric;

        uint64_t hash = 525201411107845655ull;
        for (char c : seed)
        {
            hash ^= static_cast<uint64_t>(c);
            hash *= 0x5bd1e9955bd1e995ull;
            hash ^= hash >> 47;
        }
        return hash;
    }

    uint64_t seed;
    PRNG rng;
};

inline std::string datagen_time_string() {
    const auto time = std::time(nullptr);
    std::string formatted = std::ctime(&time);
    if (!formatted.empty() && formatted.back() == '\n')
        formatted.pop_back();
    return formatted;
}

} // namespace Stockfish::Tools

#endif
