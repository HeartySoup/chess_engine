#include "vision.h"

#include <algorithm>
#include <cmath>

#include "line_words.h"
#include "notation.h"
#include "plan_why.h"
#include "words.h"

VisionMaker::VisionMaker(const Recap& recap) : urgent(!recap.threat.is_null()), start(recap.start), line(recap.line) {
    if (recap.over || line.empty() || recap.score.mateIn) { stage = DONE, reached = 1; return; }
    ways.emplace(start, line, recap.threat);
    next();
    reached = now();
}
const Board& VisionMaker::position() const { return stage == WAY ? ways->position() : stage == SWAPS ? swapper->position() : stage == KEYS ? weigher->position() : stage == AIM ? aimer->position() : stage == ROAD ? opener->position() : stage == FIND ? finder->position() : stage == LINES ? start : stage == CLUES ? seeker->position() : stage == ANSWER || stage == THEN ? next_one : stage == TEAM ? waker->position() : stage == LATER ? builder->position() : dreamer->position(); }
int VisionMaker::line_count() const { return stage == LATER ? builder->line_count() : stage == LINES ? OTHERS : stage == ANSWER || stage == THEN ? ANSWERS : 1; }
int VisionMaker::nodes() const { return stage == WAY ? ways->nodes() : stage == SWAPS ? swapper->nodes() : stage == KEYS ? weigher->nodes() : stage == AIM ? aimer->nodes() : stage == ROAD ? opener->nodes() : stage == FIND ? finder->nodes() : stage == LINES ? WIDE : stage == CLUES ? seeker->nodes() : stage == ANSWER || stage == THEN ? ANSWER_NODES : stage == TEAM ? waker->nodes() : stage == LATER ? builder->nodes() : dreamer->nodes(); }
void VisionMaker::answer(const std::vector<PlanLine>& lines) {
    if (stage == WAY) ways->answer(lines);
    else if (stage == SWAPS) swapper->answer(lines);
    else if (stage == KEYS) weigher->answer(lines);
    else if (stage == AIM) aimer->answer(lines);
    else if (stage == ROAD) opener->answer(lines);
    else if (stage == FIND) finder->answer(lines);
    else if (stage == LINES) {
        // The best move is the one that is told, whatever comes first here.
        std::vector<Move> best{line[0]};
        for (const PlanLine& l : lines) if (!l.moves.empty() && l.moves[0] != line[0]) best.push_back(l.moves[0]);
        seeker.emplace(start, best);
        stage = CLUES;
    }
    else if (stage == CLUES) seeker->answer(lines);
    else if (stage == ANSWER) {
        found.answers = good_answers({line[0]}, lines);
        stage = THEN;
        if (line.size() >= 3) next_one = played(start, {line.begin(), line.begin() + 3});
        if (line.size() < 3 || is_over(next_one)) waker.emplace(start), stage = TEAM;
    }
    else if (stage == THEN) {
        found.answersThen = good_answers({line.begin(), line.begin() + 3}, lines);
        waker.emplace(start);
        stage = TEAM;
    }
    else if (stage == TEAM) waker->answer(lines);
    else if (stage == LATER) builder->answer(lines);
    else if (stage != DONE) dreamer->answer(lines);
    next();
    reached = std::max(reached, now());  // (never back, when more questions come up)
}
double VisionMaker::now() const {
    switch (stage) {
        case WAY: return 0.02;
        case SWAPS: return 0.03 + 0.01 * swapper->progress();
        case KEYS: return 0.04 + 0.005 * weigher->progress();
        case AIM: return 0.045 + 0.003 * aimer->progress();
        case ROAD: return 0.048 + 0.002 * opener->progress();
        case FIND: return 0.05 + 0.05 * finder->progress();
        case LINES: return 0.1;
        case CLUES: return 0.1 + 0.13 * seeker->progress();
        case ANSWER: return 0.23;
        case THEN: return 0.24;
        case TEAM: return 0.25 + 0.05 * waker->progress();
        case MINE: return 0.3 + 0.2 * dreamer->progress();
        case THEIRS: return 0.5 + 0.2 * dreamer->progress();
        case LATER: return 0.7 + 0.3 * builder->progress();
        default: return 1;
    }
}

