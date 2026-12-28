/*
  Fairy-Stockfish, a UCI chess variant playing engine derived from Stockfish
  Copyright (C) 2026 The Fairy-Stockfish developers

  This program is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.
*/

/* Experimental five-piece implementation, included privately by mate_table.cpp.
 * Fixed material, ordinary checkmating kings; no search-path integration.
 */

struct FiveTable {
  using Placement = std::array<int, 5>; // white king, black king, three supports
  const Variant* variant;
  std::array<PieceType, 3> types;
  std::array<Color, 3> owners;
  std::array<std::string, 3> symbols;
  std::string variantName;
  int n;
  uint32_t count;
  uint64_t budget;
  MateTableStorage::Nodes nodes;
  std::array<std::unique_ptr<FourTable>, 3> bases;
  std::vector<Square> squares;
  std::array<int, SQUARE_NB> squareIndex;
  std::vector<Bitboard> kings;
  std::array<std::vector<Bitboard>, 3> captureSteps, quietSteps;
  std::array<bool, 3> captureIndependent = {}, quietIndependent = {};
  std::array<int, 3> baseOfMissing = {};
  int pairA = -1, pairB = -1, single = -1;
  uint32_t pairCount = 0;
  std::vector<std::array<int, 2>> pairSquares;
  std::array<std::vector<std::vector<int>>, 3> reverseQuiet;
  std::array<Bitboard, 3> regions;
  uint64_t legal[2] = {}, wins[2] = {}, losses[2] = {}, draws[2] = {}, mates[2] = {};
  uint32_t maximum[2] = {};
  std::map<uint32_t, std::array<uint64_t, 4>> histogram;
  uint64_t signature = 14695981039346656037ULL;
  uint64_t captureEdges = 0, processed = 0, peakQueueBytes = 0, verified = 0;
  TimePoint elapsed = 0, baseTime = 0, initializeTime = 0, propagateTime = 0, verifyTime = 0;

  FiveTable(const Variant* v, std::array<PieceType, 3> pt, std::array<Color, 3> colors,
            std::array<std::string, 3> names, std::string name, uint64_t bytes)
      : variant(v), types(pt), owners(colors), symbols(names), variantName(std::move(name)),
        n((int(v->maxFile) + 1) * (int(v->maxRank) + 1)), count(0), budget(bytes) {
    for (int a = 0; a < 3 && pairA < 0; ++a)
        for (int b = a + 1; b < 3; ++b)
            if (types[a] == types[b] && owners[a] == owners[b])
            { pairA = a; pairB = b; single = 3 - a - b; break; }
    if (pairA >= 0)
    {
        pairCount = uint32_t(n * (n - 1) / 2);
        for (int hi = 1; hi < n; ++hi)
            for (int lo = 0; lo < hi; ++lo) pairSquares.push_back({lo, hi});
        count = uint32_t(2 * uint64_t(n) * n * n * pairCount);
    }
    else count = uint32_t(2 * uint64_t(n) * n * n * n * n);
  }

  void canonicalize(Placement& p) const {
    if (pairA >= 0 && p[pairA + 2] >= 0 && p[pairB + 2] >= 0 && p[pairA + 2] > p[pairB + 2])
        std::swap(p[pairA + 2], p[pairB + 2]);
  }

  uint32_t index(const Placement& p, int turn) const {
    uint64_t tuple = uint64_t(p[0]) * n + p[1];
    if (pairA >= 0)
    {
        int lo = p[pairA + 2], hi = p[pairB + 2];
        assert(lo < hi);
        tuple = (tuple * n + p[single + 2]) * pairCount + hi * (hi - 1) / 2 + lo;
    }
    else for (int s = 0; s < 3; ++s) tuple = tuple * n + p[s + 2];
    return uint32_t(2 * tuple + turn);
  }

  Node read(uint32_t i) const {
    auto value = nodes.get(i);
    Node node;
    node.distance = value.distance;
    node.remaining = value.remaining;
    switch (value.status)
    {
    case MateTableStorage::Status::INVALID: node.result = INVALID; break;
    case MateTableStorage::Status::UNRESOLVED_DRAW: node.result = nodes.generating() ? UNKNOWN : DRAW; break;
    case MateTableStorage::Status::WIN: node.result = WIN; break;
    case MateTableStorage::Status::LOSS: node.result = LOSS; break;
    }
    return node;
  }

