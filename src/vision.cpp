#include "vision.h"

#include <algorithm>
#include <cmath>

#include "line_words.h"
#include "notation.h"
#include "plan_why.h"
#include "words.h"

namespace {
// How much of the work each lane is, on average (seconds with one thread).
constexpr double WORK[] = {15, 8, 5, 1.3, 5.4, 1.1, 13, 17};
}  // namespace

VisionMaker::VisionMaker(const Recap& recap) : start(recap.start), line(recap.line) {
    std::fill(std::begin(at), std::end(at), DONE);
    if (recap.over || line.empty() || recap.score.mateIn) { reached = 1; return; }
    ways.emplace(start, line, recap.threat), at[REASONS] = WAY;
    next_one = played(start, {line[0]});
    if (!is_over(next_one)) at[ANSWERS_] = ANSWER;
    swapper.emplace(start), at[TRADES] = SWAPS;
    aimer.emplace(start), at[TARGETS] = AIM;
    if (recap.threat.is_null()) finder.emplace(start, line), at[CHOICE] = FIND;  // (else there is something to answer first)
    waker.emplace(start), at[SLEEPERS] = TEAM;
    player.emplace(start, line, recap.score.cp), at[STORY] = PLAY;
    dreamer.emplace(start, line), at[WISHES] = MINE;
    for (int lane = 0; lane < LANES; ++lane) next(lane);
    reach();
}
int VisionMaker::first_lane() const {
    int lane = 0;
    while (lane < LANES && at[lane] == DONE) ++lane;
    return lane;
}
const Board& VisionMaker::position(int lane) const {
    if (lane >= LANES) return start;
    switch (at[lane]) {
        case WAY: return ways->position();
        case CLUES: return seeker->position();
        case ANSWER: case THEN: return next_one;
        case SWAPS: return swapper->position();
        case KEYS: return weigher->position();
        case AIM: return aimer->position();
        case ROAD: return opener->position();
        case FIND: return finder->position();
        case TEAM: return waker->position();
        case PLAY: return player->position();
        case MINE: case THEIRS: return dreamer->position();
        case LATER: return builder->position();
        default: return start;
    }
}
int VisionMaker::line_count(int lane) const {
    const Stage stage = lane < LANES ? at[lane] : DONE;
    return stage == LATER ? builder->line_count() : stage == LINES ? OTHERS : stage == ANSWER || stage == THEN ? ANSWERS : 1;
}
int VisionMaker::nodes(int lane) const {
    if (lane >= LANES) return 0;
    switch (at[lane]) {
        case WAY: return ways->nodes();
        case LINES: return WIDE;
        case CLUES: return seeker->nodes();
        case ANSWER: case THEN: return ANSWER_NODES;
        case SWAPS: return swapper->nodes();
        case KEYS: return weigher->nodes();
        case AIM: return aimer->nodes();
        case ROAD: return opener->nodes();
        case FIND: return finder->nodes();
        case TEAM: return waker->nodes();
        case PLAY: return player->nodes();
        case MINE: case THEIRS: return dreamer->nodes();
        case LATER: return builder->nodes();
        default: return 0;
    }
}
void VisionMaker::answer(int lane, const std::vector<PlanLine>& lines) {
    switch (at[lane]) {
        case WAY: ways->answer(lines); break;
        case LINES: {
            // The best move is the one that is told, whatever comes first here.
            std::vector<Move> best{line[0]};
            for (const PlanLine& l : lines) if (!l.moves.empty() && l.moves[0] != line[0]) best.push_back(l.moves[0]);
            seeker.emplace(start, best);
            at[lane] = CLUES;
            break;
        }
        case CLUES: seeker->answer(lines); break;
        case ANSWER:
            found.answers = good_answers({line[0]}, lines);
            at[lane] = DONE;
            if (line.size() < 3) break;
            next_one = played(start, {line.begin(), line.begin() + 3});
            if (!is_over(next_one)) at[lane] = THEN;
            break;
        case THEN:
            found.answersThen = good_answers({line.begin(), line.begin() + 3}, lines);
            at[lane] = DONE;
            break;
        case SWAPS: swapper->answer(lines); break;
        case KEYS: weigher->answer(lines); break;
        case AIM: aimer->answer(lines); break;
        case ROAD: opener->answer(lines); break;
        case FIND: finder->answer(lines); break;
        case TEAM: waker->answer(lines); break;
        case PLAY: player->answer(lines); break;
        case MINE: case THEIRS: dreamer->answer(lines); break;
        case LATER: builder->answer(lines); break;
        default: return;
    }
    next(lane);
    reach();
}
double VisionMaker::part(int lane) const {
    switch (at[lane]) {
        case WAY: return 0;
        case LINES: return 0.05;
        case CLUES: return 0.3 + 0.7 * seeker->progress();
        case ANSWER: return 0;
        case THEN: return 0.5;
        case SWAPS: return 0.35 * swapper->progress();
        case KEYS: return 0.35 + 0.65 * weigher->progress();
        case AIM: return 0.8 * aimer->progress();
        case ROAD: return 0.8 + 0.2 * opener->progress();
        case FIND: return finder->progress();
        case TEAM: return waker->progress();
        case PLAY: return player->progress();
        case MINE: return 0.45 * dreamer->progress();
        case THEIRS: return 0.45 + 0.3 * dreamer->progress();
        case LATER: return 0.75 + 0.25 * builder->progress();
        default: return 1;
    }
}
void VisionMaker::reach() {
    double sum = 0, all = 0;
    for (int lane = 0; lane < LANES; ++lane) sum += WORK[lane] * part(lane), all += WORK[lane];
    reached = done() ? 1 : std::max(reached, std::min(0.99, sum / all));  // (never back, when more questions come up)
}

