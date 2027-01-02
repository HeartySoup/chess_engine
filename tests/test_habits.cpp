// Tests for studying games (game_study.h) and what is made of it (habits.h).

#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "game_study.h"
#include "habits.h"
#include "pgn.h"
#include "plan.h"
#include "search.h"
#include "tt.h"

#include "../tools/play_out.h"  // look, plan_lines

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static StudiedGame study(const std::string& pgn, bool white) {
    static TranspositionTable tt(32);
    GameStudy s(read_pgn(pgn).game, white);
    double before = 0;
    while (!s.done()) {
        CHECK(s.progress() >= before - 1e-9); CHECK(s.progress() <= 1);
        before = s.progress();
        if (s.fresh()) tt.clear();
        s.answer(plan_lines(look(s.position(), s.nodes(), s.line_count(), tt)));
    }
    CHECK(s.progress() == 1);
    return s.result();
}

int main() {
    init_attack_tables();

    // ---- A short game: 3... Nf6 overlooks the mate that was threatened ----
    const std::string scholar = "[White \"Ann\"]\n[Black \"Bob\"]\n[WhiteElo \"1200\"]\n[BlackElo \"?\"]\n[Result \"1-0\"]\n\n1. e4 e5 2. Qh5 Nc6 3. Bc4 Nf6 4. Qxf7# 1-0";
    const StudiedGame bob = study(scholar, false);
    CHECK(bob.player() == "Bob"); CHECK(bob.opponent() == "Ann"); CHECK(bob.opponentRating == 1200); CHECK(bob.rating == 0);
    CHECK(bob.moves.size() == 7); CHECK(bob.points.size() == 8); CHECK(bob.points.back() == 0);
    CHECK(bob.mistakes.size() == 1);
    if (!bob.mistakes.empty()) {
        const StudiedMistake& m = bob.mistakes[0];
        CHECK(m.ply == 5); CHECK(m.lost > 0.3); CHECK(m.allowed); CHECK(m.allowedMate == 1); CHECK(m.wasThreat);
        CHECK(kind_of(m) == MistakeKind::THREAT); CHECK(!m.best.empty()); CHECK(m.text.find("4. Qxf7#") != std::string::npos);
        CHECK(m.line.size() == 1);
    }
    // White's moves, in the same game: nothing that bad.
    const StudiedGame ann = study(scholar, true);
    CHECK(ann.points.back() == 1);
    for (std::size_t i = 1; i < ann.lost.size(); i += 2) CHECK(ann.lost[i] == 0);  // Black's moves aren't hers
    CHECK(ann.key() != bob.key()); CHECK(ann.key() == study_key(read_pgn(scholar).game, true));

    // ---- What each kind of mistake is, on one move ----
    const auto one = [](const char* fen, const char* moves, bool white) {
        const StudiedGame g = study("[SetUp \"1\"]\n[FEN \"" + std::string(fen) + "\"]\n\n" + moves, white);
        if (g.mistakes.empty()) { std::printf("no mistake: %s\n", moves); ++failures; return StudiedMistake(); }
        return g.mistakes.back();  // (the moves before it may not be the best either)
    };
    // The pawn on g2 was protecting the knight on f3.
    const StudiedMistake pawn = one("rnb1k2r/pp3pp1/2pp1q1p/2b1p3/2B1P3/2NP1N2/PPP2PPP/R2QK2R w KQkq - 0 8", "8. g3 *", true);
    CHECK(pawn.loses); CHECK(pawn.cause == LossCause::LEFT_GUARD); CHECK(kind_of(pawn) == MistakeKind::UNDOES);
    CHECK(pawn.text.find("The pawn on g2 was protecting the knight on f3.") != std::string::npos);
    // The queen goes where a pawn can take it.
    const StudiedMistake queen = one("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2", "2. Qg4 Nf6 3. Qg5 a6 4. Qxe5+ Be7 5. Qg3 d5 6. Qg6 *", true);
    CHECK(kind_of(queen) != MistakeKind::OTHER);

    // ---- The file ----
    for (const StudiedGame& g : {bob, ann}) {
        const std::vector<StudiedGame> back = read_studies(write_study(g));
        CHECK(back.size() == 1);
        if (back.size() != 1) continue;
        CHECK(back[0].key() == g.key()); CHECK(write_study(back[0]) == write_study(g));
        CHECK(back[0].mistakes.size() == g.mistakes.size());
    }
    // What is damaged is left out, and the rest is still read.
    const std::string good = write_study(bob);
    std::string bad = good;
    bad.replace(bad.find("moves e2e4"), 10, "moves e2e5");
    CHECK(read_studies(bad + good).size() == 1);
    CHECK(read_studies(good.substr(0, good.size() / 2) + "\n" + good).size() == 1);
    CHECK(read_studies("").empty()); CHECK(read_studies("nonsense\n\nmistake 3\n").empty());
    // A game that isn't one.
    CHECK(study("*", true).mistakes.empty());

    // ---- What comes back: made-up games, 40 half-moves of knights ----
    const auto made = [](const std::vector<std::pair<int, MistakeKind>>& mistakes, double lost) {
        std::string moves;
        for (int i = 0; i < 20; ++i) moves += std::to_string(i + 1) + (i % 2 ? ". Ng1 Ng8 " : ". Nf3 Nf6 ");
        StudiedGame g;
        const Game game = read_pgn("[White \"Eve\"]\n[Black \"Fay\"]\n\n" + moves + "*").game;
        g.white = "Eve"; g.black = "Fay";
        for (int node : game.line_through(0)) if (node != 0) g.moves.push_back(game.node(node).move);
        g.points.assign(g.moves.size() + 1, 0.5); g.lost.assign(g.moves.size(), 0);
        CHECK(g.moves.size() == 40);
        for (const auto& [ply, kind] : mistakes) {
            StudiedMistake m;
            m.ply = ply; m.lost = lost; m.text = "Text."; m.best = "Best.";
            if (kind == MistakeKind::THREAT) m.allowed = m.wasThreat = true;
            if (kind == MistakeKind::MISSES_WIN) m.missed = true;
            if (kind == MistakeKind::LOSES) m.loses = true;
            if (kind == MistakeKind::SLOW) m.urgent = true;
            CHECK(kind_of(m) == kind);
            g.lost[ply] = lost; g.mistakes.push_back(m);
        }
        return g;
    };
    using K = MistakeKind;
    CHECK(habit_report({}).cards.empty()); CHECK(!habit_report({}).headline.empty());
    // Once isn't a habit.
    CHECK(find_habits({made({{4, K::THREAT}}, 0.3)}).empty());
    CHECK(habit_report({made({{4, K::THREAT}}, 0.3)}).note == "No kind of mistake came up in more than one game.");
    CHECK(habit_report({made({{4, K::THREAT}}, 0.3)}).headline == "1 mistake in 1 game");
    // Many threats, among as many others: more than usual.
    std::vector<StudiedGame> games;
    for (int i = 0; i < 30; ++i) games.push_back(made({{22, i % 5 ? K::THREAT : K::LOSES}, {30, i % 2 ? K::LOSES : K::MISSES_WIN}}, 0.2 + 0.01 * i));
    const std::vector<Habit> habits = find_habits(games);
    CHECK(habits.size() == 4); if (habits.size() == 4) { CHECK(habits[3].what == Habit::OVERLOOKS); CHECK(habits[3].usual > 11 && habits[3].usual < 12); }
    for (const Habit& h : habits) {
        CHECK(h.more == (h.what == Habit::OVERLOOKS));
        CHECK(h.times == (h.more || h.kind == K::THREAT ? 24 : h.kind == K::LOSES ? 21 : 15)); CHECK(h.games <= h.times);
        CHECK(int(h.where.size()) == h.times);
        for (std::size_t i = 1; i < h.where.size(); ++i)
            CHECK(games[h.where[i - 1].first].mistakes[h.where[i - 1].second].lost >= games[h.where[i].first].mistakes[h.where[i].second].lost);
        CHECK(count_again(h, games).first == h.times);
    }
    const HabitReport report = habit_report(games);
    CHECK(report.headline == "60 mistakes in 30 games"); CHECK(report.cards.size() == 3);
    CHECK(report.cards[0].heading == "More than other players"); CHECK(report.cards[0].title == "Overlooking what your opponent can take");  // and no second card about the same
    CHECK(report.cards[1].heading == "Worth working on"); CHECK(report.cards[2].heading.empty());
    for (const HabitReport::Card& c : report.cards) {
        CHECK(c.examples.size() == 3);
        for (const HabitReport::Example& e : c.examples) { CHECK(e.game >= 0 && e.game < 30); CHECK(e.ply == 23 || e.ply == 31); CHECK(e.text.find(" against Fay: Text.") != std::string::npos); }
    }
    // All in the opening; and what isn't compared is never called more.
    games.clear();
    for (int i = 0; i < 20; ++i) games.push_back(made({{2, K::SLOW}, {8, K::SLOW}}, 0.2));
    const std::vector<Habit> early = find_habits(games);
    CHECK(early.size() == 2); if (early.size() == 2) { CHECK(!early[0].more); CHECK(early[1].what == Habit::OPENING); CHECK(early[1].more); CHECK(early[1].times == 40); }
    // Few games say little: not more than usual, and the note says so.
    games.resize(1); games.push_back(made({{4, K::SLOW}}, 0.2));
    for (const Habit& h : find_habits(games)) CHECK(!h.more);
    CHECK(habit_report(games).note.find("from few games") != std::string::npos);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
