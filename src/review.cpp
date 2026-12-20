#include "review.h"

#include <algorithm>

#include "notation.h"

// How much of the better line goes into the game, counting both sides' moves.
// Enough to see the idea. The end of an engine's line is mostly guesswork.
static constexpr std::size_t BETTER_LINE = 6;

Judgment judge(double pointsLost) {
    // In an even game, half a pawn is about 0.06 points, a whole one 0.11 and
    // two are 0.21. (There is no official rule: every website has its own.)
    if (pointsLost >= 0.20) return Judgment::BLUNDER;
    if (pointsLost >= 0.10) return Judgment::MISTAKE;
    if (pointsLost >= 0.05) return Judgment::INACCURACY;
    return Judgment::FINE;
}

Review::Review(const Game& game) {
    Board board = game.start();
    for (int node : game.line_through(Game::ROOT)) {
        ReviewedPosition position;
        position.node = node;
        if (node != Game::ROOT) {
            const Move move = game.node(node).move;
            position.played = move;
            position.move = line_to_san(board, { move });
            position.whiteMoved = board.side_to_move() == WHITE;
            board.make_move(move);
        }
        positions.push_back(position);
    }
}

int Review::index_of(int node) const {
    const auto it = std::find_if(positions.begin(), positions.end(), [&](const ReviewedPosition& p) { return p.node == node; });
    return it == positions.end() ? -1 : int(it - positions.begin());
}

double Review::points_lost(int i) const {
    if (i < 1 || !positions[i - 1].score || !positions[i].score) return 0;
    // The engine would have played it too. If it looks worse now, that's only
    // because the engine sees one move further than before.
    const std::vector<Move>& best = positions[i - 1].score->best;
    if (!best.empty() && best[0] == positions[i].played) return 0;
    const double before = positions[i - 1].score->points, after = positions[i].score->points;
    return positions[i].whiteMoved ? before - after : after - before;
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

void Review::keep_common(const Game& game) {
    const std::vector<int> line = game.line_through(Game::ROOT);
    std::size_t same = 0;
    while (same < positions.size() && same < line.size() && positions[same].node == line[same]) ++same;
    positions.resize(same);
}

std::vector<std::pair<int, int>> annotate(Game& game, const Review& review) {
    std::vector<std::pair<int, int>> added;
    for (int i = 1; i < review.size(); ++i) {
        const Judgment judgment = review.judgment(i);
        if (judgment == Judgment::FINE) continue;
        const int node = review.at(i).node;

        // PGN's numbers for these symbols. 1 to 6 all say how good a move is.
        const int nag = judgment == Judgment::BLUNDER ? 4 : judgment == Judgment::MISTAKE ? 2 : 6;
        const std::vector<int>& nags = game.node(node).nags;
        if (std::none_of(nags.begin(), nags.end(), [](int n) { return n >= 1 && n <= 6; })) {
            game.add_nag(node, nag);
            added.push_back({ node, nag });
        }

        // The better line starts where the bad move was played. If the game
        // has some of these moves already, add_move just follows them.
        const std::vector<Move>& best = review.at(i - 1).score->best;
        int at = review.at(i - 1).node;
        for (std::size_t k = 0; k < std::min(best.size(), BETTER_LINE); ++k) at = game.add_move(at, best[k]);
    }
    return added;
}
