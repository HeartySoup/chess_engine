// Measures the game plan's ideas (src/plan.h) against what stronger play did
// from the same positions: reads the file plan_lines wrote.
//
//   plan_check [FILE] [--show IDEA hit|miss [COUNT]]
//   plan_check FILE --suite [odd|even] [--missed THEME]   for the Strategic Test Suite: how often the plan talks
//                                   about the suite's theme, there and in the other themes
//   plan_check [FILE] --told        what the plan would tell: how often it's right, and has a reason (reasons.h)
//   plan_check [FILE] --causes      is an idea right more often when more causes point to it?
//   plan_check [FILE] --cards N     the ideas of every Nth position as the app's cards, to read
//   plan_check [FILE] --features    one line per idea found, to fit choose_ideas' numbers with
//   plan_check [FILE] --weak        one line per hole and weak pawn on the board, to fit weaknesses' numbers with
//
// For each kind of idea and each place it was found in:
//   claimed   how often the line shows it
//   true      ... and how often the reference play did the same, with the
//             same file, square or pawn
//   by luck   how often the reference has an idea of this kind anyway

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "notation.h"
#include "plan.h"
#include "reasons.h"
#include "squares.h"

namespace {

struct Case {
    std::string id;
    Board start;
    std::vector<PlanLine> expected, played;
    std::vector<std::vector<Move>> again;  // the best move played out twice more
    std::vector<Move> reference;  // for the suite: its best move, played out
};

std::vector<Case> read(const std::string& file) {
    std::vector<Case> cases;
    std::ifstream in(file);
    std::string text;
    while (std::getline(in, text)) {
        std::istringstream words(text);
        std::string what;
        words >> what;
        if (what == "P") {
            Case c;
            words >> c.id;
            std::string fen;
            std::getline(words, fen);
            if (!c.start.set_fen(fen.substr(1))) { std::printf("bad position %s\n", fen.c_str()); std::exit(1); }
            cases.push_back(std::move(c));
            continue;
        }
        std::string kind, score, uci;
        words >> kind >> score;
        PlanLine line;
        if (score[0] == '#') line.score.mateIn = std::atoi(score.c_str() + 1);
        else line.score.cp = std::atoi(score.c_str());
        Board b = cases.back().start;
        while (words >> uci) {
            line.moves.push_back(parse_uci(b, uci));
            b.make_move(line.moves.back());
        }
        if (kind == "pv") cases.back().expected.push_back(line);
        else if (kind == "play") cases.back().played.push_back(line);
        else if (kind == "again") cases.back().again.push_back(line.moves);
        else cases.back().reference = line.moves;
    }
    // The file may still be being written: only whole cases count.
    std::erase_if(cases, [](const Case& c) { return c.reference.empty() || c.played.empty(); });
    return cases;
}

bool among(const std::vector<Idea>& ideas, const Idea& idea) {
    for (const Idea& i : ideas) if (same_idea(i, idea)) return true;
    return false;
}

// The ideas the plan would tell, as the app makes it.
std::vector<Idea> told_ideas(const Case& c, double from) {
    PlanLines lines;
    lines.expected = c.expected;
    lines.played = {c.played[0].moves};
    lines.played.insert(lines.played.end(), c.again.begin(), c.again.end());
    for (std::size_t i = 1; i < c.played.size(); ++i)
        if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2) lines.others.push_back(c.played[i].moves);
    std::vector<Idea> ideas = choose_ideas(c.start, lines);
    std::erase_if(ideas, [&](const Idea& i) { return i.weight < from; });
    return ideas;
}

