#include "training_data_generator.h"

#include "sfen_writer.h"
#include "binz_replay_move.h"
#include "packed_sfen.h"
#include "sfen_packer.h"
#include "datagen_random.h"
#include "opening_book.h"

#include "misc.h"
#include "position.h"
#include "thread.h"
#include "tt.h"
#include "uci.h"

#include "nnue/evaluate_nnue.h"

#include "syzygy/tbprobe.h"

#include "apiutil.h"

#include <atomic>
#include <charconv>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <random>
#include <shared_mutex>
#include <sstream>
#include <unordered_set>

using namespace std;

namespace Stockfish::Tools
{
    namespace fs = std::filesystem;

    // Class to generate sfen with multiple threads
    struct TrainingDataGenerator
    {
        struct Params
        {
            // Min and max depths for search during gensfen
            int search_depth_min = 3;
            int search_depth_max = -1;

            // Number of the nodes to be searched.
            // 0 represents no limits.
            uint64_t nodes = 0;

            // Upper limit of evaluation value of generated situation
            int eval_limit = 3000;
            int eval_diff_limit = 64000;

            // minimum ply with random move
            // maximum ply with random move
            // Number of random moves in one station
            int random_move_minply = 1;
            int random_move_maxply = 24;
            int random_move_count = 5;

            // Move kings with a probability of 1/N when randomly moving like Apery software.
            // When you move the king again, there is a 1/N chance that it will randomly moved
            // once in the opponent's turn.
            // Apery has N=2. Specifying 0 here disables this function.
            int random_move_like_apery = 0;

            // For when using multi pv instead of random move.
            // random_multi_pv is the number of candidates for MultiPV.
            // When adopting the move of the candidate move, the difference
            // between the evaluation value of the move of the 1st place
            // and the evaluation value of the move of the Nth place is.
            // Must be in the range random_multi_pv_diff.
            // random_multi_pv_depth is the search depth for MultiPV.
            int random_multi_pv = 5;
            int random_multi_pv_diff = 100;
            int random_multi_pv_depth = -1;

            // The minimum and maximum ply (number of steps from
            // the initial phase) of the sfens to write out.
            int write_minply = 5;
            int write_maxply = 400;

            uint64_t save_every = std::numeric_limits<uint64_t>::max();

            std::string output_file_name = "training_data";

            SfenOutputType sfen_format = SfenOutputType::Bin;
            BinzOptions binz_options;
            bool binz_replay = false;
            bool dual_output = false;

            std::string seed;

            float write_out_draw_game_in_training_data_generation = 1;
            bool detect_draw_by_consecutive_low_score = true;
            bool detect_draw_by_insufficient_mating_material = true;
            bool filter_captures = true;
            bool filter_checks = false;
            bool filter_promotions = false;

            unsigned num_threads = 0;

            std::string book;

            void enforce_constraints()
            {
                search_depth_max = std::max(search_depth_min, search_depth_max);

                // Limit the maximum to a one-stop score. (Otherwise you might not end the loop)
                eval_limit = std::min(eval_limit, (int)mate_in(2));

                save_every = std::max(save_every, REPORT_STATS_EVERY);

                num_threads = unsigned(int(Options["Threads"]));

                if (random_multi_pv_depth <= 0)
                    random_multi_pv_depth = search_depth_max;
            }
        };

        // Hash to limit the export of identical sfens
        static constexpr uint64_t GENSFEN_HASH_SIZE = 64 * 1024 * 1024;
        // It must be 2**N because it will be used as the mask to calculate hash_index.
        static_assert((GENSFEN_HASH_SIZE& (GENSFEN_HASH_SIZE - 1)) == 0);

        static constexpr uint64_t REPORT_DOT_EVERY = 5000;
        static constexpr uint64_t REPORT_STATS_EVERY = 200000;
        static_assert(REPORT_STATS_EVERY % REPORT_DOT_EVERY == 0);

        explicit TrainingDataGenerator(const Params& prm) : params(prm)
        {
            if (prm.binz_replay)
            {
                auto filename = prm.output_file_name;
                if (prm.dual_output)
                {
                    if (!open_dual_output())
                        return;
                    filename = (dual_stage / "corpus").u8string();
                }
                replay_writer = create_binz_replay_output(filename, prm.binz_options,
                                    *variants.find(Options["UCI_Variant"])->second, prm.save_every);
                if (replay_writer && !replay_writer->good())
                    packing_failed = true;
            }
            else
                sfen_writer = std::make_unique<SfenWriter>(prm.output_file_name, prm.num_threads,
                                  prm.save_every, prm.sfen_format, SfenWriter::DefaultBufferSize,
                                  prm.binz_options);

            if (output_failed())
                return;
            hash = std::vector<std::atomic<Key>>(GENSFEN_HASH_SIZE);
            for (auto& entry : hash)
                std::atomic_init(&entry, Key(0));
            prngs.reserve(prm.num_threads);
            auto seed = prm.seed;
            prngs.emplace_back(seed);
            for (uint64_t i = 1; i < prm.num_threads; ++i)
                prngs.emplace_back(prngs.back().next_worker());

            if (!prm.book.empty())
            {
                opening_book = open_opening_book(prm.book, prngs[0]);
                if (opening_book == nullptr)
                {
                    std::cout << "WARNING: Failed to open opening book " << prm.book << ". Falling back to startpos.\n";
                }
            }

            // Output seed to verify by the user if it's not identical by chance.
            std::cout << prngs[0] << std::endl;
        }

