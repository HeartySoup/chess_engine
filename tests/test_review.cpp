// Tests for the rules of a review (review.h), with scores made up by hand
// instead of an engine. Prints "all checks passed", or each check that failed.

#include <cmath>
#include <cstdio>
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