  bool store(uint32_t i, const Node& node) {
    auto status = node.result == INVALID ? MateTableStorage::Status::INVALID
                : node.result == WIN ? MateTableStorage::Status::WIN
                : node.result == LOSS ? MateTableStorage::Status::LOSS
                : MateTableStorage::Status::UNRESOLVED_DRAW;
    return nodes.set(i, status, node.distance, node.remaining);
  }

  Placement decode(uint32_t i) const {
    uint32_t tuple = i / 2;
    Placement p;
    if (pairA >= 0)
    {
        const auto& pair = pairSquares[tuple % pairCount];
        tuple /= pairCount;
        p[pairA + 2] = pair[0]; p[pairB + 2] = pair[1];
        p[single + 2] = int(tuple % n); tuple /= n;
        p[1] = int(tuple % n); p[0] = int(tuple / n);
    }
    else for (int j = 4; j >= 0; --j) { p[j] = int(tuple % n); tuple /= n; }
    return p;
  }

  Bitboard captures(int s, int from, Bitboard occupied) const {
    return captureIndependent[s] ? captureSteps[s][from]
         : attacks_bb(owners[s], types[s], squares[from], occupied) & regions[s];
  }

  Bitboard quiets(int s, int from, Bitboard occupied) const {
    return quietIndependent[s] ? quietSteps[s][from]
         : moves_bb(owners[s], types[s], squares[from], occupied) & regions[s];
  }

  Bitboard occupied(const Placement& p) const {
    Bitboard bb = square_bb(squares[p[0]]) | squares[p[1]];
    for (int j = 2; j < 5; ++j) if (p[j] >= 0) bb |= squares[p[j]];
    return bb;
  }

  bool attacked(int target, Color by, const Placement& p) const {
    if (kings[p[by]] & squares[target]) return true;
    Bitboard occ = occupied(p);
    for (int s = 0; s < 3; ++s)
        if (owners[s] == by && p[s + 2] >= 0 && (captures(s, p[s + 2], occ) & squares[target]))
            return true;
    return false;
  }

  Node lookup(const Placement& p, int turn) const {
    int missing = -1;
    for (int s = 0; s < 3; ++s) if (p[s + 2] < 0) { missing = s; break; }
    if (missing < 0) return read(index(p, turn));
    FourTable::Placement child = {p[0], p[1], -1, -1};
    int at = 2;
    for (int s = 0; s < 3; ++s) if (s != missing) child[at++] = p[s + 2];
    return bases[baseOfMissing[missing]]->lookup(child, turn);
  }

  template<typename Visitor>
  void successors(const Placement& p, Color turn, Visitor visit) const {
    Bitboard occ = occupied(p), friends = square_bb(squares[p[turn]]);
    Bitboard enemies = square_bb(squares[p[~turn]]);
    for (int s = 0; s < 3; ++s)
        if (p[s + 2] >= 0)
            (owners[s] == turn ? friends : enemies) |= squares[p[s + 2]];
    for (int mover = 0; mover < 5; ++mover)
    {
        if (mover < 2 ? mover != turn : owners[mover - 2] != turn || p[mover] < 0) continue;
        Bitboard destinations;
        if (mover < 2) destinations = kings[p[mover]] & ~friends;
        else
        {
            int s = mover - 2;
            destinations = (quiets(s, p[mover], occ) & ~occ) | (captures(s, p[mover], occ) & enemies);
        }
        destinations &= ~square_bb(squares[p[~turn]]);
        while (destinations)
        {
            int to = squareIndex[pop_lsb(destinations)];
            Placement child = p;
            for (int s = 0; s < 3; ++s)
                if (owners[s] != turn && child[s + 2] == to) child[s + 2] = -1;
            child[mover] = to;
            if (!attacked(child[turn], ~turn, child))
            { canonicalize(child); visit(child, mover, to); }
        }
    }
  }

