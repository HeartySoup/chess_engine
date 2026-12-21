#pragma once

// The transposition table: the search's memory.
//
// Different move orders often reach the same position (a "transposition"):
//   1. Nf3 Nf6 2. d4   and   1. d4 Nf6 2. Nf3
// Without a memory, the search works such a position out again every time it
// meets it. The table remembers, for each position searched, what was found:
// the score, how deep the search went, and the best move. When the position
// comes up again, a result from a deep enough search can be used at once.
//
// It helps even without transpositions. Iterative deepening searches the
// same positions again, one ply deeper each time, and the best move the
// table remembers from last time is usually still best, so it's tried first.
//
// The table is one big array. A position's key (zobrist.h) says which slot it
// belongs in, so finding it again is a single lookup.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "move.h"
#include "zobrist.h"

// What a stored score means. Alpha-beta often stops searching a position
// early, and then it only knows a limit on the score, not the score itself.
enum class Bound : std::uint8_t {
    NONE,   // empty slot
    EXACT,  // the true score: it ended up between alpha and beta
    LOWER,  // at least this: one move reached beta and the rest were skipped ("fail high")
    UPPER,  // at most this: no move reached alpha ("fail low")
};

// One slot: 16 bytes, so a million of them fit in 16 MB.
struct TTEntry {
    Key key = 0;              // the whole key, to check this is really the position looked for
                              // (stored mixed with the rest, see TranspositionTable::store)
    Move move;                // the best move found here, or the null move if none is known
    std::int16_t score = 0;   // side to move's view; mates counted from this position, not the root
    std::uint8_t depth = 0;   // how many plies deep this position was searched
    Bound bound = Bound::NONE;
    std::uint8_t generation = 0;  // which search wrote it, to tell old results from new ones
};
static_assert(sizeof(TTEntry) == 16, "a slot should stay 16 bytes");

class TranspositionTable {
public:
    static constexpr std::size_t DEFAULT_MB = 16;

    explicit TranspositionTable(std::size_t megabytes = DEFAULT_MB) { resize(megabytes); }

    // Change the size. This empties the table. 0 turns it off: then probe
    // never finds anything and store does nothing.
    void resize(std::size_t megabytes);
    // Forget everything (a new game).
    void clear();
    // Call at the start of each search, so its results can be told from older ones.
    void new_search() { ++generation; }

    // Looks for this position. If the table has it, copies the entry into
    // `found` and returns true.
    bool probe(Key key, TTEntry& found) const;
    // Remember what the search found for this position.
    void store(Key key, int depth, int score, Bound bound, Move move);

    // How full the table is, in thousandths (UCI's "hashfull"), estimated
    // from the first 1000 slots: keys spread evenly, so they're typical.
    int hashfull() const;
    std::size_t slots() const { return entries.size(); }
    std::size_t megabytes() const { return entries.size() * sizeof(TTEntry) / (1024 * 1024); }

private:
    // The number of slots is a power of two, so a key's slot is just its
    // lowest bits: key & (slots - 1).
    std::size_t index(Key key) const { return std::size_t(key & (entries.size() - 1)); }

    // The 8 bytes after the key, as one number.
    static std::uint64_t data_of(const TTEntry& e);

    std::vector<TTEntry> entries;
    std::uint8_t generation = 0;
};
