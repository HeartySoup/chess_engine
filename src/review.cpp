#include "review.h"

#include <algorithm>
#include <cmath>

#include "movegen.h"
#include "notation.h"
#include "openings.h"
#include "search.h"

// How much of the better line goes into the game, counting both sides' moves.
// Enough to see the idea. The end of an engine's line is mostly guesswork.
static constexpr std::size_t BETTER_LINE = 6;

// This is the tuner's formula, with the K it found in our own games
// (tools/tune.cpp). It says more than the score itself: the step from 0 to +2
// decides most games, the step from +8 to +10 changes nothing.
double points_for_score(int centipawns) {
    constexpr double K = 0.794;
    return 1.0 / (1.0 + std::pow(10.0, -K * centipawns / 400.0));
}

Judgment judge(double pointsLost) {
    // In an even game, half a pawn is about 0.06 points, a whole one 0.11 and
    // two are 0.21. (There is no official rule: every website has its own.)
    if (pointsLost >= 0.20) return Judgment::BLUNDER;
    if (pointsLost >= 0.10) return Judgment::MISTAKE;
    if (pointsLost >= 0.05) return Judgment::INACCURACY;
    return Judgment::FINE;
}

// What a piece is worth here, in centipawns, as the search's SEE counts it.
static int worth(PieceType type) {
    constexpr int VALUES[] = { 100, 300, 300, 500, 900, 0 };
    return VALUES[type];
}

// What the opponent can win with one capture now, as SEE counts it, and which
// piece that takes. `after` is the position after a move, the opponent to move.
struct Risk {
    int gain = 0;          // centipawns
    PieceType piece = PAWN;
};
static Risk risk(const Board& after) {
    MoveList replies;
    generate_legal_moves(after, replies);
    Risk most;
    for (Move reply : replies) {
        if (!reply.is_capture() || reply.flag() == EP_CAPTURE) continue;
        // SEE only answers "at least this much?". Pieces are worth whole
        // hundreds, so asking in steps of 100 finds the exact amount.
        int gain = 0;
        while (gain < 1000 && see_at_least(after, reply, gain + 100)) gain += 100;
        if (gain > most.gain) most = { gain, type_of(after.piece_on(reply.to())) };
    }
    return most;
}

// How much `move` gives away: what the opponent can win next, less what the
// move took itself. A fair trade gives away nothing.
static int given_away(Board& board, Move move) {
    const int took = move.flag() == EP_CAPTURE ? worth(PAWN) : move.is_capture() ? worth(type_of(board.piece_on(move.to()))) : 0;
    board.make_move(move);
    const int away = risk(board).gain - took;
    board.undo_move();
    return away;
}

// Is `move` a sacrifice? It gives away a knight or more (at least a pawn's
// worth, counting what it took), while another move would have given away at
// least a pawn less. That leaves out a fork: there every move loses something.
static bool is_sacrifice(Board& board, Move move, const MoveList& legal) {
    board.make_move(move);
    const Risk after = risk(board);
    board.undo_move();
    const int away = given_away(board, move);
    if (after.piece == PAWN || away < 100) return false;
    for (Move other : legal)
        if (other != move && given_away(board, other) <= away - 100) return true;
    return false;
}

ReviewedPosition describe_move(Board& board, Move move, bool bookSoFar) {
    ReviewedPosition position;
    position.played = move;
    position.move = line_to_san(board, { move });
    position.whiteMoved = board.side_to_move() == WHITE;
    MoveList legal;
    generate_legal_moves(board, legal);
    position.choices = int(legal.size());
    position.sacrifice = is_sacrifice(board, move, legal);
    // Taking back what the opponent just took: on the same square, or
    // a piece of the same worth somewhere else.
    if (move.is_capture() && board.moves_made() > 0 && board.last_move().is_capture()) {
        const Move last = board.last_move();
        board.undo_move();
        const int lost = last.flag() == EP_CAPTURE ? worth(PAWN) : worth(type_of(board.piece_on(last.to())));
        board.make_move(last);
        const int took = move.flag() == EP_CAPTURE ? worth(PAWN) : worth(type_of(board.piece_on(move.to())));
        position.recapture = last.to() == move.to() || took == lost;
    }
    position.escape = board.in_check();
    board.make_move(move);
    position.mates = board.in_check() && final_result(board).has_value();
    position.book = bookSoFar && !opening_at(board).empty();
    return position;
}

