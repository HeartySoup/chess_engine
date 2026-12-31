// Tests for the pieces that matter most (key_pieces.h). Prints "all checks
// passed", or each check that failed.
#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bitboard.h"
#include "key_pieces.h"
#include "line_words.h"
#include "movegen.h"
#include "../tools/play_out.h"
#include "squares.h"
#include "tt.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
std::vector<KeyPiece> found_in(const Board& b) {
    TranspositionTable tt(32);
    KeyFinder finder(b);
    int asked = 0;
    while (!finder.done() && ++asked < 200) finder.answer(plan_lines(look(finder.position(), finder.nodes(), finder.line_count(), tt)));
    CHECK(finder.done()); CHECK(finder.progress() == 1);
    return finder.result();
}
const KeyPiece* at(const std::vector<KeyPiece>& all, const char* square) {
    for (const KeyPiece& k : all) if (k.square == square_from_string(square)) return &k;
    return nullptr;
}
void check_words(const Board& b, const KeyWords& w) {
    if (w.name.empty()) return;
    const bool good = w.text.back() == '.' && !has(w.text, "  ") && !has(w.text, "..") && !has(w.text, "**") && !has(w.text, " .") && !has(w.text, " ,") && !has(w.name, "  ") && w.text.size() < 170;
    if (!good) std::printf("FAIL words: %s: %s\n   in %s\n", w.name.c_str(), w.text.c_str(), b.fen().c_str()), ++failures;
}
}  // namespace

int main() {
    init_attack_tables();
    // ---- What is found, and why ----
    {   // The pawn on h3 keeps the knight out of g4.
        const Board b = board("r3r1k1/pp3pbp/1q1ppnpB/2p5/2P1P3/1PP1Q2P/P2N1PP1/R3R1K1 b - - 1 15");
        const auto all = found_in(b);
        const KeyPiece* k = at(all, "h3");
        CHECK(k);
        if (k) {
            CHECK(k->kind == KeyPiece::KEY_PAWN && !k->own && k->why == KeyPiece::KEEPS_OUT && k->piece == F6 && k->about == G4);
            CHECK(k->worth >= KeyFinder::KEY && k->alone <= KeyFinder::PROVES * k->worth);
            const KeyWords w = key_words(b, *k, {});
            CHECK(w.name == "White's key pawn on h3"); CHECK(has(w.text, "it keeps your knight on f6 out of g4")); CHECK(!w.good && !w.used && w.does.empty());
        }
    }
    {   // The rook on h1 looks at the king, if only its own pawn weren't there.
        const Board b = board("rn1q1rk1/pbp2ppp/4p3/1p2P3/1BpPn3/5N2/P1Q2PPP/R3KB1R b KQ - 2 11");
        const auto all = found_in(b);
        const KeyPiece* k = at(all, "h2");
        CHECK(k);
        if (k) {
            CHECK(k->kind == KeyPiece::IN_THE_WAY && !k->own && k->piece == H1);
            const KeyWords w = key_words(b, *k, {});
            CHECK(has(w.text, "Don't take it")); CHECK(w.good);
        }
    }
    {   // A knight that never got out.
        const Board b = board("N5nr/pp1kbpp1/3p3p/4p3/2B1P3/2PPBq2/PP3P1P/R4RK1 b - - 3 15");
        const KeyPiece* k = nullptr;
        const auto all = found_in(b);
        k = at(all, "g8");
        CHECK(k);
        if (k) { CHECK(k->kind == KeyPiece::PASSENGER && k->own); CHECK(has(key_words(b, *k, {}).text, "almost playing without it")); }
    }
    {   // Only next to the king, with a pawn of Black's in between: that is not "all that stands between".
        const Board b = board("rnbq1rk1/pp3ppp/2pb1n2/3p2N1/4p3/1P2P1P1/PBPP1PBP/RN1QK2R w KQ - 2 8");
        KeyPiece k;
        k.kind = KeyPiece::IN_THE_WAY, k.why = KeyPiece::SHUTS, k.square = H2, k.own = true, k.piece = H1, k.about = H7, k.worth = -120;
        CHECK(has(key_words(b, k, {}).text, "it keeps your rook on h1 from aiming at h7, right next to Black's king. You'd be better off without it."));
        k.about = G8; CHECK(has(key_words(b, k, {}).text, "all that stands between"));
    }
    // Nothing to find: at the start everybody is worth the same. In check, or
    // decided, nobody asks.
    CHECK(KeyFinder(board("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3")).done());

    // ---- The words ----
    std::mt19937 random(9);
    int told = 0, does = 0;
    for (int game = 0; game < 300; ++game) {
        Board b = board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        for (int ply = 0; ply < 90; ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            if (!legal.size() || b.is_insufficient_material()) break;
            const Move next = legal.begin()[random() % legal.size()];
            if (ply % 7 == 3 && !b.in_check())
                for (Bitboard p = b.occupied() & ~b.pieces(KING); p;) {
                    KeyPiece k;
                    k.square = pop_lsb(p), k.own = color_of(b.piece_on(k.square)) == b.side_to_move();
                    const bool pawn = type_of(b.piece_on(k.square)) == PAWN;
                    k.kind = !pawn ? KeyPiece::PASSENGER : random() % 2 ? KeyPiece::KEY_PAWN : KeyPiece::IN_THE_WAY;
                    k.why = pawn ? KeyPiece::Why(1 + random() % 6) : KeyPiece::SHUT_IN, k.worth = 200 + int(random() % 400);
                    Bitboard others = b.occupied() & ~square_bb(k.square) & ~b.pieces(KING);
                    for (int n = int(random() % 10); n > 0 && (others & (others - 1)); --n) pop_lsb(others);
                    k.piece = lsb(others), k.about = k.why == KeyPiece::PROTECTS || k.why == KeyPiece::SHUTS ? b.king_square(random() % 2 ? WHITE : BLACK) : Square(random() % 64);
                    const KeyWords w = key_words(b, k, {next});
                    check_words(b, w);
                    told += !w.name.empty(), does += !w.does.empty();
                    CHECK(w.does.empty() || w.used); CHECK(w.squares & square_bb(k.square));
                    if (next.from() == k.square) CHECK(w.used);
                }
            b.make_move(next);
        }
    }
    CHECK(told > 1000); CHECK(does > 20);
    if (!failures) std::printf("all checks passed\n");
    return failures ? 1 : 0;
}
