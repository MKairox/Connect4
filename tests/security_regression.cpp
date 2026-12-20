// Native regression tests for untrusted WASM-facing inputs.
#include "../connect4_clean.cpp"
#include <cassert>
#include <cstdint>
#include <cstring>

int main() {
    init_ai();

    // Invalid coordinates must be rejected before bit shifts.
    assert(play_move(-1) == -2);
    assert(play_move(7) == -2);
    assert(get_cell(-1, 0) == -1);
    assert(get_cell(0, 7) == -1);

    // Reject malformed opening-book headers before shifting/allocating.
    const uint8_t bad_book[] = {7, 6, 14, 1, 1, 40};
    assert(load_book_from_memory(bad_book, sizeof(bad_book)) == 0);

    // A valid empty cache header, deliberately unaligned, must parse safely.
    uint8_t unaligned[17] = {};
    uint8_t* cache = unaligned + 1;
    const uint32_t magic = 0x34434643u;
    const uint32_t version = 1u;
    const uint64_t count = 0u;
    std::memcpy(cache, &magic, sizeof(magic));
    std::memcpy(cache + 4, &version, sizeof(version));
    std::memcpy(cache + 8, &count, sizeof(count));
    assert(load_cache_from_memory(cache, 16) == 1);

    // A truncated cache must be rejected without changing live state.
    assert(load_cache_from_memory(cache, 15) == 0);

    // The browser solver must return a legal move within its hard node budget
    // even when the opening book is unavailable.
    const uint64_t first_piece = uint64_t{1} << (3 * (ROWS + 1));
    const int reply = get_best_move(
        static_cast<uint32_t>(first_piece), static_cast<uint32_t>(first_piece >> 32),
        0, 0,
        static_cast<uint32_t>(first_piece), static_cast<uint32_t>(first_piece >> 32),
        1);
    assert(reply >= 0 && reply < COLS);
    assert(!(first_piece & top(reply)));
    assert(get_last_search_nodes() <= 150000);

    // The exported solver must reject impossible move counts.
    assert(get_best_move(0, 0, 0, 0, 0, 0, 43) == -1);
    return 0;
}