        ~TrainingDataGenerator()
        {
            if (!dual_stage.empty())
            {
                dual_bin.close();
                replay_writer.reset();
                std::error_code ignored;
                fs::remove_all(dual_stage, ignored);
            }
        }

        bool generate(uint64_t limit);

    private:
        Params params;

        std::vector<DatagenRandom> prngs;

        std::mutex stats_mutex;
        TimePoint last_stats_report_time;

        // sfen exporter
        std::unique_ptr<SfenWriter> sfen_writer;
        std::unique_ptr<BinzReplayOutput> replay_writer;
        std::mutex replay_mutex;
        fs::path dual_stage;
        std::ofstream dual_bin;

        bool open_dual_output()
        {
            const auto base = params.output_file_name;
            std::error_code error;
            if (fs::exists(fs::u8path(base + ".bin"), error) || error
                || fs::exists(fs::u8path(base + ".binz"), error) || error)
            {
                sync_cout << "ERROR: Dual output destination already exists or is inaccessible." << sync_endl;
                return false;
            }
            const auto stage = fs::u8path(base + ".dual.tmp");
            if (!fs::create_directory(stage, error))
            {
                sync_cout << "ERROR: Cannot create dual output staging directory: " << stage.u8string() << sync_endl;
                return false;
            }
            dual_stage = stage;
            dual_bin.open(stage / "corpus.bin", std::ios::binary);
            if (!dual_bin)
                sync_cout << "ERROR: Cannot open staged PackedSfen output." << sync_endl;
            return bool(dual_bin);
        }

        bool output_failed() const
        {
            return packing_failed || (params.binz_replay ? !replay_writer : sfen_writer->has_failed());
        }

        bool finish_output()
        {
            if (!params.binz_replay)
                return sfen_writer->finish();
            if (!replay_writer || !replay_writer->finish())
                return false;
            if (!params.dual_output)
                return true;

            dual_bin.close();
            if (!dual_bin)
                return false;
            const auto packed = fs::u8path(params.output_file_name + ".bin");
            const auto delta = fs::u8path(params.output_file_name + ".binz");
            std::error_code error;
            fs::create_hard_link(dual_stage / "corpus.bin", packed, error);
            if (!error)
            {
                fs::create_hard_link(dual_stage / "corpus.binz", delta, error);
                if (!error)
                    return true;
                std::error_code rollback;
                fs::remove(packed, rollback);
                if (rollback)
                    sync_cout << "ERROR: Cannot remove unpaired PackedSfen output: " << rollback.message() << sync_endl;
            }
            sync_cout << "ERROR: Cannot publish dual output: " << error.message() << sync_endl;
            return false;
        }

        std::atomic_bool packing_failed{false};

        vector<std::atomic<Key>> hash; // 64MB*sizeof(HASH_KEY) = 512MB

        std::unique_ptr<OpeningBook> opening_book;

        static void set_gensfen_search_limits();

        void generate_worker(
            Thread& th,
            std::atomic<uint64_t>& counter,
            std::atomic<uint64_t>& draw_counter,
            uint64_t limit);

        bool was_seen_before(const Position& pos);

        optional<int8_t> get_current_game_result(
            Position& pos,
            const vector<int>& move_hist_scores) const;

        vector<uint8_t> generate_random_move_flags(DatagenRandom& prng);

        optional<Move> choose_random_move(
            DatagenRandom& prng,
            Position& pos,
            std::vector<uint8_t>& random_move_flag,
            int ply,
            int& random_move_c);

        bool commit_psv(
            Thread& th,
            PSVector& sfens,
            int8_t lastTurnIsWin,
            std::atomic<uint64_t>& counter,
            std::atomic<uint64_t>& draw_counter,
            uint64_t limit,
            Color result_color);

        bool commit_replay(Thread& th, const vector<ReplayPly>& moves, PSVector& packed, size_t retained, int8_t result,
                           Color result_color, std::atomic<uint64_t>& counter,
                           std::atomic<uint64_t>& draw_counter, uint64_t limit);

        bool skip_draw(int8_t result, uint64_t count, uint64_t draws) const
        {
            return result == 0
                && float(draws + 1) / (count + 1) > params.write_out_draw_game_in_training_data_generation;
        }

