// Is it true what a recap says (src/recap.h)? Takes positions from games
// between people, one of each, and asks Stockfish about every claim.
//
//   recap_check GAMES [--skip N] [--positions N] [--show] [--wrong] [--threads N]
//   recap_check --fens FILE [--show] ...      positions, one FEN in each line
//   recap_check GAMES --seen N ...            as with the engine on next to the board:
//                                             it has looked at N million positions
//   recap_check GAMES --plan ...              only "The plan" of quiet positions:
//                                             does Stockfish's own play go for it, too?
//   recap_check GAMES --later ...             the same for "The longer plan" where something
//                                             has to be done first (vision.h)
//   recap_check GAMES --wants ...             only "What Black wants", with a sixth of the
//                                             nodes: so it's a bit worse here than in the app
//
//   the move    is the move that is told a good one? (at most 0.04 points worse)
//   stands      does the score have the name it gets, or the one next to it?
//   threat      does doing nothing cost a lot, if they play what is said?
//   stopped     ... and is that move no good any more after the best one?
//   only        is the next best move clearly worse?
//   worse       is the move that is warned about clearly worse?
//   ends        ... and does the score after it have the name it gets, or the one next to it?
//   wins        does the best move win material in Stockfish's line, too?
//   follows     does it still cost a lot after the moves that show the point of the threat?
//   trade       is that trade about as good as the best move?
//   wish        is what they would play if you did nothing a good move for them?
//   likes       is what you would play next, if they did nothing, a good move?
//   calm        does doing nothing really cost little?
//   takes       is it as good to take that piece? (may take: is it no mistake?)
//   grabs       is about that much material lost, if they may take it?
//   menace      is what the best move threatens good, if they do nothing about it?

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "balance_story.h"
#include "bitboard.h"
#include "explain.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "plan_story.h"
#include "vision.h"
#include "play_out.h"
#include "recap.h"
#include "stockfish.h"
#include "words.h"

