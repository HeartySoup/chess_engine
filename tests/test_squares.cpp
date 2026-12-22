// Tests for what the pawns make of the squares (squares.h): weak pawns, holes
// and outposts, each with a case that comes close but isn't one, and the same
// for both colors. Prints "all checks passed", or each check that failed.

#include <cstdio>
#include <string>

#include "bitboard.h"
#include "squares.h"

static int failures = 0;
#define CHECK_SQUARES(found, expected) do { const std::string got_ = listed(found); if (got_ != (expected)) { \
    std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, got_.c_str(), expected); ++failures; } } while (0)

static std::string listed(Bitboard b) {
    std::string s;
    while (b) s += (s.empty() ? "" : " ") + square_to_string(pop_lsb(b));
    return s;
}

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}

// The same position with the colors swapped: the board upside down, White's
// pieces Black's.
static Board swapped(const Board& b) {
    std::string rows[8], row;
    int n = 0;
    const std::string fen = b.fen(), pieces = fen.substr(0, fen.find(' '));
    for (char ch : pieces + "/") {
        if (ch == '/') { rows[n++] = row; row.clear(); continue; }
        row += ch >= 'a' && ch <= 'z' ? char(ch - 32) : ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch;
    }
    std::string turned;
    for (int r = 7; r >= 0; --r) turned += rows[r] + (r ? "/" : "");
    return position(turned + (b.side_to_move() == WHITE ? " b" : " w") + " - - 0 1");
}
static Bitboard upside_down(Bitboard b) {
    Bitboard turned = 0;
    while (b) turned |= square_bb(Square(pop_lsb(b) ^ 56));
    return turned;
}

int main() {
    init_attack_tables();

    // A backward pawn on d6: c5 and e5 have gone ahead, e4 guards d5.
    const Board sicilian = position("6k1/pp3ppp/3p4/2p1p3/2P1P3/8/PP3PPP/6K1 w - - 0 1");
    CHECK_SQUARES(weak_pawns(sicilian, BLACK), "d6");
    CHECK_SQUARES(holes(sicilian, BLACK) & file_bb(3), "d5");
    CHECK_SQUARES(holes(sicilian, WHITE) & file_bb(3), "d3 d4");  // c4 and e4 have gone past both
    // Not backward: nothing keeps it from going to d5 ...
    CHECK_SQUARES(weak_pawns(position("6k1/pp3ppp/3p4/2p1p3/8/8/PP3PPP/6K1 w - - 0 1"), BLACK) & file_bb(3), "");
    // ... or the pawn on c7 can still protect it. Then d5 is no hole either.
    const Board protectable = position("6k1/ppp2ppp/3p4/4p3/2P1P3/8/PP3PPP/6K1 w - - 0 1");
    CHECK_SQUARES(weak_pawns(protectable, BLACK), "");
    CHECK_SQUARES(holes(protectable, BLACK), "");  // (f7 still guards e6)

    // An isolated pawn on d5, with the hole in front of it. An enemy pawn on
    // its file shields it; one that nothing stops is passed, not weak.
    const Board isolated = position("6k1/pp3ppp/8/3p4/8/4P3/PP3PPP/6K1 w - - 0 1");
    CHECK_SQUARES(weak_pawns(isolated, BLACK), "d5");
    CHECK_SQUARES(never_guarded(isolated, BLACK) & square_bb(D4), "d4");
    CHECK_SQUARES(weak_pawns(position("6k1/pp3ppp/8/3p4/3P4/8/PP3PPP/6K1 w - - 0 1"), BLACK), "");
    CHECK_SQUARES(weak_pawns(position("6k1/pp3ppp/8/3p4/8/8/PP3PPP/6K1 w - - 0 1"), BLACK), "");
    CHECK_SQUARES(passed_pawns(position("6k1/pp3ppp/8/3p4/8/8/PP3PPP/6K1 w - - 0 1"), BLACK), "d5");

    // The start: every square ahead can be guarded, except by nobody behind.
    const Board start = position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    CHECK_SQUARES(holes(start, WHITE) | holes(start, BLACK) | weak_pawns(start, WHITE) | weak_pawns(start, BLACK), "");
    // Without pawns there's nothing to guard with.
    CHECK_SQUARES(holes(position("6k1/8/8/8/8/8/8/6K1 w - - 0 1"), WHITE), "a3 b3 c3 d3 e3 f3 g3 h3 a4 b4 c4 d4 e4 f4 g4 h4");
    // A pawn at the edge guards one file only; g6 leaves holes on f6 and h6.
    CHECK_SQUARES(holes(position("6k1/5p1p/6p1/8/8/8/8/6K1 w - - 0 1"), BLACK) & (file_bb(5) | file_bb(6) | file_bb(7)), "f6 h6");

    // Outposts: protected by a pawn, and never attacked by one.
    auto outposts = [](const Board& b, Color c) {
        Bitboard found = 0;
        for (int s = 0; s < 64; ++s) if (is_outpost(b, c, Square(s))) found |= square_bb(Square(s));
        return found;
    };
    CHECK_SQUARES(outposts(sicilian, WHITE), "d5");
    CHECK_SQUARES(outposts(sicilian, BLACK), "d4");
    CHECK_SQUARES(outposts(protectable, WHITE), "");  // ... c6 can chase it away

    // Everything is the same for the other color.
    for (const Board& b : {sicilian, protectable, isolated, start})
        for (Color c : {WHITE, BLACK}) {
            const Board turned = swapped(b);
            CHECK_SQUARES(upside_down(weak_pawns(turned, opposite(c))), listed(weak_pawns(b, c)).c_str());
            CHECK_SQUARES(upside_down(holes(turned, opposite(c))), listed(holes(b, c)).c_str());
            CHECK_SQUARES(upside_down(passed_pawns(turned, opposite(c))), listed(passed_pawns(b, c)).c_str());
            CHECK_SQUARES(upside_down(outposts(turned, opposite(c))), listed(outposts(b, c)).c_str());
        }

    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d FAILURES\n", failures);
    return failures != 0;
}