// The suite's themes that the plan has ideas for.
struct Theme { const char* name; std::vector<IdeaKind> ideas; };
const std::vector<Theme> THEMES = {
    {"Undermine", {IdeaKind::PAWN_BREAK}},
    {"Open_Files_and_Diagonals", {IdeaKind::OPEN_FILE, IdeaKind::DIAGONAL}},
    {"Knight_Outposts", {IdeaKind::OUTPOST, IdeaKind::WEAK_SQUARE, IdeaKind::KNIGHT_CENTER}},
    {"Square_Vacancy", {IdeaKind::OUTPOST, IdeaKind::WEAK_SQUARE, IdeaKind::INVADE, IdeaKind::SEVENTH_RANK}},
    {"Bishop_vs_Knight", {IdeaKind::BISHOP_PAIR}},
    {"Offer_of_Simplification", {IdeaKind::TRADE_QUEENS, IdeaKind::TRADE_PIECES}},
    {"Simplification", {IdeaKind::TRADE_QUEENS, IdeaKind::TRADE_PIECES}},
    {"AKPC", {IdeaKind::WING_PAWNS, IdeaKind::PAWN_STORM, IdeaKind::PAWN_BREAK}},  // the f-, g- and h-pawns advance
    {"Advancement_of_a/b/c_pawns", {IdeaKind::WING_PAWNS, IdeaKind::PAWN_BREAK, IdeaKind::PUSH_PASSED, IdeaKind::MAKE_PASSED}},
    {"King_Activity", {IdeaKind::ACTIVE_KING}},
    {"Center_Control", {IdeaKind::CENTER, IdeaKind::PAWN_BREAK, IdeaKind::KNIGHT_CENTER}},
    {"Pawn_Play_in_the_Center", {IdeaKind::CENTER, IdeaKind::PAWN_BREAK}},
    {"7th_Rank", {IdeaKind::SEVENTH_RANK}},
};

// Positions of a theme whose best move doesn't show its idea.
void show_missed(const std::vector<Case>& cases, const std::string& theme) {
    for (const Theme& t : THEMES) {
        if (theme != t.name) continue;
        for (const Case& c : cases) {
            if (c.id.rfind(t.name, 0) != 0) continue;
            const std::vector<Idea> ideas = find_ideas(c.start, to_quiet_end(c.start, c.reference));
            if (std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return std::find(t.ideas.begin(), t.ideas.end(), i.kind) != t.ideas.end(); })) continue;
            std::printf("%s  %s\n  %s\n ", c.id.c_str(), c.start.fen().c_str(), line_to_san(c.start, c.reference).c_str());
            for (const Idea& i : ideas) std::printf(" [%s]", i.text.c_str());
            std::printf("\n");
        }
    }
}

void check_suite(const std::vector<Case>& cases) {
    std::printf("%zu positions. How often a theme's ideas are there: in its own positions, and in all the others\n\n", cases.size());
    std::printf("%-28s %5s %6s | %17s | %17s | %17s\n", "theme", "found", "", "in the best move's", "the plan tells", "... if it found");
    std::printf("%-28s %5s %6s | %17s | %17s | %17s\n", "", "best", "number", "play-out", "it", "the best move");
    for (const Theme& t : THEMES) {
        int number[2] = {}, best[2] = {}, inBest[2] = {}, inPlan[2] = {}, inPlanFound[2] = {};
        for (const Case& c : cases) {
            const int other = c.id.rfind(t.name, 0) != 0;
            const bool found = c.played[0].moves[0] == c.reference[0];
            auto about = [&](const std::vector<Idea>& ideas) {
                for (const Idea& i : ideas) for (IdeaKind k : t.ideas) if (i.kind == k) return true;
                return false;
            };
            const bool told = about(told_ideas(c, IDEA_POSSIBLE));
            ++number[other];
            best[other] += found;
            inBest[other] += about(find_ideas(c.start, to_quiet_end(c.start, c.reference)));
            inPlan[other] += told;
            inPlanFound[other] += told && found;
        }
        auto percent = [](int a, int b) { return b ? 100.0 * a / b : 0.0; };
        std::printf("%-28s %4.0f%% %6d", t.name, percent(best[0], number[0]), number[0]);
        std::printf(" | %5.0f%% %9.0f%%", percent(inBest[0], number[0]), percent(inBest[1], number[1]));
        std::printf(" | %5.0f%% %9.0f%%", percent(inPlan[0], number[0]), percent(inPlan[1], number[1]));
        std::printf(" | %5.0f%% %9.0f%%\n", percent(inPlanFound[0], best[0]), percent(inPlanFound[1], best[1]));
    }
}

std::vector<Board> replay(const Board& b, const std::vector<Move>& line) {
    std::vector<Board> at = {b};
    for (Move m : to_quiet_end(b, line)) { at.push_back(at.back()); at.back().make_move(m); }
    return at;
}

