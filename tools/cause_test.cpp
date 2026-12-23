// Is a cause really the reason for an idea? Take a position where both are
// there, change the board a little so that the cause is gone, and let the
// engine play it out again. If the cause matters, the idea should go too.
//
// But any change disturbs the play. So each position is changed a few times
// (a king, piece or pawn moved a little, a pawn added or taken away), and for every
// link the changes that took the cause away are held against those in the same
// position that left it. A king's move is only held against other moves of a
// king. What counts is the difference between the two:
//
//   kept   how often the idea was still there after a change that left the cause
//   gone   ... and after one that took it away
//
// One play-out says something about all links in its position. The changes are
// picked to take away the causes that have been tested least so far.
//
//   cause_test LINKS POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--wanted N] [--out FILE] [--show CAUSE]
//
// LINKS has a line for each link to test: effect, about, cause, and maybe a
// second cause that has to be there too (as in cause_model's output).
//
// Some causes say two things at once: "your king can walk to e5, and from
// there it attacks a pawn". If such a cause is gone, it isn't clear which of
// the two mattered. So a fifth word in the line may name the cause that is the
// first part ("your king can walk to e5"): then only changes count that leave
// that one, and what is tested is the rest.
// POSITIONS was written by "plan_lines --only-ref".

#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>

#include "board_change.h"
#include "cause_data.h"
#include "play_out.h"