        void report(uint64_t done, uint64_t draws, uint64_t new_done);

        void maybe_report(uint64_t done, uint64_t draws);
    };

    bool TrainingDataGenerator::generate(uint64_t limit)
    {
        if (output_failed() || !limit)
            return !params.dual_output && finish_output();

        last_stats_report_time = now();

        Search::prepare_training_search();

        std::atomic<uint64_t> counter{0};
        std::atomic<uint64_t> draw_counter{0};
        const std::function<void(Thread&)> work = [&](Thread& th) {
            generate_worker(th, counter, draw_counter, limit);
        };
        for (Thread* th : Threads)
            th->start_job(work);
        for (Thread* th : Threads)
            th->wait_for_search_finished();
        Search::Limits = Search::LimitsType{};

        if (packing_failed || !finish_output())
            return false;

        if (limit % REPORT_STATS_EVERY != 0)
        {
            report(limit, draw_counter, limit % REPORT_STATS_EVERY);
        }

        std::cout << std::endl;
        return true;
    }

    void TrainingDataGenerator::generate_worker(
        Thread& th,
        std::atomic<uint64_t>& counter,
        std::atomic<uint64_t>& draw_counter,
        uint64_t limit)
    {
        // For the time being, it will be treated as a draw
        // at the maximum number of steps to write.
        // Maximum StateInfo + Search PV to advance to leaf buffer
        std::vector<StateInfo> states(
            params.write_maxply + MAX_PLY /* == search_depth_min + α */);

        StateInfo si;

        auto& prng = prngs[th.id()];

        // end flag
        bool quit = false;

        // repeat until the specified number of times
        while (!quit && !output_failed())
        {
            // It is necessary to set a dependent thread for Position.
            // When parallelizing, Threads (since this is a vector<Thread*>,
            // Do the same for up to Threads[0]...Threads[thread_num-1].
            auto& pos = th.rootPos;
            if (opening_book != nullptr)
            {
                auto& fen = opening_book->next_fen();
                pos.set(variants.find(Options["UCI_Variant"])->second, fen, false, &si, &th);
            }
            else
            {
                pos.set(variants.find(Options["UCI_Variant"])->second, variants.find(Options["UCI_Variant"])->second->startFen, false, &si, &th);
            }

            int resign_counter = 0;
            bool should_resign = prng.rand(10) > 1;
            // Vector for holding the sfens in the current simulated game.
            PSVector packed_sfens;
            vector<ReplayPly> replay_moves;
            size_t retained = 0;
            if (params.binz_replay)
                replay_moves.reserve(params.write_maxply);
            if (!params.binz_replay || params.dual_output)
                packed_sfens.reserve(params.write_maxply + MAX_PLY);

            // Precomputed flags. Used internally by choose_random_move.
            vector<uint8_t> random_move_flag = generate_random_move_flags(prng);

            // A counter that keeps track of the number of random moves
            // When random_move_minply == -1, random moves are
            // performed continuously, so use it at this time.
            // Used internally by choose_random_move.
            int actual_random_move_count = 0;

            // Save history of move scores for adjudication
            vector<int> move_hist_scores;

            auto flush_psv = [&](int8_t result) {
                if (params.binz_replay)
                    quit = commit_replay(th, replay_moves, packed_sfens, retained, result, pos.side_to_move(),
                                         counter, draw_counter, limit);
                else
                    quit = commit_psv(th, packed_sfens, result, counter, draw_counter, limit, pos.side_to_move());
            };

            for (int ply = 0; ; ++ply)
            {
                // Current search depth
                const int depth = params.search_depth_min + (int)prng.rand(params.search_depth_max - params.search_depth_min + 1);

                // Starting search calls init_for_search
                auto [eval_value, eval_pv] = Search::training_search(pos, pos.checkers() || pos.is_immediate_game_end() ? 0 : -1);
                auto [qsearch_value, qsearch_pv] = Search::training_search(pos, 0);
                auto [search_value, search_pv] = Search::training_search(pos, depth, 1, params.nodes);

                // This has to be performed after search because it needs to know
                // rootMoves which are filled in init_for_search.
                const auto result = get_current_game_result(pos, move_hist_scores);
                if (result.has_value())
                {
                    flush_psv(result.value());
                    break;
                }

                // Always adjudicate by eval limit.
                // Also because of this we don't have to check for TB/MATE scores
                if (abs(search_value) >= params.eval_limit)
                {
                    resign_counter++;
                    if ((should_resign && resign_counter >= 4) || abs(search_value) >= VALUE_KNOWN_WIN) {
                        flush_psv((search_value >= params.eval_limit) ? 1 : -1);
                        break;
                    }
                }
                else
                {
                    resign_counter = 0;
                }

                // In case there is no PV and the game was not ended here
                // there is nothing we can do, we can't continue the game,
                // we don't know the result, so discard this game.
                if (search_pv.empty())
                {
                    break;
                }

                // Save the move score for adjudication.
                move_hist_scores.push_back(search_value);

                // Discard stuff before write_minply is reached
                // because it can harm training due to overfitting.
                // Initial positions would be too common.

                // Filter for static positions using abs(qsearch_value - eval_value)
                // sync_cout << pos.fen() << " | " << search_value << " | " << qsearch_value << " | " << eval_value << sync_endl;
                const bool keep = ply >= params.write_minply && !was_seen_before(pos)
                    && !pos.checkers() && pos.nnue_applicable()
                    && std::abs(qsearch_value - eval_value) <= params.eval_diff_limit
                    && !(params.filter_captures && pos.capture(search_pv[0]))
                    && !(params.filter_checks && pos.gives_check(search_pv[0]))
                    && !(params.filter_promotions
                         && (type_of(search_pv[0]) == PROMOTION || type_of(search_pv[0]) == PIECE_PROMOTION));
                if (keep)
                {
                    // For check counting variants the training target should subtract the check bonus.
                    if (pos.check_counting())
                    {
                        search_value -=  6 * 1200 / (5 * pos.checks_remaining( pos.side_to_move()))
                                       - 6 * 1200 / (5 * pos.checks_remaining(~pos.side_to_move()));
                    }
                    if (!params.binz_replay || params.dual_output)
                    {
                        auto& psv = packed_sfens.emplace_back();
                        if (!sfen_pack(pos, psv.sfen))
                        {
                            if (!packing_failed.exchange(true))
                                sync_cout << "ERROR: Position exceeds the packed SFEN record size. "
                                             "Use BINZ replay or rebuild with largedata=yes." << sync_endl;
                            return;
                        }
                        psv.score = search_value;
                        psv.move = std::uint16_t(search_pv[0]);
                        psv.gamePly = params.dual_output ? pos.game_ply() : ply;
                    }
                }

                // Update the next move according to best search result or random move.
                auto random_move = choose_random_move(prng, pos, random_move_flag, ply, actual_random_move_count);
                const Move next_move = random_move.has_value() ? *random_move : search_pv[0];

                // We don't have the whole game yet, but it ended,
                // so the writing process ends and the next game starts.
                // This shouldn't really happen.
                if (!is_ok(next_move))
                {
                    break;
                }

                if (params.binz_replay)
                {
                    replay_moves.push_back({next_move, std::int16_t(keep ? search_value : 0), !keep,
                                            ReplayMoveCodec::classify(pos, next_move),
                                            pos.walling() && !pos.wall_or_move()});
                    retained += keep;
                }

                // Do move.
                pos.do_move(next_move, states[ply]);

                // Simulate piece flow
                if (pos.two_boards())
                {
                    std::string fen = pos.fen();
                    for (PieceSet ps = pos.piece_types(); ps;)
                    {
                        PieceType pt = pop_lsb(ps);
                        if (pt == KING || int(prng.rand(PieceValue[EG][pt])) > 20 + (pos.variant()->nnueMaxPieces / 2 - pos.count<ALL_PIECES>() - pos.count_in_hand(ALL_PIECES)))
                            continue;
                        for (Color c : { WHITE, BLACK })
                            fen.insert(fen.find(']'), 1, pos.piece_to_char()[make_piece(c, pt)]);
                    }
                    pos.set(variants.find(Options["UCI_Variant"])->second, fen, false, &si, &th);
                }
            }
        }
    }

