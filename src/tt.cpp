#include "tt.h"

#include <algorithm>
#include <bit>

void TranspositionTable::resize(std::size_t megabytes) {
    // As many slots as fit, rounded down to a power of two (see index()).
    const std::size_t fit = megabytes * 1024 * 1024 / sizeof(TTEntry);
    entries = std::vector<TTEntry>(fit == 0 ? 0 : std::bit_floor(fit));
    generation = 0;
}

void TranspositionTable::clear() {
    std::fill(entries.begin(), entries.end(), TTEntry{});
    generation = 0;
}

const TTEntry* TranspositionTable::probe(Key key) const {
    if (entries.empty())
        return nullptr;
    // Many positions share each slot, so the slot may hold a different one:
    // only the full key tells.
    const TTEntry& e = entries[index(key)];
    return (e.key == key && e.bound != Bound::NONE) ? &e : nullptr;
}

void TranspositionTable::store(Key key, int depth, int score, Bound bound, Move move) {
    if (entries.empty())
        return;
    TTEntry& e = entries[index(key)];

    // The table is far smaller than the number of positions a search visits,
    // so results keep pushing each other out. Which to keep? A deeper result
    // from this same search cost more to find, so it stays. Anything else (a
    // shallower result, or one from an earlier search) makes way for the new one.
    if (e.bound != Bound::NONE && e.generation == generation && e.depth > depth)
        return;

    // Searches that fail low don't find a best move. If an earlier search of
    // the same position did, keep that move: it's still the best guess.
    if (move.is_null() && e.key == key)
        move = e.move;

    e = TTEntry{key, move, std::int16_t(score), std::uint8_t(depth), bound, generation};
}

int TranspositionTable::hashfull() const {
    const std::size_t sample = std::min<std::size_t>(1000, entries.size());
    if (sample == 0)
        return 0;
    std::size_t used = 0;
    for (std::size_t i = 0; i < sample; ++i)
        if (entries[i].bound != Bound::NONE)
            ++used;
    return int(used * 1000 / sample);
}
