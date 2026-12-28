// Tests for the explanation of a position (commentary.h) and what it is made
// of: what a move does (move_facts.h) and who has what (position_facts.h).
// Prints "all checks passed", or each check that failed.
//
// How often the explanations are true in real positions is measured by
// tools/commentary_check, not here.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "commentary.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "position_facts.h"
#include "search.h"
#include "tt.h"
#include "../tools/play_out.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static Square at(const char* name) { return make_square(name[0] - 'a', name[1] - '1'); }
static std::vector<Move> moves(const Board& start, const char* line) {
    Board b = start;
    std::vector<Move> all;
    std::istringstream words(line);
    std::string san, error;
    while (words >> san) {
        const Move m = parse_san(b, san, error);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", san.c_str(), b.fen().c_str()); ++failures; break; }
        all.push_back(m);
        b.make_move(m);
    }
    return all;
}
// What the first move of the line does, with the rest as what follows.
static std::vector<MoveFact> facts(const std::string& fen, const char* line) {
    const Board b = position(fen);
    const std::vector<Move> all = moves(b, line);
    return all.empty() ? std::vector<MoveFact>() : move_facts(b, all[0], {all.begin() + 1, all.end()});
}
static void check_says(int row, const std::vector<MoveFact>& found, const char* text, bool wanted = true) {
    if (std::any_of(found.begin(), found.end(), [&](const MoveFact& f) { return f.text == text; }) == wanted) return;
    std::printf("FAIL line %d: %s \"%s\", only:\n", row, wanted ? "doesn't say" : "says", text);
    for (const MoveFact& f : found) std::printf("    %s\n", f.text.c_str());
    ++failures;
}
static void check_has(int row, const std::string& fen, const char* text, bool wanted = true) {
    const std::vector<PositionFact> found = position_facts(position(fen));
    if (std::any_of(found.begin(), found.end(), [&](const PositionFact& f) { return f.text == text; }) == wanted) return;
    std::printf("FAIL line %d: %s \"%s\", only:\n", row, wanted ? "doesn't say" : "says", text);
    for (const PositionFact& f : found) std::printf("    %s\n", f.text.c_str());
    ++failures;
}
#define SAYS(...) check_says(__LINE__, __VA_ARGS__)
#define HAS(...) check_has(__LINE__, __VA_ARGS__)

// The same position with the colors changed.
static std::string mirrored(const std::string& fen) {
    std::istringstream in(fen);
    std::string board, side, castling, ep, rest, row;
    in >> board >> side >> castling >> ep;
    std::getline(in, rest);
    std::vector<std::string> rows;
    std::istringstream b(board);
    while (std::getline(b, row, '/')) rows.insert(rows.begin(), row);
    std::string out;
    const auto swapped = [](std::string s) { for (char& c : s) c = char(std::isupper(c) ? std::tolower(c) : std::toupper(c)); return s; };
    for (const std::string& r : rows) out += (out.empty() ? "" : "/") + swapped(r);
    std::string rights = swapped(castling);
    std::sort(rights.begin(), rights.end());  // white's first
    if (ep != "-") ep[1] = ep[1] == '3' ? '6' : '3';
    return out + (side == "w" ? " b " : " w ") + rights + " " + ep + rest;
}

// The explanation of a position, where the best line is given.
static Commentary explained(const std::string& fen, const char* line, const char* asked = nullptr, std::vector<Claim>* claims = nullptr) {
    const Board b = position(fen);
    TranspositionTable tt(32);
    Commentator c(b, moves(b, line), asked ? moves(b, asked)[0] : Move());
    int looks = 0;
    double before = 0;
    while (!c.done() && ++looks < 40) {
        CHECK(c.progress() >= before); before = c.progress();
        c.answer(plan_lines(look(c.position(), c.nodes(), c.line_count(), tt)));
    }
    CHECK(c.done()); CHECK(looks < 25);
    if (claims) *claims = c.claims();
    return c.result();
}
static bool tells(const std::vector<Commentary::Part>& parts, Commentary::Part::Kind kind, const char* text) {
    return std::any_of(parts.begin(), parts.end(), [&](const auto& p) { return p.kind == kind && p.text.find(text) != std::string::npos; });
}