  bool build(const std::atomic_bool& cancelled, std::string& error, Format format) {
    const TimePoint started = now();
    uint64_t smaller = 2 * uint64_t(n) * n * n * n * 2
                     + 4 * uint64_t(n) * n * n * sizeof(Node)
                     + 2 * uint64_t(n) * n * n * sizeof(Bitboard);
    uint64_t overhead = 3 * smaller + 16 * 1048576;
    uint64_t queueAllowance = uint64_t(count) * sizeof(uint32_t);
    uint64_t required = uint64_t(count) * 3 + queueAllowance + overhead;
    if (required > budget) { error = "five-piece memory budget exceeded"; return false; }
    // Reuse identical capture-destination material classes, e.g. either Knight.
    for (int missing = 0; missing < 3; ++missing)
    {
        std::array<PieceType, 2> pt;
        std::array<Color, 2> colors;
        std::array<std::string, 2> names;
        int at = 0;
        for (int s = 0; s < 3; ++s) if (s != missing)
        { pt[at] = types[s]; colors[at] = owners[s]; names[at++] = symbols[s]; }
        int previous = -1;
        for (int j = 0; j < missing; ++j)
            if (bases[baseOfMissing[j]]->types == pt && bases[baseOfMissing[j]]->owners == colors)
            { previous = baseOfMissing[j]; break; }
        if (previous >= 0) { baseOfMissing[missing] = previous; continue; }
        baseOfMissing[missing] = missing;
        bases[missing].reset(new FourTable(variant, pt, colors, names, variantName, budget));
        if (!bases[missing]->build(cancelled, error, format)
            || !bases[missing]->verify(cancelled, error, format)) return false;
    }
    baseTime = now() - started;
    if (!nodes.allocate(count, budget - overhead - queueAllowance))
    { error = nodes.error(); return false; }
    squareIndex.fill(-1);
    Bitboard board = board_size_bb(variant->maxFile, variant->maxRank);
    for (Rank r = RANK_1; r <= variant->maxRank; ++r)
        for (File f = FILE_A; f <= variant->maxFile; ++f)
        { Square sq = make_square(f, r); squareIndex[sq] = int(squares.size()); squares.push_back(sq); }
    kings.resize(n);
    for (int i = 0; i < n; ++i) kings[i] = attacks_bb<KING_TYPE_TAG>(squares[i]) & board;
    for (int s = 0; s < 3; ++s)
    {
        regions[s] = variant->mobilityRegion[owners[s]][types[s]];
        regions[s] = regions[s] ? regions[s] & board : board;
        const PieceInfo* info = pieceMap.at(types[s]);
        captureIndependent[s] = info->slider[false][MODALITY_CAPTURE].empty()
                             && info->intervals[false][MODALITY_CAPTURE].empty();
        quietIndependent[s] = info->slider[false][MODALITY_QUIET].empty()
                           && info->intervals[false][MODALITY_QUIET].empty();
        captureSteps[s].resize(n); quietSteps[s].resize(n); reverseQuiet[s].resize(n);
        for (int x = 0; x < n; ++x)
        {
            captureSteps[s][x] = attacks_bb(owners[s], types[s], squares[x], 0) & regions[s];
            quietSteps[s][x] = moves_bb(owners[s], types[s], squares[x], 0) & regions[s];
            Bitboard destinations = quietSteps[s][x];
            while (destinations) reverseQuiet[s][squareIndex[pop_lsb(destinations)]].push_back(x);
        }
    }
    // Distance buckets handle capture exits with nonzero DTM. A tentative
    // winning distance may improve before it is popped; old entries are skipped.
    std::vector<std::vector<uint32_t>> buckets;
    uint64_t queueBytes = 0;
    auto enqueue = [&](uint32_t i) {
        uint32_t d = read(i).distance;
        if (buckets.size() <= d) buckets.resize(d + 1);
        auto& bucket = buckets[d];
        uint64_t oldBytes = bucket.capacity() * sizeof(uint32_t);
        if (bucket.size() == bucket.capacity())
        {
            size_t capacity = bucket.capacity() ? 2 * bucket.capacity() : 1;
            if (uint64_t(capacity) * sizeof(uint32_t) - oldBytes > queueAllowance - queueBytes)
            { error = "five-piece queue memory budget exceeded"; return; }
            bucket.reserve(capacity);
        }
        bucket.push_back(i);
        queueBytes += bucket.capacity() * sizeof(uint32_t) - oldBytes;
        peakQueueBytes = std::max(peakQueueBytes, queueBytes);
    };
    TimePoint report = now();
    for (int wk = 0; wk < n; ++wk)
        for (int bk = 0; bk < n; ++bk)
        {
            if (cancelled.load(std::memory_order_relaxed)) return false;
            if (wk == bk || (kings[wk] & squares[bk])) continue;
            if (now() - report > 2000)
            { message("five-piece phase initialize white_king " + std::to_string(wk), format); report = now(); }
            for (int x = 0; x < n; ++x)
                if (x != wk && x != bk)
                    for (int y = 0; y < n; ++y)
                    {
                        if (y == wk || y == bk || y == x) continue;
                        for (int z = 0; z < n; ++z)
                        {
                            if (z == wk || z == bk || z == x || z == y) continue;
                            Placement p = {wk, bk, x, y, z};
                            if (pairA >= 0 && p[pairA + 2] >= p[pairB + 2]) continue;
                            bool check[2] = {attacked(wk, BLACK, p), attacked(bk, WHITE, p)};
                            for (Color turn : {WHITE, BLACK})
                            {
                                if (check[~turn]) continue;
                                uint32_t i = index(p, turn);
                                Node node;
                                node.result = UNKNOWN;
                                uint32_t winningDistance = UINT32_MAX, losingDistance = 0;
                                uint16_t moveCount = 0;
                                successors(p, turn, [&](const Placement& child, int, int) {
                                    ++moveCount;
                                    if (child[2] >= 0 && child[3] >= 0 && child[4] >= 0) { ++node.remaining; return; }
                                    ++captureEdges;
                                    Node target = lookup(child, ~turn);
                                    if (target.result == LOSS) winningDistance = std::min(winningDistance, target.distance + 1);
                                    else if (target.result == WIN) losingDistance = std::max(losingDistance, target.distance + 1);
                                    else ++node.remaining; // Drawing exits can never force a loss.
                                });
                                if (!moveCount)
                                {
                                    node.result = check[turn] || variant->stalemateValue < VALUE_DRAW ? LOSS
                                                : variant->stalemateValue > VALUE_DRAW ? WIN : DRAW;
                                    if (check[turn]) ++mates[turn];
                                }
                                else if (winningDistance != UINT32_MAX)
                                { node.result = WIN; node.distance = winningDistance; }
                                else
                                { node.distance = losingDistance; if (!node.remaining) node.result = LOSS; }
                                if (!store(i, node)) { error = nodes.error(); return false; }
                                if (node.result == WIN || node.result == LOSS) enqueue(i);
                                if (!error.empty()) return false;
                            }
                        }
                    }
        }
    initializeTime = now() - started - baseTime;
    for (uint32_t d = 0; d < buckets.size(); ++d)
    {
        for (size_t offset = 0; offset < buckets[d].size(); ++offset)
        {
            if (!(processed & 65535))
            {
                if (cancelled.load(std::memory_order_relaxed)) return false;
                if (now() - report > 2000)
                { message("five-piece phase propagate dtm " + std::to_string(d) + " processed " + std::to_string(processed), format); report = now(); }
            }
            uint32_t i = buckets[d][offset];
            const Node child = read(i);
            if (child.distance != d) continue;
            ++processed;
            Placement p = decode(i);
            Color mover = Color(1 - (i & 1));
            auto visit = [&](Placement parent) {
                canonicalize(parent);
                uint32_t j = index(parent, mover);
                Node node = read(j);
                if (node.result != UNKNOWN && node.result != WIN) return;
                // Stalemate draws share the unresolved code but have no edges.
                if (node.result == UNKNOWN && !node.remaining) return;
                if (child.result == LOSS)
                {
                    if (node.result == WIN && node.distance <= d + 1) return;
                    node.result = WIN; node.distance = d + 1;
                    if (store(j, node)) enqueue(j);
                }
                else if (node.result == UNKNOWN)
                {
                    node.distance = std::max(node.distance, d + 1);
                    if (!--node.remaining) node.result = LOSS;
                    if (store(j, node) && node.result == LOSS) enqueue(j);
                }
            };
            Bitboard from = kings[p[mover]] & ~occupied(p);
            while (from)
            { Placement parent = p; parent[mover] = squareIndex[pop_lsb(from)]; visit(parent); }
            for (int s = 0; s < 3; ++s)
                if (owners[s] == mover)
                    for (int old : reverseQuiet[s][p[s + 2]])
                    {
                        if (occupied(p) & squares[old]) continue;
                        Placement parent = p; parent[s + 2] = old;
                        canonicalize(parent);
                        uint32_t j = index(parent, mover);
                        Result result = read(j).result;
                        if ((result == UNKNOWN || result == WIN)
                            && (quiets(s, old, occupied(parent)) & squares[p[s + 2]]))
                            visit(parent);
                    }
            if (!nodes.good()) { error = nodes.error(); return false; }
            if (!error.empty()) return false;
        }
        queueBytes -= buckets[d].capacity() * sizeof(uint32_t);
        std::vector<uint32_t>().swap(buckets[d]);
    }
    propagateTime = now() - started - baseTime - initializeTime;
    nodes.finish(); // Remaining unresolved entries are draws; counters are no longer needed.
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!(i & 65535) && cancelled.load(std::memory_order_relaxed)) return false;
        Node node = read(i);
        if (node.result == DRAW)
        {
            node.distance = 0;
            if (!store(i, node)) { error = nodes.error(); return false; }
        }
        signature = (signature ^ uint8_t(node.result)) * 1099511628211ULL;
        for (unsigned shift = 0; shift < 32; shift += 8)
            signature = (signature ^ uint8_t(node.distance >> shift)) * 1099511628211ULL;
        if (node.result == INVALID) continue;
        int turn = i & 1;
        ++legal[turn];
        if (node.result == DRAW) ++draws[turn];
        else
        {
            (node.result == WIN ? wins[turn] : losses[turn])++;
            maximum[turn] = std::max(maximum[turn], node.distance);
            ++histogram[node.distance][2 * turn + (node.result == LOSS)];
        }
    }
    elapsed = now() - started;
    return true;
  }

  bool verify(const std::atomic_bool& cancelled, std::string& error, Format format) {
    const TimePoint started = now();
    TimePoint report = started;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!(i & 65535))
        {
            if (cancelled.load(std::memory_order_relaxed)) return false;
            if (now() - report > 2000)
            { message("five-piece phase verify positions " + std::to_string(verified), format); report = now(); }
        }
        const Node node = read(i);
        if (node.result == INVALID) continue;
        Placement p = decode(i);
        Color turn = Color(i & 1);
        uint32_t winDistance = UINT32_MAX, lossDistance = 0;
        bool hasDraw = false;
        int moves = 0;
        successors(p, turn, [&](const Placement& child, int, int) {
            ++moves;
            Node target = lookup(child, ~turn);
            if (target.result == LOSS) winDistance = std::min(winDistance, target.distance + 1);
            else if (target.result == WIN) lossDistance = std::max(lossDistance, target.distance + 1);
            else if (target.result == DRAW) hasDraw = true;
            else error = "invalid successor";
        });
        Result result;
        uint32_t distance = 0;
        if (!moves) result = attacked(p[turn], ~turn, p) || variant->stalemateValue < VALUE_DRAW ? LOSS
                            : variant->stalemateValue > VALUE_DRAW ? WIN : DRAW;
        else if (winDistance != UINT32_MAX) { result = WIN; distance = winDistance; }
        else if (hasDraw) result = DRAW;
        else { result = LOSS; distance = lossDistance; }
        if (!error.empty() || result != node.result || distance != node.distance)
        { error = "five-piece Bellman verification failed at index " + std::to_string(i); return false; }
        ++verified;
    }
    verifyTime = now() - started;
    return true;
  }

  void stats(bool raw, Format format) const {
    message("five-piece variant " + variantName + " material " + symbols[0] + " " + color_name(owners[0])
          + " " + symbols[1] + " " + color_name(owners[1])
          + " " + symbols[2] + " " + color_name(owners[2]), format);
    for (int turn = 0; turn < 2; ++turn)
        message("summary stm " + std::string(color_name(Color(turn)))
              + " legal " + std::to_string(legal[turn]) + " wins " + std::to_string(wins[turn])
              + " draws " + std::to_string(draws[turn]) + " losses " + std::to_string(losses[turn])
              + " checkmates " + std::to_string(mates[turn]) + " max_dtm_plies " + std::to_string(maximum[turn]), format);
    if (!raw)
        for (int army = 0; army < 2; ++army)
        {
            std::map<uint32_t, std::array<uint64_t, 2>> rows;
            rows[0] = {};
            for (const auto& row : histogram)
            {
                if (row.second[2 * army]) rows[(row.first + 1) / 2][0] += row.second[2 * army];
                if (row.second[2 * (1 - army) + 1]) rows[row.first / 2][1] += row.second[2 * (1 - army) + 1];
            }
            if (format == Format::INFO)
            {
                for (const auto& row : rows)
                    message("army " + std::string(color_name(Color(army))) + " mate " + std::to_string(row.second[0])
                          + " mated " + std::to_string(row.second[1]) + " in " + std::to_string(row.first), format);
                continue;
            }
            size_t first = std::max(size_t(6), std::to_string(wins[army]).size());
            size_t second = std::max(size_t(6), std::to_string(losses[1 - army]).size());
            auto line = [&](const std::string& a, const std::string& b, const std::string& c) {
                std::ostringstream out;
                out << "| " << std::setw(int(first)) << a << " | " << std::setw(int(second)) << b
                    << " | " << std::setw(3) << c << " |";
                message(out.str(), format);
            };
            const std::string border = "+" + std::string(first + 2, '-') + "+" + std::string(second + 2, '-') + "+-----+";
            message("Statistics " + std::string(color_name(Color(army))), format);
            message(border, format);
            line("mate", "mated", "in");
            message(border, format);
            for (const auto& row : rows)
                line(row.first == 0 && !row.second[0] ? "" : std::to_string(row.second[0]),
                     std::to_string(row.second[1]), std::to_string(row.first));
            message(border, format);
            line(std::to_string(wins[army]), std::to_string(losses[1 - army]), "tot");
            message(border, format);
        }
    if (raw)
        for (const auto& row : histogram)
            message("dtm plies " + std::to_string(row.first)
                  + " white_wins " + std::to_string(row.second[0]) + " white_losses " + std::to_string(row.second[1])
                  + " black_wins " + std::to_string(row.second[2]) + " black_losses " + std::to_string(row.second[3]), format);
    message("timing bases " + std::to_string(baseTime) + " initialize " + std::to_string(initializeTime)
          + " propagate " + std::to_string(propagateTime) + " total " + std::to_string(elapsed)
          + " verify " + std::to_string(verifyTime), format);
    message("verified positions " + std::to_string(verified) + " capture_edges " + std::to_string(captureEdges), format);
    if (raw)
    {
        const auto& header = nodes.header();
        message("storage_header version " + std::to_string(header.version)
              + " dtm_bits " + std::to_string(header.dtmBits) + " status_bits " + std::to_string(header.statusBits)
              + " record_bytes " + std::to_string(header.recordBytes), format);
        message("indexing interchangeable_pair " + std::to_string(pairA >= 0 ? 1 : 0), format);
        message("diagnostics table_bytes " + std::to_string(nodes.record_bytes())
              + " counter_bytes " + std::to_string(nodes.counter_bytes())
              + " construction_peak_bytes " + std::to_string(nodes.peak_bytes())
              + " peak_queue_bytes " + std::to_string(peakQueueBytes) + " signature " + std::to_string(signature), format);
    }
  }

  void probe(const Position& pos) const {
    if (pos.count<KING_TYPE_TAG>(WHITE) != 1 || pos.count<KING_TYPE_TAG>(BLACK) != 1
        || pos.castling_rights(WHITE) || pos.castling_rights(BLACK) || pos.state()->wallSquares)
    { message("error five-piece probe requires ordinary kings without castling rights or walls"); return; }
    Placement p = {squareIndex[pos.square<KING_TYPE_TAG>(WHITE)], squareIndex[pos.square<KING_TYPE_TAG>(BLACK)], -1, -1, -1};
    Bitboard used = pos.pieces(KING);
    for (int s = 0; s < 3; ++s)
    {
        Bitboard pieces = pos.pieces(owners[s], types[s]) & ~used;
        if (pieces) { Square sq = pop_lsb(pieces); used |= sq; p[s + 2] = squareIndex[sq]; }
    }
    if (pos.pieces() != used || p[0] < 0 || p[1] < 0)
    { message("error position material does not match five-piece table"); return; }
    canonicalize(p);
    Node node = lookup(p, pos.side_to_move());
    if (node.result == INVALID) { message("error illegal table position"); return; }
    auto name = [](Result r) { return r == WIN ? "win" : r == LOSS ? "loss" : "draw"; };
    message("probe result " + std::string(name(node.result)) + (node.result == DRAW ? "" : " dtm_plies " + std::to_string(node.distance)));
    successors(p, pos.side_to_move(), [&](const Placement& child, int mover, int to) {
        Node target = lookup(child, ~pos.side_to_move());
        message("edge move " + UCI::move(pos, make_move(squares[p[mover]], squares[to]))
              + " result " + name(target.result) + (target.result == DRAW ? "" : " dtm_plies " + std::to_string(target.distance)));
    });
    message("probe complete");
  }
};
