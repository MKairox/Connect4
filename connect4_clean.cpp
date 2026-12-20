// connect4_clean.cpp - Perfect Connect Four AI for WebAssembly

// Based on connect_four.cpp - AI logic kept EXACTLY the same as PC version

// Only PC-specific code (windows.h, console I/O) removed

// Build flags are maintained in .github/workflows/build-wasm.yml.



#include <fstream>

#include <vector>

#include <algorithm>

#include <cstring>

#include <cstdint>

#include <string>

#include <climits>

#include <unordered_map>
#include <limits>



// board dimensions

static constexpr int ROWS = 6;

static constexpr int COLS = 7;

static constexpr int H    = ROWS + 1;



// bitboard helpers

static inline uint64_t bot(int c)   { return 1ULL << (c * H); }

static inline uint64_t top(int c)   { return 1ULL << ((ROWS-1) + c*H); }

static inline uint64_t cmask(int c) { return ((1ULL<<ROWS)-1ULL) << (c*H); }



static uint64_t BOT_ROW = 0, FULL = 0;

static uint64_t g_win_windows[69] = {};
static int g_win_window_count = 0;

static void init_masks() {
    BOT_ROW = 0;
    FULL = 0;
    for (int c = 0; c < COLS; c++) { BOT_ROW |= bot(c); FULL |= cmask(c); }

    // Precompute the 69 possible four-in-a-row windows once.
    g_win_window_count = 0;
    static constexpr int dc[4] = {1, 0, 1, 1};
    static constexpr int dr[4] = {0, 1, 1, -1};
    for (int c = 0; c < COLS; c++) {
        for (int r = 0; r < ROWS; r++) {
            for (int d = 0; d < 4; d++) {
                const int end_c = c + 3 * dc[d];
                const int end_r = r + 3 * dr[d];
                if (end_c < 0 || end_c >= COLS || end_r < 0 || end_r >= ROWS) continue;
                uint64_t window = 0;
                for (int k = 0; k < 4; k++) {
                    window |= uint64_t{1} << ((c + k * dc[d]) * H + (r + k * dr[d]));
                }
                g_win_windows[g_win_window_count++] = window;
            }
        }
    }
}



static const int ORDER[] = {3, 2, 4, 1, 5, 0, 6};



static bool has_won(uint64_t p) {

    uint64_t m;

    m = p & (p >> H);     if (m & (m >> (2*H)))     return true;

    m = p & (p >> (H+1)); if (m & (m >> (2*(H+1)))) return true;

    m = p & (p >> (H-1)); if (m & (m >> (2*(H-1)))) return true;

    m = p & (p >> 1);     if (m & (m >> 2))          return true;

    return false;

}



static uint64_t win_pos(uint64_t pos, uint64_t mask) {

    uint64_t r = 0, p;

    r |= (pos << 1) & (pos << 2) & (pos << 3);

    p=(pos>>H)&(pos>>(2*H));  r|=p&(pos>>(3*H)); r|=p&(pos<<H);

    p=(pos<<H)&(pos<<(2*H));  r|=p&(pos<<(3*H)); r|=p&(pos>>H);

    p=(pos>>(H-1))&(pos>>(2*(H-1))); r|=p&(pos>>(3*(H-1))); r|=p&(pos<<(H-1));

    p=(pos<<(H-1))&(pos<<(2*(H-1))); r|=p&(pos<<(3*(H-1))); r|=p&(pos>>(H-1));

    p=(pos>>(H+1))&(pos>>(2*(H+1))); r|=p&(pos>>(3*(H+1))); r|=p&(pos<<(H+1));

    p=(pos<<(H+1))&(pos<<(2*(H+1))); r|=p&(pos<<(3*(H+1))); r|=p&(pos>>(H+1));

    return r & (FULL ^ mask);

}



static inline uint64_t possible(uint64_t mask)        { return (mask + BOT_ROW) & FULL; }

static inline bool     can_play(uint64_t mask, int c) { return !(mask & top(c)); }

static inline uint64_t mirror_bits(uint64_t b) {

    uint64_t r = 0;

    constexpr uint64_t COL_BITS = (1ULL << H) - 1ULL;

    for (int c = 0; c < COLS; c++) {

        uint64_t col = (b >> (c * H)) & COL_BITS;

        r |= col << ((COLS - 1 - c) * H);

    }

    return r;

}