int main() {
    init_attack_tables();

    // ---- Taking back and forth on one square ----
    // The pawn on e5 is attacked by a knight and protected by a knight.
    // ---- The small things a quiet move does ----
    {
        const auto small = [](const char* fen, const char* san) {
            const Board b = position(fen);
            std::string error, all;
            for (const SmallFact& f : small_facts(b, parse_san(b, san, error))) all += f.text + "; ";
            return all;
        };
        const auto check = [&](const char* fen, const char* san, const std::string& wanted) {
            const std::string is = small(fen, san);
            if (is != wanted) { std::printf("FAIL small facts of %s: \"%s\" instead of \"%s\"\n", san, is.c_str(), wanted.c_str()); ++failures; }
        };
        check("4k3/8/8/8/8/8/8/1N2K3 w - - 0 1", "Nc3", "takes control of e4 and d5 in the center; gives the knight more to do: 8 squares to go to instead of 3; ");
        check("4k3/8/4p3/3p4/8/8/8/R5K1 w - - 0 1", "Rd1", "puts pressure on the pawn on d5; ");
        check("4k3/8/2p1p3/3p4/8/8/8/R5K1 w - - 0 1", "Rd1", "");  // two pawns hold it: no pressure
        check("4k3/8/5n2/8/4P3/8/8/R5K1 w - - 0 1", "Re1", "puts the rook on the same line as Black's king; protects the pawn on e4; ");
        check("4k3/8/8/8/4P3/8/8/R5K1 w - - 0 1", "Rc1", "");  // nothing needs it
        check("4k3/8/8/8/8/8/4P3/4KB2 w - - 0 1", "e4", "puts a pawn in the center, where it covers d5 and f5; opens the diagonal for the bishop on f1; ");
        check("4k3/8/4p3/3p4/8/8/8/3R2K1 w - - 0 1", "Rxd5", "");  // a capture isn't a quiet move
    }

    CHECK(exchange(position("4k3/8/2n5/4p3/8/5N2/8/4K3 w - - 0 1"), at("e5"), WHITE) == 0);
    CHECK(exchange(position("4k3/8/8/4p3/8/5N2/8/4K3 w - - 0 1"), at("e5"), WHITE) == 100);
    // A rook behind a rook counts too; and a pawn may take first.
    CHECK(exchange(position("3rk3/8/8/3n4/8/8/3R4/3RK3 w - - 0 1"), at("d5"), WHITE) == 300);
    // The pawn on g2 is pinned: it takes back only on paper. On its line it may take.
    CHECK(exchange(position("4k1r1/8/8/8/8/5q2/6P1/6K1 w - - 0 1"), at("f3"), WHITE) == 0);
    CHECK(exchange_on_paper(position("4k1r1/8/8/8/8/5q2/6P1/6K1 w - - 0 1"), at("f3"), WHITE) > 800);
    CHECK(exchange(position("4k1r1/8/8/8/8/8/6R1/6K1 w - - 0 1"), at("g8"), WHITE) > 0);
    CHECK(exchange(position("3rk3/3r4/8/3n4/8/8/3R4/3RK3 w - - 0 1"), at("d5"), WHITE) == 0);
    CHECK(exchange(position("3rk3/8/8/3n4/2P5/8/8/4K3 w - - 0 1"), at("d5"), WHITE) == 200);
    // The king can't take what is protected.
    CHECK(exchange(position("4k3/8/8/8/8/2b5/3n4/4K3 w - - 0 1"), at("d2"), WHITE) == 0);
    CHECK(exchange(position("4k3/8/8/8/8/8/3n4/4K3 w - - 0 1"), at("d2"), WHITE) == 300);
    CHECK(loose_pieces(position("4k3/8/2n5/4p3/8/5N2/8/4K3 w - - 0 1"), BLACK) == 0);

    // ---- What a move does ----
    const char* RUY = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3";
    SAYS(facts("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2", "Nf3"), "attacks the pawn on e5");
    SAYS(facts(RUY, "Bb5 a6 O-O"), "makes room for castling");
    SAYS(facts(RUY, "d4"), "challenges the pawn on e5");
    SAYS(facts("r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 4", "Bxc6 dxc6"), "trades the bishop for the knight on c6");
    SAYS(facts("r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 4", "Ba4"), "gets the bishop away from the pawn on a6, which was attacking it");
    SAYS(facts("r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 4", "O-O"), "brings the king to safety");
    // A fork, and a check with it.
    SAYS(facts("r3k3/8/8/3N4/8/8/8/4K3 w - - 0 1", "Nc7+"), "gives check");
    SAYS(facts("r3k3/8/8/3N4/8/8/8/4K3 w - - 0 1", "Nc7+"), "attacks the rook");
    SAYS(facts("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1", "Ra8#"), "is checkmate");
    // h3 keeps the bishop out only if one could go there.
    SAYS(facts("r2qkb1r/pppb1ppp/2np1n2/4p3/4P3/2NP1N2/PPP2PPP/R1BQKB1R w KQkq - 0 6", "h3"), "keeps Black's knight and bishop out of g4");
    SAYS(facts("4k3/8/8/8/8/8/7P/4K3 w - - 0 1", "h3"), "keeps Black's knight and bishop out of g4", false);
    SAYS(facts("rnbqk1nr/pppp1ppp/4p3/8/1b1P4/5N2/PPP1PPPP/RNBQKB1R w KQkq - 0 3", "c3"), "attacks the bishop on b4");
    SAYS(facts("4r1k1/8/8/8/8/8/8/4K3 w - - 0 1", "Kd1"), "gets the king out of check");
    SAYS(facts("4k3/4r3/8/8/8/8/8/R3K3 w - - 0 1", "Kd1"), "gets the king out of check");
    // What is taken back at once attacks nothing any more.
    SAYS(facts("2r1k2r/8/2n5/8/3B4/8/8/2R1K3 w - - 0 1", "Rxc6 Rxc6"), "attacks the rook on c8", false);

    // ---- Who has what ----
    HAS("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1", "White is a pawn up");
    HAS("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "White is a pawn up", false);
    CHECK(position_facts(position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1")).empty());
    HAS("2b1kb2/pp3ppp/8/8/8/8/PP3PPP/2B1KN2 w - - 0 1", "Black has the two bishops");
    HAS("4k3/8/8/3P4/8/8/8/4K3 w - - 0 1", "White has a passed pawn on d5");
    CHECK(new_facts(position("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1"), position("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1")).empty());

    // Colors make no difference: in random positions both the facts of the
    // position and those of every move come out the same, mirrored.
    std::mt19937 random(7);
    for (int game = 0; game < 40; ++game) {
        Board b = position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        Move last;
        for (int ply = 0; ply < 70; ++ply) {
            MoveList legal;
            generate_legal_moves(b, legal);
            if (legal.size() == 0) break;
            if (ply % 5 == 0) {
                const Board m = position(mirrored(b.fen()));
                const auto one = position_facts(b), other = position_facts(m);
                CHECK(one.size() == other.size());
                double sum = 0;
                for (const auto& f : one) { sum += f.good == WHITE ? f.weight : -f.weight; CHECK(!f.text.empty() && f.text.back() != '.'); }
                for (const auto& f : other) sum += f.good == WHITE ? f.weight : -f.weight;
                if (std::abs(sum) > 0.01) { std::printf("FAIL: not the same mirrored: %s\n", b.fen().c_str()); ++failures; }
                for (Move x : legal) {
                    Board turned = m;
                    std::string uci = x.to_uci();
                    uci[1] = char('1' + '8' - uci[1]); uci[3] = char('1' + '8' - uci[3]);
                    const Move y = parse_uci(turned, uci);
                    CHECK(!y.is_null());
                    const auto f = move_facts(b, x, {}, last), g = move_facts(m, y);
                    if (last.is_null() || !last.is_capture()) {
                        if (f.size() != g.size()) { std::printf("FAIL: %s in %s says %zu things, mirrored %zu\n", x.to_uci().c_str(), b.fen().c_str(), f.size(), g.size()); ++failures; }
                    }
                    for (const auto& t : f) CHECK(!t.text.empty());
                }
            }
            last = *(legal.begin() + random() % legal.size());
            b.make_move(last);
        }
    }

    // ---- The whole explanation, with our own engine ----
    // The pawn on e4 is attacked twice: White has to do something about it.
    std::vector<Claim> claims;
    const Commentary c = explained("r2q1rk1/1b1nbppp/pp1ppn2/8/2PNP3/1PN1B3/P3BPPP/R2Q1RK1 w - - 0 12", "Qc2 Qc7 Rac1", "h3", &claims);
    CHECK(c.bestText == "12. Qc2");
    CHECK(tells(c.reasons, Commentary::Part::POINT, "protects the pawn on e4"));
    // (How bad waiting is, is close to the border between the two ways to say it.)
    const bool waits = tells(c.reasons, Commentary::Part::URGENT, "otherwise Black plays 12... Nxe4") || tells(c.reasons, Commentary::Part::WANTS, "Black would like to play 12... Nxe4");
    CHECK(waits);
    if (!waits) for (const auto& p : c.reasons) std::printf("    %s\n", p.text.c_str());
    CHECK(c.about.rfind("12. h3 loses a pawn", 0) == 0);
    CHECK(c.steps.size() == 3); CHECK(c.steps[0].name == "12. Qc2"); CHECK(c.steps[0].own); CHECK(!c.steps[1].own);
    CHECK(!claims.empty());
    for (const Claim& one : claims) CHECK(!one.moves.empty() && !one.other.empty() && !one.answer.is_null());
    // The short one starts with what is wrong with the move that was played.
    CHECK(short_reasons(c, true, true).rfind("12. h3 loses a pawn", 0) == 0);
    CHECK(short_reasons(c, true, false).rfind("Why 12. Qc2? It protects the pawn on e4", 0) == 0);
    CHECK(short_reasons(Commentary(), true, true).empty());

    // Checkmate, or no line: done at once. An engine without an answer ends it too.
    CHECK(Commentator(position("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1"), {}).done());
    CHECK(Commentator(position("R5k1/5ppp/8/8/8/8/8/4K3 b - - 0 1"), {}).done());
    Commentator lost(position(RUY), moves(position(RUY), "Bb5"));
    CHECK(!lost.done()); lost.answer({}); CHECK(lost.done()); CHECK(lost.progress() == 1);

    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d FAILURES\n", failures);
    return failures != 0;
}
