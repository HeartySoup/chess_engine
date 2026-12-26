#include "plan_story.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "movegen.h"
#include "squares.h"
#include "words.h"

namespace {

using Part = PlanStory::Part;
constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};

Bitboard squares_of(const std::vector<Move>& moves) {
    Bitboard b = 0;
    for (Move m : moves) b |= square_bb(m.to());
    return b;
}
// Every other move, from the first on: one side's.
std::vector<Move> own_moves(const std::vector<Move>& line) {
    std::vector<Move> own;
    for (std::size_t i = 0; i < line.size(); i += 2) own.push_back(line[i]);
    return own;
}
// "White's king and White's queen on d7": whose they are.
std::string named(const Board& b, Bitboard squares) {
    std::vector<std::string> all;
    while (squares) {
        const Square s = pop_lsb(squares);
        all.push_back((all.empty() ? name_of(color_of(b.piece_on(s))) + "'s " : "") + piece_on_text(b, s));
    }
    return listed(all);
}
std::string with_dot(std::string s) {
    if (!s.empty() && s.back() != '.' && s.back() != '!') s += '.';
    return s;
}

// What there is to notice in the position before the move is found: the
// pattern that makes it work. Empty if there's nothing sure to say.
Part clue(const GamePlan& plan, const Commentary* why) {
    const Board& b = plan.start;
    const Color us = plan.side, them = opposite(us);
    const std::string we = name_of(us), they = name_of(them);
    const Move best = plan.line[0];
    const PieceType mover = type_of(b.piece_on(best.from()));

    // Only what stands there now already counts as something to notice.
    const LineStory& win = plan.tactic.empty() ? plan.prize : plan.tactic;
    for (const Tactic& t : win.named) {
        const Bitboard targets = t.targets;
        if (!targets || (targets & ~b.pieces(them))) continue;
        const int count = std::popcount(targets);
        const std::string names = named(b, targets), are = count > 1 ? " are" : " is";
        switch (t.motif) {
            case Motif::FORK: if (count >= 2) return {"", capital(names) + " can be attacked at the same time.", targets, {}}; break;
            case Motif::SKEWER: if (count >= 2) return {"", capital(names) + " stand on one line.", targets, {}}; break;
            case Motif::PIN: return {"", named(b, targets & ~b.pieces(KING)) + (std::popcount(targets & ~b.pieces(KING)) > 1 ? " stand" : " stands") + " on a line with " + they + "'s king.", targets | b.pieces(them, KING), {}};
            case Motif::HANGING_PIECE: if (!(b.attackers_to(lsb(targets)) & b.pieces(them))) return {"", capital(names) + are + " not protected.", targets, {}}; break;
            case Motif::TRAPPED_PIECE: return {"", capital(names) + (count > 1 ? " have" : " has") + " hardly any squares to go to.", targets, {}};
            case Motif::CAPTURING_DEFENDER: return {"", capital(names) + " needs its protector: without that it's lost.", targets, {}};
            case Motif::DEFLECTION: return {"", capital(names) + " can't leave: it has something to guard.", targets, {}};
            default: break;
        }
    }
    if (plan.tactic.mateIn) {
        const Square k = b.king_square(them);
        int ways = 0;
        for (Bitboard to = king_attacks(k) & ~b.pieces(them); to;) if (!b.is_attacked(pop_lsb(to), us)) ++ways;
        const std::string squares = ways == 0 ? "no safe square" : ways == 1 ? "only one safe square" : "only " + std::to_string(ways) + " safe squares";
        if (ways <= 2) return {"", they + "'s king on " + square_to_string(k) + " has " + squares + " to go to.", square_bb(k), {}};
    }
    // It takes something. Back, or because it can.
    const Move last = b.moves_made() > 0 ? b.last_move() : Move();
    if (best.is_capture() && !last.is_null() && last.is_capture() && last.to() == best.to())
        return {"", they + " has just taken on " + square_to_string(best.to()) + ", and " + we + " can take back.", square_bb(best.to()), {}};
    // What the other side is about to do.
    if (!plan.threat.empty()) return {"", "If " + we + " does nothing, " + plan.threat.sentence(they), squares_of(own_moves(plan.threatLine)), own_moves(plan.threatLine)};
    if (best.is_capture() && best.flag() != EP_CAPTURE) {
        const PieceType taken = type_of(b.piece_on(best.to()));
        const std::string name = named(b, square_bb(best.to()));
        if (!(b.attackers_to(best.to()) & b.pieces(them))) return {"", name + " is not protected.", square_bb(best.to()), {}};
        if (VALUE[int(taken)] > VALUE[int(mover)] + 50) return {"", name + " can be taken by a " + word_of(mover) + ".", square_bb(best.to()), {}};
    }
    if (why)
        for (const Commentary::Part& p : why->reasons)
            if (p.kind == Commentary::Part::URGENT && p.text.rfind("Nothing", 0) != 0) return {"", p.text, p.squares, p.line};
    return {};
}