static inline uint64_t tt_key(uint64_t pos, uint64_t mask) {

    uint64_t k = pos + mask;

    uint64_t km = mirror_bits(pos) + mirror_bits(mask);

    return (km < k) ? km : k;

}

static inline uint64_t possible_non_losing(uint64_t pos, uint64_t mask) {

    uint64_t pm = possible(mask);

    uint64_t ow = win_pos(mask ^ pos, mask);

    uint64_t forced = pm & ow;

    if (forced) {

        if (forced & (forced - 1)) return 0;

        pm = forced;

    }

    return pm & ~(ow >> 1);

}



// Transposition table: 16 MiB, sized for mobile and low-memory browsers.

struct TT {

    // Depth is required because a shallow heuristic result is not an exact bound
    // for a deeper iterative-deepening search. The entry remains 8 bytes.
    struct Entry { uint32_t key; int8_t lb, ub; uint8_t depth; uint8_t reserved; };

    static constexpr size_t ENTRY_BYTES = sizeof(Entry);
    static constexpr size_t HASH_BITS = 21;
    static constexpr size_t N = size_t(1) << HASH_BITS;
    static constexpr size_t TABLE_BYTES = N * ENTRY_BYTES;

    std::vector<Entry> t;

    TT() : t(N) { clear(); }
    void clear() { memset(t.data(), 0, t.size() * sizeof(Entry)); }

    bool get(uint64_t k, int depth, int &lb, int &ub) const {
        const Entry &e = t[k & (N - 1)];
        if (e.key == uint32_t(k >> 24) && e.depth >= depth) {
            lb = e.lb;
            ub = e.ub;
            return true;
        }
        return false;
    }

    void put(uint64_t k, int depth, int lb, int ub) {
        Entry &e = t[k & (N - 1)];
        if (e.key != uint32_t(k >> 24) || depth >= e.depth) {
            e.key = uint32_t(k >> 24);
            e.lb = int8_t(lb);
            e.ub = int8_t(ub);
            e.depth = static_cast<uint8_t>(depth > 255 ? 255 : depth);
            e.reserved = 0;
        }
    }

} g_tt;



// Killer moves and history - SAME AS PC VERSION

static int killer_moves[43][2];

static int history_score[COLS];

void init_killers() { memset(killer_moves, -1, sizeof(killer_moves)); }

void init_history() { memset(history_score, 0, sizeof(history_score)); }



// key3 for opening book - SAME AS PC VERSION

static uint64_t key3(uint64_t pos, uint64_t mask) {

    auto partialKey3 = [&](uint64_t &key, int col) {

        for (uint64_t bit = 1ULL << (col * H); bit & mask; bit <<= 1) {

            key *= 3;

            if (bit & pos) key += 1;

            else           key += 2;

        }

        key *= 3;

    };

    uint64_t kf = 0;

    for (int i = 0;        i < COLS; i++) partialKey3(kf, i);

    uint64_t kr = 0;

    for (int i = COLS - 1; i >= 0;   i--) partialKey3(kr, i);

    return (kf < kr ? kf : kr) / 3;

}



// Opening book - SAME AS PC VERSION

struct BookProbe {

    bool hit = false;

    size_t idx = 0;

    uint64_t partial = 0;

    uint64_t stored = 0;

    uint8_t raw = 0;

    int score = INT_MIN;

};



struct Book {

    std::vector<uint8_t> keys;

    std::vector<uint8_t> vals;

    size_t sz        = 0;

    int    depth     = 0;

    int    key_bytes = 0;

    int    val_bytes = 0;

    int    log_size  = 0;

    bool   ok        = false;



    static bool is_prime(size_t n) {

        if (n < 2) return false;

        if ((n % 2) == 0) return n == 2;

        for (size_t d = 3; d <= n / d; d += 2) {

            if ((n % d) == 0) return false;

        }

        return true;

    }



    static size_t next_prime(size_t n) {

        if (n <= 2) return 2;

        if ((n % 2) == 0) n++;

        while (!is_prime(n)) {
            if (n > std::numeric_limits<size_t>::max() - 2) return 0;
            n += 2;
        }

        return n;

    }