namespace {
constexpr int SF_START = 3000000, SF_NODES = 1000000;
struct Count {
    int all = 0, right = 0;
    void add(bool ok) { ++all, right += ok; }
    std::string text() const { return std::to_string(all ? int(std::lround(100.0 * right / all)) : 0) + "% of " + std::to_string(all); }
};
// Stockfish plays the position out, looking anew at every move.
std::vector<Move> played_by(Stockfish& sf, const Board& start, Move first) {
    std::vector<Move> line;
    Board b = start;
    if (!first.is_null()) { line.push_back(first); b.make_move(first); }
    while (int(line.size()) < PLIES && !over(b)) {
        const auto lines = sf.look(b, 300000);
        if (lines.empty() || lines[0].moves.empty()) break;
        line.push_back(lines[0].moves[0]);
        b.make_move(line.back());
    }
    return line;
}
bool close(int a, int b) { return std::abs(a - b) <= 1 && a * b >= 0; }
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 24;
    int threads = 12;
    std::uint64_t seen = 0;
    bool quick = false, show = false, wrong = false, fens = false, planOnly = false, later = false, wantsOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--positions") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--wrong") wrong = true;
        else if (a == "--fens") fens = true;
        else if (a == "--plan") planOnly = true;
        else if (a == "--later") planOnly = later = true;  // the plan for after the forced moves (vision.h)
        else if (a == "--quick") quick = true;  // the recap with a quarter of the nodes
        else if (a == "--wants") wantsOnly = true;
        else if (a == "--seen") seen = std::strtoull(argv[++i], nullptr, 10) * 1000000;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    std::atomic<std::size_t> next{skip};
    std::mutex print;
    constexpr const char* NAMES[] = {"stands", "threat", "stopped", "only", "worse", "ends", "wins", "follows", "menace", "trade", "wish", "likes", "calm", "takes", "may take", "leads", "tempo", "costs", "left", "also", "spoils", "looms", "late", "accepts", "grabs"};
    Count good, all, kinds[RecapClaim::COUNT];
    int positions = 0, perfect = 0;
    Count target, idea, sound;
    int quiet = 0, silent = 0;
    double nodes = 0, words = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(128);
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            Board b;
            if (fens) { if (!b.set_fen(games[g])) continue; }
            else {
                std::istringstream s(games[g]);
                std::vector<std::string> moves;
                std::string w, error;
                for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
                std::mt19937 r(unsigned(g) * 7 + 3);
                const std::size_t ply = std::min<std::size_t>(12 + r() % 50, moves.size() - 5);
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    ok = !m.is_null();
                    if (ok) b.make_move(m);
                }
                if (!ok) continue;
            }
            if (over(b)) continue;
            tt.clear();
            std::vector<PlanLine> longer;
            if (seen) longer = plan_lines(look(b, seen, 3, tt)), tt.clear();
            Recapper recapper(b, longer);
            double used = 0;
            // (That section comes early: the rest isn't looked at then.)
            const auto wants = [&] { return std::any_of(recapper.claims().begin(), recapper.claims().end(), [](const RecapClaim& c) { return c.kind == RecapClaim::CALM || c.kind == RecapClaim::WISH || c.kind == RecapClaim::GRABS || c.kind == RecapClaim::THREAT; }); };
            while (!recapper.done() && !(wantsOnly && wants())) { used += recapper.nodes(); recapper.answer(plan_lines(look(recapper.position(), recapper.nodes() / (wantsOnly ? 6 : quick ? 4 : 1), recapper.line_count(), tt))); }
            const Recap& raw = recapper.result();
            if (raw.line.empty()) continue;
            tt.clear();
            BalanceStudent student(b, raw.line, raw.score);
            while (!wantsOnly && !later && !student.done()) student.answer(plan_lines(look(student.position(), student.nodes(), 1, tt)));
            if (planOnly) {
                if (raw.quiet == later) { const std::lock_guard lock(print); ++positions; continue; }
                GamePlan plan;
                Recap told;
                Move first = raw.line[0];
                int vision_first = 0;
                if (later) {
                    VisionMaker maker(raw);
                    while (!maker.done()) maker.answer(plan_lines(look(maker.position(), maker.nodes(), maker.line_count(), tt)));
                    Vision vision = maker.result();
                    if (!vision.later || int(raw.line.size()) <= vision.first) { const std::lock_guard lock(print); ++positions, ++quiet, ++silent; continue; }
                    vision.mine.clear();  // (wishes: tools/dream_check)
                    told = tell_recap(raw, nullptr, nullptr, nullptr, &vision);
                    plan = *vision.later, first = raw.line[vision.first], vision_first = vision.first, b = vision.calm;
                } else {
                    TranspositionTable small(32);  // as the app does it
                    Board before = b;
                    if (b.moves_made() > 0) before.undo_move();
                    PlanBuilder p = b.moves_made() > 0 ? PlanBuilder(b, b.side_to_move(), before, b.last_move()) : PlanBuilder(b, b.side_to_move());
                    while (!p.done()) p.answer(plan_lines(look(p.position(), p.nodes(), p.line_count(), small)));
                    plan = p.plan();
                    told = tell_recap(raw, &student.result(), &plan);
                }
                std::string text;
                for (const Recap::Part& part : told.parts) if (part.kind == Recap::Part::PLAN) text += (text.empty() ? "" : "\n    ") + (part.name.empty() ? "" : part.name + ": ") + part.text;
                // (Rows without a plan are about something else.)
                if (text.find(later ? "Once that's settled" : "What it changes") == std::string::npos) text.clear();
                sf.forget();
                // Does it lose anything to play on like that? The plan is only told if this
                // line carries it out.
                double loss = 0;
                if (!text.empty()) {
                    std::vector<Move> rest(raw.line.begin() + vision_first, raw.line.end());
                    if (rest.size() > 10) rest.resize(10);
                    const Board end = ::played(b, to_quiet_end(b, rest));
                    if (!over(end)) { const double p = points(sf.look(end, 400000)[0].score); loss = points(sf.look(b, 400000)[0].score) - (end.side_to_move() == b.side_to_move() ? p : 1 - p); }
                }
                std::vector<std::vector<Move>> played;
                if (!text.empty()) played = {played_by(sf, b, Move()), played_by(sf, b, first)};
                const auto does = [&](const Idea& i) {
                    for (const auto& line : played) for (const Idea& other : find_ideas(b, line)) if (same_idea(other, i)) return true;
                    return false;
                };
                std::string judged;
                const std::lock_guard lock(print);
                ++positions, ++quiet;
                if (!text.empty()) sound.add(loss <= 0.05);
                if (text.empty()) { ++silent; }
                else if (!told.planTheme.empty()) {
                    bool ok = false;
                    for (const auto& line : played) { const Service s = service(told.planTheme[0], b, line); ok |= s.goes_for && s.early > s.chance * 1.3; }
                    target.add(ok), judged += ok ? "ok target" : "WRONG target";
                } else {
                    for (const Idea& i : told.planIdeas) {
                        const bool ok = does(i);
                        idea.add(ok), judged += ok ? "ok idea" : "WRONG idea";
                    }
                }
                const std::vector<Move> shown = later ? std::vector<Move>(raw.line.begin() + vision_first, raw.line.end()) : raw.line;
                if (show) std::printf("\n%s  %s\n  %s\n    %s\n", b.fen().c_str(), line_to_san(b, shown).substr(0, 70).c_str(), text.c_str(), (judged + (loss > 0.05 && !text.empty() ? "  COSTS " + std::to_string(loss).substr(0, 5) : "")).c_str());
                continue;
            }
            const Recap recap = wantsOnly ? raw : tell_recap(raw, &student.result(), nullptr);

            // For the side to move at the start.
            const auto ours = [&](const Board& at, int count) {
                LineScore s;
                std::vector<Move> line;
                if (over(at)) { if (at.in_check()) s.mateIn = at.side_to_move() == b.side_to_move() ? -1 : 1; }
                else if (const auto l = sf.look(at, count); !l.empty()) s = at.side_to_move() == b.side_to_move() ? l[0].score : flipped(l[0].score), line = l[0].moves;
                return PlanLine{s, line};
            };
            const auto after = [&](const std::vector<Move>& moves) {
                Board at = b;
                for (Move m : moves) { if (m.is_null()) at = pass_from(at); else at.make_move(m); }
                return at;
            };
            sf.forget();
            const std::vector<PlanLine> theirs = sf.look(b, wantsOnly ? SF_NODES : SF_START, 2);
            if (theirs.empty()) continue;
            const PlanLine then = ours(after({raw.line[0]}), 2 * SF_NODES);
            const double best = std::max(points(theirs[0].score), points(then.score));
            const bool fine = points(then.score) >= best - 0.04;
            const int state = state_of(theirs[0].score);
            std::string judged;
            struct Result { int kind; bool ok; };
            std::vector<Result> results;
            for (const RecapClaim& c : recapper.claims()) {
                bool ok = false;
                std::string judge;
                const auto note = [&](LineScore s) { judge = s.mateIn ? "#" + std::to_string(s.mateIn) : std::to_string(s.cp); };
                if (c.kind == RecapClaim::STANDS) ok = close(c.state, state), note(theirs[0].score);
                else if (c.kind == RecapClaim::ONLY) ok = theirs[0].moves[0] == raw.line[0] && (theirs.size() < 2 || points(theirs[1].score) <= best - 0.05), note(theirs.size() > 1 ? theirs[1].score : LineScore{});
                else if (c.kind == RecapClaim::WINS) {
                    std::vector<Move> l = joined(raw.line[0], then.moves);
                    if (l.size() > 9) l.resize(9);
                    ok = !tell(b, to_quiet_end(b, l), 0).empty();
                    judge = line_to_san(b, l);
                } else if (c.kind == RecapClaim::WISH || c.kind == RecapClaim::LIKES) {
                    // About as good as the best move there.
                    const PlanLine top = ours(after({c.moves.begin(), c.moves.end() - 1}), SF_NODES), p = ours(after(c.moves), SF_NODES);
                    note(p.score);
                    ok = std::abs(points(top.score) - points(p.score)) <= 0.04;
                } else if (c.kind == RecapClaim::LEADS) {
                    // It's still bad in the end, and none of your answers in it is a mistake.
                    const PlanLine p = ours(after(c.moves), SF_NODES);
                    note(p.score);
                    ok = best - points(p.score) >= 0.04;  // as for WORSE
                    for (std::size_t i = 2; i < c.moves.size() && ok; i += 2) {
                        const std::vector<Move> to(c.moves.begin(), c.moves.begin() + i), with(c.moves.begin(), c.moves.begin() + i + 1);
                        ok = points(ours(after(to), SF_NODES).score) - points(ours(after(with), SF_NODES).score) <= 0.06;
                        if (!ok) judge += " mistake at " + std::to_string(i);
                    }
                } else if (c.kind == RecapClaim::COSTS) {
                    // Two thirds of it, in Stockfish's line.
                    std::vector<Move> l = joined(c.moves[0], ours(after(c.moves), 2 * SF_NODES).moves);
                    if (l.size() > 10) l.resize(10);
                    const double was = raw.materialValue, now = material_text(played(b, to_quiet_end(b, l)), b.side_to_move()).value;
                    ok = 100 * (was - now) >= 0.66 * c.state;
                    judge = std::to_string(c.state) + ", there " + std::to_string(int(100 * (was - now)));
                } else if (c.kind == RecapClaim::GRABS) {
                    // As for COSTS, but nothing was played before it.
                    std::vector<Move> l = joined(c.moves[1], ours(after(c.moves), 2 * SF_NODES).moves);
                    if (l.size() > 9) l.resize(9);
                    const Board free = pass_from(b);
                    const double was = raw.materialValue, now = material_text(played(free, to_quiet_end(free, l)), b.side_to_move()).value;
                    ok = 100 * (was - now) >= 0.66 * c.state;
                    judge = std::to_string(c.state) + ", there " + std::to_string(int(100 * (was - now)));
                } else if (c.kind == RecapClaim::ACCEPTS) {
                    // For whoever gives: about as good as anything else, also when it's taken.
                    const bool own = c.moves.size() == 2;
                    const PlanLine top = ours(after({c.moves.begin(), c.moves.end() - 2}), 2 * SF_NODES), p = ours(after(c.moves), 2 * SF_NODES);
                    note(p.score);
                    const double have = own ? points(p.score) : 1 - points(p.score), could = own ? points(top.score) : 1 - points(top.score);
                    ok = have >= could - 0.06 && (!c.state || have >= 0.53);
                } else if (c.kind == RecapClaim::LOOMS) {
                    // Much worse for you than if you may answer: a pawn at least, or mate.
                    const PlanLine p = ours(after(c.moves), SF_NODES), was = ours(after({c.moves.begin(), c.moves.end() - 2}), SF_NODES);
                    note(p.score);
                    ok = p.score.mateIn < 0 ? was.score.mateIn >= 0 || was.score.mateIn < p.score.mateIn : was.score.mateIn == 0 && p.score.mateIn == 0 && p.score.cp <= was.score.cp - 60;
                } else if (c.kind == RecapClaim::LATE) {
                    const PlanLine top = ours(after({c.moves.begin(), c.moves.end() - 1}), SF_NODES), p = ours(after(c.moves), SF_NODES);
                    note(p.score);
                    ok = points(top.score) - points(p.score) >= 0.04;
                } else if (c.kind == RecapClaim::LEFT) {
                    Board was = b;
                    was.undo_move();
                    was = pass_from(was);
                    const PlanLine top = ours(was, SF_NODES), p = ours(played(was, {c.moves[0]}), SF_NODES);
                    note(p.score);
                    ok = points(top.score) - points(p.score) >= 0.04;
                } else {
                    // Far ahead, a rook more hardly shows in points. So here it's
                    // about two thirds of a pawn, or a mate that is closer.
                    const auto gains = [](LineScore was, LineScore now) { return now.mateIn > 0 ? was.mateIn <= 0 || now.mateIn < was.mateIn : now.mateIn == 0 && was.mateIn == 0 && now.cp >= was.cp + 33; };
                    const PlanLine p = ours(after(c.moves), SF_NODES);
                    note(p.score);
                    const double lost = best - points(p.score);
                    ok = c.kind == RecapClaim::SPOILS ? lost <= -0.03 : c.kind == RecapClaim::TEMPO ? lost >= 0.06 && p.score.cp < 30 : c.kind == RecapClaim::THREAT || c.kind == RecapClaim::FOLLOWS ? lost >= 0.06 : c.kind == RecapClaim::MENACE ? gains(theirs[0].score, p.score) : c.kind == RecapClaim::STOPPED || c.kind == RecapClaim::TRADE || c.kind == RecapClaim::TAKES || c.kind == RecapClaim::ALSO ? lost <= 0.04 : c.kind == RecapClaim::CALM || c.kind == RecapClaim::MAY_TAKE ? lost <= 0.14 : c.kind == RecapClaim::WORSE ? lost >= 0.04 : close(c.state, state_of(p.score));
                }
                results.push_back({c.kind, ok});
                judged += "\n    " + std::string(ok ? "ok   " : "WRONG ") + NAMES[c.kind] + " (" + judge + ")";
            }
            std::string text;
            double count = 0;
            for (const Recap::Part& p : recap.parts) {
                text += "\n  [" + (p.name.empty() ? p.heading + "] " : (p.kind == Recap::Part::USE ? "  so: " : "") + p.name + "] -> ") + p.text;
                count += double(std::count(p.text.begin(), p.text.end(), ' ') + 1);
            }
            const std::lock_guard lock(print);
            ++positions, nodes += used, words += count;
            good.add(fine);
            bool bad = !fine;
            for (const Result& r : results) kinds[r.kind].add(r.ok), all.add(r.ok), bad = bad || !r.ok;
            perfect += !bad;
            if (show || (wrong && bad))
                std::printf("\n%s  (%d, Stockfish %d/#%d%s)  %s\n  = %s%s%s\n", b.fen().c_str(), raw.score.cp, theirs[0].score.cp, theirs[0].score.mateIn, fine ? "" : (" BAD MOVE, better " + move_text(b, theirs[0].moves[0])).c_str(),
                    line_to_san(b, {raw.line.begin(), raw.line.begin() + std::min<std::size_t>(6, raw.line.size())}).c_str(), recap.title.c_str(), text.c_str(), judged.c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    if (planOnly) {
        std::printf("\n%d positions, %d quiet, %d of them without a plan\n  a target               %s\n  an idea                %s\n  loses nothing          %s\n", positions, quiet, silent, target.text().c_str(), idea.text().c_str(), sound.text().c_str());
        return 0;
    }
    std::printf("\n%d positions, %.0f million nodes and %.0f words each; nothing wrong at all in %d%%\n", positions, nodes / positions / 1e6, words / positions, 100 * perfect / std::max(1, positions));
    std::printf("the move is good: %s\nall claims: %s\n", good.text().c_str(), all.text().c_str());
    for (int k = 0; k < RecapClaim::COUNT; ++k) std::printf("  %-8s %s\n", NAMES[k], kinds[k].text().c_str());
}