void VisionMaker::make_later() {
    const Board before = played(start, {line.begin(), line.begin() + found.first - 1});
    builder.emplace(found.calm, found.calm.side_to_move(), before, line[found.first - 1]);
    at[WISHES] = LATER;
}
void VisionMaker::next(int lane) {
    const auto sure = [](const std::vector<Dream>& all) {
        std::vector<Dream> kept;
        for (const Dream& d : all) if (is_fair(d)) kept.push_back(d);
        std::stable_sort(kept.begin(), kept.end(), [](const Dream& a, const Dream& b) { return a.gain > b.gain; });
        return kept;
    };
    Stage& stage = at[lane];
    if (stage == WAY && ways->done()) found.way = ways->result(), stage = LINES;
    if (stage == CLUES && seeker->done()) found.clues = seeker->result(), stage = DONE;
    if (stage == SWAPS && swapper->done()) {
        found.swaps = swapper->result(), found.tried = swapper->tried(), found.queens = swapper->queens();
        weigher.emplace(start);
        stage = KEYS;
    }
    if (stage == KEYS && weigher->done()) found.keys = weigher->result(), stage = DONE;
    if (stage == AIM && aimer->done()) {
        for (const KeyTarget& t : aimer->result()) if (is_told(start, t, line)) found.targets.push_back(t);
        opener.emplace(start);
        stage = ROAD;
    }
    if (stage == ROAD && opener->done()) found.file = opener->result(), stage = DONE;
    if (stage == FIND && finder->done()) found.finding = finder->result(), stage = DONE;
    if (stage == TEAM && waker->done()) found.theirsAsleep = waker->theirs(), found.oursAsleep = waker->ours(), stage = DONE;
    if (stage == PLAY && player->done()) found.whole = player->result(), stage = DONE;
    if (stage == MINE && dreamer->done()) {
        found.first = dreamer->first();
        if (found.first < 0) {
            // At least no check, and nobody takes anything at that moment? And the
            // line has to go on, or else no plan can be seen in it.
            for (int k = 2; found.first < 0 && k <= Dreamer::FORCED && int(line.size()) >= k + 4; k += 2)
                if (!line[k].is_capture() && !line[k - 1].is_capture() && !played(start, {line.begin(), line.begin() + k}).in_check()) found.first = k;
            // A capture just before is fine if it was the last one on that square.
            for (int k = 2; found.first < 0 && k <= Dreamer::FORCED && int(line.size()) >= k + 4; k += 2)
                if (!line[k].is_capture() && line[k].to() != line[k - 1].to() && !played(start, {line.begin(), line.begin() + k}).in_check()) found.first = k;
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
