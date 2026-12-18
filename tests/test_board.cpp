// Tests for the board: perft, Zobrist keys, repetitions, and the null move.
// Prints "all checks passed", or each check that failed.

#include <cstdio>
#include <string>
#include <unordered_map>

#include "movegen.h"
#include "notation.h"
#include "perft.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// What makes two positions "the same" for repetition: the first four FEN fields
// (pieces, side to move, castling, en passant), with the en passant square
// dropped when no capture there is possible.
static std::string identity(const Board& b) {
    const std::string f = b.fen();
    std::string fields[4];
    std::size_t pos = 0;
    for (std::string& field : fields) {
        const std::size_t space = f.find(' ', pos);
        field = f.substr(pos, space - pos);
        pos = space + 1;
    }
    if (!b.en_passant_possible())
        fields[3] = "-";
    return fields[0] + ' ' + fields[1] + ' ' + fields[2] + ' ' + fields[3];
}

// Visits every position up to `depth` moves deep and checks the key in each:
// the running key equals the key from scratch, undo restores it, the same
// position always has the same key, and different positions different keys.
static std::unordered_map<Key, std::string> positionOfKey;
static std::unordered_map<std::string, Key> keyOfPosition;
static long long visited = 0, collisions = 0;

static void walk(Board& b, int depth) {
    ++visited;
    CHECK(b.key() == b.key_from_scratch());
    const std::string id = identity(b);
    auto [k, newKey] = positionOfKey.try_emplace(b.key(), id);
    if (!newKey && k->second != id) {
        ++collisions;
        std::printf("COLLISION %s / %s\n", k->second.c_str(), id.c_str());
    }
    auto [p, newPosition] = keyOfPosition.try_emplace(id, b.key());
    if (!newPosition && p->second != b.key()) {
        std::printf("FAIL same position, two keys: %s\n", id.c_str());
        ++failures;
    }
    if (depth == 0 || failures > 5)
        return;
    MoveList moves;
    generate_legal_moves(b, moves);
    for (Move m : moves) {
        const Key before = b.key();
        b.make_move(m);
        walk(b, depth - 1);
        b.undo_move();
        CHECK(b.key() == before);
    }
}

// The board after playing some moves (UCI notation) from a FEN.
static Board after(const char* uciMoves, const char* fen = START_FEN) {
    Board b;
    b.set_fen(fen);
    std::size_t pos = 0;
    const std::string s(uciMoves);
    while (pos < s.size()) {
        std::size_t space = s.find(' ', pos);
        if (space == std::string::npos)
            space = s.size();
        const std::string text = s.substr(pos, space - pos);
        pos = space + 1;
        if (text.empty())
            continue;
        const Move m = parse_uci(b, text);
        if (m.is_null()) {
            std::printf("FAIL bad move %s\n", text.c_str());
            ++failures;
            return b;
        }
        b.make_move(m);
    }
    return b;
}

