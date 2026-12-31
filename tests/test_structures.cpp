// Tests for the pawn structures (structures.h). Prints "all checks passed", or
// each check that failed.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "squares.h"
#include "structures.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
// The same position with the colors changed.
Board mirrored(const Board& b) {
    std::istringstream words(b.fen());
    std::string rows, side, castle, ep, rest, out;
    words >> rows >> side >> castle >> ep;
    std::vector<std::string> all;
    std::istringstream r(rows);
    for (std::string x; std::getline(r, x, '/');) all.push_back(x);
    std::reverse(all.begin(), all.end());
    for (std::size_t i = 0; i < all.size(); ++i) out += (i ? "/" : "") + all[i];
    for (char& c : out) c = std::isupper(c) ? char(std::tolower(c)) : char(std::toupper(c));
    return board(out + (side == "w" ? " b" : " w") + " - - 0 20");
}
Structure::Kind kind_of(const Board& b) { const auto s = structure_of(b); return s.empty() ? Structure::COUNT : s[0].kind; }
const UsualMove* find(const std::vector<UsualMove>& all, PieceType t, const char* to) {
    for (const UsualMove& u : all) if (u.piece == t && u.to == square_from_string(to)) return &u;
    return nullptr;
}
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
}  // namespace

int main() {
    init_attack_tables();

    // The French chain, seen by both sides.
    const Board french = board("rnbqkbnr/pp3ppp/2p1p3/3pP3/3P4/5N2/PPP2PPP/RNBQKB1R b KQkq - 0 5");
    CHECK(kind_of(french) == Structure::FRENCH);
    {
        const Structure s = structure_of(french)[0];
        CHECK(s.owner == WHITE && !s.same);
        CHECK(structure_title(s, french, BLACK) == "Pawn chains: d4 and e5 against d5 and e6");
        CHECK(structure_detail(s, french, BLACK) == "your chain points to the queenside, White's to the kingside");
        CHECK(structure_detail(s, french, WHITE) == "your chain points to the kingside, Black's to the queenside");
        const auto black = usual_moves(french, s, BLACK), white = usual_moves(french, s, WHITE);
        const UsualMove* c5 = find(black, PAWN, "c5");
        CHECK(c5 && c5->why == "it attacks the pawn on d4, which holds up the one on e5" && c5->times() > 2);
        const UsualMove* h4 = find(white, PAWN, "h4");
        CHECK(h4 && has(h4->why, "kingside, where the pawn chain points"));
        CHECK(!find(white, PAWN, "b4"));  // the wrong side: it isn't usual
        std::string error;
        const Move push = parse_san(french, "c5", error);
        CHECK(usual_move(black, french, push) && usual_move(black, french, push)->to == square_from_string("c5"));
        CHECK(!usual_move(black, french, parse_san(french, "h6", error)));
    }
    // An isolated pawn: a knight in front of it, that nobody can chase away.
    const Board alone = board("r1bq1rk1/pp2bppp/2n1pn2/8/3P4/2NB1N2/PP3PPP/R1BQ1RK1 b - - 0 11");
    {
        const Structure s = structure_of(alone)[0];
        CHECK(s.kind == Structure::ISOLANI && s.owner == WHITE);
        CHECK(structure_title(s, alone, WHITE) == "Your isolated pawn on d4" && structure_title(s, alone, BLACK) == "White's isolated pawn on d4");
        const auto black = usual_moves(alone, s, BLACK), white = usual_moves(alone, s, WHITE);
        const UsualMove* d5 = find(black, KNIGHT, "d5");
        CHECK(d5 && d5->why == "there it holds up the isolated pawn, and no pawn can chase it away");
        CHECK(find(white, KNIGHT, "e5"));
    }
    // With a pawn on c2 it isn't isolated.
    CHECK(kind_of(board("r1bq1rk1/pp2bppp/2n1pn2/8/3P4/2NB1N2/PPP2PPP/R1BQ1RK1 b - - 0 11")) != Structure::ISOLANI);
    // A closed King's Indian: the break belongs to Black, on the kingside.
    const Board indian = board("r1bq1rk1/ppp1npbp/3p1np1/3Pp3/2P1P3/2N2N2/PP2BPPP/R1BQ1RK1 b - - 0 9");
    {
        const Structure s = structure_of(indian)[0];
        CHECK(s.kind == Structure::INDIAN && structure_detail(s, indian, BLACK) == "your chain points to the kingside, White's to the queenside");
        const auto black = usual_moves(indian, s, BLACK);
        const UsualMove* f5 = find(black, PAWN, "f5");
        CHECK(f5 && f5->why == "it attacks the pawn on e4, which holds up the one on d5");
    }
    // A hole, the same for the other color, and one that is alike for both sides.
    const Board hole = board("rnbqkb1r/1p3ppp/p2p1n2/4p3/4P3/1NN5/PPP2PPP/R1BQKB1R w KQkq - 0 7");
    CHECK(kind_of(hole) == Structure::HOLE && structure_title(structure_of(hole)[0], hole, WHITE) == "A hole on d5");
    CHECK(kind_of(mirrored(hole)) == Structure::HOLE && structure_title(structure_of(mirrored(hole))[0], mirrored(hole), WHITE) == "A hole on d4");
    const Board same = board("r1bqkb1r/pppn1ppp/5n2/3p4/3P4/5N2/PPPN1PPP/R1BQKB1R w KQkq - 0 6");
    CHECK(kind_of(same) == Structure::OPEN_E && structure_of(same)[0].same && structure_title(structure_of(same)[0], same, WHITE) == "Pawns on d4 and d5");
    // Which pawns block each other: the e-pawns here, the d-pawns there.
    const Board italian = board("r1bqk2r/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQK2R w KQkq - 0 6");
    const Board queens = board("rnbqk2r/ppp2ppp/4pn2/3p4/3P4/3BPN2/PPP2PPP/RNBQK2R w KQkq - 0 6");
    CHECK(kind_of(italian) == Structure::ITALIAN && has(structure_detail(structure_of(italian)[0], italian, WHITE), "the e-pawns block"));
    CHECK(kind_of(queens) == Structure::QUEENS && has(structure_detail(structure_of(queens)[0], queens, WHITE), "the d-pawns block"));
    CHECK(kind_of(board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1")) == Structure::COUNT);

    // Any position: the colors make no difference, only what is possible is
    // called usual, and "no pawn can chase it away" is true.
    std::mt19937 rng(5);
    int seen = 0, usual = 0;
    for (int game = 0; game < 1500; ++game) {
        Board b;
        for (int ply = 0; ply < 60; ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            if (!legal.size()) break;
            // (Mostly pawns and pieces to the middle, or there'd be few structures.)
            Move m = legal.begin()[rng() % legal.size()];
            for (int k = 0; k < 3 && !(square_bb(m.to()) & 0x00003C3C3C3C0000ULL); ++k) m = legal.begin()[rng() % legal.size()];
            b.make_move(m);
            const auto s = structure_of(b);
            const Board o = mirrored(b);
            const auto t = structure_of(o);
            CHECK(s.size() == t.size());
            if (s.empty() || t.empty()) continue;
            ++seen;
            CHECK(s[0].kind == t[0].kind && s[0].same == t[0].same && (s[0].same || s[0].owner != t[0].owner));
            CHECK((s[0].squares & ~b.pieces(PAWN)) == 0 && s[0].squares);
            for (const Color c : {WHITE, BLACK}) {
                CHECK(!structure_title(s[0], b, c).empty() && !structure_detail(s[0], b, c).empty());
                const auto here = usual_moves(b, s[0], c), there = usual_moves(o, t[0], opposite(c));
                CHECK(here.size() == there.size());
                for (std::size_t i = 0; i < here.size() && i < there.size(); ++i) {
                    const UsualMove& u = here[i];
                    ++usual;
                    CHECK(int(u.to) == (int(there[i].to) ^ 56) && u.why.empty() == there[i].why.empty());
                    CHECK(b.pieces(c, u.piece) && !(b.pieces(c, u.piece) & square_bb(u.to)));
                    CHECK(u.share >= 12 && u.times() > 1.2);
                    if (has(u.why, "no pawn can chase")) for (Bitboard p = b.pieces(opposite(c), PAWN); p;) {
                        const Square q = pop_lsb(p);
                        CHECK(std::abs(file_of(q) - file_of(u.to)) != 1 || relative_rank(c, q) <= relative_rank(c, u.to));
                    }
                }
            }
        }
    }
    CHECK(seen > 1000 && usual > 3000);
    if (failures) std::printf("%d checks failed\n", failures);
    else std::printf("all checks passed\n");
    return failures != 0;
}