// Each hole and weak pawn on the board, in which lines the other side goes
// for it, and whether it does so in the reference play.
void list_weaknesses(const std::vector<Case>& cases) {
    std::printf("position\tpawn\tused\texpected\tplayed\tthere\tminor\tguards\toutpost\tturn\n");
    for (std::size_t n = 0; n < cases.size(); ++n) {
        const Case& c = cases[n];
        const Board& b = c.start;
        const std::vector<Board> reference = replay(b, c.reference), first = replay(b, c.expected[0].moves);
        std::vector<std::vector<Board>> plays = {replay(b, c.played[0].moves)};
        for (const auto& moves : c.again) plays.push_back(replay(b, moves));
        for (Color us : {WHITE, BLACK})
            for (const bool pawn : {false, true})
                for (Bitboard all = pawn ? weak_pawns(b, us) : holes(b, us); all;) {
                    const Square s = pop_lsb(all);
                    const Color them = opposite(us);
                    int played = 0;
                    for (const auto& play : plays) played += goes_for(play, us, s, pawn);
                    const Bitboard hit = b.attackers_to(s), pieces = b.pieces(them) & ~b.pieces(them, PAWN) & ~b.pieces(them, KING);
                    std::printf("%zu\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n", n, pawn, goes_for(reference, us, s, pawn), goes_for(first, us, s, pawn), played,
                                !pawn && (pieces & square_bb(s)), bool(hit & (b.pieces(them, KNIGHT) | b.pieces(them, BISHOP))),
                                std::popcount(hit & b.pieces(us) & ~b.pieces(us, KING)), bool(pawn_attacks_of(b, them) & square_bb(s)), b.side_to_move() == them);
                }
    }
}

// How often the weaknesses that the plan calls likely are gone for.
void check_weaknesses(const std::vector<Case>& cases) {
    int number[2] = {}, right[2] = {}, with = 0;
    for (const Case& c : cases) {
        const std::vector<Board> reference = replay(c.start, c.reference);
        PlanLines lines;
        lines.expected = c.expected;
        lines.played = {c.played[0].moves};
        lines.played.insert(lines.played.end(), c.again.begin(), c.again.end());
        bool any = false;
        for (const Weakness& w : find_weaknesses(c.start, lines, c.start.side_to_move())) {
            if (w.weight < WEAKNESS_LIKELY) continue;
            any = true;
            ++number[w.pawn];
            right[w.pawn] += goes_for(reference, w.owner, w.square, w.pawn);
        }
        with += any;
    }
    std::printf("\nlikely weaknesses (in %.0f%% of the positions)\n", 100.0 * with / cases.size());
    for (const bool pawn : {false, true}) std::printf("%-22s %8d %4.0f%%\n", pawn ? "weak pawns" : "weak squares", number[pawn], number[pawn] ? 100.0 * right[pawn] / number[pawn] : 0.0);
}

// How often what the plan tells is what the reference did.
void check_told(const std::vector<Case>& cases) {
    int number[IDEA_NB + 1][2] = {}, right[IDEA_NB + 1][2] = {}, reason[IDEA_NB + 1] = {}, with = 0;
    for (const Case& c : cases) {
        const std::vector<Idea> truth = find_ideas(c.start, to_quiet_end(c.start, c.reference));
        bool any = false;
        for (const Idea& i : told_ideas(c, IDEA_POSSIBLE)) {
            const int group = i.weight < IDEA_LIKELY;
            any = any || !group;
            const bool because = !find_reasons(c.start, i).empty();
            for (int k : {int(i.kind), IDEA_NB}) { ++number[k][group]; right[k][group] += among(truth, i); reason[k] += because; }
        }
        with += any;
    }
    std::printf("%zu positions, %.0f%% with a likely idea\n\n%-22s %14s %18s %14s\n", cases.size(), 100.0 * with / cases.size(), "idea", "likely: right", "possible: right", "with a reason");
    for (int k = 0; k <= IDEA_NB; ++k) {
        std::printf("%-22s", k == IDEA_NB ? "all" : idea_name(IdeaKind(k)));
        for (int g : {0, 1}) std::printf(" %8d %4.0f%%", number[k][g], number[k][g] ? 100.0 * right[k][g] / number[k][g] : 0.0);
        const int all = number[k][0] + number[k][1];
        std::printf(" %8.0f%%\n", all ? 100.0 * reason[k] / all : 0.0);
    }
}