namespace {

const char* const KIND_NAME[] = {"your piece", "your pawn", "their piece or pawn", "empty square", "position"};
constexpr int WHOLE = 4;

struct Link { int effect = -1, kind = -1, cause = -1, second = -1, base = -1; std::string text; };

int kind_of(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return p == NO_PIECE ? 3 : color_of(p) != b.side_to_move() ? 2 : type_of(p) == PAWN ? 1 : 0;
}

struct Tally {
    int positions = 0;       // with a change of each kind
    int takenAway = 0;       // changes that took it away, for picking the next ones
    double kept = 0, gone = 0, sum = 0, squares = 0;
    std::string examples;
};
constexpr int CHANGES = 4;   // for each position
constexpr double ENOUGH = 1e-6;  // how much a link that was tested often enough still needs it: less than any other

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::vector<std::string> files;
    std::string outFile = "data/cause_test.tsv", show;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3);
    std::size_t most = 6000, skip = 0;
    std::uint64_t nodes = 100000;
    int wanted = 60;  // positions for each link; more to tell small differences
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--nodes" && i + 1 < argc) nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--wanted" && i + 1 < argc) wanted = std::atoi(argv[++i]);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--show" && i + 1 < argc) show = argv[++i];
        else files.push_back(a);
    }
    if (files.size() != 2) { std::printf("cause_test LINKS POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--wanted N] [--out FILE] [--show CAUSE]\n"); return 1; }

    std::map<std::string, int> causeNumber;
    for (std::size_t c = 0; c < all_causes().size(); ++c) causeNumber[all_causes()[c].key] = int(c);
    std::vector<Link> links;
    std::ifstream in(files[0]);
    std::string text;
    while (std::getline(in, text)) {
        std::vector<std::string> part(1);
        for (char ch : text) { if (ch == '\t') part.emplace_back(); else if (ch != '\r') part.back() += ch; }
        if (part.size() < 3 || part[0] == "effect") continue;
        Link l;
        for (int e = 0; e < EFFECT_NB; ++e) if (part[0] == effect_name(e)) l.effect = e;
        for (int k = 0; k < 5; ++k) if (part[1] == KIND_NAME[k]) l.kind = k;
        if (causeNumber.count(part[2])) l.cause = causeNumber[part[2]];
        if (part.size() > 3 && causeNumber.count(part[3])) l.second = causeNumber[part[3]];
        if (part.size() > 4 && !part[4].empty()) {
            if (!causeNumber.count(part[4])) { std::printf("unknown cause: %s\n", text.c_str()); return 1; }
            l.base = causeNumber[part[4]];
        }
        if (l.effect < 0 || l.kind < 0 || l.cause < 0) { std::printf("unknown link: %s\n", text.c_str()); return 1; }
        l.text = part[0] + "\t" + part[1] + "\t" + part[2] + "\t" + (part.size() > 3 ? part[3] : "") + (l.base >= 0 ? "still " + part[4] : "");
        links.push_back(l);
    }
    const std::vector<Position> positions = read(files[1]);
    most = std::min(skip + most, positions.size());

    std::vector<Tally> tally(links.size());
    std::mutex counting;
    std::atomic<std::size_t> next{skip};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t p; (p = next++) < most;) {
                const Board& b = positions[p].start;
                const bool black = b.side_to_move() == BLACK;
                const Row row = make_row(b, positions[p].line);

                // The causes that matter for the links, here and after a change.
                auto causes_of = [&](const Board& x, const std::vector<int>& which) {
                    const Scene scene(x);
                    std::map<int, Bitboard> found;
                    for (int c : which) found[c] = all_causes()[c].find(scene);
                    return found;
                };
                // The links whose cause and idea are both here, and one place for each.
                std::vector<int> which;
                for (const Link& l : links) if (row.any[l.effect]) { which.push_back(l.cause); if (l.second >= 0) which.push_back(l.second); if (l.base >= 0) which.push_back(l.base); }
                std::sort(which.begin(), which.end());
                which.erase(std::unique(which.begin(), which.end()), which.end());
                const auto now = causes_of(b, which);
                auto holds = [](const Link& l, const std::map<int, Bitboard>& c, Square s) {
                    for (int k : {l.cause, l.second}) if (k >= 0 && !(s == NO_SQUARE ? c.at(k) : c.at(k) >> s & 1)) return false;
                    return true;
                };
                auto has_base = [](const Link& l, const std::map<int, Bitboard>& c, Square s) {
                    return l.base < 0 || (s == NO_SQUARE ? c.at(l.base) != 0 : (c.at(l.base) >> s & 1) != 0);
                };
                struct Active { int link; Square s; };
                std::vector<Active> active;
                std::mt19937 random(unsigned(p) * 7919 + 13);
                for (int n = 0; n < int(links.size()); ++n) {
                    const Link& l = links[n];
                    if (!row.any[l.effect]) continue;
                    if (l.kind == WHOLE) { if (holds(l, now, NO_SQUARE) && has_base(l, now, NO_SQUARE)) active.push_back({n, NO_SQUARE}); continue; }
                    std::vector<Square> at;
                    for (Bitboard w = turned(row.where[l.effect], black); w;) { const Square s = pop_lsb(w); if (kind_of(b, s) == l.kind && holds(l, now, s) && has_base(l, now, s)) at.push_back(s); }
                    if (!at.empty()) active.push_back({n, at[random() % at.size()]});
                }
                if (active.empty()) continue;

                tt.clear();
                const SearchReport before = look(b, 30000, 1, tt);
                if (is_mate_score(before.score)) continue;
                // What each change does to each link: 0 leaves the cause, 1
                // takes it away, 2 touches the piece itself or takes the
                // first part of the cause away too, which says nothing.
                struct Option { Change change; std::vector<char> does; bool king; };
                std::vector<Option> options;
                std::vector<Change> all = changes(b, NO_SQUARE);
                std::shuffle(all.begin(), all.end(), random);
                Board changed;
                // At least 80, and more as long as there's a cause that none
                // of them takes away.
                std::vector<char> away(active.size());
                for (const Change& c : all) {
                    if (options.size() >= 80 && std::find(away.begin(), away.end(), 0) == away.end()) break;
                    if (!changed.set_fen(apply(b, c)) || changed.in_check() != b.in_check()) continue;
                    const auto then = causes_of(changed, which);
                    Option o{c, std::vector<char>(active.size()), type_of(c.piece) == KING};
                    for (std::size_t k = 0; k < active.size(); ++k)
                        o.does[k] = active[k].s != NO_SQUARE && (c.from == active[k].s || c.to == active[k].s) ? 2 : !has_base(links[active[k].link], then, active[k].s) ? 2 : !holds(links[active[k].link], then, active[k].s);
                    for (std::size_t k = 0; k < active.size(); ++k) away[k] |= o.does[k] == 1;
                    options.push_back(std::move(o));
                }
                std::vector<double> need(active.size());
                {
                    const std::lock_guard<std::mutex> lock(counting);
                    for (std::size_t k = 0; k < active.size(); ++k) need[k] = tally[active[k].link].takenAway >= wanted * 2 ? ENOUGH : 1.0 / (4 + tally[active[k].link].takenAway);
                }
                // Everything here was tested often enough.
                if (*std::max_element(need.begin(), need.end()) <= ENOUGH) continue;
                std::vector<const Option*> picked;
                std::vector<int> taken(active.size());
                std::vector<std::array<int, 2>> takenBy(active.size()), leftBy(active.size());  // [by a king's move]
                for (int tries = 0; int(picked.size()) < CHANGES && tries < 10 && !options.empty(); ++tries) {
                    double best = 0;
                    Option* choice = nullptr;
                    for (Option& o : options) {
                        if (o.does.empty()) continue;
                        double worth = 0;
                        for (std::size_t k = 0; k < active.size(); ++k) if (o.does[k] == 1) worth += taken[k] ? need[k] * 0.1 : need[k];
                        if (worth > best) { best = worth; choice = &o; }
                    }
                    // Something to hold them against: a cause that was taken
                    // away needs a change that leaves it too. With many links
                    // that comes by itself, with few it doesn't.
                    if (!picked.empty() && (!choice || int(picked.size()) == CHANGES - 1)) {
                        double most_needed = 0;
                        for (Option& o : options) {
                            if (o.does.empty()) continue;
                            double worth = 0;
                            for (std::size_t k = 0; k < active.size(); ++k) if (o.does[k] == 0 && takenBy[k][o.king] && !leftBy[k][o.king]) worth += need[k];
                            if (worth > most_needed) { most_needed = worth; choice = &o; }
                        }
                    }
                    if (!choice) break;
                    // Not a change that gives something away: the game has to
                    // stay about as good for both sides.
                    changed.set_fen(apply(b, choice->change));
                    tt.clear();
                    const SearchReport r = over(changed) ? SearchReport{} : look(changed, 30000, 1, tt);
                    if (r.pv.empty() || is_mate_score(r.score) || std::abs(r.score - before.score) > 100) { choice->does.clear(); continue; }
                    for (std::size_t k = 0; k < active.size(); ++k) {
                        taken[k] += choice->does[k] == 1;
                        takenBy[k][choice->king] += choice->does[k] == 1;
                        leftBy[k][choice->king] += choice->does[k] == 0;
                    }
                    picked.push_back(new Option(*choice));
                    choice->does.clear();
                }
                using Two = std::array<double, 2>;  // without and with a king's move
                std::vector<Two> kept(active.size()), gone(active.size()), keptN(active.size()), goneN(active.size());
                std::string shown;
                for (const Option* o : picked) {
                    changed.set_fen(apply(b, o->change));
                    tt.clear();
                    const Row then = make_row(changed, play_out(changed, {}, nodes, tt));
                    for (std::size_t k = 0; k < active.size(); ++k) {
                        const Link& l = links[active[k].link];
                        const Square s = active[k].s;
                        const bool there = s == NO_SQUARE ? then.any[l.effect] : then.where[l.effect] >> (black ? s ^ 56 : s) & 1;
                        if (o->does[k] == 2) continue;
                        (o->does[k] ? gone : kept)[k][o->king] += there;
                        (o->does[k] ? goneN : keptN)[k][o->king] += 1;
                        if (!show.empty() && all_causes()[l.cause].key == show)
                            shown += "    " + l.text + (s == NO_SQUARE ? "" : " " + square_to_string(s)) + (o->does[k] ? "\n      gone: " : "\n      kept: ") + changed.fen() + (there ? "  idea" : "  no idea") + "\n";
                    }
                    delete o;
                }
                const std::lock_guard<std::mutex> lock(counting);
                if (!shown.empty()) std::printf("%s\n%s", b.fen().c_str(), shown.c_str());
                for (std::size_t k = 0; k < active.size(); ++k) {
                    Tally& a = tally[active[k].link];
                    a.takenAway += int(goneN[k][0] + goneN[k][1]);
                    double x = 0, y = 0;
                    int ways = 0;
                    for (int w : {0, 1}) if (goneN[k][w] && keptN[k][w]) { x += kept[k][w] / keptN[k][w]; y += gone[k][w] / goneN[k][w]; ++ways; }
                    if (!ways) continue;
                    x /= ways;
                    y /= ways;
                    ++a.positions;
                    a.kept += x;
                    a.gone += y;
                    a.sum += x - y;
                    a.squares += (x - y) * (x - y);
                }
                if (p % 500 == 0) { std::printf("%zu of %zu\n", p, most); std::fflush(stdout); }
            }
        });
    for (std::thread& t : pool) t.join();

    std::ofstream out(outFile, std::ios::binary);
    out << "effect\tabout\tcause\tand\tpositions\tkept\tgone\tdifference\terror\n";
    int tested = 0, enough = 0;
    for (std::size_t n = 0; n < links.size(); ++n) {
        const Tally& a = tally[n];
        if (a.positions < 2) continue;
        ++tested;
        enough += a.positions >= 25;
        const double count = a.positions, mean = a.sum / count, error = std::sqrt(std::max(a.squares / count - mean * mean, 0.0) / (count - 1));
        char line[400];
        std::snprintf(line, sizeof line, "%s\t%d\t%.3f\t%.3f\t%.3f\t%.3f\n", links[n].text.c_str(), a.positions, a.kept / count, a.gone / count, mean, error);
        out << line;
    }
    std::printf("%zu links, %d tested, %d of them in 25 positions or more\n", links.size(), tested, enough);
    return 0;
}