int main() {
    init_attack_tables();

    // ---- 1. Perft: the move generator is still right ----
    for (const PerftCase& c : PERFT_SUITE) {
        Board b;
        b.set_fen(c.fen);
        const std::uint64_t n = perft(b, c.depth);
        if (n != c.expected) {
            std::printf("FAIL perft %s: %llu, expected %llu\n", c.name, (unsigned long long)n, (unsigned long long)c.expected);
            ++failures;
        }
    }

    // ---- 2. Keys ----
    for (const PerftCase& c : PERFT_SUITE) {
        Board b;
        b.set_fen(c.fen);
        walk(b, c.depth >= 5 ? 4 : c.depth);
    }
    std::printf("%lld positions walked, %zu different ones, %lld key collisions\n",
                visited, keyOfPosition.size(), collisions);
    CHECK(collisions == 0);

    CHECK(after("g1f3 g8f6 d2d4").key() == after("d2d4 g8f6 g1f3").key());   // a transposition
    CHECK(after("g1f3 g8f6 f3g1 f6g8").key() == Board().key());
    { Board w; w.set_fen("4k3/8/8/8/8/8/8/4K3 w - - 0 1");
      Board b; b.set_fen("4k3/8/8/8/8/8/8/4K3 b - - 0 1");
      CHECK(w.key() != b.key()); }                                         // side to move counts
    { Board all; all.set_fen("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
      Board some; some.set_fen("r3k2r/8/8/8/8/8/8/R3K2R w Kkq - 0 1");
      CHECK(all.key() != some.key()); }                                    // castling rights count
    // After 1. e4 nobody can take en passant, so it's the same as the FEN without an ep square...
    { Board b = after("e2e4");
      Board f; f.set_fen("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1");
      CHECK(!b.en_passant_possible()); CHECK(b.key() == f.key()); }
    // ...but with a black pawn on d4 the capture is possible, so the ep square counts.
    { Board b = after("e2e4", "rnbqkbnr/ppp1pppp/8/8/3p4/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
      Board f; f.set_fen("rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1");
      CHECK(b.en_passant_possible()); CHECK(b.key() != f.key()); CHECK(b.key() == b.key_from_scratch()); }

    // ---- 3. Repetitions ----
    CHECK(after("g1f3 g8f6 f3g1 f6g8").repetitions() == 1);
    CHECK(after("g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8").repetitions() == 2);
    CHECK(after("g1f3 g8f6 f3g1").repetitions() == 0);                    // Black to move: not the start position
    CHECK(after("g1f3 g8f6 f3g1 f6g8 e2e4").repetitions() == 0);
    CHECK(after("e2e4 e7e5 g1f3 g8f6 f3g1 f6g8").repetitions() == 1);
    CHECK(after("g1f3 g8f6 f3g1 f6g8 e2e4 e7e5 g1f3 g8f6 f3g1 f6g8").repetitions() == 1);  // the pawn moves cut it off
    // is_repetition(searchPly): pretend the last searchPly moves were the search's own
    { Board b = after("g1f3 g8f6 f3g1 f6g8");   // seen once before, 4 plies ago
      CHECK(b.is_repetition(4));     // all 4 moves were the search's: a repeat inside the search
      CHECK(!b.is_repetition(3));    // the earlier one is from the real game: only the 2nd time
      CHECK(!b.is_repetition(0)); }
    { Board b = after("g1f3 g8f6 f3g1 f6g8 g1f3 g8f6 f3g1 f6g8");
      CHECK(b.is_repetition(0));     // the third time, counting the game
      CHECK(b.is_repetition(4)); }
    { Board b; b.set_fen("4k3/8/8/8/8/8/8/4K3 w - - 60 80");
      CHECK(b.repetitions() == 0); CHECK(!b.is_repetition(10)); }       // no history to repeat

    // ---- 4. The null move ----
    { Board b = after("e2e4 g8f6");
      const std::string fenBefore = b.fen();
      const Key keyBefore = b.key();
      b.make_null_move();
      CHECK(b.side_to_move() == BLACK);
      CHECK(b.key() == b.key_from_scratch());
      CHECK(b.key() != keyBefore);
      CHECK(b.last_move().is_null());
      Board f; f.set_fen("rnbqkb1r/pppppppp/5n2/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 2");
      CHECK(b.key() == f.key());                 // the same pieces, Black to move
      b.undo_null_move();
      CHECK(b.fen() == fenBefore); CHECK(b.key() == keyBefore); CHECK(b.last_move() == parse_uci(after("e2e4"), "g8f6")); }
    // A pass gives up an en passant chance.
    { Board b = after("e2e4", "rnbqkbnr/ppp1pppp/8/8/3p4/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
      CHECK(b.en_passant_possible());
      b.make_null_move();
      CHECK(b.ep_square() == NO_SQUARE); CHECK(b.key() == b.key_from_scratch());
      b.make_null_move();                       // (two passes in a row: only for this test)
      CHECK(!b.en_passant_possible()); CHECK(b.key() == b.key_from_scratch());
      b.undo_null_move(); b.undo_null_move();
      CHECK(b.en_passant_possible()); CHECK(b.key() == b.key_from_scratch()); }
    // Repetition doesn't look back past a pass.
    { Board b = after("g1f3 g8f6 f3g1 f6g8");
      b.make_null_move();
      CHECK(b.repetitions() == 0);
      b.undo_null_move();
      CHECK(b.repetitions() == 1); }
    // Material for the zugzwang check
    { Board b; b.set_fen("8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1");
      CHECK(!b.has_non_pawn_material(WHITE)); CHECK(!b.has_non_pawn_material(BLACK)); }
    CHECK(Board().has_non_pawn_material(WHITE));

    // ---- 5. Draws by material ----
    // Dead: nobody can ever mate.
    for (const char* fen : { "4k3/8/8/8/8/8/8/4K3 w - - 0 1",        // king against king
                             "4k3/8/8/8/8/8/8/1N2K3 w - - 0 1",        // a knight
                             "4k3/8/8/8/8/8/8/2B1K3 w - - 0 1",        // a bishop
                             "5b2/4k3/8/8/8/8/8/2B1K3 w - - 0 1",      // bishops on c1 and f8: both dark squares
                             "4k3/8/8/8/8/4B3/8/2B1K3 w - - 0 1" }) {  // two bishops, both on dark squares
        Board b; b.set_fen(fen);
        if (!b.is_insufficient_material()) { std::printf("FAIL should be a dead draw: %s\n", fen); ++failures; }
    }
    // Not dead: mate is still possible (even if only with the other side's help).
    for (const char* fen : { "2b1k3/8/8/8/8/8/8/2B1K3 w - - 0 1",      // bishops on c1 (dark) and c8 (light)
                             "4k3/8/8/8/8/8/8/1N2KN2 w - - 0 1",       // two knights
                             "4k3/8/8/8/8/8/8/1N2KB2 w - - 0 1",       // bishop and knight
                             "4kn2/8/8/8/8/8/8/2B1K3 w - - 0 1",       // bishop against knight
                             "4k3/8/8/8/8/8/4P3/4K3 w - - 0 1",        // a pawn can promote
                             "4k3/8/8/8/8/8/8/R3K3 w - - 0 1",         // a rook
                             "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1" }) {
        Board b; b.set_fen(fen);
        if (b.is_insufficient_material()) { std::printf("FAIL not a dead draw: %s\n", fen); ++failures; }
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
