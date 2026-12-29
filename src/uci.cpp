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

#include <cstdlib>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iomanip>
#ifdef USE_ZSTD
#include "tools/training_data_generator.h"
#endif
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>

#include "evaluate.h"
#include "mate_table.h"
#include "movegen.h"
#include "position.h"
#include "search.h"
#include "thread.h"
#include "tds.hpp"
#include "timeman.h"
#include "tt.h"
#include "uci.h"
#include "xboard.h"
#include "syzygy/tbprobe.h"

using namespace std;

namespace Stockfish {

extern vector<string> setup_bench(const Position&, istream&);

namespace {

  struct RootRepetition {
      Key key = 0;
      int count = 0;
  };

  // position() is called when engine receives the "position" UCI command.
  // The function sets up the position described in the given FEN string ("fen")
  // or the starting position ("startpos") and then makes the moves given in the
  // following move list ("moves").

  void position(Position& pos, istringstream& is, StateListPtr& states,
                RootRepetition* rootRepetition = nullptr) {

    Move m;
    string token, fen;

    is >> token;
    // Parse as SFEN if specified
    bool sfen = token == "sfen";

    if (token == "startpos")
    {
        fen = variants.find(Options["UCI_Variant"])->second->startFen;
        is >> token; // Consume "moves" token if any
    }
    else if (token == "fen" || token == "sfen")
        while (is >> token && token != "moves")
            fen += token + " ";
    else
        return;

    states = StateListPtr(new std::deque<StateInfo>(1)); // Drop old and create a new one
    pos.set(variants.find(Options["UCI_Variant"])->second, fen, Options["UCI_Chess960"], &states->back(), Threads.main(), sfen);

    const bool countRepetitions = rootRepetition && pos.variant()->mandatory_n_fold_rule();
    std::unordered_map<Key, uint8_t> repetitions;
    if (countRepetitions)
        repetitions.emplace(pos.repetition_key(), 1);

    // Parse move list (if any)
    while (is >> token && (m = UCI::to_move(pos, token)) != MOVE_NONE)
    {
        states->emplace_back();
        pos.do_move(m, states->back());
        if (countRepetitions)
        {
            auto& count = repetitions[pos.repetition_key()];
            if (count < UINT8_MAX)
                ++count;
        }
    }
    if (rootRepetition)
        *rootRepetition = {pos.repetition_key(), countRepetitions ? repetitions.at(pos.repetition_key()) : 0};
  }

  string json_piece_code(Piece pc) {
    std::ostringstream ss;
    int code = pc == NO_PIECE ? 0 : (int(type_of(pc)) | (color_of(pc) == BLACK ? 0x80 : 0));
    ss << std::uppercase << std::hex << std::setfill('0') << std::setw(2)
       << code;
    return ss.str();
  }

  Piece last_move_piece(const Position& pos, Move m) {
    if (m == MOVE_NONE || m == MOVE_NULL)
        return NO_PIECE;

    Color us = ~pos.side_to_move();
    if (type_of(m) == DROP)
        return make_piece(us, dropped_piece_type(m));
    if (type_of(m) == CASTLING)
        return make_piece(us, pos.castling_king_piece(us));

    Square to = to_sq(m);
    if (!pos.empty(to) && color_of(pos.piece_on(to)) == us)
        return pos.piece_on(to);

    Square from = from_sq(m);
    if (is_multi_move(m) && !pos.empty(from) && color_of(pos.piece_on(from)) == us)
        return pos.piece_on(from);

    return NO_PIECE;
  }

  string position_json(const Position& pos) {
    string board, stm, castling, ep, nmove, fullmove;
    std::istringstream fen(pos.fen());
    fen >> board >> stm >> castling >> ep >> nmove >> fullmove;

    std::ostringstream ss;
    ss << "{\"pp\":[";
    bool first = true;
    for (Rank r = pos.max_rank(); r >= RANK_1; --r)
        for (File f = FILE_A; f <= pos.max_file(); ++f)
        {
            if (!first)
                ss << ",";
            first = false;
            ss << "\"" << json_piece_code(pos.piece_on(make_square(f, r))) << "\"";
        }

    Move lastMove = pos.state()->move;
    ss << "],\"stm\":\"" << (pos.side_to_move() == WHITE ? "w" : "b")
       << "\",\"c\":\"" << castling
       << "\",\"ep\":\"" << ep
       << "\",\"nmove\":\"" << nmove
       << "\",\"ply\":\"" << pos.game_ply()
       << "\",\"lm\":\"";
    if (lastMove != MOVE_NONE)
        ss << json_piece_code(last_move_piece(pos, lastMove)) << UCI::move(pos, lastMove);
    ss << "\"}";
    return ss.str();
  }

