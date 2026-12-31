// Tests for how a longer plan comes about (build_up.h). Prints "all checks
// passed", or each check that failed.
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "build_up.h"
#include "squares.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const char* fen) { Board b; CHECK(b.set_fen(fen)); return b; }
std::vector<Move> line(Board b, std::initializer_list<const char*> sans) {
    std::vector<Move> all;
    for (const char* san : sans) { std::string error; const Move m = parse_san(b, san, error); CHECK(!m.is_null()); all.push_back(m), b.make_move(m); }
    return all;
}
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
}  // namespace

int main() {
    init_attack_tables();
    // Two pieces go at the pawn on c7, and only the queen protects it.
    Board b = board("r1bq1rk1/p1p1npbp/2Pp2p1/3Pp2n/Q3P3/2NBBN2/P4PPP/1R2R1K1 w - - 1 17");
    BuildUp u = pressure_on(b, line(b, {"Qa5", "Nf4", "Bxf4", "exf4", "Nb5", "a6"}), Square(50));
    CHECK(u.steps == "**17. Qa5** attacks it with the queen, and **19. Nb5** attacks it with the knight.");
    CHECK(u.count == "Then it's attacked twice and protected once."); CHECK(u.moves.size() == 2);
    // A knight moves away: the rook behind it is what attacks then.
    b = board("r3k3/n7/8/8/P7/8/8/3QK3 b - - 0 20");
    u = pressure_on(b, line(b, {"Nc6"}), Square(24));
    CHECK(has(u.steps, "opens the line from your rook on a8 to it")); CHECK(has(u.count, "attacked once and protected once, so the queen on d1 has to stay with it"));
    // The bishop covers the square, until it's taken.
    b = board("2b3k1/p4ppp/8/8/8/3N4/P4PPP/1R4K1 w - - 0 20");
    u = build_up(b, line(b, {"Ne5", "f6", "Nc6", "Be6", "Rb7"}), 4);
    CHECK(has(u.wait, "Now the bishop on c8 covers b7: after **20. Rb7** it could take the rook.")); CHECK(has(u.wait, "Once it has moved away, as after **21... Be6**, b7 is free."));
    // An own piece is in the way of a pawn.
    b = board("6k1/5ppp/8/8/8/2N5/2P2PPP/6K1 w - - 0 20");
    u = build_up(b, line(b, {"Nd5", "Kf8", "c4"}), 2);
    CHECK(u.wait == "Now your own knight on c3 is in the way of the pawn. **20. Nd5** clears it."); CHECK(u.steps.empty());
    // Nothing is in the way: then there's nothing to say, and a knight's way is no news.
    b = board("6k1/5ppp/8/8/8/2N5/2P2PPP/6K1 w - - 0 20");
    u = build_up(b, line(b, {"Kf1", "Kf8", "Nd5"}), 2);
    CHECK(u.wait.empty() && u.steps.empty() && u.moves.empty());
    // No plan without a move for it.
    CHECK(build_up(b, line(b, {"Kf1", "Kf8"}), 2).steps.empty()); CHECK(build_up(b, {}, 2).wait.empty()); CHECK(pressure_on(b, {}, Square(53)).steps.empty());
    // Any line, any move: it holds together.
    std::mt19937 random(9);
    for (int game = 0; game < 400; ++game) {
        Board at = board("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3");
        const auto step = [&](Board& on) { MoveList legal; generate_legal_moves(on, legal); if (!legal.size()) return Move(); const Move m = *(legal.begin() + random() % legal.size()); on.make_move(m); return m; };
        for (unsigned i = random() % 50; i-- > 0;) if (step(at).is_null()) break;
        std::vector<Move> moves;
        Board on = at;
        while (moves.size() < 11) { const Move m = step(on); if (m.is_null()) break; moves.push_back(m); }
        for (std::size_t goal = 0; goal <= moves.size(); ++goal) {
            const BuildUp x = build_up(at, moves, goal);
            CHECK(x.steps.empty() == x.moves.empty());
            if (!x.wait.empty()) CHECK(x.waitSquares && x.wait.back() == '.');
        }
        for (Bitboard p = at.pieces(opposite(at.side_to_move()), PAWN); p;) { const BuildUp x = pressure_on(at, moves, pop_lsb(p)); CHECK(x.steps.empty() == x.moves.empty()); }
    }
    if (!failures) std::printf("all checks passed\n");
    return failures != 0;
}