Review::Review(const Game& game) {
    Board board = game.start();
    bool inBook = true;  // so far every move was in the list of openings
    for (int node : game.line_through(Game::ROOT)) {
        ReviewedPosition position;
        if (node != Game::ROOT) {
            position = describe_move(board, game.node(node).move, inBook);
            inBook = position.book;
        }
        position.node = node;
        positions.push_back(position);
    }
}

int Review::index_of(int node) const {
    const auto it = std::find_if(positions.begin(), positions.end(), [&](const ReviewedPosition& p) { return p.node == node; });
    return it == positions.end() ? -1 : int(it - positions.begin());
}

double lost_points(const ReviewedPosition& before, const ReviewedPosition& move) {
    if (!before.score || !move.score) return 0;
    // The engine would have played it too. If it looks worse now, that's only
    // because the engine sees one move further than before.
    const std::vector<Move>& best = before.score->best;
    if (!best.empty() && best[0] == move.played) return 0;
    const double was = before.score->points, is = move.score->points;
    return move.whiteMoved ? was - is : is - was;
}

double Review::points_lost(int i) const { return i >= 1 ? lost_points(positions[i - 1], positions[i]) : 0; }

void Review::set_score(int i, PositionScore score) {
    const std::optional<PositionScore>& old = positions[i].score;
    if (!score.secondPoints && old && old->secondPoints && !score.best.empty() && !old->best.empty() && score.best[0] == old->best[0])
        score.secondPoints = old->secondPoints;
    positions[i].score = std::move(score);
}

std::vector<int> Review::take_only_move_checks() {
    std::vector<int> checks;
    for (int i = 1; i < size(); ++i) {
        ReviewedPosition& before = positions[i - 1];
        if (!before.score || before.lookedForSecond || positions[i].book || positions[i].choices < 2) continue;
        if (before.score->best.empty() || before.score->best[0] != positions[i].played) continue;
        before.lookedForSecond = true;
        checks.push_back(i - 1);
    }
    return checks;
}

std::vector<int> Review::take_doubtful() {
    // Less than an inaccuracy: a quick look is a little off now and then.
    constexpr double DOUBT = 0.03;
    std::vector<int> doubtful;
    const auto take = [&](int i) {
        ReviewedPosition& position = positions[i];
        if (position.lookedCloser || position.score->best.empty()) return;  // the game is over there: no doubt
        position.lookedCloser = true;
        doubtful.push_back(i);
    };
    for (int i = 1; i < size(); ++i) {
        if (points_lost(i) < DOUBT) continue;
        take(i - 1);
        take(i);
    }
    return doubtful;
}

int Review::count(bool white, Judgment wanted) const {
    int n = 0;
    for (int i = 1; i < size(); ++i) n += positions[i].whiteMoved == white && judgment(i) == wanted;
    return n;
}

Grade Review::grade(int i) const {
    if (i < 1) return Grade::NONE;  // the start: no move
    return grade_move(positions[i - 1], positions[i]);
}

