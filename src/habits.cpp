#include "habits.h"

#include <algorithm>
#include <cmath>

#include "notation.h"

namespace {
bool has(const std::vector<Motif>& motifs, Motif m) { return std::find(motifs.begin(), motifs.end(), m) != motifs.end(); }
}  // namespace

MistakeKind kind_of(const StudiedMistake& m) {
    // Both sides had something: what counts is where most of the points went.
    // What the opponent had only just given away was a missed chance.
    const bool chance = m.gift >= m.lost / 2;
    const bool missed = m.missed && (!m.allowed || chance), allowed = m.allowed && !missed;
    if (allowed) {
        if (m.wasThreat) return MistakeKind::THREAT;
        if (m.allowedMate) return MistakeKind::ALLOWS_MATE;
        return has(m.allowedBy, Motif::HANGING_PIECE) ? MistakeKind::HANGING : MistakeKind::ALLOWS_TACTIC;
    }
    if (missed) return m.missedMate ? MistakeKind::MISSES_MATE : MistakeKind::MISSES_WIN;
    if (m.leaves) return MistakeKind::MISSES_WIN;
    if (m.loses) {
        if (!m.cause) return MistakeKind::LOSES;
        switch (*m.cause) {
            case LossCause::IGNORED: case LossCause::STILL_LOST: return MistakeKind::THREAT;
            case LossCause::TOOK_GUARDED: case LossCause::CAN_BE_TAKEN: case LossCause::NOT_SAFE: return MistakeKind::HANGING;
            default: return MistakeKind::UNDOES;
        }
    }
    return m.urgent ? MistakeKind::SLOW : MistakeKind::OTHER;
}

const char* kind_name(MistakeKind kind) {
    constexpr const char* NAMES[] = {"hanging", "threat", "undoes", "allows tactic", "allows mate", "loses", "misses mate", "misses win", "slow", "other"};
    return NAMES[int(kind)];
}