// Is an idea more often right when more causes point to it? By how sure the
// plan is without looking at the causes, and by how many there are.
void check_causes(const std::vector<Case>& cases) {
    constexpr int STEPS = 5, MOST = 5;
    int number[STEPS + 1][MOST] = {}, right[STEPS + 1][MOST] = {};
    for (const Case& c : cases) {
        const std::vector<Idea> truth = find_ideas(c.start, to_quiet_end(c.start, c.reference));
        for (const Idea& i : told_ideas(c, 0)) {
            const int step = std::min(int(i.weight * STEPS), STEPS - 1), causes = std::min(int(match_rules(c.start, i).size()), MOST - 1);
            for (int k : {step, STEPS}) { ++number[k][causes]; right[k][causes] += among(truth, i); }
        }
    }
    std::printf("%-16s", "causes there:");
    for (int m = 0; m < MOST; ++m) std::printf("%15d", m);
    for (int k = 0; k <= STEPS; ++k) {
        if (k == STEPS) std::printf("\n%-16s", "all");
        else std::printf("\nsure %3d - %3d%%  ", 100 * k / STEPS, 100 * (k + 1) / STEPS);
        for (int m = 0; m < MOST; ++m) if (number[k][m]) std::printf("  %4.0f%% (%5d)", 100.0 * right[k][m] / number[k][m], number[k][m]); else std::printf("%15s", "");
    }
    std::printf("\n");
}