Grade grade_move(const ReviewedPosition& previous, const ReviewedPosition& move) {
    const double lost = lost_points(previous, move);
    switch (judge(lost)) {
    case Judgment::BLUNDER: return Grade::BLUNDER;
    case Judgment::MISTAKE: return Grade::MISTAKE;
    case Judgment::INACCURACY: return Grade::INACCURACY;
    case Judgment::FINE: break;
    }
    if (move.book) return Grade::BOOK;  // known without the engine
    if (!previous.score || !move.score) return Grade::NONE;
    const PositionScore &before = *previous.score, &after = *move.score;
    const bool isBest = !before.best.empty() && before.best[0] == move.played;
    // Points from the view of the player who moved.
    const auto mine = [&](double whitePoints) { return move.whiteMoved ? whitePoints : 1 - whitePoints; };

    // Brilliant: a sacrifice that is (nearly) the best move, by someone who
    // doesn't lose with it, and who wasn't winning easily anyway. Unless the
    // sacrifice leads to checkmate: that's always worth seeing.
    const bool mates = !after.text.empty() && after.text[0] == '#' && (after.text[1] == '-') != move.whiteMoved;
    if (move.sacrifice && (isBest || lost <= 0.02) && mine(after.points) >= 0.45 && (mine(before.points) < 0.95 || mates))
        return Grade::BRILLIANT;
    // Great: the only good move. But some only moves are plain to see: taking
    // back what was just taken, getting out of check, and checkmate.
    // And it must matter: no praise for the only way to lose slowly.
    const bool plain = move.recapture || move.escape || move.mates;
    if (isBest && before.secondPoints && !plain && mine(after.points) >= 0.30 && mine(before.points) - mine(*before.secondPoints) >= 0.10)
        return Grade::GREAT;
    if (isBest) return Grade::BEST;
    return lost <= 0.02 ? Grade::EXCELLENT : Grade::GOOD;
}

int Review::count(bool white, Grade wanted) const {
    int n = 0;
    for (int i = 1; i < size(); ++i) n += positions[i].whiteMoved == white && grade(i) == wanted;
    return n;
}

std::optional<double> Review::accuracy(bool white) const {
    // The formula is Lichess's: a move that loses 5% of the points (an
    // inaccuracy) is worth 80, one that loses 20% (a blunder) about 40.
    double sum = 0;
    int moves = 0;
    for (int i = 1; i < size(); ++i) {
        if (positions[i].whiteMoved != white || !known(i)) continue;
        const double lost = std::max(0.0, points_lost(i)) * 100;
        sum += std::clamp(103.1668 * std::exp(-0.04354 * lost) - 3.1669, 0.0, 100.0);
        ++moves;
    }
    if (moves == 0) return std::nullopt;
    return sum / moves;
}

void Review::keep_common(const Game& game) {
    const std::vector<int> line = game.line_through(Game::ROOT);
    std::size_t same = 0;
    while (same < positions.size() && same < line.size() && positions[same].node == line[same]) ++same;
    positions.resize(same);
}

std::vector<std::pair<int, int>> annotate(Game& game, const Review& review) {
    std::vector<std::pair<int, int>> added;
    for (int i = 1; i < review.size(); ++i) {
        const Grade grade = review.grade(i);
        const Judgment judgment = review.judgment(i);
        // PGN's numbers for these symbols. 1 to 6 all say how good a move is.
        const int nag = grade == Grade::BRILLIANT ? 3 : grade == Grade::GREAT ? 1 : judgment == Judgment::BLUNDER ? 4
                      : judgment == Judgment::MISTAKE ? 2 : judgment == Judgment::INACCURACY ? 6 : 0;
        if (nag == 0) continue;
        const int node = review.at(i).node;
        const std::vector<int>& nags = game.node(node).nags;
        if (std::none_of(nags.begin(), nags.end(), [](int n) { return n >= 1 && n <= 6; })) {
            game.add_nag(node, nag);
            added.push_back({ node, nag });
        }
        if (judgment == Judgment::FINE) continue;  // only a bad move needs a better line

        // The better line starts where the bad move was played. If the game
        // has some of these moves already, add_move just follows them.
        const std::vector<Move>& best = review.at(i - 1).score->best;
        int at = review.at(i - 1).node;
        for (std::size_t k = 0; k < std::min(best.size(), BETTER_LINE); ++k) at = game.add_move(at, best[k]);
    }
    return added;
}
