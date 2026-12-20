#include "levels.h"

#include <algorithm>

// Found by letting each level play 160 games against the next one. The higher
// one gets 77 to 96 points out of 100, and the last step is smaller (73).
// Measured again after the search got its pruning: a depth now goes faster
// but less thoroughly, so levels 8 and 9 search deeper than before.
static constexpr Level LEVELS[] = {
    { "1 - Beginner",       1, 0,    250, 30, 2 },
    { "2 - Beginner",       1, 0,    140, 30, 2 },
    { "3 - Casual player",  2, 0,    120, 30, 4 },
    { "4 - Casual player",  2, 0,    70,  20, 4 },
    { "5 - Club player",    3, 0,    65,  20, 6 },
    { "6 - Club player",    3, 0,    35,  12, 6 },
    { "7 - Strong player",  4, 0,    30,  10, 8 },
    { "8 - Strong player",  6, 0,    18,  6,  10 },
    { "9 - Expert",         9, 0,    5,   3,  10 },
    { "10 - Full strength", 0, 3000, 0,   1,  10 },
};

std::span<const Level> levels() { return LEVELS; }

int choose(const std::vector<int>& scores, int mistake, std::mt19937& random) {
    // Small mistakes are common and big ones rare: a bell curve.
    std::normal_distribution<double> bell(0, std::max(1, mistake));
    int best = 0;
    double bestScore = -1e9;
    for (int i = 0; i < int(scores.size()); ++i) {
        const double score = scores[i] + (mistake > 0 ? bell(random) : 0);
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}