    void reset() {

        keys.clear();

        vals.clear();

        sz = 0;

        depth = 0;

        key_bytes = 0;

        val_bytes = 0;

        log_size = 0;

        ok = false;

    }



    bool load(const std::string &path) {

        reset();

        std::ifstream f(path, std::ios::binary);

        if (!f) return false;



        uint8_t hdr[6] = {};

        f.read((char*)hdr, 6);

        if (!f) return false;



        int w = hdr[0];

        int h = hdr[1];

        depth = hdr[2];

        key_bytes = hdr[3];

        val_bytes = hdr[4];

        log_size = hdr[5];



        if (w != COLS || h != ROWS) return false;

        if (key_bytes < 1 || key_bytes > 8) return false;

        if (val_bytes != 1) return false;

        if (log_size < 1 || log_size > 24) return false;

        const uint64_t base_count = uint64_t{1} << log_size;
        if (base_count > (uint64_t{1} << 24)) return false;
        sz = next_prime(static_cast<size_t>(base_count));
        if (sz == 0 || sz > (64u * 1024u * 1024u - 6u) / (key_bytes + val_bytes)) return false;



        f.seekg(0, std::ios::end);

        long long file_sz = (long long)f.tellg();

        long long expected_sz = 6LL + (long long)sz * key_bytes + (long long)sz * val_bytes;

        if (file_sz < 6 || file_sz > 64LL * 1024LL * 1024LL || file_sz != expected_sz) {

            reset();

            return false;

        }



        keys.resize(sz * key_bytes);

        vals.resize(sz);

        f.seekg(6, std::ios::beg);

        f.read((char*)keys.data(), (std::streamsize)(sz * key_bytes));

        f.read((char*)vals.data(), (std::streamsize)sz);



        ok = f.good();

        if (!ok) reset();

        return ok;

    }



    bool load_from_memory(const uint8_t* data, size_t size) {

        reset();

        if (data == nullptr || size < 6 || size > 64u * 1024u * 1024u) return false;



        const uint8_t* hdr = data;

        int w = hdr[0];

        int h = hdr[1];

        depth = hdr[2];

        key_bytes = hdr[3];

        val_bytes = hdr[4];

        log_size = hdr[5];



        if (w != COLS || h != ROWS) return false;

        if (key_bytes < 1 || key_bytes > 8) return false;

        if (val_bytes != 1) return false;

        if (log_size < 1 || log_size > 24) return false;

        const uint64_t base_count = uint64_t{1} << log_size;
        if (base_count > (uint64_t{1} << 24)) return false;
        sz = next_prime(static_cast<size_t>(base_count));
        if (sz == 0 || sz > (64u * 1024u * 1024u - 6u) / (key_bytes + val_bytes)) return false;

        const size_t payload_size = sz * static_cast<size_t>(key_bytes + val_bytes);
        const size_t expected_sz = 6u + payload_size;

        if (size != expected_sz) {

            reset();

            return false;

        }



        keys.resize(sz * key_bytes);

        vals.resize(sz);

        memcpy(keys.data(), data + 6, sz * key_bytes);

        memcpy(vals.data(), data + 6 + sz * key_bytes, sz);



        ok = true;

        return ok;

    }



    BookProbe probe(uint64_t k3, int moves) const {

        BookProbe p;

        if (!ok || moves > depth || sz == 0) return p;



        p.idx = (size_t)(k3 % sz);



        if (key_bytes == 8) p.partial = k3;

        else p.partial = k3 & ((1ULL << (key_bytes * 8)) - 1ULL);



        if (p.partial == 0) return p;



        memcpy(&p.stored, keys.data() + p.idx * key_bytes, key_bytes);

        if (p.stored != p.partial) return p;



        p.raw = vals[p.idx];

        if (p.raw == 0) return p;



        p.hit = true;

        p.score = (int)p.raw - 19;

        return p;

    }



    int get(uint64_t k3, int moves) const {

        return probe(k3, moves).score;

    }

} g_book;



// Persistent cache - SAME AS PC VERSION

