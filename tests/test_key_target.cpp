// Tests for the key target (key_target.h), the key file (key_file.h) and how a
// strength is used (use_strength.h). Prints "all checks passed", or each check that
// failed.
#include <algorithm>
#include <bit>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bitboard.h"
#include "imbalance.h"
#include "key_file.h"
#include "key_target.h"
#include "movegen.h"
#include "notation.h"
#include "../tools/play_out.h"
#include "setup.h"
#include "squares.h"
#include "swaps.h"
#include "tt.h"
#include "use_strength.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }
std::vector<Move> moves(Board b, const std::vector<std::string>& san) {
    std::vector<Move> all;
    std::string error;
    for (const std::string& s : san) { const Move m = parse_san(b, s, error); CHECK(!m.is_null()); if (m.is_null()) break; all.push_back(m); b.make_move(m); }
    return all;
}
template <class Finder> auto found_in(const Board& b) {
    TranspositionTable tt(32);
    Finder finder(b);
    int asked = 0;
    while (!finder.done() && ++asked < 300) finder.answer(plan_lines(look(finder.position(), finder.nodes(), finder.line_count(), tt)));
    CHECK(finder.done()); CHECK(finder.progress() == 1);
    return finder.result();
}
void check_text(const Board& b, std::string t) {
    if (t.empty()) return;
    while (has(t, "... ")) t.erase(t.find("... "), 4);  // (a move of Black's)
    int stars = 0;
    for (std::size_t i = 0; i + 1 < t.size(); ++i) if (t[i] == '*' && t[i + 1] == '*') ++stars, ++i;
    const bool good = t.back() == '.' && stars % 2 == 0 && !has(t, "  ") && !has(t, "..") && !has(t, " .") && !has(t, " ,") && !has(t, "the .") && t.size() < 420;
    if (!good) std::printf("FAIL words: %s\n   in %s\n", t.c_str(), b.fen().c_str()), ++failures;
}
// The same position with the colors changed.
Board mirrored(const Board& b) {
    Setup s = setup_of(b), m = s;
    for (int q = 0; q < 64; ++q) { const Piece p = s.squares[q ^ 56]; m.squares[q] = p == NO_PIECE ? p : make_piece(opposite(color_of(p)), type_of(p)); }
    m.sideToMove = opposite(s.sideToMove), m.castling = 0, m.epSquare = NO_SQUARE;
    return board(setup_fen(m));
}
const char* const KNIGHTS = "1rb2rk1/p1qnp1b1/1p3npp/2p1p3/2P5/2N1BNPP/PP3PB1/R2QR1K1 w - - 0 17";
const char* const TWO = "1r3nk1/1bq3b1/1p3n1p/1Pp3p1/8/4B1PP/PPQ2PB1/3RR1K1 w - - 0 26";
}  // namespace

