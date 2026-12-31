// Tests for what there is to see on the board (sights.h). Prints "all checks
// passed", or each check that failed.
#include <bit>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "sights.h"
#include "words.h"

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
const Sight* find(const std::vector<Sight>& all, const char* name) {
    for (const Sight& s : all) if (s.name == name) return &s;
    return nullptr;
}
}  // namespace

int main() {
    init_attack_tables();
    const Board b = board("r1bq1rk1/p1p1npbp/2Pp2p1/3Pp2n/Q3P3/2NBBN2/P4PPP/1R2R1K1 w - - 1 17");
    std::vector<Sight> all = sights_of(b, WHITE);
    // The pawn on c7 can't move, and no pawn is next to it that could protect it.
    const Sight* weak = find(all, "Weak pawn on c7");
    CHECK(weak); if (weak) CHECK(weak->good == WHITE && weak->detail == "it can't move, and only the queen on d8 protects it");
    CHECK(find(all, "Open b-file")); CHECK(find(all, "Pawn break f7-f5")); CHECK(find(all, "Stuck knight on e7"));
    // The pawn on d6 has one next to it that... can't go anywhere either, but e5 has d6.
    CHECK(!find(all, "Weak pawn on e5"));
    // What the line does something about comes first, with the move that does.
    link_sights(b, line(b, {"Qa5", "Nf4", "Bxf4", "exf4", "Nb5", "a6"}), all);
    weak = find(all, "Weak pawn on c7");
    CHECK(weak); if (weak) CHECK(weak->when == 0 && move_text(b, weak->used) == "17. Qa5");
    bool unused = false;
    for (const Sight& s : all) { if (s.when < 0) unused = true; else CHECK(!unused); }
    // For the other side the same things are there, only "your" changes.
    CHECK(sights_of(b, BLACK).size() == all.size());
    // In the first position there's next to nothing to say, and no weak pawn.
    for (const Sight& s : sights_of(board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), WHITE)) CHECK(s.kind != Sight::WEAK_PAWN && s.kind != Sight::OPEN_FILE && s.kind != Sight::PASSED_PAWN);
    // Along random games: short, about real squares, and true where it's easy to check.
    std::mt19937 random(4);
    for (int game = 0; game < 60; ++game) {
        Board at = board("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
        for (int ply = 0; ply < 90; ++ply) {
            MoveList legal;
            generate_legal_moves(at, legal);
            if (!legal.size()) break;
            at.make_move(*(legal.begin() + random() % legal.size()));
            for (const Sight& s : sights_of(at, at.side_to_move())) {
                CHECK(!s.name.empty() && !s.detail.empty() && s.squares && s.name.size() + s.detail.size() < 110);
                if (s.kind == Sight::WEAK_PAWN || s.kind == Sight::PASSED_PAWN) CHECK(s.about & at.pieces(PAWN));
                if (s.kind == Sight::OPEN_FILE) CHECK(!(s.about & at.pieces(PAWN)));
                if (has(s.detail, "nothing protects it") && s.kind == Sight::LOOSE) CHECK(!(at.attackers_to(Square(std::countr_zero(s.about))) & at.pieces(opposite(s.good))));
            }
        }
    }
    if (!failures) std::printf("all checks passed\n");
    return failures != 0;
}