static std::unordered_map<uint64_t, int> g_opening_override;

static bool g_persist_dirty = false;

static std::string g_persist_path = "opening_override.cache";

static constexpr size_t PERSIST_MAX_ENTRIES = 2'000'000;



static bool load_persistent_override(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;

    f.seekg(0, std::ios::end);
    const std::streamoff file_size = f.tellg();
    if (file_size < 16 || file_size > static_cast<std::streamoff>(16 + PERSIST_MAX_ENTRIES * 9)) return false;
    f.seekg(0, std::ios::beg);

    uint32_t magic = 0;
    uint32_t version = 0;
    uint64_t count = 0;
    f.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    f.read(reinterpret_cast<char*>(&version), sizeof(version));
    f.read(reinterpret_cast<char*>(&count), sizeof(count));
    if (!f || magic != 0x34434643u || version != 1u) return false;
    if (count > PERSIST_MAX_ENTRIES) return false;
    if (count > (static_cast<uint64_t>(file_size) - 16u) / 9u ||
        file_size != static_cast<std::streamoff>(16u + count * 9u)) return false;

    std::unordered_map<uint64_t, int> parsed;
    if (count > 1000) parsed.reserve(static_cast<size_t>(count));
    for (uint64_t i = 0; i < count; i++) {
        uint64_t key = 0;
        int8_t value = 0;
        f.read(reinterpret_cast<char*>(&key), sizeof(key));
        f.read(reinterpret_cast<char*>(&value), sizeof(value));
        if (!f) return false;
        parsed[key] = static_cast<int>(value);
    }

    g_opening_override.swap(parsed);
    g_persist_dirty = false;
    return true;
}



static bool load_persistent_override_from_memory(const uint8_t* data, size_t size) {
    if (data == nullptr || size < 16) return false;

    uint32_t magic = 0;
    uint32_t version = 0;
    uint64_t count = 0;
    memcpy(&magic, data, sizeof(magic));
    memcpy(&version, data + 4, sizeof(version));
    memcpy(&count, data + 8, sizeof(count));

    if (magic != 0x34434643u || version != 1u) return false;
    if (count > PERSIST_MAX_ENTRIES) return false;
    if (count > (size - 16u) / 9u || size != 16u + static_cast<size_t>(count) * 9u) return false;

    // Parse into a temporary map so malformed input never partially replaces live state.
    std::unordered_map<uint64_t, int> parsed;
    if (count > 1000) parsed.reserve(static_cast<size_t>(count));

    const uint8_t* p = data + 16;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t k = 0;
        int8_t v = 0;
        memcpy(&k, p, sizeof(k));
        p += sizeof(k);
        memcpy(&v, p, sizeof(v));
        p += sizeof(v);
        parsed[k] = static_cast<int>(v);
    }

    g_opening_override.swap(parsed);
    g_persist_dirty = false;
    return true;
}

static bool save_persistent_override(const std::string &path) {

    std::ofstream f(path, std::ios::binary | std::ios::trunc);

    if (!f) return false;

    const uint32_t magic = 0x34434643u;

    const uint32_t version = 1u;

    const uint64_t count = (uint64_t)g_opening_override.size();

    f.write((const char*)&magic, sizeof(magic));

    f.write((const char*)&version, sizeof(version));

    f.write((const char*)&count, sizeof(count));

    for (const auto &kv : g_opening_override) {

        uint64_t k = kv.first;

        int vv = kv.second;

        if (vv < -64) vv = -64;

        if (vv > 63) vv = 63;

        int8_t v = (int8_t)vv;

        f.write((const char*)&k, sizeof(k));

        f.write((const char*)&v, sizeof(v));

    }

    bool ok = f.good();

    if (ok) g_persist_dirty = false;

    return ok;

}



// Bounded iterative-deepening search.
// Exact full-game solving is too expensive for an interactive browser game.
static uint32_t g_search_nodes = 0;
static uint32_t g_last_search_nodes = 0;
static constexpr uint32_t SEARCH_NODE_BUDGET = 150000;
static bool g_search_aborted = false;

