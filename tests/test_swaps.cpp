// Tests for the trades (swaps.h). Prints "all checks passed", or each check that
// failed.
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "../tools/play_out.h"
#include "squares.h"
#include "swaps.h"
#include "tt.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
int count_of(const Board& b, Color c, PieceType t) { return std::popcount(b.pieces(c, t)); }
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
// The same position with the colors changed.
Board mirrored(const Board& b) {
    std::istringstream words(b.fen());
    std::string rows, side, castling, out;
    words >> rows >> side >> castling;
    std::vector<std::string> all;
    std::istringstream r(rows);
    for (std::string x; std::getline(r, x, '/');) all.push_back(x);
    std::reverse(all.begin(), all.end());
    for (std::size_t i = 0; i < all.size(); ++i) out += (i ? "/" : "") + all[i];
    for (char& c : out) c = std::isupper(c) ? char(std::tolower(c)) : char(std::toupper(c));
    std::string upper, lower;
    for (char c : castling) if (c != '-') (std::isupper(c) ? lower : upper) += std::isupper(c) ? char(std::tolower(c)) : char(std::toupper(c));
    castling = upper + lower;
    return board(out + (side == "w" ? " b " : " w ") + (castling.empty() ? "-" : castling) + " - 0 20");
}
std::vector<Swap> judged(const Board& b) {
    TranspositionTable tt(16);
    SwapStudent student(b);
    int asked = 0;
    while (!student.done() && ++asked < 60) student.answer(plan_lines(look(student.position(), student.nodes(), student.line_count(), tt)));
    CHECK(student.done()); CHECK(asked < 40); CHECK(student.progress() == 1);
    return student.result();
}
}  // namespace

int main() {
    init_attack_tables();

    // ---- Which pairs there are ----
    {
        // Only the queens: the bishop has nobody to be traded for.
        const Board b = board("3Q4/5ppk/4p2p/8/1p3P2/1P2q2P/6PK/5B2 b - - 0 41");
        const std::vector<Swap> all = swaps_of(b);
        CHECK(all.size() == 1);
        if (!all.empty()) { CHECK(all[0].own == QUEEN && all[0].theirs == QUEEN); CHECK(all[0].from == square_from_string("e3") && all[0].to == square_from_string("d8")); CHECK(all[0].after.side_to_move() == BLACK); CHECK(!all[0].after.pieces(QUEEN)); }
        // Bishops of different colors never meet.
        CHECK(swaps_of(board("6k1/5ppp/3b4/8/8/3B4/5PPP/6K1 w - - 0 30")).empty());
        CHECK(swaps_of(board("6k1/5ppp/4b3/8/8/3B4/5PPP/6K1 w - - 0 30")).size() == 1);
    }

    // ---- Without what one side has more ----
    {
        Swap s;
        s.own = s.theirs = QUEEN, s.from = square_from_string("e3"), s.to = square_from_string("d8");
        const auto even = evened(board("3Q4/5ppk/4p2p/8/1p3P2/1P2q2P/6PK/5B2 b - - 0 41"), s);
        CHECK(even && !even->pieces(BISHOP) && std::popcount(even->pieces(PAWN)) == 9);  // (the pawn for it stays)
        // A rook for a knight is a knight again.
        s.from = square_from_string("c1"), s.to = square_from_string("d8");
        const auto other = evened(board("3q1rk1/5ppp/5n2/8/8/8/5PPP/2Q1RRK1 w - - 0 25"), s);
        CHECK(other && count_of(*other, WHITE, ROOK) == 1 && count_of(*other, WHITE, KNIGHT) == 1 && count_of(*other, BLACK, KNIGHT) == 1);
    }

    // ---- With the engine ----
    {
        // A bishop down, and only the queen holds it.
        const Board b = board("3Q4/5ppk/4p2p/8/1p3P2/1P2q2P/6PK/5B2 b - - 0 41");
        const std::vector<Swap> all = judged(b);
        CHECK(all.size() == 1 && all[0].gain < -0.1 && all[0].material == Swap::DECIDES);
        if (!all.empty()) { const SwapWords w = swap_words(b, all[0]); CHECK(w.name == "Keep the queens on"); CHECK(w.text == "with the queens gone, White's extra bishop decides the game."); }
        // Behind in development and with the weaker king: off with them.
        const Board late = board("r2q1rk1/4bppp/p4nn1/1ppp1B2/3P4/2P3Q1/PP4PP/RNB1R1K1 w - - 1 16");
        const std::vector<Swap> off = judged(late);
        CHECK(!off.empty() && off[0].own == QUEEN && off[0].gain > 0);
        if (!off.empty()) { const SwapWords w = swap_words(late, off[0]); CHECK(w.name == "Trade queens"); CHECK(has(w.text, "your king is the weaker one")); }
        // Nobody thinks of trades in check.
        CHECK(judged(board("rnbqk1nr/pppp1ppp/8/4p3/1b1P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 3")).empty());
        CHECK(judged(board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1")).empty());
    }

    // ---- Any position: the words are whole, the reasons fit, and colors don't matter ----
    std::mt19937 random(5);
    int told = 0;
    for (int game = 0; game < 400; ++game) {
        Board b = board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        for (int ply = 0; ply < 90; ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            if (!legal.size() || b.is_insufficient_material()) break;
            b.make_move(legal.begin()[random() % legal.size()]);
            if (ply % 9 || b.in_check()) continue;
            const Board there = mirrored(b);
            const std::vector<Swap> all = swaps_of(b), same = swaps_of(there);
            CHECK(all.size() == same.size());
            for (std::size_t i = 0; i < all.size(); ++i) {
                Swap s = all[i];
                CHECK(count_of(s.after, b.side_to_move(), s.own) + 1 == count_of(b, b.side_to_move(), s.own));
                CHECK(count_of(s.after, opposite(b.side_to_move()), s.theirs) + 1 == count_of(b, opposite(b.side_to_move()), s.theirs));
                s.material = Swap::Material(random() % 3);
                for (const double gain : {0.1, -0.1}) {
                    s.gain = gain, s.now.cp = int(random() % 400) - 200, s.then.cp = int(random() % 400) - 200;
                    const SwapWords w = swap_words(b, s);
                    CHECK(w.because.size() <= 2); CHECK(w.name.empty() == w.because.empty()); CHECK(w.name.empty() == w.text.empty());
                    for (const SwapReason& r : w.because) CHECK((r.share > 0) == (gain > 0));
                    if (w.name.empty()) continue;
                    ++told;
                    const bool good = w.text.back() == '.' && !has(w.text, "  ") && !has(w.text, "..") && !has(w.text, "**") && !has(w.text, " .") && !has(w.text, " ,");
                    if (!good) std::printf("FAIL words: %s: %s\n   in %s\n", w.name.c_str(), w.text.c_str(), b.fen().c_str()), ++failures;
                }
                for (Swap t : same) {
                    if (t.own != s.own || t.theirs != s.theirs || t.from != Square(int(s.from) ^ 56) || t.to != Square(int(s.to) ^ 56)) continue;
                    t.material = s.material;
                    double x = 0, y = 0;
                    for (const SwapReason& r : swap_reasons(b, s)) x += r.share;
                    for (const SwapReason& r : swap_reasons(there, t)) y += r.share;
                    if (std::abs(x - y) > 1e-9) std::printf("FAIL mirrored: %f and %f in %s\n", x, y, b.fen().c_str()), ++failures;
                }
            }
        }
    }
    CHECK(told > 1000);

    if (!failures) std::printf("all checks passed\n");
    return failures ? 1 : 0;
}