  void print_position_debug(Position& pos, istringstream& is) {
    string subcommand;
    if (!(is >> subcommand))
        sync_cout << pos << sync_endl;
    else if (subcommand == "board")
    {
        std::ostringstream ss;
        print_board(ss, pos);
        sync_cout << ss.str() << sync_endl;
    }
    else if (subcommand == "fen")
        sync_cout << pos.fen() << sync_endl;
    else if (subcommand == "sfen")
        sync_cout << pos.fen(true) << sync_endl;
    else if (subcommand == "json")
        sync_cout << position_json(pos) << sync_endl;
    else
        sync_cout << pos << sync_endl;
  }

  // trace_eval() prints the evaluation for the current position, consistent with the UCI
  // options set so far.

  void trace_eval(Position& pos) {

    StateListPtr states(new std::deque<StateInfo>(1));
    Position p;
    p.set(pos.variant(), pos.fen(), Options["UCI_Chess960"], &states->back(), Threads.main());

    Eval::NNUE::verify();

    sync_cout << "\n" << Eval::trace(p) << sync_endl;
  }


  // setoption() is called when engine receives the "setoption" UCI command. The
  // function updates the UCI option ("name") to the given value ("value").

  void setoption(istringstream& is) {

    TDS::wait();

    string token, name, value;

    is >> token; // Consume "name" token

    if (CurrentProtocol == UCCI)
        name = token;
    else
    // Read option name (can contain spaces)
    while (is >> token && token != "value")
        name += (name.empty() ? "" : " ") + token;

    // Read option value (can contain spaces)
    while (is >> token)
        value += (value.empty() ? "" : " ") + token;

    if (Options.count(name))
        Options[name] = value;
    // Deal with option name aliases in UCI dialects
    else if (is_valid_option(Options, name))
        Options[name] = value;
    else
        sync_cout << "No such option: " << name << sync_endl;
  }


  // go() is called when engine receives the "go" UCI command. The function sets
  // the thinking time and other parameters from the input string, then starts
  // the search.

  void go(Position& pos, istringstream& is, StateListPtr& states, const std::vector<Move>& banmoves = {},
          RootRepetition rootRepetition = {}) {

    TDS::wait();
    Search::LimitsType limits;
    string token;
    bool ponderMode = false;

    limits.startTime = now(); // As early as possible!

    // TDS is deliberately a separate fixed-depth minimax path. Do not map it
    // onto Search::Limits: ordinary search semantics must remain unchanged.
    if (is >> token && token == "tds-minimax")
    {
        int depth = 0;
        if (!(is >> depth) || depth < 1)
            sync_cout << "info string usage: go tds-minimax <depth>" << sync_endl;
        else
            TDS::start(pos, depth);
        return;
    }
    is.clear();
    is.seekg(0);

    limits.banmoves = banmoves;
    if (rootRepetition.key == pos.repetition_key())
        limits.rootRepetitionCount = rootRepetition.count;
    bool isUsi = CurrentProtocol == USI;
    int secResolution = Options["usemillisec"] ? 1 : 1000;

    while (is >> token)
        if (token == "searchmoves") // Needs to be the last command on the line
            while (is >> token)
                limits.searchmoves.push_back(UCI::to_move(pos, token));

        else if (token == "wtime")     is >> limits.time[isUsi ? BLACK : WHITE];
        else if (token == "btime")     is >> limits.time[isUsi ? WHITE : BLACK];
        else if (token == "winc")      is >> limits.inc[isUsi ? BLACK : WHITE];
        else if (token == "binc")      is >> limits.inc[isUsi ? WHITE : BLACK];
        else if (token == "movestogo") is >> limits.movestogo;
        else if (token == "depth")     is >> limits.depth;
        else if (token == "nodes")     is >> limits.nodes;
        else if (token == "movetime")  is >> limits.movetime;
        else if (token == "mate")      is >> limits.mate;
        else if (token == "perft")     is >> limits.perft;
        else if (token == "infinite")  limits.infinite = 1;
        else if (token == "ponder")    ponderMode = true;
        // UCCI commands
        else if (token == "time")         is >> limits.time[pos.side_to_move()], limits.time[pos.side_to_move()] *= secResolution;
        else if (token == "opptime")      is >> limits.time[~pos.side_to_move()], limits.time[~pos.side_to_move()] *= secResolution;
        else if (token == "increment")    is >> limits.inc[pos.side_to_move()], limits.inc[pos.side_to_move()] *= secResolution;
        else if (token == "oppincrement") is >> limits.inc[~pos.side_to_move()], limits.inc[~pos.side_to_move()] *= secResolution;
        // USI commands
        else if (token == "byoyomi")
        {
            int byoyomi = 0;
            is >> byoyomi;
            limits.inc[WHITE] = limits.inc[BLACK] = byoyomi;
            limits.time[WHITE] += byoyomi;
            limits.time[BLACK] += byoyomi;
        }

    Threads.start_thinking(pos, states, limits, ponderMode);
  }