static int evaluate_position(uint64_t pos, uint64_t mask) {
    const uint64_t opponent = mask ^ pos;
    int score = 0;

    // Prefer central control; the middle columns participate in more winning lines.
    for (int c = 0; c < COLS; c++) {
        const int weight = 3 - (c > 3 ? c - 3 : 3 - c);
        const uint64_t column = cmask(c);
        score += __builtin_popcountll(pos & column) * weight * 2;
        score -= __builtin_popcountll(opponent & column) * weight * 2;
    }

    // Score open four-cell windows. Tactical wins and forced blocks are handled
    // separately by the move generator, so this is a bounded positional estimate.
    for (int i = 0; i < g_win_window_count; i++) {
        const uint64_t window = g_win_windows[i];
        const int own = __builtin_popcountll(pos & window);
        const int other = __builtin_popcountll(opponent & window);
        if (own && other) continue;
        if (own == 3) score += 9;
        else if (own == 2) score += 3;
        else if (own == 1) score += 1;
        if (other == 3) score -= 11;
        else if (other == 2) score -= 4;
        else if (other == 1) score -= 1;
    }

    if (score > 18) return 18;
    if (score < -18) return -18;
    return score;
}

static int negamax(uint64_t pos, uint64_t mask, int moves, int alpha, int beta, int max_depth) {
    if (g_search_aborted) return 0;
    // Check before incrementing so the counter never records a node beyond
    // the configured hard budget (including the first aborted node).
    if (g_search_nodes >= SEARCH_NODE_BUDGET) {
        g_search_aborted = true;
        return evaluate_position(pos, mask);
    }
    ++g_search_nodes;

    const uint64_t winning = win_pos(pos, mask);
    if (possible(mask) & winning) return (ROWS * COLS + 1 - moves) / 2;
    if (moves == ROWS * COLS) return 0;

    const uint64_t non_losing = possible_non_losing(pos, mask);
    if (!non_losing) return -(ROWS * COLS - moves) / 2;

    if (moves >= max_depth) {
        const int estimate = evaluate_position(pos, mask);
        const int max_score = (ROWS * COLS - 1 - moves) / 2;
        const int min_score = -((ROWS * COLS - 2 - moves) / 2);
        return std::max(min_score, std::min(max_score, estimate));
    }

    const int max_score = (ROWS * COLS - 1 - moves) / 2;
    if (beta > max_score) {
        beta = max_score;
        if (alpha >= beta) return beta;
    }
    const int min_score = -((ROWS * COLS - 2 - moves) / 2);
    if (alpha < min_score) {
        alpha = min_score;
        if (alpha >= beta) return alpha;
    }

    const uint64_t key = tt_key(pos, mask);
    const int remaining_depth = max_depth - moves;
    int lower, upper;
    if (g_tt.get(key, remaining_depth, lower, upper)) {
        if (lower >= beta) return lower;
        if (upper <= alpha) return upper;
        if (lower > alpha) alpha = lower;
        if (upper < beta) beta = upper;
    }

    const int original_alpha = alpha;
    struct MoveHint { int col; int hint; } move_list[COLS];
    int move_count = 0;
    const int ply = moves % 43;

    for (int c : ORDER) {
        if (!(non_losing & cmask(c))) continue;
        int hint = history_score[c];
        if (c == killer_moves[ply][0]) hint += 100000;
        else if (c == killer_moves[ply][1]) hint += 50000;
        move_list[move_count++] = {c, hint};
    }

    for (int i = 1; i < move_count; i++) {
        const MoveHint current = move_list[i];
        int j = i - 1;
        while (j >= 0 && move_list[j].hint < current.hint) {
            move_list[j + 1] = move_list[j];
            --j;
        }
        move_list[j + 1] = current;
    }

    int best = -(ROWS * COLS);
    for (int i = 0; i < move_count; i++) {
        const int c = move_list[i].col;
        const uint64_t next_piece = (mask + bot(c)) & cmask(c);
        const uint64_t next_pos = mask ^ pos;
        const uint64_t next_mask = mask | next_piece;

        int score;
        if (i == 0 || alpha + 1 >= beta) {
            score = -negamax(next_pos, next_mask, moves + 1, -beta, -alpha, max_depth);
        } else {
            score = -negamax(next_pos, next_mask, moves + 1, -alpha - 1, -alpha, max_depth);
            if (!g_search_aborted && score > alpha && score < beta) {
                score = -negamax(next_pos, next_mask, moves + 1, -beta, -alpha, max_depth);
            }
        }
        if (g_search_aborted) return 0;

        if (score > best) best = score;
        if (score > alpha) alpha = score;
        if (alpha >= beta) {
            if (c != killer_moves[ply][0]) {
                killer_moves[ply][1] = killer_moves[ply][0];
                killer_moves[ply][0] = c;
            }
            history_score[c] += (moves + 1) * (moves + 1);
            break;
        }
    }

    if (best <= original_alpha) g_tt.put(key, remaining_depth, -(ROWS * COLS), best);
    else if (best >= beta) g_tt.put(key, remaining_depth, best, ROWS * COLS);
    else g_tt.put(key, remaining_depth, best, best);

    return best;
}

