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

void tell_positional(const GamePlan& plan, const Commentary* why, PlanStory& story) {
    const Theme* theme = !plan.themes.empty() && is_clear(plan.themes[0]) ? &plan.themes[0] : nullptr;
    const Idea* idea = plan.purpose >= 0 ? &plan.ideas[plan.purpose] : nullptr;
    // Taking back, or saving a piece, is no plan.
    if (idea && idea->kind == IdeaKind::WIN_MATERIAL && (plan.line[0].is_capture() || !plan.threat.empty())) idea = nullptr;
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
    } else if (idea) {
        // No target, but an idea that the line carries out.
        story.title = idea->goal.substr(0, idea->goal.find(" ("));  // (without the numbers)
        if (!idea->because.empty()) story.because = {"", with_dot(in_names(idea->because[0].text, plan.side)), idea->because[0].squares, {}};
        if (!idea->how.empty() && idea->how != move_text(plan.start, plan.line[0])) {
            roles.heading = "How";
            roles.parts.push_back({"", idea->how + ".", idea->squares, idea->moves});
        }
    } else {
        const Move best = plan.line[0], last = plan.start.moves_made() > 0 ? plan.start.last_move() : Move();
        const std::vector<Part> point = points(why, 1);
        const bool attacked = !point.empty() && point[0].text.find("was attacking") != std::string::npos;
        const std::string mover = piece_on_text(plan.start, best.from());
        if (best.is_capture() && !last.is_null() && last.is_capture() && last.to() == best.to()) {
            story.title = "Take back on " + square_to_string(best.to());
            story.because = {"", "Then several plans are about as good.", square_bb(best.to()), {}};
        } else if (attacked) {
            story.title = "First save the " + mover;
            story.because = {"", "It's attacked. After that several plans are about as good.", square_bb(best.from()), {best}};
        } else if (best.is_capture() && best.flag() != EP_CAPTURE) {
            story.title = "Take the " + piece_on_text(plan.start, best.to());
            story.because = {"", "After that there's no single target: several plans are about as good.", square_bb(best.to()), {best}};
        } else {
            story.title = "Improve the pieces";
            story.because = {"", "There's no single target here: several plans are about as good.", 0, {}};
        }
        // What it would like to play anyway.
        roles.heading = "Useful soon";
        const std::string wants = name_of(plan.side) + " wants to ";
        if (why)
            for (const Commentary::Part& p : why->plans)
                if (p.text.rfind(wants, 0) == 0 && roles.parts.size() < 3 && (p.line.empty() || p.line[0] != plan.line[0])) roles.parts.push_back({"", capital(p.text.substr(wants.size())), p.squares, p.line});
    }
    const std::vector<Part> point = points(why, 1);
    if (theme && !roles.parts.empty()) story.sections.push_back(roles);
    if (!point.empty()) story.sections.push_back({theme && theme->now ? "How it starts" : "The best move now", point});
    if (!theme && !roles.parts.empty()) story.sections.push_back(roles);
    // One thing to look out for: only if it's real, and the best move's reason
    // hasn't told it already.
    const auto told = [&](const char* words) { return !point.empty() && point[0].text.find(words) != std::string::npos; };
    if (told("was attacking") || told("was under attack") || told("takes back") || (point.empty() && !why)) return;
    if (!plan.threat.empty()) {
        const std::vector<Move> own = own_moves(plan.threatLine);
        story.sections.push_back({"Watch out", {{"", "If " + name_of(plan.side) + " does nothing, " + plan.threat.sentence(name_of(opposite(plan.side))), squares_of(own), own}}});
    } else if (why) {
        for (const Commentary::Part& p : why->reasons)
            if (p.kind == Commentary::Part::URGENT && p.text.find("has to act now") != std::string::npos) { story.sections.push_back({"Watch out", {{"", p.text, p.squares, p.line}}}); break; }
    }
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