void VisionMaker::make_later() {
    const Board before = played(start, {line.begin(), line.begin() + found.first - 1});
    builder.emplace(found.calm, found.calm.side_to_move(), before, line[found.first - 1]);
    stage = LATER;
}
void VisionMaker::next() {
    const auto sure = [](const std::vector<Dream>& all) {
        std::vector<Dream> kept;
        for (const Dream& d : all) if (is_fair(d)) kept.push_back(d);
        std::stable_sort(kept.begin(), kept.end(), [](const Dream& a, const Dream& b) { return a.gain > b.gain; });
        return kept;
    };
    if (stage == WAY && ways->done()) {
        found.way = ways->result();
        swapper.emplace(start);
        stage = SWAPS;
    }
    if (stage == SWAPS && swapper->done()) {
        found.swaps = swapper->result(), found.tried = swapper->tried();
        weigher.emplace(start);
        stage = KEYS;
    }
    if (stage == KEYS && weigher->done()) {
        found.keys = weigher->result();
        aimer.emplace(start);
        stage = AIM;
    }
    if (stage == AIM && aimer->done()) {
        for (const KeyTarget& t : aimer->result()) if (is_told(start, t, line)) found.targets.push_back(t);
        opener.emplace(start);
        stage = ROAD;
    }
    if (stage == ROAD && opener->done()) {
        found.file = opener->result();
        stage = LINES;
        if (!urgent) finder.emplace(start, line), stage = FIND;
    }
    if (stage == FIND && finder->done()) {
        found.finding = finder->result();
        stage = LINES;
    }
    if (stage == CLUES && seeker->done()) {
        found.clues = seeker->result();
        next_one = played(start, {line[0]});
        stage = ANSWER;
        if (is_over(next_one)) waker.emplace(start), stage = TEAM;
    }
    if (stage == TEAM && waker->done()) {
        found.theirsAsleep = waker->theirs(), found.oursAsleep = waker->ours();
        dreamer.emplace(start, line);
        stage = MINE;
    }
    if (stage == MINE && dreamer->done()) {
        found.first = dreamer->first();
        if (found.first < 0) {
            // At least no check, and nobody takes anything at that moment? And the
            // line has to go on, or else no plan can be seen in it.
            for (int k = 2; found.first < 0 && k <= Dreamer::FORCED && int(line.size()) >= k + 4; k += 2)
                if (!line[k].is_capture() && !line[k - 1].is_capture() && !played(start, {line.begin(), line.begin() + k}).in_check()) found.first = k;
            if (found.first < 0) { stage = DONE; return; }
            found.busy = true;
            found.calm = played(start, {line.begin(), line.begin() + found.first});
            make_later();
            return;
        }
        found.calm = dreamer->calm_board();
        found.mine = sure(dreamer->result());
        dreamer.emplace(pass_from(found.calm), std::vector<Move>());
        stage = THEIRS;
    }
    if (stage == THEIRS && dreamer->done()) {
        if (dreamer->first() == 0) found.theirs = sure(dreamer->result());
        if (found.first == 0) { stage = DONE; return; }
        make_later();
    }
    if (stage == LATER && builder->done()) {
        if (!builder->plan().over) found.later = builder->plan();
        stage = DONE;
    }
}

DreamWords dream_words(const Board& calm, const Dream& d, Color you) {
    DreamWords w;
    w.strong = false;
    const Color us = color_of(calm.piece_on(d.from)), them = opposite(us);
    const std::string they = name_of(them);
    const std::vector<DreamFact> facts = dream_reasons(calm, d);
    const std::string mine = piece_on_text(calm, d.from), to = square_to_string(d.to);
    const int cp = d.after - d.before;
    const auto kind = [](const DreamFact& f, std::initializer_list<DreamFact::Kind> of) { return std::find(of.begin(), of.end(), f.kind) != of.end(); };
    std::vector<std::string> now, there;
    for (const DreamFact& f : facts) {
        const bool present = d.kind == Dream::TRADE || kind(f, {DreamFact::ROOM, DreamFact::WAKES});
        std::vector<std::string>& into = present ? now : there;
        w.strong = w.strong || (f.worth >= 6 && f.kind != DreamFact::FREES && f.kind != DreamFact::P_FREES && f.kind != DreamFact::MIDDLE);
        if (into.size() < 2) into.push_back(f.text), w.squares |= f.squares;
    }
    const auto one = [](const std::vector<std::string>& all) { return all.empty() ? std::string() : capital(all.size() == 2 ? all[0] + ", and " + all[1] : all[0]) + "."; };
    if (std::abs(state_of({d.before, 0})) >= 4) return {};  // decided already
    // (Only how much it is, and not "you'd be better then": for a piece it's
    // compared with doing nothing, and that isn't how the game stands.)
    const std::string worth = d.kind != Dream::TRADE ? "The engine puts that at " + pawns_text(cp) + "." : "The engine says it " + std::string(cp > 0 ? "is worth " : "costs ") + pawns_text(std::abs(cp)) + ".";
    if (d.kind == Dream::TRADE) {
        const std::string pair = "your " + mine + " for " + they + "'s " + piece_on_text(calm, d.to);
        w.squares |= square_bb(d.from) | square_bb(d.to);
        if (d.gain > 0) {
            w.name = "The trade you want", w.goal = "Trade " + pair + " if you get the chance.";
        } else {
            w.name = "The trade to avoid", w.goal = "Don't trade " + pair + ".";
        }
        w.why = one(now), w.gain = worth;
        if (w.why.empty()) w.goal.clear();  // nothing to see: nothing to tell
    } else {
        const std::string piece = word_of(d.piece);
        w.name = "Where your " + piece + " wants to be";
        w.goal = d.kind == Dream::PAWN ? "Push your " + mine + " to " + to + "." : "Bring your " + mine + " to " + to + ".";
        w.squares |= square_bb(d.from) | square_bb(d.to);
        w.why = one(now);
        std::string does = one(there);
        // The next step, if it hits something.
        if (!d.next.empty() && d.next[0].from() == d.to)
            if (const auto b = dreamed(calm, d)) {
                Board again = pass_from(*b);
                const std::string then = purpose_text(again, d.next, 30);
                for (const char* hit : {"wins", "forks", "mates", "starts a checkmate"})
                    if (then.rfind(hit, 0) == 0 && then.find("**") == std::string::npos) { does += (does.empty() ? "" : " ") + std::string("From there it even threatens **") + to_san(again, d.next[0]) + "**, which " + then + "."; break; }
            }
        if (!w.strong || (does.empty() && w.why.empty())) return {};  // nothing that a player could see
        w.gain = does + (does.empty() ? "" : " ") + worth;
        // The pawn it's about in the text is "it".
        if (d.kind == Dream::PAWN && !there.empty()) w.gain = "On " + to + " " + there[0] + (there.size() > 1 ? ", and " + there[1] : "") + ". " + worth;
    }
    if (us != you) for (std::string* s : {&w.name, &w.goal, &w.why, &w.gain}) *s = to_you(in_names(*s, us), you);
    return w;
}