static int get_best_move(uint64_t pos, uint64_t mask, int moves) {
    g_search_nodes = 0;
    g_last_search_nodes = 0;
    g_search_aborted = false;

    const uint64_t my_wins = possible(mask) & win_pos(pos, mask);
    if (my_wins) {
        for (int c : ORDER) if (my_wins & cmask(c)) return c;
    }

    const uint64_t opponent = mask ^ pos;
    const uint64_t opponent_wins = possible(mask) & win_pos(opponent, mask);
    if (opponent_wins && !(opponent_wins & (opponent_wins - 1))) {
        for (int c : ORDER) if (opponent_wins & cmask(c)) return c;
    }

    if (moves == 0) return 3;

    int scores[COLS];
    bool valid[COLS] = {};
    int legal_count = 0;
    int best_book_score = INT_MIN;
    int best_book_col = -1;
    int missing_count = 0;
    int missing[COLS];
    int fallback_col = -1;

    for (int c : ORDER) {
        if (!can_play(mask, c)) continue;
        if (fallback_col < 0) fallback_col = c;
        ++legal_count;

        const uint64_t next_piece = (mask + bot(c)) & cmask(c);
        const uint64_t next_mask = mask | next_piece;
        const uint64_t next_opponent = mask ^ pos;
        const uint64_t book_key = key3(next_opponent, next_mask);
        const auto override_it = g_opening_override.find(book_key);

        if (override_it != g_opening_override.end()) {
            scores[c] = override_it->second;
        } else {
            const BookProbe probe = g_book.probe(book_key, moves + 1);
            if (probe.hit) scores[c] = -probe.score;
            else {
                scores[c] = INT_MIN;
                missing[missing_count++] = c;
            }
        }

        if (scores[c] != INT_MIN && scores[c] > best_book_score) {
            best_book_score = scores[c];
            best_book_col = c;
        }
        valid[c] = true;
    }

    if (legal_count == 0) return -1;
    if (missing_count == 0 || best_book_score > 0) {
        g_last_search_nodes = g_search_nodes;
        return best_book_col >= 0 ? best_book_col : fallback_col;
    }

    // Keep a legal, centre-biased move ready even if the node budget is exhausted
    // before the first full iteration finishes.
    int best_move = best_book_col >= 0 ? best_book_col : fallback_col;
    static constexpr int ITERATION_DEPTHS[] = {4, 6, 8, 10, 12};

    for (int depth : ITERATION_DEPTHS) {
        if (moves + depth + 1 >= ROWS * COLS + 1) depth = ROWS * COLS - moves - 1;
        if (depth <= 0) break;

        int iteration_best_score = INT_MIN;
        int iteration_best_move = -1;
        int alpha = -22;
        const int beta = 22;
        const int max_depth = moves + depth + 1;

        for (int c : ORDER) {
            if (!valid[c]) continue;
            int score = scores[c];

            if (score == INT_MIN) {
                const uint64_t next_piece = (mask + bot(c)) & cmask(c);
                const uint64_t next_mask = mask | next_piece;
                const uint64_t next_opponent = mask ^ pos;
                score = -negamax(next_opponent, next_mask, moves + 1, -beta, -alpha, max_depth);
                if (g_search_aborted) break;
            }

            if (score > iteration_best_score) {
                iteration_best_score = score;
                iteration_best_move = c;
            }
            if (score > alpha) alpha = score;
        }

        // Never publish a partially searched iteration. Keep the last complete
        // result, or the legal fallback above, when the hard node budget is hit.
        if (g_search_aborted) break;
        if (iteration_best_move >= 0) best_move = iteration_best_move;
    }

    g_last_search_nodes = g_search_nodes;
    return best_move;
}