  // bench() is called when engine receives the "bench" command. Firstly
  // a list of UCI commands is setup according to bench parameters, then
  // it is run one by one printing a summary at the end.

  void bench(Position& pos, istream& args, StateListPtr& states) {

    string token;
    uint64_t num, nodes = 0, cnt = 1;

    vector<string> list = setup_bench(pos, args);
    num = count_if(list.begin(), list.end(), [](string s) { return s.find("go ") == 0 || s.find("eval") == 0; });

    TimePoint elapsed = now();

    for (const auto& cmd : list)
    {
        istringstream is(cmd);
        is >> skipws >> token;

        if (token == "go" || token == "eval")
        {
            cerr << "\nPosition: " << cnt++ << '/' << num << " (" << pos.fen() << ")" << endl;
            if (token == "go")
            {
               go(pos, is, states);
               Threads.main()->wait_for_search_finished();
               nodes += Threads.nodes_searched();
            }
            else
               trace_eval(pos);
        }
        else if (token == "setoption")  setoption(is);
        else if (token == "position")   position(pos, is, states);
        else if (token == "ucinewgame") { Search::clear(); elapsed = now(); } // Search::clear() may take some while
    }

    elapsed = now() - elapsed + 1; // Ensure positivity to avoid a 'divide by zero'

    dbg_print(); // Just before exiting

    cerr << "\n==========================="
         << "\nTotal time (ms) : " << elapsed
         << "\nNodes searched  : " << nodes
         << "\nNodes/second    : " << 1000 * nodes / elapsed << endl;
  }

  // The win rate model returns the probability (per mille) of winning given an eval
  // and a game-ply. The model fits rather accurately the LTC fishtest statistics.
  int win_rate_model(Value v, int ply) {

     // The model captures only up to 240 plies, so limit input (and rescale)
     double m = std::min(240, ply) / 64.0;

     // Coefficients of a 3rd order polynomial fit based on fishtest data
     // for two parameters needed to transform eval to the argument of a
     // logistic function.
     double as[] = {-3.68389304,  30.07065921, -60.52878723, 149.53378557};
     double bs[] = {-2.0181857,   15.85685038, -29.83452023,  47.59078827};
     double a = (((as[0] * m + as[1]) * m + as[2]) * m) + as[3];
     double b = (((bs[0] * m + bs[1]) * m + bs[2]) * m) + bs[3];

     // Transform eval to centipawns with limited range
     double x = std::clamp(double(100 * v) / PawnValueEg, -2000.0, 2000.0);

     // Return win rate in per mille (rounded to nearest)
     return int(0.5 + 1000 / (1 + std::exp((a - x) / b)));
  }

  // load() is called when engine receives the "load" or "check" command.
  // The function reads variant configuration files.

  void load(istringstream& is, bool check = false) {

    string token;
    std::getline(is >> std::ws, token);

    // The argument to load either is a here-doc or a file path
    if (token.rfind("<<", 0) == 0)
    {
        // Trim the EOF marker
        if (!(stringstream(token.substr(2)) >> token))
            token = "";

        // Parse variant config till EOF marker
        stringstream ss;
        std::string line;
        while (std::getline(cin, line) && line != token)
            ss << line << std::endl;
        if (check)
#ifdef FSF_RUNTIME_PIECE_SLOTS
            UCI::check_stride_variants(ss);
#else
            variants.parse_istream<true>(ss);
#endif
        else
        {
#ifdef FSF_VARIANT_STRIDE
            UCI::load_stride_variants(ss.str());
#else
            variants.parse_istream<false>(ss);
            Options["UCI_Variant"].set_combo(variants.get_keys());
#endif
        }
    }
    else
    {
        // store path if non-empty after trimming
        std::size_t end = token.find_last_not_of(' ');
        if (end != std::string::npos)
        {
            if (check)
#ifdef FSF_RUNTIME_PIECE_SLOTS
            {
                token.erase(end + 1);
                std::ifstream input(token);
                if (input)
                    UCI::check_stride_variants(input);
                else
                    std::cerr << "Unable to open file " << token << std::endl;
            }
#else
                variants.parse<true>(token.erase(end + 1));
#endif
            else
                Options["VariantPath"] = token.erase(end + 1);
        }
    }
  }

#ifdef USE_ZSTD
  void write_trainer_piece_values(ostream& out, const Variant& variant, bool json) {
    bool first = true;
    for (PieceSet ps = variant.pieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        if (pt == variant.nnueKing)
            continue;
        if (json)
        {
            const Value value = PieceValue[MG][pt];
            out << (first ? "\n" : ",\n") << "    \"" << variant.nnue_piece_index(pt) + 1
                << "\": " << value;
            first = false;
        }
        else
            out << "  " << variant.nnue_piece_index(pt) + 1 << ": " << PieceValue[MG][pt] << ",\n";
    }
    if (json && !first)
        out << '\n' << "  ";
    out << "}\n";
  }

