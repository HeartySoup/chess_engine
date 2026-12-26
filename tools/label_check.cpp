// Is it true what the labels say (src/board_labels.h, src/board_study.h)?
// Takes positions from games between people, one of each, and asks Stockfish:
//
//   (Stockfish's scores are halved, as everywhere here. 0.4 is then about a 40%
//   chance to win from an even position.)
//
//   hanging, badly guarded   taking it is worth at least 0.4 more than waiting
//   weak square              (that only seems to be guarded) going there loses nothing
//   poisoned                 taking it is worse than waiting
//   misplaced                the side is better off by at least 0.4 with it on the
//                            square that is named
//   an idea that fails       it's worse than the best move by 0.05 points, and
//                            what goes wrong is that something is lost, too
//
// The facts are true anyway. For those the question is whether they matter: in
// Stockfish's play from there, are these pieces taken (or moved, or the squares
// used) more often than others of the same kind?
//
//   label_check GAMES [--skip N] [--positions N] [--threads N] [--show] [--places] [--no-sf]

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "board_study.h"
#include "explain.h"
#include "play_out.h"
#include "review.h"
#include "setup.h"
#include "stockfish.h"
#include "why_lost.h"
#include "words.h"

namespace {
constexpr int SF_LOOK = 250000, SF_PLAY = 100000;
double points(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp); }
int cp_of(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 2000 : -2000) : std::clamp(s.cp, -2000, 2000); }
Board turn_of(const Board& b, Color c) { return b.side_to_move() == c ? b : passed_position(b); }
struct Count { int all = 0, right = 0; };
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 100;
    int threads = 12;
    bool show = false, places = false, judge = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--places") places = true;
        else if (a == "--no-sf") judge = false;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    const std::size_t end = std::min(games.size(), skip + most);
    std::mutex writing;
    std::map<std::string, Count> counts, facts;
    std::map<std::string, int> seen;
    int positions = 0;
    double nodes = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            std::optional<Stockfish> sf;
            if (judge) sf.emplace();
            for (std::size_t k; (k = next++) < end;) {
                std::istringstream words(games[k]);
                std::string w;
                std::vector<std::string> moves;
                for (int i = 0; words >> w; ++i) if (i >= 3) moves.push_back(w);
                if (moves.size() < 30) continue;
                std::mt19937 random(unsigned(k) + 1);
                const std::size_t ply = std::min<std::size_t>(12 + random() % 50, moves.size() - 5);
                Board b;
                std::string error;
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    if (m.is_null()) ok = false; else b.make_move(m);
                }
                if (!ok || over(b)) continue;
                tt.clear();
                if (sf) sf->forget();
                BoardStudent s(b);
                double used = 0;
                while (!s.done()) { used += s.nodes(); s.answer(plan_lines(look(s.position(), s.nodes(), 1, tt))); }
                const BoardStudy& study = s.result();
                std::string text = "\n### " + b.fen() + "\n";
                std::map<std::string, Count> here, factsHere;
                const auto worth = [&](const Board& at, Color side, std::vector<Move>* line = nullptr) {
                    int cp = 0;
                    if (over(at)) cp = at.in_check() ? -2000 : 0;
                    else if (const auto lines = sf->look(at, SF_LOOK); !lines.empty()) { cp = cp_of(lines[0].score); if (line) *line = lines[0].moves; }
                    return at.side_to_move() == side ? cp : -cp;
                };
                // Its play from here: what is taken, what moves, where pieces go.
                Bitboard taken = 0, moved = 0, visited[2] = {0, 0};
                std::vector<Move> played;
                if (sf) {
                    Board at = b;
                    Bitboard still = b.occupied();
                    for (int i = 0; i < PLIES && !over(at); ++i) {
                        const auto lines = sf->look(at, SF_PLAY);
                        if (lines.empty() || lines[0].moves.empty()) break;
                        const Move m = lines[0].moves[0];
                        played.push_back(m);
                        if (m.is_capture() && (still & square_bb(m.to()))) taken |= square_bb(m.to());
                        if (still & square_bb(m.from())) moved |= square_bb(m.from());
                        if (type_of(at.piece_on(m.from())) != PAWN) visited[at.side_to_move()] |= square_bb(m.to());
                        still &= ~square_bb(m.from()) & ~square_bb(m.to());
                        at.make_move(m);
                    }
                }
                Bitboard labelled[BoardLabel::COUNT] = {};
                for (const BoardLabel& l : study.labels) {
                    labelled[l.kind] |= square_bb(l.square);
                    std::string verdict;
                    const Color owner = opposite(l.good);
                    if (sf && l.tried) {
                        const Board at = turn_of(b, l.kind == BoardLabel::POISONED ? owner : l.good), waits = turn_of(b, opposite(at.side_to_move()));
                        const Color c = l.kind == BoardLabel::MISPLACED ? owner : at.side_to_move();
                        int gain = 0;
                        if (l.kind == BoardLabel::MISPLACED) {
                            const Board w2 = turn_of(b, l.good);
                            Setup setup = setup_of(w2);
                            const Square to = l.moves[0].to();
                            setup.squares[to] = setup.squares[l.square];
                            setup.squares[l.square] = NO_PIECE;
                            Board there;
                            there.set_fen(setup_fen(setup));
                            gain = worth(there, c) - worth(w2, c);
                        } else {
                            Board after = at;
                            after.make_move(l.moves[0]);
                            gain = worth(after, c) - worth(waits, c);
                        }
                        const bool right = l.kind == BoardLabel::POISONED ? gain <= 0 : l.kind == BoardLabel::WEAK_SQUARE ? gain >= -15 : gain >= 40;
                        ++here[label_name(l.kind)].all;
                        here[label_name(l.kind)].right += right;
                        if (!l.hidden.empty()) { ++here[std::string(label_name(l.kind)) + ", with a hidden reason"].all; here[std::string(label_name(l.kind)) + ", with a hidden reason"].right += right; }
                        verdict = (right ? "  [right " : "  [WRONG ") + std::to_string(gain) + "]";
                    }
                    text += "  " + std::string(l.good == WHITE ? "+W " : "+B ") + label_name(l.kind) + " " + square_to_string(l.square) + " (" + std::to_string(int(l.weight)) + "): " + l.here + (l.hidden.empty() ? "" : " // " + l.hidden) + verdict + "\n";
                }
                if (places && sf)
                    for (const auto& p : s.places()) {
                        const Color c = color_of(b.piece_on(p.from));
                        const Board w2 = turn_of(b, opposite(c));
                        Setup setup = setup_of(w2);
                        setup.squares[p.to] = setup.squares[p.from];
                        setup.squares[p.from] = NO_PIECE;
                        Board there;
                        there.set_fen(setup_fen(setup));
                        const int gain = worth(there, c) - worth(w2, c);
                        const std::lock_guard lock(writing);
                        std::printf("PLACE %c %d %d %d %d\n", "PNBRQK"[type_of(b.piece_on(p.from))], p.gain, gain, int((moved >> p.from) & 1), b.game_phase());
                    }
                for (const Attempt& a : study.attempts) {
                    std::string verdict;
                    if (sf && !a.works) {
                        Board after = b;
                        after.make_move(a.move);
                        std::vector<Move> answer;
                        const double best = points_for_score(worth(b, b.side_to_move())), now = points_for_score(worth(after, b.side_to_move(), &answer));
                        const bool right = best - now >= 0.05;
                        answer.insert(answer.begin(), a.move);
                        const bool loses = !tell(b, to_quiet_end(b, answer), 1).empty();
                        ++here["idea fails"].all;
                        here["idea fails"].right += right;
                        if (a.loses) { ++here["idea fails: loses something"].all; here["idea fails: loses something"].right += right && loses; }
                        verdict = std::string(right ? "  [right " : "  [WRONG ") + std::to_string(best - now) + (loses ? " loses]" : "]");
                    }
                    ++here[std::string("ideas of kind ") + std::to_string(a.kind)].all;
                    here[std::string("ideas of kind ") + std::to_string(a.kind)].right += a.works;
                    text += "  " + a.idea + "? " + a.looks + (a.works ? " It works." : " NO (" + std::to_string(a.worse).substr(0, 4) + "): " + a.why + "  " + line_to_san(b, a.line)) + verdict + "\n";
                }
                if (sf)
                    for (Bitboard p = b.occupied() & ~b.pieces(KING); p;) {
                        const Square q = pop_lsb(p);
                        const std::string type = std::string(type_of(b.piece_on(q)) == PAWN ? " pawns" : " pieces");
                        const bool own = color_of(b.piece_on(q)) == b.side_to_move();
                        (void)own;
                        bool any = false;
                        for (int i = 0; i < BoardLabel::COUNT; ++i) {
                            if (i == BoardLabel::WEAK_SQUARE || i == BoardLabel::EXPOSED_KING || !(labelled[i] & square_bb(q))) continue;
                            any = true;
                            auto& f = factsHere[std::string(label_name(BoardLabel::Kind(i))) + type + ": taken"];
                            ++f.all; f.right += (taken >> q) & 1;
                            auto& g = factsHere[std::string(label_name(BoardLabel::Kind(i))) + type + ": moved"];
                            ++g.all; g.right += (moved >> q) & 1;
                        }
                        if (any) continue;
                        auto& f = factsHere["(none)" + type + ": taken"];
                        ++f.all; f.right += (taken >> q) & 1;
                        auto& g = factsHere["(none)" + type + ": moved"];
                        ++g.all; g.right += (moved >> q) & 1;
                    }
                // What the label says could be played: is it?
                for (const BoardLabel& l : study.labels)
                    if (sf && !l.moves.empty() && (l.kind == BoardLabel::PAWN_BREAK || l.kind == BoardLabel::UNSTABLE || l.kind == BoardLabel::FREE_FILE || l.kind == BoardLabel::FORK_SQUARE || l.kind == BoardLabel::LINED_UP)) {
                        auto& f = factsHere[std::string(label_name(l.kind)) + ": that move is played"];
                        ++f.all; f.right += std::find(played.begin(), played.end(), l.moves[0]) != played.end();
                    }
                for (const BoardLabel& l : study.labels)
                    if (l.kind == BoardLabel::WEAK_SQUARE) { auto& f = factsHere[l.hidden.empty() ? "Weak square: visited" : "Weak square, hidden reason: visited"]; ++f.all; f.right += (visited[l.good] >> l.square) & 1; }
                const std::lock_guard lock(writing);
                ++positions;
                nodes += used;
                for (auto& [n, c] : here) { counts[n].all += c.all; counts[n].right += c.right; }
                for (auto& [n, c] : factsHere) { facts[n].all += c.all; facts[n].right += c.right; }
                for (const BoardLabel& l : study.labels) ++seen[label_name(l.kind)];
                if (show) std::printf("%s", text.c_str());
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %.1f million nodes each\n", positions, nodes / positions / 1e6);
    for (const auto& [n, c] : seen) std::printf("  %-16s %5.2f per position\n", n.c_str(), double(c) / positions);
    for (const auto& [n, c] : counts) std::printf("  %-40s %4d  right %3.0f%%\n", n.c_str(), c.all, 100.0 * c.right / c.all);
    for (const auto& [n, c] : facts) std::printf("  %-40s %5d  %3.0f%%\n", n.c_str(), c.all, 100.0 * c.right / c.all);
}