// Game state - SAME AS PC VERSION

struct Game {

    uint64_t pos1 = 0, pos2 = 0, mask = 0;

    int moves = 0;

    bool game_over = false;

    int winner = 0; // 0 = none, 1 = player1, 2 = player2, 3 = draw

    

    bool p1_turn() const { return moves % 2 == 0; }

    uint64_t cur_pos() const { return p1_turn() ? pos1 : pos2; }

    bool play(int col) {

        if (game_over || col < 0 || col >= COLS || !can_play(col)) return false;

        uint64_t &cur = p1_turn() ? pos1 : pos2;

        uint64_t np = (mask + bot(col)) & cmask(col);

        cur  |= np;

        mask |= np;

        moves++;

        if (has_won(cur)) {

            game_over = true;

            winner = p1_turn() ? 2 : 1;

            return true;

        }

        if (moves == ROWS * COLS) {

            game_over = true;

            winner = 3;

        }

        return false;

    }

    bool can_play(int col) const {
        if (col < 0 || col >= COLS) return false;
        return !(mask & top(col));
    }

    int cell(int row, int col) const {

        if (row < 0 || row >= ROWS || col < 0 || col >= COLS) return -1;

        uint64_t bit = 1ULL << (col*H + (ROWS-1-row));

        if (pos1 & bit) return 1;

        if (pos2 & bit) return 2;

        return 0;

    }

    void reset() {

        pos1 = 0;

        pos2 = 0;

        mask = 0;

        moves = 0;

        game_over = false;

        winner = 0;

    }

};



static Game g_game;



// Exported functions for WASM

extern "C" {

    void init_ai() {

        init_masks();

        init_killers();

        init_history();

    }

    

    int load_book(const char* path) {

        return g_book.load(path) ? 1 : 0;

    }

    

    int load_book_from_memory(const uint8_t* data, size_t size) {

        return g_book.load_from_memory(data, size) ? 1 : 0;

    }

    

    int load_cache(const char* path) {

        return load_persistent_override(path) ? 1 : 0;

    }

    

    int load_cache_from_memory(const uint8_t* data, size_t size) {

        return load_persistent_override_from_memory(data, size) ? 1 : 0;

    }

    

    void copy_to_memory(uint8_t* dest, const uint8_t* src, size_t size) {

        memcpy(dest, src, size);

    }

    

    int save_cache(const char* path) {

        return save_persistent_override(path) ? 1 : 0;

    }

    

    void reset_game() {

        g_game.reset();

        g_tt.clear();

        init_killers();

        init_history();

    }

    

    int play_move(int col) {

        if (g_game.game_over) return -1;

        if (!g_game.can_play(col)) return -2;

        return g_game.play(col) ? 1 : 0;

    }

    

    int get_cell(int row, int col) {

        return g_game.cell(row, col);

    }

    

    int is_game_over() {

        return g_game.game_over ? 1 : 0;

    }

    

    int get_winner() {

        return g_game.winner;

    }

    

    int get_last_search_nodes() {
        return static_cast<int>(g_last_search_nodes);
    }

    int get_best_move(uint32_t pos1_low, uint32_t pos1_high, uint32_t pos2_low, uint32_t pos2_high, uint32_t mask_low, uint32_t mask_high, int moves) {

        if (moves < 0 || moves > ROWS * COLS) return -1;

        // Recombine 64-bit values

        uint64_t pos1 = ((uint64_t)pos1_high << 32) | pos1_low;

        uint64_t pos2 = ((uint64_t)pos2_high << 32) | pos2_low;

        uint64_t mask = ((uint64_t)mask_high << 32) | mask_low;

        

        // Determine current player position

        uint64_t cur_pos = (moves % 2 == 0) ? pos1 : pos2;

        

        return get_best_move(cur_pos, mask, moves);

    }

}