void print_cards(const std::vector<Case>& cases, int every) {
    for (std::size_t k = 0; k < cases.size(); k += every) {
        const Case& c = cases[k];
        std::printf("%s\n", c.start.fen().c_str());
        for (const Idea& i : told_ideas(c, IDEA_POSSIBLE)) {
            const char* word = "  Because  ";
            for (const Reason& r : find_reasons(c.start, i)) { std::printf("%s%s.%s\n", word, r.text.c_str(), r.together ? " The two matter much more together." : ""); word = "      and  "; }
            std::printf("%s%s.\n      How  %s\n\n", word[2] == 'B' ? "      Aim  " : "       So  ", i.goal.c_str(), i.how.c_str());
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file = "data/plan_dev.txt", showKind, showWhat, half, missed;
    int showCount = 5;
    int cards = 0;
    bool causes = false;
    bool features = false, suite = false, told = false, weak = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--show" && i + 2 < argc) {
            showKind = argv[++i];
            showWhat = argv[++i];
            if (i + 1 < argc && std::isdigit((unsigned char)argv[i + 1][0])) showCount = std::atoi(argv[++i]);
        } else if (a == "--suite") suite = true;
        else if (a == "odd" || a == "even") half = a;
        else if (a == "--missed" && i + 1 < argc) missed = argv[++i];
        else if (a == "--told") told = true;
        else if (a == "--causes") causes = true;
        else if (a == "--cards" && i + 1 < argc) cards = std::atoi(argv[++i]);
        else if (a == "--features") features = true;
        else if (a == "--weak") weak = true;
        else file = a;
    }
    std::vector<Case> cases = read(file);
    // The suite's odd numbers are for improving the rules, the even ones for
    // measuring them in the end.
    if (!half.empty()) std::erase_if(cases, [&](const Case& c) { return ((c.id.back() - '0') % 2 == 1) != (half == "odd"); });
    if (!missed.empty()) { show_missed(cases, missed); return 0; }
    if (suite) { check_suite(cases); return 0; }
    if (weak) { list_weaknesses(cases); return 0; }
    if (causes) { check_causes(cases); return 0; }
    if (cards > 0) { print_cards(cases, cards); return 0; }
    if (told) { check_told(cases); check_weaknesses(cases); return 0; }
    if (features) {
        // Which position, which idea, was it true, and what choose_ideas can
        // know: in which lines it is and how early, how close the other moves
        // are, and how many proven causes (reasons.h) point to it.
        std::printf("position\tidea\ttrue\texpected\tplayed\tagain\tothers\tothersof\tply\tphase\tsame\tcauses\n");
        for (std::size_t n = 0; n < cases.size(); ++n) {
            const Case& c = cases[n];
            auto ideas_in = [&](const std::vector<Move>& line) { return find_ideas(c.start, to_quiet_end(c.start, line)); };
            const std::vector<Idea> truth = ideas_in(c.reference), first = ideas_in(c.expected[0].moves), play = ideas_in(c.played[0].moves);
            std::vector<std::vector<Idea>> others;
            for (std::size_t i = 1; i < c.played.size(); ++i)
                if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2) others.push_back(ideas_in(c.played[i].moves));
            std::vector<std::vector<Idea>> again;
            for (const auto& moves : c.again) again.push_back(ideas_in(moves));
            std::vector<Idea> all = play;
            auto merge = [&](const std::vector<Idea>& more) { for (const Idea& i : more) if (!among(all, i)) all.push_back(i); };
            merge(first);
            for (const auto& o : again) merge(o);
            for (const auto& o : others) merge(o);
            for (const Idea& i : all) {
                int in = 0, more = 0, ply = 99;
                for (const auto& o : others) in += among(o, i);
                for (const auto& o : again) more += among(o, i);
                for (const PlanLine* l : {&c.played[0], &c.expected[0]})
                    for (std::size_t k = 0; k < l->moves.size(); k += 2)
                        for (Move m : i.moves) if (m == l->moves[k]) ply = std::min(ply, int(k));
                std::printf("%zu\t%s\t%d\t%d\t%d\t%d\t%d\t%zu\t%d\t%d\t%d\t%zu\n", n, idea_name(i.kind), among(truth, i), among(first, i), among(play, i), more, in,
                            others.size(), ply, c.start.game_phase(), c.played[0].moves[0] == c.reference[0], match_rules(c.start, i).size());
            }
        }
        return 0;
    }
    struct Count { int claimed = 0, right = 0; };
    // By where the idea was found: the first look's line only, the best move
    // played out only, both, and both plus another good move's play.
    enum { EXPECTED, PLAYED, BOTH, ALL, PLACES };
    Count counts[IDEA_NB][PLACES], sum[PLACES];
    int luck[IDEA_NB] = {}, sameFirst = 0;
    for (const Case& c : cases) {
        auto ideas_in = [&](const std::vector<Move>& line) { return find_ideas(c.start, to_quiet_end(c.start, line)); };
        const std::vector<Idea> truth = ideas_in(c.reference), first = ideas_in(c.expected[0].moves), play = ideas_in(c.played[0].moves);
        std::vector<Idea> others;
        for (std::size_t i = 1; i < c.played.size(); ++i)
            if (win_chances(c.played[0].score) - win_chances(c.played[i].score) < 0.2)
                for (const Idea& idea : ideas_in(c.played[i].moves)) others.push_back(idea);
        if (c.played[0].moves[0] == c.reference[0]) ++sameFirst;
        bool has[IDEA_NB] = {};
        for (const Idea& i : truth) has[int(i.kind)] = true;
        for (int k = 0; k < IDEA_NB; ++k) luck[k] += has[k];
        auto count = [&](const Idea& i, int place) {
            const bool right = among(truth, i);
            ++counts[int(i.kind)][place].claimed; ++sum[place].claimed;
            if (right) { ++counts[int(i.kind)][place].right; ++sum[place].right; }
            if (showKind == idea_name(i.kind) && (showWhat == "hit") == right && showCount-- > 0) {
                std::printf("%s  %s\n  %s\n  found in %s\n  play      %s\n  reference %s\n  there:", c.id.c_str(), c.start.fen().c_str(), i.text.c_str(),
                            place == EXPECTED ? "the first look" : place == PLAYED ? "the play" : "both",
                            line_to_san(c.start, c.played[0].moves).c_str(), line_to_san(c.start, c.reference).c_str());
                for (const Idea& t : truth) std::printf(" [%s]", t.text.c_str());
                std::printf("\n\n");
            }
        };
        for (const Idea& i : play) count(i, !among(first, i) ? PLAYED : among(others, i) ? ALL : BOTH);
        for (const Idea& i : first) if (!among(play, i)) count(i, EXPECTED);
    }
    std::printf("%zu positions; the best move is the reference's in %.0f%%\n\n", cases.size(), 100.0 * sameFirst / cases.size());
    std::printf("%-22s %8s | %16s | %16s | %16s | %16s\n", "idea", "by luck", "first look only", "play only", "both", "both + others");
    auto cell = [](const Count& c) { std::printf(" | %5d %9.0f%%", c.claimed, c.claimed ? 100.0 * c.right / c.claimed : 0.0); };
    for (int k = 0; k < IDEA_NB; ++k) {
        std::printf("%-22s %7.0f%%", idea_name(IdeaKind(k)), 100.0 * luck[k] / cases.size());
        for (int p = 0; p < PLACES; ++p) cell(counts[k][p]);
        std::printf("\n");
    }
    std::printf("%-22s %8s", "all", "");
    for (int p = 0; p < PLACES; ++p) cell(sum[p]);
    std::printf("\n");
    return 0;
}