  void write_trainer_config_json(ostream& out, const Variant& variant) {
    out << "{\n"
        << "  \"RANKS\": " << variant.maxRank + 1 << ",\n"
        << "  \"FILES\": " << variant.maxFile + 1 << ",\n"
        << "  \"KING_SQUARES\": " << variant.nnueKingSquare << ",\n"
        << "  \"PIECE_TYPES\": " << popcount(variant.pieceTypes) << ",\n"
        << "  \"PIECE_COUNT\": " << variant.nnueMaxPieces << ",\n"
        << "  \"USE_POCKETS\": " << (variant.nnueUsePockets ? "true" : "false") << ",\n"
        << "  \"PIECE_VALUES\": {";
    write_trainer_piece_values(out, variant, true);
    out << "}\n";
  }

  // trainer_config <variant> [format legacy|json] [directory]
  void write_trainer_config(istringstream& is) {
    string variant = Options["UCI_Variant"];
    string path, format = "legacy";
    is >> variant;
    std::getline(is >> std::ws, path);
    istringstream options(path);
    string token;
    if (options >> token && token == "format")
    {
        if (!(options >> format) || (format != "legacy" && format != "json"))
        {
            std::cerr << "trainer_config format must be legacy or json" << std::endl;
            return;
        }
        path.clear();
        std::getline(options >> std::ws, path);
    }
    path.erase(path.find_last_not_of(" \t\n\r\f\v") + 1);

    if (variant != string(Options["UCI_Variant"]))
    {
        Threads.stop = true;
        Threads.main()->wait_for_search_finished();
        Options["UCI_Variant"] = variant;
    }
    auto entry = variants.find(variant);
    if (entry == variants.end() || variant != string(Options["UCI_Variant"]))
    {
        std::cerr << "Unknown variant for trainer_config: " << variant << std::endl;
        return;
    }
    const Variant* v = entry->second;
    std::cerr << "Writing config for variant " + variant << std::endl;

    const int dataSize = (v->maxFile + 1) * (v->maxRank + 1) + v->nnueMaxPieces * 5
                        + popcount(v->pieceTypes) * 2 * 5 + 50 > 512 ? 1024 : 512;

    if (dataSize > DATA_SIZE)
        std::cerr << std::endl << "Warning: Recommended training data size " << dataSize
                  << " not compatible with current version. "
                  << "Please recompile with largedata=yes" << std::endl << std::endl;

    if (format == "json")
    {
        if (path.empty())
        {
            write_trainer_config_json(std::cout, *v);
            std::cout << std::flush;
            return;
        }

        const string filename = path + "/variant.json";
        ofstream output(filename);
        if (!output)
        {
            std::cerr << "Could not open " << filename << " for writing" << std::endl;
            return;
        }
        write_trainer_config_json(output, *v);
        output.close();
        if (!output)
            std::cerr << "Could not finish writing " << filename << std::endl;
        else
            std::cerr << "Wrote " << filename << std::endl;
        return;
    }

    ostream* varianth = &std::cerr;
    ostream* variantpy = &std::cerr;
    ofstream out1;
    ofstream out2;
    if (!path.empty())
    {
        out1.open(path + "/variant.h");
        out2.open(path + "/variant.py");
        if (out1.is_open())
            varianth = &out1;
        if (out2.is_open())
            variantpy = &out2;
    }

    if (out1.is_open())
        std::cerr << "Writing variant.h to " << path << std::endl;
    else
        std::cerr << "---------------- variant.h ---------------------" << std::endl;
    *varianth
    << "#define FILES " << v->maxFile + 1 << std::endl
    << "#define RANKS " << v->maxRank + 1 << std::endl
    << "#define PIECE_TYPES " << popcount(v->pieceTypes) << std::endl
    << "#define PIECE_COUNT " << v->nnueMaxPieces << std::endl
    << "#define POCKETS " << (v->nnueUsePockets ? "true" : "false") << std::endl
    << "#define KING_SQUARES " << v->nnueKingSquare << std::endl
    << "#define HAS_KING " << (v->nnueKing != NO_PIECE_TYPE ? 1 : 0) << std::endl
    << "#define DATA_SIZE " << DATA_SIZE << std::endl;

    if (out1.is_open()) {
        out1.close();
    }

    if (out2.is_open())
        std::cerr << "Writing variant.py to " << path << std::endl;
    else
        std::cerr << "---------------- variant.py --------------------" << std::endl;
    *variantpy
    << "RANKS = " << v->maxRank + 1 << std::endl
    << "FILES = " << v->maxFile + 1 << std::endl
    << "SQUARES = RANKS * FILES" << std::endl
    << "KING_SQUARES = " << v->nnueKingSquare << std::endl
    << "PIECE_TYPES = " << popcount(v->pieceTypes) << std::endl
    << "PIECES = 2 * PIECE_TYPES" << std::endl
    << "USE_POCKETS = " << (v->nnueUsePockets ? "True" : "False") << std::endl
    << "POCKETS = 2 * FILES if USE_POCKETS else 0" << std::endl
    << std::endl
    << "PIECE_VALUES = {" << std::endl;
    write_trainer_piece_values(*variantpy, *v, false);

    if (out2.is_open()) {
        out2.close();
    }
  }
#endif

} // namespace


/// UCI::loop() waits for a command from stdin, parses it and calls the appropriate
/// function. Also intercepts EOF from stdin to ensure gracefully exiting if the
/// GUI dies unexpectedly. When called with some command line arguments, e.g. to
/// run 'bench', once the command is executed the function returns immediately.
/// In addition to the UCI ones, also some additional debug commands are supported.

void UCI::loop(int argc, char* argv[]) {

  Position pos;
  MateTable mateTable;
  string token, cmd;
  StateListPtr states(new std::deque<StateInfo>(1));
  RootRepetition rootRepetition;

  assert(variants.find(Options["UCI_Variant"])->second != nullptr);
  pos.set(variants.find(Options["UCI_Variant"])->second, variants.find(Options["UCI_Variant"])->second->startFen, false, &states->back(), Threads.main());

  for (int i = 1; i < argc; ++i)
      cmd += std::string(argv[i]) + " ";

  // XBoard state machine
  XBoard::stateMachine = new XBoard::StateMachine(pos, states);
  // UCCI banmoves state
  std::vector<Move> banmoves = {};

  if (argc > 1 && (std::strcmp(argv[1], "noautoload") == 0))
  {
      cmd = "";
      argc = 1;
  }
#ifndef FSF_VARIANT_STRIDE
  else if (argc == 1 || !(std::strcmp(argv[1], "load") == 0))
  {
      // Check environment for variants.ini file
      char *envVariantPath = std::getenv("FAIRY_STOCKFISH_VARIANT_PATH");
      if (envVariantPath != NULL)
          Options["VariantPath"] = std::string(envVariantPath);
  }
#endif

  do {
#ifdef FSF_VARIANT_STRIDE
      const auto previousGeometry = stride_revision();
      const string previousVariant = Options["UCI_Variant"];
#endif
      if (argc == 1 && !getline(cin, cmd)) // Block here waiting for input or EOF
          cmd = "quit";

      istringstream is(cmd);

      token.clear(); // Avoid a stale if getline() returns empty or blank line
      is >> skipws >> token;

      // Analysis reads the selected variant's shared movement tables. Finish
      // it before any command that could change those tables or start search.
      if (token != "mate-table" && token != "api" && token != "isready")
          mateTable.stop();

      if (    token == "quit"
          ||  token == "stop")
      {
          Threads.stop = true;
          if (token == "quit")
              TDS::wait();
      }

      // The GUI sends 'ponderhit' to tell us the user has played the expected move.
      // So 'ponderhit' will be sent if we were told to ponder on the same move the
      // user has played. We should continue searching but switch from pondering to
      // normal search.
      else if (token == "ponderhit")
          Threads.main()->ponder = false; // Switch to normal search

      else if (token == "uci" || token == "usi" || token == "ucci" || token == "xboard" || token == "ucicyclone")
      {
          CurrentProtocol =  token == "uci"  ? (CurrentProtocol == UCI_CYCLONE ? UCI_CYCLONE : UCI_GENERAL)
                           : token == "ucicyclone" ? UCI_CYCLONE
                           : token == "usi"  ? USI
                           : token == "ucci" ? UCCI
                           : XBOARD;
          string defaultVariant = string(
#ifdef LARGEBOARDS
                                           CurrentProtocol == USI  ? "shogi"
                                         : CurrentProtocol == UCCI || CurrentProtocol == UCI_CYCLONE ? "xiangqi"
#else
                                           CurrentProtocol == USI  ? "minishogi"
                                         : CurrentProtocol == UCCI || CurrentProtocol == UCI_CYCLONE ? "minixiangqi"
#endif
                                                           : "chess");
#ifdef FSF_VARIANT_STRIDE
          if (const char* variant = std::getenv("FSF_STRIDE_TEST_VARIANT"))
              defaultVariant = variant;
#endif
          Options["UCI_Variant"].set_default(defaultVariant);
          std::istringstream ss("startpos");
          position(pos, ss, states, &rootRepetition);
          if (is_uci_dialect(CurrentProtocol) && token != "ucicyclone")
              sync_cout << "id name " << engine_info(true)
                          << "\n" << Options
                          << "\n" << token << "ok"  << sync_endl;
          // Allow to enforce protocol at startup
          argc = 1;
      }

      else if (CurrentProtocol == XBOARD)
          XBoard::stateMachine->process_command(token, is);

      else if (token == "setoption")  setoption(is);
      // UCCI-specific banmoves command
      else if (token == "banmoves")
          while (is >> token)
              banmoves.push_back(UCI::to_move(pos, token));
      else if (token == "go")         go(pos, is, states, banmoves, rootRepetition);
      else if (token == "position")   position(pos, is, states, &rootRepetition), banmoves.clear();
      else if (token == "mate-table")
      {
          mateTable.command(is, pos);
          if (argc > 1) mateTable.wait();
      }
      else if (token == "api")
      {
          string apiCommand;
          is >> apiCommand;
          if (apiCommand == "mate-table")
          {
              mateTable.command(is, pos);
              if (argc > 1) mateTable.wait();
              continue;
          }
          mateTable.stop();
          if (apiCommand != "shuffle-position")
          {
              sync_cout << "info string api " << apiCommand << " status unsupported" << sync_endl;
              continue;
          }

          string subcommand;
          if (is >> subcommand && subcommand == "status")
          {
              sync_cout << "info string api shuffle-position status supported" << sync_endl;
              continue;
          }

          string variantName = Options["UCI_Variant"];
          const Variant* v = variants.find(variantName)->second;
          uint64_t seed = random_shuffle_seed();
          if (!subcommand.empty())
          {
              if (subcommand == "seed")
                  is >> seed;
              else
              {
                  std::stringstream ss(subcommand);
                  ss >> seed;
              }
          }
          bool supportsShuffle = v->shuffleSquaresMethod[WHITE] != SHUFFLE_NONE
                              || v->shuffleSquaresMethod[BLACK] != SHUFFLE_NONE;
          string shuffled = supportsShuffle ? shuffle_position(v, seed ? seed : 1, Threads.main())
                                            : v->startFen;
          if (supportsShuffle && shuffled.empty())
              sync_cout << "info string error shuffle-position is not configured or invalid" << sync_endl;
          else
              sync_cout << "info string variant " << variantName << " "
                        << (supportsShuffle ? "shufflepos " : "startpos ") << shuffled << sync_endl;
      }
      else if (token == "ucinewgame" || token == "usinewgame" || token == "uccinewgame") Search::clear();
      else if (token == "isready")    sync_cout << "readyok" << sync_endl;

      // Additional custom non-UCI commands, mainly for debugging.
      // Do not use these commands during a search!
      else if (token == "flip")     rootRepetition = {}, pos.flip();
      else if (token == "bench")    rootRepetition = {}, bench(pos, is, states);
      else if (token == "d")        print_position_debug(pos, is);
      else if (token == "eval")     trace_eval(pos);
      else if (token == "compiler") sync_cout << compiler_info() << sync_endl;
      else if (token == "build_info") sync_cout << "info string build " << build_info() << sync_endl;
      else if (token == "export_net")
      {
          std::optional<std::string> filename;
          std::string f;
          if (is >> skipws >> f)
              filename = f;
          Eval::NNUE::save_eval(filename);
      }
      else if (token == "load")     { load(is); argc = 1; } // continue reading stdin
      else if (token == "check")    load(is, true);
#ifdef USE_ZSTD
      else if (token == "trainer_config")
      {
#ifndef FSF_VARIANT_STRIDE
          const string previousVariant = Options["UCI_Variant"];
#endif
          write_trainer_config(is);
#ifndef FSF_VARIANT_STRIDE
          if (previousVariant != string(Options["UCI_Variant"]))
          {
              banmoves.clear();
              std::istringstream start("startpos");
              position(pos, start, states, &rootRepetition);
          }
#endif
      }
      else if (token == "generate_training_data") Tools::generate_training_data(is);
#endif
      // UCI-Cyclone omits the "position" keyword
      else if (token == "fen" || token == "startpos")
      {
#ifdef LARGEBOARDS
          if (CurrentProtocol == UCI_GENERAL && Options["UCI_Variant"] == "chess")
          {
              CurrentProtocol = UCI_CYCLONE;
              Options["UCI_Variant"].set_default("xiangqi");
          }
#endif
          is.seekg(0);
          position(pos, is, states, &rootRepetition);
      }
      else if (!token.empty() && token[0] != '#')
          sync_cout << "Unknown command: " << cmd << sync_endl;

#ifdef FSF_VARIANT_STRIDE
      if ((token == "setoption" || token == "load"
#ifdef USE_ZSTD
           || token == "trainer_config"
#endif
          )
          && (previousGeometry != stride_revision() || previousVariant != string(Options["UCI_Variant"])))
      {
          banmoves.clear();
          std::istringstream start("startpos");
          position(pos, start, states, &rootRepetition);
      }
#endif
  } while (token != "quit" && argc == 1); // Command line args are one-shot
}


/// UCI::value() converts a Value to a string suitable for use with the UCI
/// protocol specification:
///
/// cp <x>    The score from the engine's point of view in centipawns.
/// mate <y>  Mate in y moves, not plies. If the engine is getting mated
///           use negative values for y.

string UCI::value(Value v) {

  assert(-VALUE_INFINITE < v && v < VALUE_INFINITE);

  stringstream ss;

  if (CurrentProtocol == XBOARD)
  {
      if (abs(v) < VALUE_MATE_IN_MAX_PLY)
          ss << v * 100 / PawnValueEg;
      else
          ss << (v > 0 ? XBOARD_VALUE_MATE + VALUE_MATE - v + 1 : -XBOARD_VALUE_MATE - VALUE_MATE - v - 1) / 2;
  } else

  if (abs(v) < VALUE_MATE_IN_MAX_PLY)
      ss << (CurrentProtocol == UCCI ? "" : "cp ") << v * 100 / PawnValueEg;
  else if (CurrentProtocol == USI)
      // In USI, mate distance is given in ply
      ss << "mate " << (v > 0 ? VALUE_MATE - v : -VALUE_MATE - v);
  else
      ss << "mate " << (v > 0 ? VALUE_MATE - v + 1 : -VALUE_MATE - v - 1) / 2;

  return ss.str();
}


/// UCI::wdl() report WDL statistics given an evaluation and a game ply, based on
/// data gathered for fishtest LTC games.

string UCI::wdl(Value v, int ply) {

  stringstream ss;

  int wdl_w = win_rate_model( v, ply);
  int wdl_l = win_rate_model(-v, ply);
  int wdl_d = 1000 - wdl_w - wdl_l;
  ss << " wdl " << wdl_w << " " << wdl_d << " " << wdl_l;

  return ss.str();
}


/// UCI::square() converts a Square to a string in algebraic notation (g1, a7, etc.)

std::string UCI::square(const Position& pos, Square s) {
  auto fileString = [](File f) {
      std::string out;
      int file = int(f);
      do
      {
          out.insert(out.begin(), char('a' + file % 26));
          file = file / 26 - 1;
      } while (file >= 0);
      return out;
  };

#if defined(LARGEBOARDS) || defined(FSF_GENERIC_BB64)
  if (CurrentProtocol == USI)
      return std::to_string(pos.max_file() - file_of(s) + 1) + char('a' + pos.max_rank() - rank_of(s));
  else if (pos.max_rank() == RANK_10 && CurrentProtocol != UCI_GENERAL)
      return fileString(file_of(s)) + char('0' + rank_of(s));
  else
      return fileString(file_of(s)) + std::to_string(rank_of(s) + 1);
#else
  return CurrentProtocol == USI ? std::to_string(pos.max_file() - file_of(s) + 1) + char('a' + pos.max_rank() - rank_of(s))
                                : fileString(file_of(s)) + char('1' + rank_of(s));
#endif
}

/// UCI::dropped_piece() generates a piece label string from a Move.

string UCI::dropped_piece(const Position& pos, Move m) {
  assert(type_of(m) == DROP);
  string symbol;
  if (dropped_piece_type(m) == pos.promoted_piece_type(in_hand_piece_type(m)))
      // Dropping as promoted piece
      symbol = "+" + pos.piece_symbol(make_piece(BLACK, in_hand_piece_type(m)));
  else
      symbol = pos.piece_symbol(make_piece(BLACK, dropped_piece_type(m)));

  std::transform(symbol.begin(), symbol.end(), symbol.begin(), [](unsigned char c) { return std::toupper(c); });
  return symbol;
}


/// UCI::move() converts a Move to a string in coordinate notation (g1f3, a7a8q).
/// The only special case is castling, where we print in the e1g1 notation in
/// normal chess mode, and in e1h1 notation in chess960 mode. Internally all
/// castling moves are always encoded as 'king captures rook'.

string UCI::move(const Position& pos, Move m) {

  Square from = from_sq(m);
  Square to = to_sq(m);

  if (m == MOVE_NONE)
      return CurrentProtocol == USI ? "resign" : "(none)";

  if (m == MOVE_NULL)
      return "0000";

  if (is_pass(m) && CurrentProtocol == XBOARD)
      return "@@@@";

  if (is_gating(m) && gating_square(m) == to)
      from = to_sq(m), to = from_sq(m);
  else if (type_of(m) == CASTLING && !pos.is_chess960())
  {
      to = make_square(to > from ? pos.castling_kingside_file() : pos.castling_queenside_file(), rank_of(from));
      // If the castling move is ambiguous with a normal king move, switch to 960 notation
      if (pos.pseudo_legal(make_move(from, to)))
          to = to_sq(m);
  }

  string move = type_of(m) == DROP ? UCI::dropped_piece(pos, m) + (CurrentProtocol == USI ? '*' : '@') + UCI::square(pos, to)
              : type_of(m) == LION ? UCI::square(pos, from) + UCI::square(pos, LionVia[from][lion_path_index(m)]) + UCI::square(pos, to)
              : is_hook(m) ? UCI::square(pos, from) + UCI::square(pos, hook_sq(m)) + UCI::square(pos, to)
              : is_double_move(m) ? UCI::square(pos, from) + UCI::square(pos, double_move_sq(m)) + UCI::square(pos, to)
                                   : UCI::square(pos, from) + UCI::square(pos, to);

  if (type_of(m) == LION_DOG || is_triple_move(m) || is_free_eagle_move(m))
  {
      Square path[MAX_PATH_SQUARES];
      int n = pos.move_path(m, path);
      move = UCI::square(pos, from);
      for (int i = 0; i < n; ++i) move += UCI::square(pos, path[i]);
  }
  // Wall square
  if (pos.walling() && CurrentProtocol == XBOARD)
      move += "," + UCI::square(pos, to) + UCI::square(pos, gating_square(m));

  if (type_of(m) == PROMOTION || is_path_pawn_promotion(m))
      move += pos.piece_symbol(make_piece(BLACK, is_path_promotion(m) ? path_promotion_type(m) : promotion_type(m)));
  else if (type_of(m) == EN_PASSANT && pos.contagious_promotion_type(m))
      move += pos.piece_symbol(make_piece(BLACK, pos.contagious_promotion_type(m)));
  else if (type_of(m) == PIECE_PROMOTION || is_path_promotion(m))
      move += '+';
  else if (type_of(m) == PIECE_DEMOTION || is_path_demotion(m))
      move += '-';
  else if (is_gating(m))
  {
      move += pos.piece_symbol(make_piece(BLACK, gating_type(m)));
      if (gating_square(m) != from)
          move += UCI::square(pos, gating_square(m));
  }

  // Wall square
  if (pos.walling() && CurrentProtocol != XBOARD)
      move += "," + UCI::square(pos, to) + UCI::square(pos, gating_square(m));

  return move;
}


/// UCI::to_move() converts a string representing a move in coordinate notation
/// (g1f3, a7a8q) to the corresponding legal Move, if any.

Move UCI::to_move(const Position& pos, string& str) {

  if (str.length() == 5)
  {
      if (str[4] == '=')
          // shogi moves refraining from promotion might use equals sign
          str.pop_back();
      else
          // Junior could send promotion piece in uppercase
          str[4] = char(tolower(str[4]));
  }

  for (const auto& m : MoveList<LEGAL>(pos))
      if (str == UCI::move(pos, m) || (is_pass(m) && str == UCI::square(pos, from_sq(m)) + UCI::square(pos, to_sq(m))))
          return m;

  return MOVE_NONE;
}

std::string UCI::option_name(std::string name) {
  if (CurrentProtocol == UCCI && name == "Hash")
      return "hashsize";
  if (CurrentProtocol == USI)
  {
      if (name == "Hash" || name == "Ponder" || name == "MultiPV")
          return "USI_" + name;
      if (name.substr(0, 4) == "UCI_")
          name = "USI_" + name.substr(4);
  }
  if (CurrentProtocol == UCCI || CurrentProtocol == USI)
      std::replace(name.begin(), name.end(), ' ', '_');
  return name;
}

bool UCI::is_valid_option(UCI::OptionsMap& options, std::string& name) {
  for (const auto& it : options)
  {
      std::string optionName = option_name(it.first);
      if (!options.key_comp()(optionName, name) && !options.key_comp()(name, optionName))
      {
          name = it.first;
          return true;
      }
  }
  return false;
}

Protocol CurrentProtocol = UCI_GENERAL; // Global object

} // namespace Stockfish