    bool TrainingDataGenerator::was_seen_before(const Position& pos)
    {
        // Look into the position hashtable to see if the same
        // position was seen before.
        // This is a good heuristic to exclude already seen
        // positions without many false positives.
        const auto key = pos.key();
        return hash[key & (GENSFEN_HASH_SIZE - 1)].exchange(key, std::memory_order_relaxed) == key;
    }

    optional<int8_t> TrainingDataGenerator::get_current_game_result(
        Position& pos,
        const vector<int>& move_hist_scores) const
    {
        // Variables for draw adjudication.
        // Todo: Make this as an option.

        // start the adjudication when ply reaches this value
        constexpr int adj_draw_ply = 80;

        // 4 move scores for each side have to be checked
        constexpr int adj_draw_cnt = 8;

        // move score in CP
        constexpr int adj_draw_score = 0;

        // For the time being, it will be treated as a
        // draw at the maximum number of steps to write.
        const int ply = move_hist_scores.size();

        std::function <int (Value)> sign = [](Value v) {
            return v > 0 ? 1 : v < 0 ? -1 : 0;
        };

        auto adjudicated_draw_result = [&]() {
            return pos.material_counting() ? sign(pos.material_counting_result()) : 0;
        };

        // has it reached the max length
        if (ply >= params.write_maxply)
        {
            return adjudicated_draw_result();
        }

        // is it a draw by fifty-move rule or by 3-fold repetition
        Value v = VALUE_DRAW;
        if (pos.is_game_end(v))
        {
            return sign(v);
        }

        if(pos.this_thread()->rootMoves.empty())
        {
            // If there is no legal move
            return pos.checkers()
                ? sign(pos.checkmate_value()) /* mate */
                : sign(pos.stalemate_value()) /* stalemate */;
        }

        // Adjudicate game to a draw if the last 4 scores of each engine is 0.
        if (params.detect_draw_by_consecutive_low_score)
        {
            if (ply >= adj_draw_ply)
            {
                int num_cons_plies_within_draw_score = 0;
                bool is_adj_draw = false;

                for (auto it = move_hist_scores.rbegin();
                    it != move_hist_scores.rend(); ++it)
                {
                    if (abs(*it) <= adj_draw_score)
                    {
                        num_cons_plies_within_draw_score++;
                    }
                    else
                    {
                        // Draw scores must happen on consecutive plies
                        break;
                    }

                    if (num_cons_plies_within_draw_score >= adj_draw_cnt)
                    {
                        is_adj_draw = true;
                        break;
                    }
                }

                if (is_adj_draw)
                {
                    return adjudicated_draw_result();
                }
            }
        }

        // Draw by insufficient mating material
        if (params.detect_draw_by_insufficient_mating_material
            && has_insufficient_material(WHITE, pos)
            && has_insufficient_material(BLACK, pos))
        {
            return adjudicated_draw_result();
        }

        return nullopt;
    }

