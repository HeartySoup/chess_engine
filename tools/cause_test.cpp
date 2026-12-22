// Is a cause really the reason for an idea? Take a position where both are
// there, change the board a little so that the cause is gone, and let the
// engine play it out again. If the cause matters, the idea should go too.
//
// But any change disturbs the play. So each position is changed a few times
// (a pawn or piece moved a little, a pawn added or taken away), and for every
// link the changes that took the cause away are held against those in the same
// position that left it. What counts is the difference between the two:
//
//   kept   how often the idea was still there after a change that left the cause
//   gone   ... and after one that took it away
//
// One play-out says something about all links in its position. The changes are
// picked to take away the causes that have been tested least so far.
//
//   cause_test LINKS POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--out FILE] [--show CAUSE]
//
// LINKS has a line for each link to test: effect, about, cause, and maybe a
// second cause that has to be there too (as in cause_model's output).
// POSITIONS was written by "plan_lines --only-ref".

#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <random>

#include "cause_data.h"
#include "play_out.h"

namespace {

const char* const KIND_NAME[] = {"your piece", "your pawn", "their piece or pawn", "empty square", "position"};
constexpr int WHOLE = 4;

struct Link { int effect = -1, kind = -1, cause = -1, second = -1; std::string text; };

int kind_of(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return p == NO_PIECE ? 3 : color_of(p) != b.side_to_move() ? 2 : type_of(p) == PAWN ? 1 : 0;
}

// One change: the piece on `from` goes to `to`; without a `from` a pawn is
// added, without a `to` one is taken away.
struct Change { Piece piece; Square from, to; };
std::string apply(const Board& b, const Change& c) {
    Piece at[64];
    for (int s = 0; s < 64; ++s) at[s] = b.piece_on(Square(s));
    if (c.from != NO_SQUARE) at[c.from] = NO_PIECE;
    if (c.to != NO_SQUARE) at[c.to] = c.piece;
    std::string fen;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            const Piece p = at[r * 8 + f];
            if (p == NO_PIECE) { ++empty; continue; }
            if (empty) fen += char('0' + empty);
            empty = 0;
            fen += "PNBRQKpnbrqk"[p];
        }
        if (empty) fen += char('0' + empty);
        if (r) fen += '/';
    }
    // Castling stays possible if the king and rook are where they were.
    std::string rights;
    const int have = b.castling_rights();
    const std::pair<int, std::pair<int, char>> CORNERS[] = {{WHITE_OO, {7, 'K'}}, {WHITE_OOO, {0, 'Q'}}, {BLACK_OO, {63, 'k'}}, {BLACK_OOO, {56, 'q'}}};
    for (const auto& [flag, corner] : CORNERS)
        if ((have & flag) && at[corner.first] == b.piece_on(Square(corner.first))) rights += corner.second;
    return fen + (b.side_to_move() == WHITE ? " w " : " b ") + (rights.empty() ? "-" : rights) + " - 0 20";
}

