// Tests for the rules of a review (review.h), with scores made up by hand
// instead of an engine. Prints "all checks passed", or each check that failed.

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "bitboard.h"
#include "notation.h"
#include "pgn.h"
#include "review.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// The moves of a game on one line, as a PGN file has them.
static std::string moves_of(const Game& game) {
    std::string text = write_pgn(game);
    text = text.substr(text.find("\n\n") + 2);
    for (char& c : text) if (c == '\n') c = ' ';
    return text;
}

// Says what White can expect in position i, and which line is best there.
static void score(Review& review, const Game& game, int i, double points, const std::string& line = "") {
    PositionScore s;
    s.points = points;
    Board board = game.board_at(review.at(i).node);
    for (std::size_t at = 0; at < line.size();) {
        const std::size_t end = std::min(line.find(' ', at), line.size());
        std::string error;
        s.best.push_back(parse_san(board, line.substr(at, end - at), error));
        CHECK(!s.best.back().is_null());
        board.make_move(s.best.back());
        at = end + 1;
    }
    review.set_score(i, s);
}

int main() {
    init_attack_tables();

    // ---- The limits ----
    CHECK(judge(-0.5) == Judgment::FINE); CHECK(judge(0) == Judgment::FINE); CHECK(judge(0.049) == Judgment::FINE);
    CHECK(judge(0.051) == Judgment::INACCURACY); CHECK(judge(0.099) == Judgment::INACCURACY);
    CHECK(judge(0.101) == Judgment::MISTAKE); CHECK(judge(0.199) == Judgment::MISTAKE);
    CHECK(judge(0.201) == Judgment::BLUNDER); CHECK(judge(1) == Judgment::BLUNDER);

    // ---- A game: what it knows, and who gets the blame ----
    Game game = read_pgn("1. e4 e5 (1... c5 2. Nf3) 2. Qh5 Ke7 3. Qxe5# 1-0").game;
    Review review(game);
    CHECK(review.size() == 6); CHECK(review.index_of(Game::ROOT) == 0); CHECK(review.at(0).move.empty());
    CHECK(review.at(3).move == "2. Qh5"); CHECK(review.at(4).move == "2... Ke7"); CHECK(review.at(5).move == "3. Qxe5#");
    CHECK(review.at(3).whiteMoved && !review.at(4).whiteMoved);
    for (int i = 0; i < 6; ++i) CHECK(review.judgment(i) == Judgment::FINE);  // nothing known yet
    CHECK(annotate(game, review).empty());

    score(review, game, 5, 1);
    score(review, game, 4, 1, "Qxe5");
    CHECK(review.judgment(5) == Judgment::FINE); CHECK(review.judgment(4) == Judgment::FINE);  // half of it isn't known
    score(review, game, 3, 0.42, "Nc6 Bc4 g6 Qf3 Nf6 Ne2 Bg7 d3");
    score(review, game, 2, 0.54, "Nf3 Nc6");
    score(review, game, 1, 0.46, "c5");
    score(review, game, 0, 0.52, "e4");
    CHECK(review.judgment(4) == Judgment::BLUNDER);    // 0.42 -> 1 is bad for Black
    CHECK(review.judgment(3) == Judgment::MISTAKE);    // 0.54 -> 0.42 is bad for White
    CHECK(review.judgment(2) == Judgment::INACCURACY); // 0.46 -> 0.54 is bad for Black
    CHECK(review.judgment(1) == Judgment::FINE);       // 0.52 -> 0.46, but it was the best move
    CHECK(review.judgment(0) == Judgment::FINE);
    CHECK(review.count(true, Judgment::MISTAKE) == 1); CHECK(review.count(false, Judgment::MISTAKE) == 0);
    CHECK(review.count(false, Judgment::BLUNDER) == 1); CHECK(review.count(false, Judgment::INACCURACY) == 1);

    // ---- Grades and accuracy ----
    // 1. e4 and 1... e5 are in the list of openings; 2. Qh5 too, but it's a mistake.
    CHECK(review.at(1).book && review.at(2).book && !review.at(4).book && !review.at(5).book);
    CHECK(review.grade(0) == Grade::NONE); CHECK(review.grade(1) == Grade::BOOK); CHECK(review.grade(2) == Grade::INACCURACY);
    CHECK(review.grade(3) == Grade::MISTAKE); CHECK(review.grade(4) == Grade::BLUNDER);
    CHECK(review.grade(5) == Grade::BEST);  // 3. Qxe5# was the engine's line
    CHECK(review.count(true, Grade::BOOK) == 1); CHECK(review.count(false, Grade::BLUNDER) == 1);
    CHECK(review.count(true, Grade::BEST) == 1); CHECK(review.count(true, Grade::GOOD) == 0);
    {
        // White lost nothing with 1 and 5, and 0.12 with 3: (100 + 100 + 58.0) / 3.
        const double white = review.accuracy(true).value_or(-1), black = review.accuracy(false).value_or(-1);
        CHECK(std::abs(white - 86.0) < 0.1);
        CHECK(black > 0 && black < white);  // an inaccuracy and a blunder
        CHECK(!Review(game).accuracy(true));  // no scores: nothing to say
        Review close(game);
        score(close, game, 3, 0.50, "Nc6");
        CHECK(close.grade(4) == Grade::NONE);       // 2... Ke7 isn't in the book, and its score is missing
        score(close, game, 4, 0.51);
        CHECK(close.grade(4) == Grade::EXCELLENT);  // lost only 0.01, but it wasn't the best
        score(close, game, 4, 0.54);
        CHECK(close.grade(4) == Grade::GOOD);       // 0.04: not yet an inaccuracy
    }

    // ---- Brilliant and great: the Opera game, Morphy 1858 ----
    {
        Game opera = read_pgn("1. e4 e5 2. Nf3 d6 3. d4 Bg4 4. dxe5 Bxf3 5. Qxf3 dxe5 6. Bc4 Nf6 7. Qb3 Qe7 8. Nc3 c6 9. Bg5 b5 "
                              "10. Nxb5 cxb5 11. Bxb5+ Nbd7 12. O-O-O Rd8 13. Rxd7 Rxd7 14. Rd1 Qe6 15. Bxd7+ Nxd7 16. Qb8+ Nxb8 17. Rd8# 1-0").game;
        Review r(opera);
        CHECK(r.size() == 34); CHECK(r.at(19).move == "10. Nxb5"); CHECK(r.at(31).move == "16. Qb8+");
        // The sacrifices: a knight for two pawns, a rook for a knight, the queen.
        CHECK(r.at(19).sacrifice); CHECK(r.at(25).sacrifice); CHECK(r.at(31).sacrifice);
        // Not sacrifices: a bishop for a knight, a check that takes a rook, and the mate.
        CHECK(!r.at(8).sacrifice); CHECK(!r.at(29).sacrifice); CHECK(!r.at(33).sacrifice); CHECK(!r.at(20).sacrifice);
        CHECK(r.at(9).recapture && r.at(26).recapture && r.at(20).recapture);  // 5. Qxf3, 13... Rxd7, 10... cxb5
        CHECK(!r.at(8).recapture && !r.at(19).recapture);  // 4... Bxf3 takes a knight for a pawn: not taking back
        CHECK(!r.at(10).recapture);  // 5... dxe5 takes a pawn for a bishop
        CHECK(r.at(22).escape && !r.at(21).escape); CHECK(r.at(33).mates && !r.at(31).mates);
        CHECK(r.at(1).choices == 20); CHECK(r.at(32).choices == 1);  // after 16. Qb8+ the knight must take

        const auto set = [&](int i, double points, const char* best, std::optional<double> second = std::nullopt, const char* text = "") {
            score(r, opera, i, points, best);
            PositionScore s = *r.at(i).score;
            s.secondPoints = second;
            s.text = text;
            r.set_score(i, s);
        };
        // 10. Nxb5 is the best move, White stays better: brilliant.
        set(18, 0.62, "Nxb5"); set(19, 0.62, "");
        CHECK(r.grade(19) == Grade::BRILLIANT);
        set(18, 0.62, "Bxb5"); set(19, 0.40, ""); CHECK(r.grade(19) == Grade::BLUNDER);  // a sacrifice that doesn't work
        set(18, 0.97, "Nxb5"); set(19, 0.97, ""); CHECK(r.grade(19) == Grade::BEST);  // White was winning anyway
        set(19, 1, "", std::nullopt, "#7"); CHECK(r.grade(19) == Grade::BRILLIANT);  // ... unless it mates
        set(18, 0.62, "Bxb5"); set(19, 0.61, ""); CHECK(r.grade(19) == Grade::BRILLIANT);  // nearly the best is enough
        set(19, 0.58, ""); CHECK(r.grade(19) == Grade::GOOD);           // not when it loses 0.04
        // 16. Qb8+ mates in 2 by giving up the queen.
        set(30, 1, "Qb8+", std::nullopt, "#2"); set(31, 1, "", std::nullopt, "#1");
        CHECK(r.grade(31) == Grade::BRILLIANT);

        // 7. Qb3 as the only good move: the second best gives away 0.12.
        set(12, 0.62, "Qb3", 0.50); set(13, 0.62, "");
        CHECK(r.grade(13) == Grade::GREAT);
        set(12, 0.62, "Qb3", 0.55); CHECK(r.grade(13) == Grade::BEST);  // the second best was nearly as good
        set(12, 0.62, "Qb3");       CHECK(r.grade(13) == Grade::BEST);  // nothing known about the second best
        set(12, 0.25, "Qb3", 0.10); set(13, 0.25, ""); CHECK(r.grade(13) == Grade::BEST);  // White is lost either way
        // For Black the same, the other way around: 8... c6, the second best is 0.13 worse for Black.
        set(15, 0.62, "c6", 0.75); set(16, 0.62, ""); CHECK(r.grade(16) == Grade::GREAT);
        // Taking back is no great move, even when everything else loses.
        set(8, 0.5, "Qxf3", 0.2); set(9, 0.5, ""); CHECK(r.grade(9) == Grade::BEST);

        // A closer look with one line keeps the second best, if the best move is the same.
        set(12, 0.62, "Qb3", 0.50);
        score(r, opera, 12, 0.63, "Qb3"); CHECK(r.at(12).score->secondPoints == 0.50);
        score(r, opera, 12, 0.63, "Nc3"); CHECK(!r.at(12).score->secondPoints);

        // Which positions need a look for the second-best move: where the
        // move played was the best, outside the book, with a choice.
        Review checks(opera);
        score(checks, opera, 0, 0.52, "e4");          // 1. e4 is in the book
        score(checks, opera, 12, 0.62, "Qb3");        // 7. Qb3 was the best
        score(checks, opera, 14, 0.62, "Bxf7+");      // 8. Nc3 wasn't
        score(checks, opera, 31, 0.0, "Nxb8");        // 16... Nxb8 was the only move
        CHECK(checks.take_only_move_checks() == std::vector<int>{ 12 });
        CHECK(checks.take_only_move_checks().empty());  // each only once

        // Into the game: !! and !.
        set(12, 0.62, "Qb3", 0.50); set(13, 0.62, "");
        set(18, 0.62, "Nxb5"); set(19, 0.62, "");
        annotate(opera, r);
        const std::string text = moves_of(opera);
        CHECK(text.find("7. Qb3 $1 ") != std::string::npos); CHECK(text.find("10. Nxb5 $3 ") != std::string::npos);
        CHECK(text.find("16. Qb8+ $3 ") != std::string::npos);
    }

    // ---- Where to look closer: around the moves that lose something ----
    {
        Review rounds = review;
        CHECK(rounds.take_doubtful() == (std::vector<int>{ 1, 2, 3, 4 }));  // moves 2, 3 and 4; move 1 was the best one
        CHECK(rounds.take_doubtful().empty());                               // each only once
        score(rounds, game, 0, 0.52, "d4");                                  // now move 1 wasn't the best any more
        CHECK(rounds.take_doubtful() == std::vector<int>{ 0 });
        Review lost(game);
        for (int i = 0; i < 5; ++i) score(lost, game, i, 0.5, i == 4 ? "a3" : "");
        score(lost, game, 5, 0);                                              // the game is over there
        CHECK(lost.take_doubtful() == std::vector<int>{ 4 });
        CHECK(Review(game).take_doubtful().empty());
    }

    // ---- Into the game: symbols, and better lines of at most 6 moves ----
    const std::string plain = moves_of(game);
    auto marks = annotate(game, review);
    CHECK(marks.size() == 3);
    const std::string annotated = "1. e4 e5 $6 (1... c5 2. Nf3) 2. Qh5 $2 (2. Nf3 Nc6) 2... Ke7 $4 (2... Nc6 3. Bc4 g6 4. Qf3 Nf6 5. Ne2) 3. Qxe5# 1-0 ";
    if (moves_of(game) != annotated) { std::printf("got %s\n", moves_of(game).c_str()); ++failures; }
    // Again: the old symbols out, the new ones in, and no line twice.
    for (const auto& [node, nag] : marks) game.remove_nag(node, nag);
    marks = annotate(game, review);
    CHECK(marks.size() == 3); CHECK(moves_of(game) == annotated);
    // A symbol that was there already stays. One about the position (14) is no judgment.
    Game judged = read_pgn("1. e4 e5 $14 2. Qh5 $1 Ke7 3. Qxe5#").game;
    Review again(judged);
    for (int i = 0; i < 6; ++i) again.set_score(i, *review.at(i).score);
    CHECK(annotate(judged, again).size() == 2); CHECK(moves_of(judged).starts_with("1. e4 e5 $14 $6 (1... c5) 2. Qh5 $1 (2. Nf3 Nc6) 2... Ke7 $4 ("));

    // ---- The game changes ----
    Review kept = review;
    kept.keep_common(game); CHECK(kept.size() == 6);  // variations and later moves don't matter
    game.remove(review.at(4).node);
    kept.keep_common(game); CHECK(kept.size() == 4); CHECK(kept.judgment(3) == Judgment::MISTAKE);
    kept.keep_common(Game()); CHECK(kept.size() == 1);

    // ---- Black moves first, and no moves at all ----
    Game black = read_pgn("[FEN \"4k3/8/8/8/8/8/8/4K2R b K - 0 7\"]\n\n7... Kd7 8. O-O *").game;
    const Review other(black);
    CHECK(other.size() == 3); CHECK(!other.at(1).whiteMoved && other.at(2).whiteMoved); CHECK(other.at(1).move == "7... Kd7");
    CHECK(Review(Game()).size() == 1); CHECK(Review().size() == 0); CHECK(Review().index_of(0) == -1);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