    vector<uint8_t> TrainingDataGenerator::generate_random_move_flags(DatagenRandom& prng)
    {
        vector<uint8_t> random_move_flag;

        // Depending on random move selection parameters setup
        // the array of flags that indicates whether a random move
        // be taken at a given ply.

        // Make an array like a[0] = 0 ,a[1] = 1, ...
        // Fisher-Yates shuffle and take out the first N items.
        // Actually, I only want N pieces, so I only need
        // to shuffle the first N pieces with Fisher-Yates.

        vector<int> a;
        a.reserve((size_t)params.random_move_maxply);

        // random_move_minply ,random_move_maxply is specified by 1 origin,
        // Note that we are handling 0 origin here.
        for (int i = std::max(params.random_move_minply - 1, 0); i < params.random_move_maxply; ++i)
        {
            a.push_back(i);
        }

        // In case of Apery random move, insert() may be called random_move_count times.
        // Reserve only the size considering it.
        random_move_flag.resize((size_t)params.random_move_maxply + params.random_move_count);

        // A random move that exceeds the size() of a[] cannot be applied, so limit it.
        for (int i = 0; i < std::min(params.random_move_count, (int)a.size()); ++i)
        {
            swap(a[i], a[prng.rand((uint64_t)a.size() - i) + i]);
            random_move_flag[a[i]] = true;
        }

        return random_move_flag;
    }

    optional<Move> TrainingDataGenerator::choose_random_move(
        DatagenRandom& prng,
        Position& pos,
        std::vector<uint8_t>& random_move_flag,
        int ply,
        int& random_move_c)
    {
        optional<Move> random_move;

        // Randomly choose one from legal move
        if (
            // 1. Random move of random_move_count times from random_move_minply to random_move_maxply
            (params.random_move_minply != -1 && ply < (int)random_move_flag.size() && random_move_flag[ply]) ||
            // 2. A mode to perform random move of random_move_count times after leaving the startpos
            (params.random_move_minply == -1 && random_move_c < params.random_move_count))
        {
            ++random_move_c;

            // It's not a mate, so there should be one legal move...
            if (params.random_multi_pv == 0)
            {
                // Normal random move
                MoveList<LEGAL> list(pos);

                // I don't really know the goodness and badness of making this the Apery method.
                if (params.random_move_like_apery == 0
                    || prng.rand(params.random_move_like_apery) != 0)
                {
                    // Normally one move from legal move
                    random_move = list.begin()[prng.rand(list.size())];
                }
                else
                {
                    // if you can move the king, move the king
                    Move moves[8]; // Near 8
                    Move* p = &moves[0];
                    for (auto& m : list)
                    {
                        if (type_of(pos.moved_piece(m)) == KING)
                        {
                            *(p++) = m;
                        }
                    }

                    size_t n = p - &moves[0];
                    if (n != 0)
                    {
                        // move to move the king
                        random_move = moves[prng.rand(n)];

                        // In Apery method, at this time there is a 1/2 chance
                        // that the opponent will also move randomly
                        if (prng.rand(2) == 0)
                        {
                            // Is it a simple hack to add a "1" next to random_move_flag[ply]?
                            random_move_flag.insert(random_move_flag.begin() + ply + 1, 1, true);
                        }
                    }
                    else
                    {
                        // Normally one move from legal move
                        random_move = list.begin()[prng.rand(list.size())];
                    }
                }
            }
            else
            {
                Search::training_search(pos, params.random_multi_pv_depth, params.random_multi_pv, params.nodes);

                // Select one from the top N hands of root Moves
                auto& rm = pos.this_thread()->rootMoves;

                uint64_t s = min((uint64_t)rm.size(), (uint64_t)params.random_multi_pv);
                for (uint64_t i = 1; i < s; ++i)
                {
                    // The difference from the evaluation value of rm[0] must
                    // be within the range of random_multi_pv_diff.
                    // It can be assumed that rm[x].score is arranged in descending order.
                    if (rm[0].score > rm[i].score + params.random_multi_pv_diff)
                    {
                        s = i;
                        break;
                    }
                }

                random_move = rm[prng.rand(s)].pv[0];
            }
        }

        return random_move;
    }