int main() {
    init_attack_tables();
    // ---- The pawn that it's all about ----
    {
        const Board b = board(KNIGHTS);
        const auto line = moves(b, {"Nh4", "Bb7", "Nb5", "Qd8", "Bxb7", "Rxb7", "Nxg6"});
        // (The pawn on e5 matters as much. The line decides which one is told.)
        const auto all = found_in<TargetFinder>(b);
        const auto at = [](const std::vector<KeyTarget>& some, Square s) { return std::find_if(some.begin(), some.end(), [&](const KeyTarget& t) { return t.square == s; }); };
        CHECK(at(all, G6) != all.end());
        if (at(all, G6) != all.end()) {
            const KeyTarget& t = *at(all, G6);
            CHECK(t.side == WHITE && t.gain >= TargetFinder::GAIN);
            CHECK(told_targets(b, all, line)[0].square == G6);
            CHECK(is_told(b, t, line));
            const TargetWords w = target_words(b, t, line);
            CHECK(w.name == "Key target: the pawn on g6"); CHECK(has(w.why, "only the king can come to help"));
            const auto p = target_plan(b, t, line);
            CHECK(p.has_value());
            if (p) {
                CHECK(has(p->goal, "Win the pawn on g6. **17. Nh4** attacks it")); CHECK(has(p->goal, "**20. Nxg6** takes it"));
                CHECK(has(p->gain, "nothing covers Black's king on the g-file")); CHECK(!p->why.empty()); CHECK(p->moves.size() == 7);
                check_text(b, p->goal), check_text(b, p->gain), check_text(b, p->why);
            }
            // A line that leaves it alone: then it isn't told.
            CHECK(!is_told(b, t, moves(b, {"a3", "a6", "b3", "a5"})));
        }
        const Board m = mirrored(b);
        const auto same = found_in<TargetFinder>(m);
        CHECK(at(same, Square(int(G6) ^ 56)) != same.end() && at(same, Square(int(G6) ^ 56))->side == BLACK);
    }
    // ---- The open file ----
    {
        const Board b = board("2kr2r1/p1pqb2Q/1p2p3/8/3p4/2NR4/PPP2PbP/R1B3K1 w - - 0 18");
        const auto k = found_in<FileFinder>(b);
        CHECK(k.has_value());
        if (k) {
            CHECK(k->file == 6 && k->side == BLACK && k->rook == G8 && k->alone && k->gain >= FileFinder::GAIN);
            const FileWords w = file_words(b, *k, moves(b, {"Bd2", "Rh8", "Rg3", "Rxh7"}));
            CHECK(w.name == "Key file: the open g-file"); CHECK(w.why == "Black's rook on g8 has it to itself.");
            CHECK(w.how == "**19. Rg3** puts something against it."); CHECK(w.moves.size() == 3); CHECK(has(w.proof, "Black's lead comes from that"));
        }
        for (const Board& o : closed(b, 6)) CHECK(std::popcount(o.pieces(PAWN)) == std::popcount(b.pieces(PAWN)) + 2 && (o.pieces(WHITE, PAWN) & file_bb(6)) && (o.pieces(BLACK, PAWN) & file_bb(6)));
        CHECK(closed(b, 0).empty());  // there are pawns on it
        CHECK(!found_in<FileFinder>(Board()).has_value());
    }
    // ---- What a strength does ----
    {
        const Board b = board(KNIGHTS);
        const auto line = moves(b, {"Nh4", "Bb7", "Nb5", "Qd8", "Bxb7", "Rxb7", "Nxg6"});
        const Balance now = balance_of(b);
        const auto better = std::find_if(now.all.begin(), now.all.end(), [](const Imbalance& i) { return i.kind == Imbalance::BETTER_MINORS && i.good == WHITE; });
        CHECK(better != now.all.end());
        if (better != now.all.end()) {
            const auto u = use_strength(b, line, *better);
            CHECK(u.has_value());
            if (u) { CHECK(u->text == "**17. Nh4** goes for the pawn on g6, and **18. Nb5** for the queen on c7 and the pawn on a7."); CHECK(u->moves.size() == 3 && u->steps.size() == 2); }
            CHECK(!use_strength(b, moves(b, {"Nh4", "Bb7", "a3"}), *better));  // one alone is no plan
            Imbalance theirs = *better;
            theirs.good = BLACK;
            CHECK(!use_strength(b, line, theirs));
        }
    }
    // ---- A rook against two pieces ----
    {
        const Board b = board(TWO);
        const auto r = rook_for_two(b);
        CHECK(r && r->rook == WHITE && r->pawns == 2);
        CHECK(!rook_for_two(board(KNIGHTS))); CHECK(!rook_for_two(Board()));
        const auto turned = rook_for_two(mirrored(b));
        CHECK(turned && turned->rook == BLACK && turned->pawns == 2);
        CHECK(has(worth_text({WHITE, 1}), "two pieces are usually worth more")); CHECK(has(worth_text({WHITE, 2}), "about even")); CHECK(has(worth_text({WHITE, 3}), "favors the rook"));
        if (r) {
            const auto line = moves(b, {"Qc4+", "Qf7", "Qxf7+", "Kxf7"});
            const auto words = [&](double rooks, double queens) { return rook_for_two_words(b, line, *r, {{ROOK, ROOK, rooks}, {QUEEN, QUEEN, queens}}); };
            CHECK(words(0.08, 0.2).text.starts_with("trade a pair of rooks if you can"));
            CHECK(has(words(0.02, 0.2).text, "changes little here"));
            CHECK(words(-0.08, 0.2).text.empty() && words(-0.08, 0.2).name.empty());
            CHECK(has(words(0.08, 0.01).text, "Trading queens is fine")); CHECK(!has(words(0.08, 0.2).text, "queens"));
            // The two pieces want the opposite.
            Board other = b;
            other.make_move(line[0]);
            const RookForTwoWords w = rook_for_two_words(other, {}, *r, {{ROOK, ROOK, -0.08}});
            CHECK(w.name == "Your two pieces against the rook" && has(w.text, "keep your rook on"));
        }
    }
    // ---- Whatever comes up: whole sentences, and nothing that isn't there ----
    std::mt19937 random(11);
    for (int game = 0; game < 150; ++game) {
        Board b;
        for (int ply = 0; ply < 90; ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            if (!legal.size()) break;
            if (ply > 14 && ply % 5 == 0 && !b.in_check()) {
                std::vector<Move> line;
                Board x = b;
                for (int i = 0; i < 9; ++i) { MoveList l; generate_legal_moves(x, l); if (!l.size()) break; line.push_back(*(l.begin() + random() % l.size())); x.make_move(line.back()); }
                for (const Color c : {WHITE, BLACK})
                    for (const KeyTarget& t : targets_of(b, c)) {
                        CHECK(b.piece_on(t.square) == make_piece(opposite(c), PAWN));
                        const TargetWords w = target_words(b, t, line);
                        check_text(b, w.why), check_text(b, w.proof), check_text(b, w.how);
                        if (const auto p = target_plan(b, t, line)) check_text(b, p->goal), check_text(b, p->gain);
                    }
                for (const Imbalance& i : balance_of(b).all) if (const auto u = use_strength(b, line, i)) { check_text(b, u->text); CHECK(u->steps.size() == 2); }
                for (int f = 0; f < 8; ++f) if (!(file_bb(f) & b.pieces(PAWN)))
                    for (const Color c : {WHITE, BLACK}) if (const Bitboard rooks = file_bb(f) & b.pieces(c, ROOK)) {
                        KeyFile k;
                        k.side = c, k.file = f, k.rook = lsb(rooks), k.lead = 100, k.gain = 60;
                        k.alone = !(file_bb(f) & (b.pieces(opposite(c), ROOK) | b.pieces(opposite(c), QUEEN)));
                        const FileWords w = file_words(b, k, line);
                        check_text(b, w.why), check_text(b, w.proof), check_text(b, w.how);
                    }
                if (const auto r = rook_for_two(b)) { const auto w = rook_for_two_words(b, line, *r, {{ROOK, ROOK, 0.05}, {QUEEN, QUEEN, 0.0}}); check_text(b, w.text); }
            }
            b.make_move(*(legal.begin() + random() % legal.size()));
        }
    }
    if (!failures) std::puts("all checks passed");
    return failures != 0;
}
