// Tests for games with variations (game.h) and for reading and writing them
// as PGN (pgn.h). Prints "all checks passed", or each check that failed.

#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "bitboard.h"
#include "game.h"
#include "movegen.h"
#include "notation.h"
#include "pgn.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(actual, expected) do { const std::string a_ = (actual), e_ = (expected); \
    if (a_ != e_) { std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, a_.c_str(), e_.c_str()); ++failures; } } while (0)

// The moves with their variations on one line, without tags. Comments only if asked for.
static std::string moves_of(const Game& game, bool notes = true) {
    std::string s;
    for (const GameText& t : in_reading_order(game)) {
        if (t.kind == GameText::VARIATION_START) { s += "( "; continue; }
        if (t.kind == GameText::VARIATION_END) { s += ") "; continue; }
        if (t.kind == GameText::COMMENT) { if (notes) s += "{" + t.text + "} "; continue; }
        s += (notes && !t.number.empty() ? t.number + " " : "") + t.text + " ";
        if (notes) for (int nag : game.node(t.node).nags) s += "$" + std::to_string(nag) + " ";
    }
    if (!s.empty()) s.pop_back();
    return s;
}
static std::string read_moves(const std::string& pgn) { const PgnGame g = read_pgn(pgn); if (!g.error.empty()) std::printf("  (%s)\n", g.error.c_str()); return moves_of(g.game); }
static int play(Game& g, int at, const char* san) {
    std::string error; const Move m = parse_san(g.board_at(at), san, error);
    if (m.is_null()) { std::printf("FAIL test move %s: %s\n", san, error.c_str()); ++failures; return at; }
    return g.add_move(at, m);
}