std::vector<Change> changes(const Board& b, Square keep) {
    std::vector<Change> all;
    for (int s = 0; s < 64; ++s) {
        const Piece p = b.piece_on(Square(s));
        if (p == NO_PIECE || type_of(p) == KING || Square(s) == keep) continue;
        for (int t = 0; t < 64; ++t) {
            const int df = std::abs((s & 7) - (t & 7)), dr = std::abs((s >> 3) - (t >> 3));
            if (s == t || Square(t) == keep || b.piece_on(Square(t)) != NO_PIECE || std::max(df, dr) > 2) continue;
            if (type_of(p) == PAWN && (df + dr > 1 || t < 8 || t >= 56)) continue;
            all.push_back({p, Square(s), Square(t)});
        }
        if (type_of(p) == PAWN) all.push_back({p, Square(s), NO_SQUARE});
    }
    for (Color c : {WHITE, BLACK}) {
        if (std::popcount(b.pieces(c, PAWN)) >= 8) continue;
        for (int t = 8; t < 56; ++t)
            if (b.piece_on(Square(t)) == NO_PIECE && Square(t) != keep && (c == WHITE ? t < 48 : t >= 16)) all.push_back({make_piece(c, PAWN), NO_SQUARE, Square(t)});
    }
    return all;
}
struct Tally {
    int positions = 0;       // with a change of each kind
    int takenAway = 0;       // changes that took it away, for picking the next ones
    double kept = 0, gone = 0, sum = 0, squares = 0;
    std::string examples;
};
constexpr int CHANGES = 4;   // for each position
constexpr int WANTED = 60;   // positions for each link

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::vector<std::string> files;
    std::string outFile = "data/cause_test.tsv", show;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3);
    std::size_t most = 6000, skip = 0;
    std::uint64_t nodes = 100000;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--positions" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--nodes" && i + 1 < argc) nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--show" && i + 1 < argc) show = argv[++i];
        else files.push_back(a);
    }
    if (files.size() != 2) { std::printf("cause_test LINKS POSITIONS [--positions N] [--skip N] [--nodes N] [--threads N] [--out FILE] [--show CAUSE]\n"); return 1; }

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
        if (l.effect < 0 || l.kind < 0 || l.cause < 0) { std::printf("unknown link: %s\n", text.c_str()); return 1; }
        l.text = part[0] + "\t" + part[1] + "\t" + part[2] + "\t" + (part.size() > 3 ? part[3] : "");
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
                for (const Link& l : links) if (row.any[l.effect]) { which.push_back(l.cause); if (l.second >= 0) which.push_back(l.second); }
                std::sort(which.begin(), which.end());
                which.erase(std::unique(which.begin(), which.end()), which.end());
                const auto now = causes_of(b, which);
                auto holds = [](const Link& l, const std::map<int, Bitboard>& c, Square s) {
                    for (int k : {l.cause, l.second}) if (k >= 0 && !(s == NO_SQUARE ? c.at(k) : c.at(k) >> s & 1)) return false;
                    return true;
                };
                struct Active { int link; Square s; };
                std::vector<Active> active;
                std::mt19937 random(unsigned(p) * 7919 + 13);
                for (int n = 0; n < int(links.size()); ++n) {
                    const Link& l = links[n];
                    if (!row.any[l.effect]) continue;
                    if (l.kind == WHOLE) { if (holds(l, now, NO_SQUARE)) active.push_back({n, NO_SQUARE}); continue; }
                    std::vector<Square> at;
                    for (Bitboard w = turned(row.where[l.effect], black); w;) { const Square s = pop_lsb(w); if (kind_of(b, s) == l.kind && holds(l, now, s)) at.push_back(s); }
                    if (!at.empty()) active.push_back({n, at[random() % at.size()]});
                }
                if (active.empty()) continue;

                tt.clear();
                const SearchReport before = look(b, 30000, 1, tt);
                if (is_mate_score(before.score)) continue;
                // What each change does to each link: 0 leaves the cause, 1
                // takes it away, 2 touches the piece itself, which says nothing.
                struct Option { Change change; std::vector<char> does; };
                std::vector<Option> options;
                std::vector<Change> all = changes(b, NO_SQUARE);
                std::shuffle(all.begin(), all.end(), random);
                Board changed;
                for (const Change& c : all) {
                    if (options.size() >= 80) break;
                    if (!changed.set_fen(apply(b, c)) || changed.in_check() != b.in_check()) continue;
                    const auto then = causes_of(changed, which);
                    Option o{c, std::vector<char>(active.size())};
                    for (std::size_t k = 0; k < active.size(); ++k)
                        o.does[k] = active[k].s != NO_SQUARE && (c.from == active[k].s || c.to == active[k].s) ? 2 : !holds(links[active[k].link], then, active[k].s);
                    options.push_back(std::move(o));
                }
                std::vector<double> need(active.size());
                {
                    const std::lock_guard<std::mutex> lock(counting);
                    for (std::size_t k = 0; k < active.size(); ++k) need[k] = tally[active[k].link].takenAway >= WANTED * 2 ? 0.02 : 1.0 / (4 + tally[active[k].link].takenAway);
                }
                // Everything here was tested often enough.
                if (*std::max_element(need.begin(), need.end()) <= 0.02) continue;
                std::vector<const Option*> picked;
                std::vector<int> taken(active.size()), left(active.size());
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
                            for (std::size_t k = 0; k < active.size(); ++k) if (o.does[k] == 0 && taken[k] && !left[k]) worth += need[k];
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
                        left[k] += choice->does[k] == 0;
                    }
                    picked.push_back(new Option(*choice));
                    choice->does.clear();
                }
                std::vector<double> kept(active.size()), gone(active.size()), keptN(active.size()), goneN(active.size());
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
                        (o->does[k] ? gone : kept)[k] += there;
                        (o->does[k] ? goneN : keptN)[k] += 1;
                        if (!show.empty() && all_causes()[l.cause].key == show)
                            shown += "    " + l.text + (s == NO_SQUARE ? "" : " " + square_to_string(s)) + (o->does[k] ? "\n      gone: " : "\n      kept: ") + changed.fen() + (there ? "  idea" : "  no idea") + "\n";
                    }
                    delete o;
                }
                const std::lock_guard<std::mutex> lock(counting);
                if (!shown.empty()) std::printf("%s\n%s", b.fen().c_str(), shown.c_str());
                for (std::size_t k = 0; k < active.size(); ++k) {
                    Tally& a = tally[active[k].link];
                    a.takenAway += int(goneN[k]);
                    if (!goneN[k] || !keptN[k]) continue;
                    const double x = kept[k] / keptN[k], y = gone[k] / goneN[k];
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
