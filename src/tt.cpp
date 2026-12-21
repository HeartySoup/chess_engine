#include "tt.h"

#include <algorithm>
#include <bit>
#include <cstring>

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

std::uint64_t TranspositionTable::data_of(const TTEntry& e) {
    std::uint64_t data;
    std::memcpy(&data, reinterpret_cast<const char*>(&e) + sizeof(Key), sizeof data);
    return data;
}

// Several search threads share the table (see SearchOptions::threads), and
// nothing stops two of them from writing one slot at the same moment, or one
// reading while another writes. A reader could then get the key of one
// position and the score of another. So the slot doesn't store the key
// itself, but key XOR data: if the two halves come from different writes,
// they don't fit together, and the slot simply looks like another position's.
bool TranspositionTable::probe(Key key, TTEntry& found) const {
    if (entries.empty())
        return false;
    // Many positions share each slot, so the slot may hold a different one:
    // only the full key tells.
    found = entries[index(key)];  // a copy, so another thread can't change it under us
    if (found.bound == Bound::NONE || (found.key ^ data_of(found)) != key)
        return false;
    found.key = key;
    return true;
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
    if (move.is_null() && (e.key ^ data_of(e)) == key)
        move = e.move;

    TTEntry fresh{0, move, std::int16_t(score), std::uint8_t(depth), bound, generation};
    fresh.key = key ^ data_of(fresh);
    e = fresh;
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