// What the commentary says about the best move itself, `most` sentences of it.
std::vector<Part> points(const Commentary* why, std::size_t most) {
    std::vector<Part> parts;
    if (why)
        for (const Commentary::Part& p : why->reasons)
            if ((p.kind == Commentary::Part::POINT || p.kind == Commentary::Part::THREATENS || p.kind == Commentary::Part::NEXT) && parts.size() < most)
                parts.push_back({"", p.text, p.squares, p.line});
    return parts;
}

void tell_puzzle(const GamePlan& plan, const Commentary* why, PlanStory& story) {
    const std::string move = move_text(plan.start, plan.line[0]);
    const std::string we = name_of(plan.side);
    if (plan.onlyLegal) {
        story.title = move + " is the only legal move";
        return;
    }
    const LineStory& win = plan.tactic.empty() ? plan.prize : plan.tactic;
    const std::vector<Move>& winLine = plan.tactic.empty() ? plan.prizeLine : plan.tacticLine;
    story.title = (plan.puzzle ? "One move stands out: " : "There's something to win: ") + move;
    if (plan.score.mateIn > 0 && plan.score.mateIn <= PlanBuilder::SOON_MATE) story.title = plan.score.mateIn == 1 ? move + " is checkmate" : "Mate in " + std::to_string(plan.score.mateIn) + ": " + move;

    if (const Part p = clue(plan, why); !p.text.empty()) story.sections.push_back({"What to notice", {p}});

    std::vector<Part> solution;
    if (!win.empty()) {
        const std::vector<Move> own = own_moves(winLine);
        solution.push_back({"", win.sentence(we), squares_of(own), own});
    } else {
        solution = points(why, 2);
    }
    if (!solution.empty()) story.sections.push_back({"Why it works", solution});

    PlanStory::Section others{"Why nothing else does", {}};
    if (why && plan.score.mateIn != 1)
        for (const Commentary::Part& p : why->instead)
            if (plan.puzzle && p.kind == Commentary::Part::INSTEAD && others.parts.size() < 2) others.parts.push_back({"", p.text, p.squares, p.line});
    if (!others.parts.empty()) story.sections.push_back(others);
}

// The idea as a title: without the numbers, and without the reason if that is
// told below it.
std::string idea_title(const Idea& idea, Color side) {
    std::string goal = idea.goal.substr(0, idea.goal.find(" ("));
    if (!idea.because.empty()) goal = goal.substr(0, goal.find(": "));
    return in_names(goal, side);
}

// Doing nothing has to cost this much (in points) before the title is about the
// threat. In 52 positions from games, Stockfish agreed on nearly all of those,
// but on hardly any between 0.1 and 0.2.
constexpr double THREAT_FIRST = 0.2;

// Is there something to deal with before any plan? What, and why. Empty if not.
Part first_of_all(const GamePlan& plan, const Commentary* why, std::string& title) {
    const std::string mover = piece_on_text(plan.start, plan.line[0].from());
    if (plan.start.in_check()) { title = "First get out of check"; return {"", "Only then is there time for a plan.", plan.start.checkers() | square_bb(plan.start.king_square(plan.side)), {}}; }
    const std::vector<Part> point = points(why, 1);
    const bool saves = !point.empty() && point[0].text.find("was attacking") != std::string::npos;
    title = saves ? "First save the " + mover : "First deal with " + name_of(opposite(plan.side)) + "'s threat";
    if (why)
        for (const Commentary::Part& p : why->reasons)
            if (p.kind == Commentary::Part::URGENT && p.text.find("has to act now") != std::string::npos) return {"", p.text, p.squares, p.line};
    if (!plan.threat.empty()) {
        const std::vector<Move> own = own_moves(plan.threatLine);
        return {"", "If " + name_of(plan.side) + " does nothing, " + plan.threat.sentence(name_of(opposite(plan.side))), squares_of(own), own};
    }
    if (saves) return {"", "It's attacked.", square_bb(plan.line[0].from()), {}};
    return {};
}