int main() {
    init_attack_tables();

    // ---- 1. The tree ----
    { Game g; const int e4 = play(g, 0, "e4"), e5 = play(g, e4, "e5"), nf3 = play(g, e5, "Nf3"), nc6 = play(g, nf3, "Nc6");
      const int f4 = play(g, e5, "f4"), c5 = play(g, e4, "c5"), nf3b = play(g, c5, "Nf3");
      CHECK(play(g, e4, "e5") == e5);   // there already
      CHECK_TEXT(moves_of(g), "1. e4 e5 ( 1... c5 2. Nf3 ) 2. Nf3 ( 2. f4 ) 2... Nc6");
      CHECK((g.path_to(f4) == std::vector<int>{ 0, e4, e5, f4 })); CHECK((g.line_through(e4) == std::vector<int>{ 0, e4, e5, nf3, nc6 }));
      CHECK((g.line_through(c5) == std::vector<int>{ 0, e4, c5, nf3b }));
      CHECK(g.in_main_line(nc6) && !g.in_main_line(f4) && !g.in_main_line(nf3b) && g.in_main_line(0));
      CHECK_TEXT(g.board_at(nf3b).fen(), "rnbqkbnr/pp1ppppp/8/2p5/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 1 2"); CHECK(g.board_at(nf3b).moves_made() == 3);
      CHECK_TEXT(g.board_at(0).fen(), START_FEN);
      g.make_main_line(nf3b);
      CHECK_TEXT(moves_of(g), "1. e4 c5 ( 1... e5 2. Nf3 ( 2. f4 ) 2... Nc6 ) 2. Nf3"); CHECK(!g.in_main_line(nc6));
      g.make_main_line(nf3b); CHECK_TEXT(moves_of(g), "1. e4 c5 ( 1... e5 2. Nf3 ( 2. f4 ) 2... Nc6 ) 2. Nf3");   // nothing to do
      g.remove(nf3); CHECK_TEXT(moves_of(g), "1. e4 c5 ( 1... e5 2. f4 ) 2. Nf3");
      g.remove(c5); CHECK_TEXT(moves_of(g), "1. e4 e5 2. f4"); CHECK(g.in_main_line(f4));
      g.remove(e4); CHECK_TEXT(moves_of(g), ""); }
    { Game g; int at = 0; for (const char* m : { "f3", "e5", "g4", "Qh4" }) at = play(g, at, m);
      CHECK(final_result(g.board_at(at)) == 0.0); CHECK(!final_result(g.start())); CHECK_TEXT(g.tag("Result"), "");
      CHECK(write_pgn(g).find("[Result \"0-1\"]") != std::string::npos); CHECK(write_pgn(g).ends_with("Qh4# 0-1\n")); }

    // ---- 2. Reading: the ways people and programs write ----
    CHECK_TEXT(read_moves("1. e4 e5 2. Nf3 Nc6 1-0"), "1. e4 e5 2. Nf3 Nc6");
    CHECK_TEXT(read_moves("1.e4 e5 2.Nf3 Nc6 *"), "1. e4 e5 2. Nf3 Nc6");
    CHECK_TEXT(read_moves("1 e4 1... e5 2 . Nf3 2...Nc6"), "1. e4 e5 2. Nf3 Nc6");
    CHECK_TEXT(read_moves("e4 e5\r\nNf3 Nc6\r\n"), "1. e4 e5 2. Nf3 Nc6");
    CHECK_TEXT(read_moves("e2e4 e7e5 g1f3"), "1. e4 e5 2. Nf3");
    CHECK_TEXT(read_moves("1. e4! e5?! 2. Nf3 $14 $6 Nc6 !? 3. Bb5!!$10"), "1. e4 $1 e5 $6 2. Nf3 $14 $6 Nc6 $5 3. Bb5 $3 $10");
    CHECK_TEXT(read_moves("{Hello} 1. e4 {best\r\n  by   test} e5 ; to the end (of) the { line\n2. Nf3 {}"),
               "{Hello} 1. e4 {best by test} 1... e5 {to the end (of) the { line} 2. Nf3");
    CHECK_TEXT(read_moves("1. e4 (1. d4 d5 (1... Nf6 2. c4) 2. c4) (1. c4) 1... e5 2. Nf3"), "1. e4 ( 1. d4 d5 ( 1... Nf6 2. c4 ) 2. c4 ) ( 1. c4 ) 1... e5 2. Nf3");
    CHECK_TEXT(read_moves("1. e4 ({or} 1. d4 {too}) 1... e5"), "1. e4 ( {or} 1. d4 {too} ) 1... e5");
    CHECK_TEXT(read_moves("1. e4 e5 (1... c5) {both good} 2. Nf3"), "1. e4 e5 {both good} ( 1... c5 ) 2. Nf3");
    CHECK_TEXT(read_moves("1. e4 {[%clk 0:03:00]} e5 {[%eval 0.2] [%clk 0:02:58]}"), "1. e4 {[%clk 0:03:00]} 1... e5 {[%eval 0.2] [%clk 0:02:58]}");
    CHECK_TEXT(read_moves("1. e4\n% for another program: 1. d4\n e5"), "1. e4 e5");
    CHECK_TEXT(read_moves("1. e4 a6 2. e5 d5 3. exd6 e.p. Nf6 4. dxc7 Nc6 5. cxd8=Q+"), "1. e4 a6 2. e5 d5 3. exd6 Nf6 4. dxc7 Nc6 5. cxd8=Q+");
    CHECK_TEXT(read_moves("1. Nf3 Nf6 2. g3 g6 3. Bg2 Bg7 4. 0-0 O-O"), "1. Nf3 Nf6 2. g3 g6 3. Bg2 Bg7 4. O-O O-O");
    // A variation that repeats the main move first: the main line must stay the main line.
    CHECK_TEXT(read_moves("1. e4 (1. e4 c5 2. Nf3) 1... e5 2. d4 1-0"), "1. e4 e5 ( 1... c5 2. Nf3 ) 2. d4");
    // Everything after the result belongs to nobody, and the result is kept.
    { const PgnGame g = read_pgn("1. e4 (1. d4 1-0) e5 1/2-1/2 2. Nf3"); CHECK_TEXT(moves_of(g.game), "1. e4 ( 1. d4 ) 1... e5"); CHECK_TEXT(g.game.tag("Result"), "1/2-1/2"); CHECK(g.error.empty()); }
    { const PgnGame g = read_pgn("\xEF\xBB\xBF[Event \"A \\\"big\\\" \\\\ one\"]\n[White \"Doe, Jane [x] {y}\"] [Black \"\"]\n[Result \"0-1\"]\n\n1. e4 1-0");
      CHECK_TEXT(g.game.tag("Event"), "A \"big\" \\ one"); CHECK_TEXT(g.game.tag("White"), "Doe, Jane [x] {y}"); CHECK_TEXT(g.game.tag("Black"), "");
      CHECK_TEXT(g.game.tag("Result"), "0-1"); CHECK(g.game.tags().size() == 4); CHECK_TEXT(moves_of(g.game), "1. e4");
      CHECK_TEXT(read_pgn_tags("[White \"W\"]\n1. nonsense").tag("White"), "W"); }
    { const std::string fen = "4k3/8/8/8/8/8/4P3/4K3 b - - 0 30";   // from another position, Black first
      const PgnGame g = read_pgn("[SetUp \"1\"]\n[FEN \"" + fen + "\"]\n\n30... Kd7 31. e4 (31. e3) *");
      CHECK_TEXT(moves_of(g.game), "30... Kd7 31. e4 ( 31. e3 )"); CHECK_TEXT(g.game.start().fen(), fen); CHECK(g.game.tags().size() == 1);
      const std::string again = write_pgn(g.game); CHECK(again.find("[SetUp \"1\"]\n[FEN \"" + fen + "\"]") != std::string::npos);
      CHECK_TEXT(moves_of(read_pgn(again).game), moves_of(g.game)); }

    // ---- 3. Mistakes in the file: keep what makes sense, and say what doesn't ----
    { const PgnGame g = read_pgn("1. e4 e5 2. Ke3 Nc6 3. d4"); CHECK_TEXT(moves_of(g.game), "1. e4 e5"); CHECK_TEXT(g.error, "move 2: 'Ke3' isn't a legal move here"); }
    { const PgnGame g = read_pgn("1. e4 e5 (1... Ke6 (2. d4 (2. d3)) 2. c4) (1... c5 -- 2. Nf3) 2. Nf3 Nc6 *");
      CHECK_TEXT(moves_of(g.game), "1. e4 e5 ( 1... c5 ) 2. Nf3 Nc6"); CHECK_TEXT(g.error, "move 1... : 'Ke6' isn't a legal move here"); }
    { const PgnGame g = read_pgn("(1. e4) 1. d4 ((1. c4) 1. f4) 1... d5) ) ] } 2. c4"); CHECK_TEXT(moves_of(g.game), "1. d4 ( 1. f4 ) 1... d5 2. c4"); CHECK(!g.error.empty()); }
    { const PgnGame g = read_pgn("1. e4 {never ends 1... e5"); CHECK_TEXT(moves_of(g.game), "1. e4"); CHECK_TEXT(g.error, "a comment never ends"); }
    { const PgnGame g = read_pgn("[FEN \"rubbish\"]\n1. e4"); CHECK_TEXT(moves_of(g.game), ""); CHECK(!g.error.empty()); }
    for (const char* text : { "", " ", "(", ")", "{", "}", "[", "[a", "[a \"", "[a \"b", "[a \"b\\", "$", "$99999999999999", "%", "1.", "...", "!", "!?!?!", "\xEF\xBB\xBF", "1. e4 (", "1. e4 ((((((", ";" }) {
        const PgnGame g = read_pgn(text); split_pgn(text); read_pgn(write_pgn(g.game)); }
    { std::string deep = "1. e4"; for (int i = 0; i < 300000; ++i) deep += "(1. d4 "; const PgnGame g = read_pgn(deep); CHECK(!g.error.empty());
      CHECK(read_pgn("1. e4 " + std::string(1000000, '(')).game.node(0).children.size() == 1); }

    // ---- 4. Many games in one file ----
    { const std::string a = "[Event \"one\"]\n[White \"A\"]\n\n1. e4 {a comment\n[White \"not a tag\"]\n} e5 1-0\n\n", b = "[White \"B\"]\n[Event \"two\"]\n\n1. d4 ; { [\nd5 0-1\n",
                        c = "[Event \"no moves\"]\n[White \"C\"]\n\n", d = "[Event \"four\"]\n[White \"D\"]\n\n1. c4 {forgot to end it\n\n", e = "[Event \"five\"]\n[White \"E\"]\n\n1. f4 *\n";
      const std::vector<std::string> games = split_pgn("\xEF\xBB\xBF\n\n" + a + b + c + d + e);
      CHECK(games.size() == 5);
      if (games.size() == 5) { CHECK(games[0].ends_with(a)); CHECK(games[1] == b); CHECK(games[2] == c); CHECK(games[3] == d); CHECK(games[4] == e);
          const char* names = "ABCDE"; for (int i = 0; i < 5; ++i) CHECK_TEXT(read_pgn_tags(games[i]).tag("White"), std::string(1, names[i])); }
      CHECK(split_pgn("").empty()); CHECK(split_pgn("\n \n").empty()); CHECK(split_pgn("1. e4 e5").size() == 1); }

    // ---- 5. Writing ----
    { const PgnGame g = read_pgn("[Annotator \"me\"]\n[White \"A \\\"B\\\"\"]\n1. e4! {Good} e5 (1... c5 2. Nf3 (2. c3)) 2. Nf3 *");
      CHECK_TEXT(write_pgn(g.game), "[Event \"?\"]\n[Site \"?\"]\n[Date \"????.??.??\"]\n[Round \"?\"]\n[White \"A \\\"B\\\"\"]\n[Black \"?\"]\n[Result \"*\"]\n[Annotator \"me\"]\n\n"
                                    "1. e4 $1 {Good} 1... e5 (1... c5 2. Nf3 (2. c3)) 2. Nf3 *\n"); }

    // Random games with random variations, comments and symbols: written and read again, nothing may
    // have changed. Then the same files with random damage: whatever is kept must still make sense.
    std::mt19937 rng(7);
    const auto pick = [&](int n) { return int(rng() % unsigned(n)); };
    const char* words[] = { "good", "(bad)", "[%clk 0:01]", "{", "1.", "e4", ";", "%", "\"", "\\", "$5", "1-0", "a-very-long-word-that-does-not-fit-so-easily", "\xC3\xA9" };
    long nodeCount = 0, damaged = 0;
    for (int round = 0; round < 400; ++round) {
        Game g; std::vector<int> ids{ 0 };
        const int size = pick(80);
        for (int i = 0; i < size; ++i) {
            const int at = pick(3) ? ids.back() : ids[pick(int(ids.size()))];
            const Board b = g.board_at(at); MoveList l; generate_legal_moves(b, l);
            if (l.size() == 0) continue;
            const int id = g.add_move(at, l.moves[pick(l.size())]);
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
            std::string comment; for (int w = pick(12); w > 0 && round % 2; --w) comment += std::string(comment.empty() ? "" : " ") + words[pick(14)];
            if (pick(4) == 0) g.add_comment(pick(9) ? id : 0, comment);
            if (pick(5) == 0 && g.node(g.node(id).parent).children[0] != id) g.add_comment_before(id, comment);
            if (pick(5) == 0) g.add_nag(id, 1 + pick(140));
        }
        nodeCount += long(ids.size());
        g.set_tag("White", "Some \"One\" \\ [x]"); g.set_tag("Other", words[pick(14)]);
        const std::string written = write_pgn(g);
        const PgnGame back = read_pgn(written);
        CHECK_TEXT(back.error, ""); CHECK_TEXT(moves_of(back.game), moves_of(g)); CHECK_TEXT(write_pgn(back.game), written);
        CHECK(split_pgn(written).size() == 1); CHECK_TEXT(back.game.tag("White"), g.tag("White"));
        for (std::size_t at = 0, next; at < written.size(); at = next + 1) { next = written.find('\n', at); if (next - at > 80) { CHECK(!"line too long"); break; } }
        for (int d = 0; d < 20; ++d) {
            std::string bad = written;
            for (int n = 1 + pick(5); n > 0; --n) { const std::size_t at = rng() % bad.size(); const int how = pick(3);
                if (how == 0) bad[at] = "(){}[]\"\\;%$!? \n1aNx\xFF"[pick(20)]; else if (how == 1) bad.erase(at, 1 + pick(10)); else bad.insert(at, bad.substr(rng() % bad.size(), pick(20)));
                if (bad.empty()) bad = " "; }
            for (const std::string& one : split_pgn(bad)) {
                const PgnGame kept = read_pgn(one); const PgnGame again = read_pgn(write_pgn(kept.game)); ++damaged;
                CHECK_TEXT(again.error, ""); CHECK_TEXT(moves_of(again.game, false), moves_of(kept.game, false)); }
        }
        if (failures > 5) break;
    }
    std::printf("%ld random moves written and read again, %ld damaged games read\n", nodeCount, damaged);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
