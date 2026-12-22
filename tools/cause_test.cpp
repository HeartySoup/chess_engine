// Is a cause really the reason for an idea? Take a position where both are
// there, change the board a little so that the cause is gone, and let the
// engine play it out again. If the cause matters, the idea should go too.
//
// But any change disturbs the play. So each position is changed twice, with
// the same kind of change (moving a pawn a square, say): once so that the
// cause is gone, and once so that it's still there. What counts is the
// difference between the two.
//
//   cause_test LINKS POSITIONS [--each N] [--nodes N] [--threads N] [--out FILE] [--show]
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
// The same kind of change: the same piece moved, added or taken away.
int change_kind(const Change& c) { return c.piece * 3 + (c.from == NO_SQUARE ? 1 : c.to == NO_SQUARE ? 2 : 0); }

bool holds(const Link& l, const Board& b, Square s) {
    const Scene scene(b);
    for (int c : {l.cause, l.second}) {
        if (c < 0) continue;
        const Bitboard where = all_causes()[c].find(scene);
        if (l.kind == WHOLE ? !where : !(where >> s & 1)) return false;
    }
    return true;
}
bool happens(const Link& l, const Board& b, Square s, const std::vector<Move>& line) {
    const Row row = make_row(b, line);
    if (l.kind == WHOLE) return row.any >> l.effect & 1;
    return row.where[l.effect] >> (b.side_to_move() == BLACK ? s ^ 56 : s) & 1;
}