void tell_positional(const GamePlan& plan, const Commentary* why, PlanStory& story) {
    const Theme* theme = !plan.themes.empty() && is_clear(plan.themes[0]) ? &plan.themes[0] : nullptr;
    const Idea* idea = plan.purpose >= 0 ? &plan.ideas[plan.purpose] : nullptr;
    const Move best = plan.line[0], last = plan.start.moves_made() > 0 ? plan.start.last_move() : Move();
    const bool takesBack = best.is_capture() && !last.is_null() && last.is_capture() && last.to() == best.to();
    const int times_played = int(plan.played.size());
    std::string urgent;
    const Part first = first_of_all(plan, why, urgent);
    if (idea && idea->kind == IdeaKind::WIN_MATERIAL) idea = nullptr;  // no plan: that's what the best move does
    story.about = theme ? PlanStory::TARGET : takesBack ? PlanStory::EXCHANGE : !first.text.empty() && (plan.start.in_check() || !plan.threat.empty() || (why && why->passCost >= THREAT_FIRST)) ? PlanStory::THREAT : idea ? PlanStory::IDEA : best.is_capture() ? PlanStory::EXCHANGE : PlanStory::NOTHING;
    PlanStory::Section roles{"Who does what", {}};
    if (theme) {
        story.title = theme->title;
        story.because = {"", theme->because, theme->target, {}};
        for (const Theme::Role& r : theme->roles) roles.parts.push_back({r.name, r.text, square_bb(r.from) | squares_of(r.moves), r.moves});
        if (theme->helpers && roles.parts.size() < 4) {
            const int count = std::popcount(theme->helpers);
            std::vector<std::string> names;
            for (Bitboard h = theme->helpers; h;) names.push_back(piece_on_text(plan.start, pop_lsb(h)));
            roles.parts.push_back({"Already", "the " + listed(names) + (count > 1 ? " look at " : " looks at ") + squares_text(theme->target), theme->helpers | theme->target, {}});
        }
    } else if (story.about == PlanStory::IDEA) {
        // No target, but an idea that the line carries out.
        story.title = idea_title(*idea, plan.side);
        if (!idea->because.empty()) story.because = {"", with_dot(in_names(idea->because[0].text, plan.side)), idea->because[0].squares, {}};
        // (A bare move is in the line already.)
        if (std::count(idea->how.begin(), idea->how.end(), ' ') > 1) {
            roles.heading = "How";
            roles.parts.push_back({"", idea->how + ".", idea->squares, idea->moves});
        }
    } else {
        if (story.about == PlanStory::THREAT) {
            story.title = urgent;
            story.because = first;
        } else if (takesBack) {
            story.title = "Take back on " + square_to_string(best.to());
            story.because = {"", name_of(opposite(plan.side)) + " has just taken there.", square_bb(best.to()), {}};
        } else if (best.is_capture() && best.flag() != EP_CAPTURE) {
            story.title = "Take the " + piece_on_text(plan.start, best.to());
            story.because = {"", "Only after that is there time for a plan.", square_bb(best.to()), {best}};
        } else {
            story.title = "Improve the pieces";
            story.because = {"", "There's no single plan here: several are about as good.", 0, {}};
        }
        if (idea) {
            roles.heading = "The plan after that";
            roles.parts.push_back({"", idea_title(*idea, plan.side) + ".", idea->squares, idea->moves});
        } else {
            // What came up most when the engine played on, and how often.
            roles.heading = "What the engine played for most";
            for (const Idea& i : plan.ideas) {
                const int times = int(std::lround(i.inPlayed * times_played));
                if (roles.parts.size() == 2 || times_played < 5 || times * 8 < times_played * 3 || i.kind == IdeaKind::WIN_MATERIAL) continue;
                roles.parts.push_back({"", idea_title(i, plan.side) + " (" + std::to_string(times) + " of " + std::to_string(times_played) + " times).", i.squares, i.moves});
            }
        }
    }
    const std::vector<Part> point = points(why, 1);
    if (theme && !roles.parts.empty()) story.sections.push_back(roles);
    if (!point.empty()) story.sections.push_back({theme && theme->now ? "How it starts" : "The best move now", point});
    if (!theme && !roles.parts.empty()) story.sections.push_back(roles);
    // One thing to look out for: only if it hasn't been told already.
    const auto told = [&](const char* words) { return !point.empty() && point[0].text.find(words) != std::string::npos; };
    if (story.about == PlanStory::THREAT || told("was attacking") || told("was under attack") || told("takes back") || (point.empty() && !why)) return;
    if (!first.text.empty() && !plan.start.in_check()) story.sections.push_back({"Watch out", {first}});
}

}  // namespace

PlanStory tell_plan(const GamePlan& plan, const Commentary* why) {
    PlanStory story;
    story.score = plan_headline(plan);
    if (plan.over || plan.line.empty()) return story;
    story.kind = plan.puzzle || !plan.prize.empty() ? PlanStory::PUZZLE : PlanStory::POSITIONAL;
    if (story.kind == PlanStory::PUZZLE) tell_puzzle(plan, why, story);
    else tell_positional(plan, why, story);
    story.waiting = !why && !plan.onlyLegal;
    return story;
}