    // Write out the phases loaded in sfens to a file.
    // result: win/loss in the next phase after the final phase in sfens
    // 1 when winning. -1 when losing. Pass 0 for a draw.
    // Return value: true if the specified number of
    // sfens has already been reached and the process ends.
    bool TrainingDataGenerator::commit_psv(
        Thread& th,
        PSVector& sfens,
        int8_t result,
        std::atomic<uint64_t>& counter,
        std::atomic<uint64_t>& draw_counter,
        uint64_t limit,
        Color result_color)
    {
        if (skip_draw(result, counter, draw_counter))
            return false;

        auto side_to_move_from_sfen = [](auto& sfen){
            return (Color)(sfen.sfen.data[0] & 1);
        };

        // From the final stage (one step before) to the first stage, give information on the outcome of the game for each stage.
        // The phases stored in sfens are assumed to be continuous (in order).
        for (auto it = sfens.rbegin(); it != sfens.rend(); ++it)
        {
            // The side to move is packed as the lowest bit of the first byte
            const Color side_to_move = side_to_move_from_sfen(*it);
            it->game_result = side_to_move == result_color ? result : -result;
        }

        // Write sfens in move order to make potential compression easier
        for (auto& sfen : sfens)
        {
            // Return true if there is already enough data generated.
            const auto iter = counter.fetch_add(1);
            if (iter >= limit)
                return true;

            // because `iter` was done, now we do one more
            draw_counter += result == 0;
            maybe_report(iter + 1, draw_counter);

            // Write out one sfen.
            sfen_writer->write(th.id(), sfen);
        }

        return false;
    }

    bool TrainingDataGenerator::commit_replay(
        Thread& th, const vector<ReplayPly>& moves, PSVector& packed, size_t retained, int8_t result,
        Color result_color, std::atomic<uint64_t>& counter, std::atomic<uint64_t>& draw_counter, uint64_t limit)
    {
        // Append complete games in one order so a block never interleaves two workers' moves.
        const std::lock_guard<std::mutex> lock(replay_mutex);
        if (output_failed() || counter >= limit)
            return true;
        if (!retained || skip_draw(result, counter, draw_counter))
            return false;

        const auto count = std::min<uint64_t>(retained, limit - counter);
        const auto white_result = std::int8_t(result_color == WHITE ? result : -result);
        if (!replay_writer->write_game(moves, count, white_result, th))
        {
            packing_failed = true;
            return true;
        }
        if (params.dual_output)
        {
            assert(packed.size() == retained);
            for (size_t i = 0; i < count; ++i)
                packed[i].game_result = (packed[i].sfen.data[0] & 1) ? -white_result : white_result;
            if (!dual_bin.write(reinterpret_cast<const char*>(packed.data()), count * sizeof(PackedSfenValue)))
            {
                packing_failed = true;
                sync_cout << "ERROR: Cannot write staged PackedSfen output." << sync_endl;
                return true;
            }
        }
        for (uint64_t i = 0; i < count; ++i)
        {
            draw_counter += result == 0;
            maybe_report(++counter, draw_counter);
        }
        return counter >= limit;
    }

    void TrainingDataGenerator::report(uint64_t done, uint64_t draws, uint64_t new_done)
    {
        const auto now_time = now();
        const TimePoint elapsed = now_time - last_stats_report_time + 1;

        sync_cout
            << endl
            << done << " sfens, "
            << new_done * 1000 / elapsed << " sfens/second, "
            << "draw rate " << draws * 100 / done << "%, "
            << "at " << datagen_time_string() << sync_endl;

        last_stats_report_time = now_time;
    }

    void TrainingDataGenerator::maybe_report(uint64_t done, uint64_t draws)
    {
        if (done % REPORT_DOT_EVERY == 0)
        {
            std::lock_guard lock(stats_mutex);

            if (done != 0)
            {
                sync_cout << '.' << std::flush << IO_UNLOCK;

                if (done % REPORT_STATS_EVERY == 0)
                {
                    report(done, draws, REPORT_STATS_EVERY);
                }
            }
        }
    }