struct Tally { int pairs = 0, kept = 0, gone = 0; double sum = 0, squares = 0; std::string examples; };

}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::vector<std::string> files;
    std::string outFile = "data/cause_test.tsv";
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3), each = 100;
    std::uint64_t nodes = 100000;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--each" && i + 1 < argc) each = std::atoi(argv[++i]);
        else if (a == "--nodes" && i + 1 < argc) nodes = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--out" && i + 1 < argc) outFile = argv[++i];
        else if (a == "--show") show = true;
        else files.push_back(a);
    }
    if (files.size() != 2) { std::printf("cause_test LINKS POSITIONS [--each N] [--nodes N] [--threads N] [--out FILE] [--show]\n"); return 1; }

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

    // Where each link's cause and idea are both there.
    struct Job { int link; std::size_t position; Square s; };
    std::vector<std::vector<Job>> found(links.size());
    in_parallel(threads, links.size(), [&](std::size_t n) {
        std::mt19937 random(unsigned(n) + 1);
        const Link& l = links[n];
        std::vector<std::size_t> order(positions.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::shuffle(order.begin(), order.end(), random);
        for (std::size_t p : order) {
            if (int(found[n].size()) >= each * 2) break;  // some will turn out not to be changeable
            const Board& b = positions[p].start;
            const Row row = make_row(b, positions[p].line);
            if (!(row.any >> l.effect & 1)) continue;
            if (l.kind == WHOLE) { if (holds(l, b, NO_SQUARE)) found[n].push_back({int(n), p, NO_SQUARE}); continue; }
            std::vector<Square> at;
            for (int s = 0; s < 64; ++s)
                if (kind_of(b, Square(s)) == l.kind && (row.where[l.effect] >> (b.side_to_move() == BLACK ? s ^ 56 : s) & 1) && holds(l, b, Square(s))) at.push_back(Square(s));
            if (!at.empty()) found[n].push_back({int(n), p, at[random() % at.size()]});
        }
    });
    std::vector<Job> jobs;
    for (int k = 0; k < each * 2; ++k) for (const auto& f : found) if (k < int(f.size())) jobs.push_back(f[k]);

    std::vector<Tally> tally(links.size());
    std::mutex counting;
    std::atomic<int> done{0};
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < jobs.size();) {
                const Job& j = jobs[k];
                const Link& l = links[j.link];
                { const std::lock_guard<std::mutex> lock(counting); if (tally[j.link].pairs >= each) continue; }
                std::mt19937 random(unsigned(k) * 7919 + 13);
                const Board& b = positions[j.position].start;
                std::vector<Change> all = changes(b, j.s);
                std::shuffle(all.begin(), all.end(), random);
                tt.clear();
                const SearchReport before = look(b, 30000, 1, tt);
                if (is_mate_score(before.score)) continue;
                // Not a change that gives something away: the game has to stay
                // about as good for both sides.
                auto fair = [&](const Board& x) {
                    if (over(x)) return false;
                    tt.clear();
                    const SearchReport r = look(x, 30000, 1, tt);
                    return !is_mate_score(r.score) && std::abs(r.score - before.score) <= 100;
                };
                Board gone, kept;
                Change goneBy{}, keptBy{};
                int tries = 0;
                bool ready = false;
                for (const Change& c : all) {
                    if (tries >= 6) break;
                    if (!gone.set_fen(apply(b, c)) || gone.in_check() != b.in_check() || holds(l, gone, j.s)) continue;
                    ++tries;
                    if (!fair(gone)) continue;
                    // The same kind of change that leaves the cause: with the
                    // same piece if possible, or the nearest of its kind.
                    std::vector<Change> like;
                    for (const Change& o : all) if (change_kind(o) == change_kind(c) && !(o.from == c.from && o.to == c.to)) like.push_back(o);
                    std::stable_sort(like.begin(), like.end(), [&](const Change& x, const Change& y) { return (x.from == c.from && c.from != NO_SQUARE) > (y.from == c.from && c.from != NO_SQUARE); });
                    int more = 0;
                    for (const Change& o : like) {
                        if (more >= 6) break;
                        if (!kept.set_fen(apply(b, o)) || kept.in_check() != b.in_check() || !holds(l, kept, j.s)) continue;
                        ++more;
                        if (!fair(kept)) continue;
                        goneBy = c; keptBy = o;
                        ready = true;
                        break;
                    }
                    if (ready) break;
                }
                if (!ready) continue;
                tt.clear();
                const std::vector<Move> goneLine = play_out(gone, {}, nodes, tt);
                tt.clear();
                const std::vector<Move> keptLine = play_out(kept, {}, nodes, tt);
                const int g = happens(l, gone, j.s, goneLine), h = happens(l, kept, j.s, keptLine);
                const std::lock_guard<std::mutex> lock(counting);
                Tally& a = tally[j.link];
                ++a.pairs;
                a.kept += h;
                a.gone += g;
                a.sum += h - g;
                a.squares += (h - g) * (h - g);
                if (show && a.pairs <= 4)
                    a.examples += "    " + b.fen() + (j.s == NO_SQUARE ? "" : "  at " + square_to_string(j.s)) + "\n      kept: " + kept.fen() + (h ? "  idea" : "  no idea") + "\n      gone: " + gone.fen() + (g ? "  idea" : "  no idea") + "\n";
                if (++done % 1000 == 0) { std::printf("%d pairs\n", int(done)); std::fflush(stdout); }
            }
        });
    for (std::thread& t : pool) t.join();

    std::ofstream out(outFile, std::ios::binary);
    out << "effect\tabout\tcause\tand\tpairs\tkept\tgone\tdifference\terror\n";
    for (std::size_t n = 0; n < links.size(); ++n) {
        const Tally& a = tally[n];
        if (!a.pairs) { std::printf("no pairs: %s\n", links[n].text.c_str()); continue; }
        const double mean = a.sum / a.pairs, error = std::sqrt(std::max(a.squares / a.pairs - mean * mean, 0.0) / a.pairs);
        char line[400];
        std::snprintf(line, sizeof line, "%s\t%d\t%.3f\t%.3f\t%.3f\t%.3f\n", links[n].text.c_str(), a.pairs, double(a.kept) / a.pairs, double(a.gone) / a.pairs, mean, error);
        out << line;
        if (show) std::printf("%s%s\n", line, a.examples.c_str());
    }
    return 0;
}