namespace {

std::string count_text(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string decimal(double x) {
    const int tenths = int(x * 10 + 0.5);
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

struct KindText { const char* title; const char* advice; };
constexpr KindText KIND_TEXTS[MISTAKE_KINDS] = {
    {"Putting pieces where they can be taken", "Before you let go of a piece, look at every enemy piece that could take it on its new square."},
    {"Not seeing what the opponent threatens", "After every move of your opponent, first ask: what would they do now if I passed?"},
    {"Moving a piece that had a job", "Before you move a piece, ask what it protects or blocks where it stands."},
    {"Allowing tactics", "Before you move, look for your opponent's checks and captures in the new position, and for one move that attacks two things."},
    {"Allowing checkmate", "When your king has few squares, look at every check your opponent would have after your move."},
    {"Losing material a few moves later", "When pieces can take each other, count it through to the end: who takes last, and what is left without protection?"},
    {"Missing checkmate", "When the enemy king has few squares, look at every check, also at those that give something up."},
    {"Missing chances to win something", "After every move of your opponent, look at all captures and checks you have before anything else."},
    {"Slow moves when something is urgent", "When pieces are close to each other, look for checks, captures and threats before quiet moves."},
    {"", ""},
};
constexpr KindText PART_TEXTS[] = {
    {"", ""},
    {"Overlooking what your opponent can take", "Before every move, two questions: what does my opponent threaten now, and what could they take after my move?"},
    {"Mistakes in the first 10 moves", "Look at the examples: which openings are they from? Learn the first moves of those, and why they are played."},
    {"Mistakes in endgames", "With few pieces left, slow down: every move counts more. Practise simple endgames with kings, pawns and rooks."},
};
constexpr int SHOWN = 3;    // kinds that are worth working on
constexpr int ENOUGH = 20;  // games

// Players with more mistakes also have more of every kind, so what is compared
// is how the mistakes are spread. `share` is what is usual: for OVERLOOKS, its
// part of all mistakes; for a part of the game, how many mistakes a move there
// has, compared with the player's other moves. `alike` says how similar players
// are: the higher, the more it takes before one is called different. (The number
// of mistakes is taken to be Poisson, and the players' own rates gamma, with
// this shape.) Measured with study_games on 60 players, 40 games each.
//
// Much isn't compared, because it came back in a player's other games no more
// often than by chance: the other kinds, moves after the 30th, being ahead or
// behind, which piece was moved. There a high number is luck.
struct Usual { double share, alike; };
constexpr Usual usual_of(Habit::What w) {
    return w == Habit::OVERLOOKS ? Usual{0.19, 24} : w == Habit::OPENING ? Usual{0.65, 6} : Usual{0.61, 16};
}
constexpr double SURE = 0.8, CLEARLY = 1.1;  // so sure that it's so many times the usual
constexpr int AT_LEAST = 4;                  // mistakes

// Which kinds cost the most is nearly the same for all players: this part of the
// points that mistakes cost. After 20 games that says more about a player's
// other games than those 20 games do! So the order counts these as if the player
// had lost BLEND more points in the usual way; that's about 40 games. Whoever
// has studied more games than that sees mostly their own order.
constexpr double COST_SHARE[MISTAKE_KINDS] = {0.085, 0.170, 0.017, 0.074, 0.021, 0.254, 0.018, 0.232, 0.130, 0};
constexpr double BLEND = 32;

// How likely it is that the player's own rate is above CLEARLY x the usual one,
// after seeing `times` where `usual` were expected.
double how_sure(int times, double usual, double alike) {
    const double shape = alike + times, x = CLEARLY * (alike + usual);
    double term = 1 / shape, sum = term;  // the incomplete gamma function, as a series
    for (int i = 1; term > 1e-12 * sum; ++i) sum += term *= x / (shape + i);
    return 1 - std::min(1.0, sum * std::exp(shape * std::log(x) - x - std::lgamma(shape)));
}

bool overlooked(MistakeKind k) { return k == MistakeKind::HANGING || k == MistakeKind::THREAT; }
bool in_part(Habit::What what, int ply, const Board& b) {
    switch (what) {
        case Habit::OPENING: return ply < 20;
        case Habit::ENDGAME: return b.game_phase() <= 8;  // of 24
        default: return false;
    }
}

}  // namespace

namespace {
constexpr int PARTS = Habit::ENDGAME + 1;
// Everything, whether it's a habit or not.
struct Counts {
    std::vector<Habit> kinds = std::vector<Habit>(MISTAKE_KINDS), parts = std::vector<Habit>(PARTS);
    int mistakes = 0, moves = 0, movesIn[PARTS] = {};
    double usual(Habit::What w) const {
        if (w == Habit::OVERLOOKS) return mistakes * usual_of(w).share;
        return moves ? movesIn[w] * usual_of(w).share * mistakes / moves : 0;
    }
};
Counts count(const std::vector<StudiedGame>& games) {
    Counts c;
    const auto add = [&](Habit& h, int g, int m) {
        ++h.times;
        if (h.where.empty() || h.where.back().first != g) ++h.games;
        h.lost += games[g].mistakes[m].lost;
        h.where.push_back({g, m});
    };
    for (int g = 0; g < int(games.size()); ++g) {
        const StudiedGame& game = games[g];
        Board b = game.start;
        std::size_t m = 0;
        for (int ply = 0; ply < int(game.moves.size()); ++ply) {
            const bool mistake = m < game.mistakes.size() && game.mistakes[m].ply == ply;
            if (game.by_player(ply)) {
                ++c.moves;
                for (int w = Habit::OPENING; w < PARTS; ++w)
                    if (in_part(Habit::What(w), ply, b)) {
                        ++c.movesIn[w];
                        if (mistake) add(c.parts[w], g, int(m));
                    }
            }
            if (mistake) {
                ++c.mistakes;
                const MistakeKind kind = kind_of(game.mistakes[m]);
                add(c.kinds[int(kind)], g, int(m));
                if (overlooked(kind)) add(c.parts[Habit::OVERLOOKS], g, int(m));
                ++m;
            }
            b.make_move(game.moves[ply]);
        }
    }
    return c;
}
}  // namespace

std::vector<Habit> find_habits(const std::vector<StudiedGame>& games) {
    Counts c = count(games);
    std::vector<Habit> found;
    const auto worst_first = [&](Habit& h) {
        std::stable_sort(h.where.begin(), h.where.end(), [&](const auto& a, const auto& b) {
            return games[a.first].mistakes[a.second].lost > games[b.first].mistakes[b.second].lost;
        });
    };
    for (int k = 0; k < MISTAKE_KINDS; ++k) {
        Habit& h = c.kinds[k];
        h.kind = MistakeKind(k);
        if (h.kind == MistakeKind::OTHER || h.games < 2) continue;  // once isn't a habit
        worst_first(h);
        found.push_back(h);
    }
    const auto blended = [](const Habit& h) { return h.lost + BLEND * COST_SHARE[int(h.kind)]; };
    std::stable_sort(found.begin(), found.end(), [&](const Habit& a, const Habit& b) { return blended(a) > blended(b); });
    for (const Habit::What what : {Habit::OVERLOOKS, Habit::OPENING, Habit::ENDGAME}) {
        Habit& h = c.parts[what];
        h.what = what;
        h.usual = c.usual(what);
        h.more = h.times >= AT_LEAST && h.games >= 2 && how_sure(h.times, h.usual, usual_of(what).alike) >= SURE;
        if (!h.more) continue;
        worst_first(h);
        found.push_back(h);
    }
    return found;
}

std::pair<int, double> count_again(const Habit& habit, const std::vector<StudiedGame>& games) {
    const Counts c = count(games);
    if (habit.what == Habit::KIND) return {c.kinds[int(habit.kind)].times, 0};
    return {c.parts[habit.what].times, c.usual(habit.what)};
}

const char* habit_name(const Habit& habit) {
    constexpr const char* NAMES[] = {"", "overlooks", "opening", "endgame"};
    return habit.what == Habit::KIND ? kind_name(habit.kind) : NAMES[habit.what];
}

HabitReport habit_report(const std::vector<StudiedGame>& games) {
    HabitReport report;
    if (games.empty()) {
        report.headline = "Study some games, and here it says which kinds of mistakes keep coming back.";
        return report;
    }
    int all = 0;
    for (const StudiedGame& g : games) all += int(g.mistakes.size());
    report.headline = count_text(all, "mistake", "mistakes") + " in " + count_text(int(games.size()), "game", "games");
    const std::vector<Habit> habits = find_habits(games);
    const auto add_card = [&](const Habit& h, const char* heading) {
        HabitReport::Card card;
        card.heading = heading;
        const KindText& text = h.what == Habit::KIND ? KIND_TEXTS[int(h.kind)] : PART_TEXTS[h.what];
        card.title = text.title;
        card.rows.push_back({"Often", count_text(h.times, "time", "times") + " in " + count_text(h.games, "game", "games")});
        if (h.more) card.rows.push_back({"Usual", "about " + std::to_string(std::max(1, int(h.usual + 0.5))) + ", for players with as many mistakes"});
        card.rows.push_back({"Cost", decimal(10 * h.lost / double(games.size())) + " points in 10 games"});
        card.rows.push_back({"Try", text.advice});
        for (std::size_t i = 0; i < h.where.size() && i < 3; ++i) {
            const auto [g, m] = h.where[i];
            const StudiedMistake& mistake = games[g].mistakes[m];
            card.examples.push_back({g, mistake.ply + 1, line_to_san(games[g].board_at(mistake.ply), {games[g].moves[mistake.ply]}) +
                                     " against " + games[g].opponent() + ": " + mistake.text});
        }
        report.cards.push_back(card);
    };
    // First what sets this player apart, then what costs points for everybody.
    for (const Habit& h : habits) if (h.more) add_card(h, report.cards.empty() ? "More than other players" : "");
    const bool compared = !report.cards.empty();
    const bool overlooks = std::any_of(habits.begin(), habits.end(), [](const Habit& h) { return h.what == Habit::OVERLOOKS; });
    int shown = 0;
    for (const Habit& h : habits)
        if (h.what == Habit::KIND && !(overlooks && overlooked(h.kind)) && shown < SHOWN) add_card(h, shown++ ? "" : "Worth working on");
    if (report.cards.empty()) report.note = "No kind of mistake came up in more than one game.";
    else if (int(games.size()) < ENOUGH) report.note = "This is from few games, so part of it is chance. It gets more reliable with " + std::to_string(ENOUGH) + " games or more.";
    if (compared) report.note += std::string(report.note.empty() ? "" : " ") + "The other players are 60 people of all strengths, in slower online games.";
    else if (!report.cards.empty()) report.note += std::string(report.note.empty() ? "" : " ") + "Nothing here is clearly more than with other players.";
    return report;
}
