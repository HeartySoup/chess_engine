// Why a mistake lost something: positions where the reason is plain to see.
#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "movegen.h"
#include "notation.h"
#include "why_lost.h"

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

using Line = std::vector<Move>;
Board position(const char* fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("bad fen %s\n", fen); ++failures; }
    return b;
}
Line play(Board b, const std::vector<const char*>& moves) {
    Line line;
    for (const char* text : moves) {
        std::string error;
        const Move m = parse_san(b, text, error);
        if (m.is_null()) { std::printf("FAIL: no move %s in %s\n", text, b.fen().c_str()); ++failures; return line; }
        line.push_back(m);
        b.make_move(m);
    }
    return line;
}
// The mistake and how it's lost, and how it goes if the player passes.
struct Story { std::string text; LossCause::Kind kind = LossCause::COUNT; Square piece = NO_SQUARE; };
Story story(const char* fen, const std::vector<const char*>& moves, const std::vector<std::vector<const char*>>& passes) {
    const Board b = position(fen);
    Line line = play(b, moves);
    if (line.empty()) return {};
    const Move played = line[0];
    line.erase(line.begin());
    std::vector<Line> other;
    for (const auto& p : passes) other.push_back(play(passed_position(b), p));
    const auto cause = why_lost(b, played, line, other);
    return cause ? Story{cause->text, cause->kind, cause->piece} : Story{};
}
}  // namespace

int main() {
    init_attack_tables();
    using C = LossCause;
    {   // It was protected before, and passing would have kept it.
        const char* knight = "5r1k/8/8/8/8/5N2/6P1/7K w - - 0 1";
        const Story s = story(knight, {"g3", "Rxf3"}, {{"Kg7"}, {"Rf7"}});
        CHECK_TEXT(s.text, "The pawn on g2 was protecting the knight on f3."); CHECK(s.kind == C::LEFT_GUARD && s.piece == F3);
        // If it isn't clear whether passing would have kept it, say nothing.
        CHECK(story(knight, {"g3", "Rxf3"}, {}).text.empty());
        CHECK(story("5r1k/8/8/8/8/5N2/7P/7K w - - 0 1", {"h3", "Rxf3"}, {{"Kg7"}, {"Rxf3"}}).text.empty());
        // Nor if passing loses something else: then there was another threat.
        CHECK(story("r4r1k/8/8/8/8/P4N2/6P1/7K w - - 0 1", {"g3", "Rxf3"}, {{"Kg7"}, {"Rxa3"}}).text.empty());
        // And nor if it's lost much later: the moves in between had more to do with it.
        CHECK_TEXT(story(knight, {"g3", "Kg7", "Kh2", "Kg8", "Kh1", "Rxf3"}, {{"Kg7"}, {"Rf7"}}).text, "The pawn on g2 was protecting the knight on f3.");
        CHECK(story(knight, {"g3", "Kg7", "Kh2", "Kg8", "Kh1", "Kg7", "Kh2", "Rxf3"}, {{"Kg7"}, {"Rf7"}}).text.empty());
        CHECK(story("5r1k/8/8/8/8/5N2/7P/7K w - - 0 1", {"h3", "Rxf3"}, {{"Kg7", "h3", "Kg8", "Kg1", "Kg7", "Kh1", "Rxf3"}}).text.empty());
    }
    {   // The threat was there already: against a piece that stays, or one that moves.
        CHECK_TEXT(story("5r1k/8/8/8/8/5N2/7P/7K w - - 0 1", {"h3", "Rxf3"}, {{"Rxf3"}, {"Rxf3"}}).text, "The knight on f3 was already under attack.");
        CHECK_TEXT(story("5r1k/4p3/8/8/8/5N2/7P/7K w - - 0 1", {"Nd4", "e5", "Kg2", "exd4"}, {{"Rxf3"}, {"Rxf3"}}).text, "The knight was under attack on f3, but d4 isn't safe either.");
    }
    {   // It goes to where it can be taken, and what if it takes something there?
        const Story s = story("4k3/4p3/8/8/4N3/8/8/4K3 w - - 0 1", {"Nd6+", "exd6"}, {{"Kd7"}});
        CHECK_TEXT(s.text, "The knight can be taken on d6."); CHECK(s.kind == C::CAN_BE_TAKEN && s.piece == D6);
        CHECK_TEXT(story("4k3/4p3/3p4/8/4N3/8/8/4K3 w - - 0 1", {"Nxd6+", "exd6"}, {{"Kd7"}}).text, "The pawn on d6 was protected.");
    }
    // It gets in the way of a protector, or out of the way of an attack.
    CHECK_TEXT(story("7k/8/8/N3r3/8/8/8/R1B4K w - - 0 1", {"Ba3", "Rxa5"}, {{"Kg7"}, {"Kg8"}}).text, "The bishop on a3 now blocks the rook on a1, which was protecting the knight on a5.");
    CHECK_TEXT(story("4r2k/8/8/8/8/4B3/8/4R2K w - - 0 1", {"Bf4", "Rxe1+"}, {{"Kg7"}, {"Kg8"}}).text, "The bishop on e3 was shielding the rook on e1 from Black's rook on e8.");
    // A square that it was guarding.
    CHECK_TEXT(story("7k/8/8/8/4n3/7P/5P2/5R1K w - - 0 1", {"f4", "Ng3+", "Kg2", "Nxf1", "Kxf1"}, {{"Kg7"}, {"Kg8"}}).text, "The pawn on f2 was keeping the knight out of g3.");
    // Castling moves the rook too: it doesn't "block" it.
    CHECK_TEXT(story("r3k1nr/ppp2ppp/3p4/4q3/4P3/2P1Q3/PP3PPP/RN3RK1 b kq - 0 12", {"O-O-O", "Qxa7"}, {{"f4", "Qe7"}, {"Nd2", "Nf6"}}).text, "The rook on a8 was protecting the pawn on a7.");
    {   // Which piece is lost? In a trade, the one that isn't made up for.
        const Board b = position("2kr1bnr/ppp3pp/1qn5/3p1b2/3P4/P4N2/1P1NBPPP/R1BQR1K1 w - - 1 12");
        CHECK(lost_piece(b, play(b, {"h3", "Nxd4", "Nxd4", "Qxd4"}), 1) == D4);
        // The mistake took something itself: taking back wins nothing.
        const Board trade = position("4k3/4p3/5n2/8/4N3/8/4P3/4K3 w - - 0 1");
        CHECK(lost_piece(trade, play(trade, {"Nxf6+", "exf6"}), 1) == NO_SQUARE);
        // It's told by where the piece stood before it ran away.
        const Board runs = position("4k3/4p3/8/8/4N3/8/8/4K3 w - - 0 1");
        CHECK(lost_piece(runs, play(runs, {"Ke2", "Kd8", "Nd6", "exd6"}), 1) == E4);
    }
    {   // What makes something free to take.
        const auto free = [](const char* fen, const char* take) { const Board b = position(fen); return why_free(b, play(b, {take})); };
        CHECK_TEXT(free("4k3/8/8/3r4/8/8/3Q4/4K3 w - - 0 1", "Qxd5"), "Nothing protects the rook on d5.");
        CHECK_TEXT(free("4k3/2p5/3r4/4P3/8/8/8/4K3 w - - 0 1", "exd6"), "The rook on d6 can be taken by a pawn.");
        CHECK_TEXT(free("4k3/2p5/3n4/8/8/3R4/3R4/4K3 w - - 0 1", "Rxd6"), "The knight on d6 has more attackers than protectors.");
    }
    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d checks failed\n", failures);
    return failures != 0;
}