    // Command to generate a game record
    void generate_training_data(istringstream& is)
    {
        Threads.stop = true;
        Threads.main()->wait_for_search_finished();

        // Number of generated game records default = 8 billion phases (Ponanza specification)
        uint64_t loop_max = 100000000UL;

        TrainingDataGenerator::Params params;

        // Add a random number to the end of the file name.
        bool random_file_name = false;
        std::string sfen_format = "bin";
        bool binz_options_given = false;
        std::string binz_record_type;

        auto read_integer = [&](auto& value) {
            std::string argument;
            is >> argument;
            const auto end = argument.data() + argument.size();
            const auto parsed = std::from_chars(argument.data(), end, value);
            return parsed.ec == std::errc() && parsed.ptr == end;
        };

        string token;
        while (true)
        {
            token = "";
            is >> token;
            if (token == "")
                break;

            if (token == "depth")
            {
                is >> params.search_depth_min;
                params.search_depth_max = params.search_depth_min;
            }
            else if (token == "min_depth")
                is >> params.search_depth_min;
            else if (token == "max_depth")
                is >> params.search_depth_max;
            else if (token == "nodes")
                is >> params.nodes;
            else if (token == "count")
                is >> loop_max;
            else if (token == "output_file_name")
                is >> params.output_file_name;
            else if (token == "eval_limit")
                is >> params.eval_limit;
            else if (token == "eval_diff_limit")
                is >> params.eval_diff_limit;
            else if (token == "random_move_min_ply")
                is >> params.random_move_minply;
            else if (token == "random_move_max_ply")
                is >> params.random_move_maxply;
            else if (token == "random_move_count")
                is >> params.random_move_count;
            else if (token == "random_move_like_apery")
                is >> params.random_move_like_apery;
            else if (token == "random_multi_pv")
                is >> params.random_multi_pv;
            else if (token == "random_multi_pv_diff")
                is >> params.random_multi_pv_diff;
            else if (token == "random_multi_pv_depth")
                is >> params.random_multi_pv_depth;
            else if (token == "write_min_ply")
                is >> params.write_minply;
            else if (token == "write_max_ply")
                is >> params.write_maxply;
            else if (token == "save_every")
                is >> params.save_every;
            else if (token == "book")
                is >> params.book;
            else if (token == "random_file_name")
                is >> random_file_name;
            else if (token == "keep_draws")
                is >> params.write_out_draw_game_in_training_data_generation;
            else if (token == "adjudicate_draws_by_score")
                is >> params.detect_draw_by_consecutive_low_score;
            else if (token == "adjudicate_draws_by_insufficient_material")
                is >> params.detect_draw_by_insufficient_mating_material;
            else if (token == "filter_captures")
                is >> params.filter_captures;
            else if (token == "filter_checks")
                is >> params.filter_checks;
            else if (token == "filter_promotions")
                is >> params.filter_promotions;
            else if (token == "data_format")
                is >> sfen_format;
            else if (token == "binz-record-type")
            {
                binz_options_given = true;
                is >> binz_record_type;
                if (binz_record_type != "packedsfen" && binz_record_type != "replay")
                {
                    cout << "ERROR: binz-record-type must be packedsfen or replay.\n";
                    return;
                }
            }
            else if (token == "block-size")
            {
                binz_options_given = true;
                if (!read_integer(params.binz_options.block_size) || !params.binz_options.block_size)
                {
                    cout << "ERROR: block-size must be a positive 32-bit record count.\n";
                    return;
                }
            }
            else if (token == "zstd-level")
            {
                binz_options_given = true;
                if (!read_integer(params.binz_options.zstd_level))
                {
                    cout << "ERROR: zstd-level must be an integer.\n";
                    return;
                }
            }
            else if (token == "seed")
                is >> params.seed;
            else if (token == "set_recommended_uci_options")
            {
                Options["Skill Level"] = std::string("20");
                Options["UCI_Chess960"] = std::string("false");
                Options["UCI_AnalyseMode"] = std::string("false");
                Options["UCI_LimitStrength"] = std::string("false");
            }
            else
            {
                cout << "ERROR: Unknown option " << token << ". Exiting...\n";
                return;
            }
        }

        params.dual_output = sfen_format == "dual";
        if (params.dual_output && ((!binz_record_type.empty() && binz_record_type != "replay")
                                  || !loop_max || params.save_every < loop_max))
        {
            cout << "ERROR: data_format dual requires a positive count, a single output pair, "
                    "and checkpoint-delta BINZ.\n";
            return;
        }
        if (sfen_format == "binz" || params.dual_output)
        {
            if (binz_record_type.empty())
                binz_record_type = params.dual_output ? "replay" : "packedsfen";
            if (!valid_binz_level(params.binz_options.zstd_level))
            {
                cout << "ERROR: zstd-level is outside the supported Zstd range for BINZ.\n";
                return;
            }
            if (!params.binz_options.zstd_level)
                params.binz_options.zstd_level = BinzOptions{}.zstd_level;
            params.sfen_format = SfenOutputType::Binz;
            params.binz_options.records = loop_max;
            params.binz_replay = binz_record_type == "replay";
            if (params.binz_replay && (!params.book.empty()
                || variants.find(Options["UCI_Variant"])->second->twoBoards))
            {
                cout << "ERROR: BINZ replay requires a single-board variant "
                        "and games from startpos.\n";
                return;
            }
            if (has_extension(params.output_file_name, "binz"))
                params.output_file_name.resize(params.output_file_name.size() - 5);
            else if (params.dual_output && has_extension(params.output_file_name, "bin"))
                params.output_file_name.resize(params.output_file_name.size() - 4);
        }
        else
        {
            if (binz_options_given)
            {
                cout << "ERROR: BINZ options require data_format binz.\n";
                return;
            }
            if (!sfen_format.empty() && sfen_format != "bin")
                cout << "WARNING: Unknown sfen format `" << sfen_format << "`. Using bin\n";
        }

        const Variant& variant = *variants.find(Options["UCI_Variant"])->second;
        if ((!params.binz_replay || params.dual_output) && ((variant.maxFile + 1) * (variant.maxRank + 1) > 128
                                   || popcount(variant.pieceTypes) - bool(variant.nnueKing) > 15))
        {
            cout << "ERROR: This variant exceeds the packed SFEN square or piece limit. Use BINZ replay.\n";
            return;
        }

        if (random_file_name)
        {
            // Give a random number to output_file_name at this point.
            // Do not use std::random_device().  Because it always the same integers on MinGW.
            DatagenRandom r(params.seed);

            // Just in case, reassign the random numbers.
            for (int i = 0; i < 10; ++i)
                r.rand(1);

            auto to_hex = [](uint64_t u) {
                std::stringstream ss;
                ss << std::hex << u;
                return ss.str();
            };

            // I don't want to wear 64bit numbers by accident, so I'next_move going to make a 64bit number 2 just in case.
            params.output_file_name += "_" + to_hex(r.next()) + to_hex(r.next());
        }

        params.enforce_constraints();

        std::cout << "INFO: Executing generate_training_data command\n";

        std::cout << "INFO: Parameters:\n";
        std::cout
            << "  - search_depth_min       = " << params.search_depth_min << endl
            << "  - search_depth_max       = " << params.search_depth_max << endl
            << "  - nodes                  = " << params.nodes << endl
            << "  - count                  = " << loop_max << endl
            << "  - eval_limit             = " << params.eval_limit << endl
            << "  - eval_diff_limit        = " << params.eval_diff_limit << endl
            << "  - num threads (UCI)      = " << params.num_threads << endl
            << "  - random_move_min_ply    = " << params.random_move_minply << endl
            << "  - random_move_max_ply    = " << params.random_move_maxply << endl
            << "  - random_move_count      = " << params.random_move_count << endl
            << "  - random_move_like_apery = " << params.random_move_like_apery << endl
            << "  - random_multi_pv        = " << params.random_multi_pv << endl
            << "  - random_multi_pv_diff   = " << params.random_multi_pv_diff << endl
            << "  - random_multi_pv_depth  = " << params.random_multi_pv_depth << endl
            << "  - write_min_ply          = " << params.write_minply << endl
            << "  - write_max_ply          = " << params.write_maxply << endl
            << "  - book                   = " << params.book << endl
            << "  - output_file_name       = " << params.output_file_name << endl
            << "  - save_every             = " << params.save_every << endl
            << "  - random_file_name       = " << random_file_name << endl
            << "  - keep_draws             = " << params.write_out_draw_game_in_training_data_generation << endl
            << "  - draw by low score      = " << params.detect_draw_by_consecutive_low_score << endl
            << "  - draw by insuff. mat.   = " << params.detect_draw_by_insufficient_mating_material << endl
            << "  - filter_captures        = " << params.filter_captures << endl
            << "  - filter_checks          = " << params.filter_checks << endl
            << "  - filter_promotions      = " << params.filter_promotions << endl;
        if (params.sfen_format == SfenOutputType::Binz)
            std::cout << "  - data_format            = " << sfen_format << '\n'
                      << "  - binz-record-type       = " << binz_record_type << '\n'
                      << "  - block-size             = " << params.binz_options.block_size << '\n'
                      << "  - zstd-level             = " << params.binz_options.zstd_level << endl;

        // Show if the training data generator uses NNUE.
        Eval::NNUE::verify();

        Threads.main()->ponder = false;

        TrainingDataGenerator gensfen(params);
        if (gensfen.generate(loop_max))
            std::cout << "INFO: generate_training_data finished." << endl;
        else
            std::cout << "ERROR: generate_training_data failed to write its output." << endl;
    }
}
