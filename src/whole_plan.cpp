#include "whole_plan.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <set>

#include "dream.h"
#include "key_target.h"
#include "king_danger.h"
#include "king_view.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "plan_why.h"
#include "recap.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr int VALUE[] = {1, 3, 3, 5, 9, 0};  // by PieceType
int many(Bitboard b) { return std::popcount(b); }
int material(const Board& b, Color c) {
    int n = 0;
    for (Bitboard p = b.pieces(c); p;) n += VALUE[int(type_of(b.piece_on(pop_lsb(p))))];
    return n;
}
Bitboard men_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
Bitboard sees(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
// The squares next to the king, and those in front of them.
Bitboard around(const Board& b, Color king) {
    const Square k = b.king_square(king);
    const Bitboard ring = king_attacks(k) | square_bb(k);
    return ring | (king == WHITE ? ring << 8 : ring >> 8);
}
Bitboard next_files(int f) { return (f > 0 ? file_bb(f - 1) : 0) | (f < 7 ? file_bb(f + 1) : 0); }

constexpr int SOON = 3;       // plies
constexpr std::size_t FORCED = 8;
// The part of the moves that goes at the king, to call it an attack: alone, or if the board
// gives a reason for it (their king is unsafe, or loses the pawns in front of it).
// With the key pawn in front of an unsafe king it's about the king anyway.
constexpr double ATTACK = 0.35, WITH_REASON = 0.23, WITH_KEY = 0.15;

// A pawn is taken, and then everything else on that square is traded: is the pawn won?
bool wins_there(const Board& b, const std::vector<Move>& game, std::size_t i) {
    const Color us = b.side_to_move();
    const auto lead = [&](const Board& at) { return material(at, us) - material(at, opposite(us)); };
    Board at = b;
    for (std::size_t k = i; k < game.size() && (k == i || game[k].to() == game[i].to()); ++k) at.make_move(game[k]);
    return lead(at) > lead(b);
}

// One game from the side of `us`: what happens, and at which ply first.
struct Told {
    std::map<std::pair<int, Square>, int> first;
    Bitboard pawns = 0;   // of the other side, taken for nothing (where they stand at the start)
    Bitboard soon = 0;    // ... by one of the first two moves: that's no plan, but what is on now
    int net = 0;          // material won in the end
    int all = 0, king = 0;  // own moves, and those about the other king
};
Told follow(const Board& start, const std::vector<Move>& game, Color us) {
    Told t;
    const Color them = opposite(us);
    std::array<Square, SQUARE_NB> who;  // which piece of the start stands there
    for (int s = 0; s < SQUARE_NB; ++s) who[std::size_t(s)] = start.piece_on(Square(s)) == NO_PIECE ? NO_SQUARE : Square(s);
    int ply = 0;
    const auto add = [&](Happening::Kind k, Square about) { t.first.try_emplace({int(k), about}, ply); };
    Board b = start;
    const auto aimed = [&](const Board& at, Bitboard zone) {
        int n = 0;
        for (Bitboard p = men_of(at, us); p;) n += (sees(at, pop_lsb(p)) & zone) != 0;
        return n;
    };
    for (std::size_t i = 0; i < game.size(); ++i, ++ply) {
        const Move m = game[i];
        const Color side = b.side_to_move();
        const PieceType type = type_of(b.piece_on(m.from()));
        const Square one = who[std::size_t(m.from())];
        const Square victim = m.flag() == EP_CAPTURE ? Square(int(m.to()) + (side == WHITE ? -8 : 8)) : m.to();
        const bool taken_back = i + 1 < game.size() && game[i + 1].to() == m.to(), takes_back = i && game[i - 1].to() == m.to() && game[i - 1].is_capture();
        const bool castles = type == KING && std::abs(file_of(m.to()) - file_of(m.from())) == 2;
        const Bitboard zone = around(b, them);
        Board then = b;
        then.make_move(m);
        if (side == us) {
            if (m.is_capture() && type_of(b.piece_on(victim)) == PAWN && !takes_back && who[std::size_t(victim)] != NO_SQUARE && (!taken_back || wins_there(b, game, i))) add(Happening::PAWN, who[std::size_t(victim)]), (ply < SOON ? t.soon : t.pawns) |= square_bb(who[std::size_t(victim)]);
            if (type == PAWN) {
                if (one != NO_SQUARE) add(Happening::PUSH, one);
                if (!m.is_capture() && (pawn_attacks(us, m.to()) & b.pieces(them, PAWN))) add(Happening::BREAK, m.to());
            } else if (castles) add(Happening::CASTLES, NO_SQUARE);
            else if (type != KING && one != NO_SQUARE) {
                add(Happening::MOVES, one);
                if (sees(then, m.to()) & zone) add(Happening::JOINS, one);
            }
            if (!b.in_check() && !takes_back) {
                ++t.all;
                t.king += then.in_check() || aimed(then, zone) > aimed(b, zone) || (square_bb(m.to()) & zone);
            }
        }
        who[std::size_t(victim)] = NO_SQUARE;
        who[std::size_t(m.to())] = one, who[std::size_t(m.from())] = NO_SQUARE;
        if (castles) {
            const bool shorter = file_of(m.to()) > file_of(m.from());
            const Square from = Square(int(m.from()) + (shorter ? 3 : -4)), to = Square(int(m.from()) + (shorter ? 1 : -1));
            who[std::size_t(to)] = who[std::size_t(from)], who[std::size_t(from)] = NO_SQUARE;
        }
        if (b.pieces(QUEEN) && !then.pieces(QUEEN)) add(Happening::QUEENS_GO, NO_SQUARE);
        for (int f = 0; f < 8; ++f) if ((b.pieces(PAWN) & file_bb(f)) && !(then.pieces(PAWN) & file_bb(f))) add(Happening::OPENS, Square(f));
        b = then;
    }
    if (b.pieces(QUEEN)) add(Happening::QUEENS_STAY, NO_SQUARE);
    const Bitboard zone = around(start, them);
    if (many(b.pieces(them, PAWN) & zone) < many(start.pieces(them, PAWN) & zone)) add(Happening::COVER, NO_SQUARE);
    const Board end = played(start, to_quiet_end(start, game));
    t.net = material(end, us) - material(end, them) - material(start, us) + material(start, them);
    return t;
}
// The pawns of which at least one falls in every game: the ones that always do, or else
// as few as possible that cover every game, those that fall most often first.
Bitboard falling(const std::vector<Told>& games) {
    Bitboard always = ~Bitboard(0), any = 0;
    int won = 0;
    for (const Told& t : games) always &= t.pawns, any |= t.pawns, won += t.net >= 1;
    if (games.empty() || won + 1 < int(games.size())) return 0;
    if (always) return always;
    std::vector<const Told*> open;
    for (const Told& t : games) open.push_back(&t);
    Bitboard set = 0;
    while (!open.empty()) {
        Square best = NO_SQUARE;
        int most = 0, all = 0;
        for (Bitboard p = any & ~set; p;) {
            const Square s = pop_lsb(p);
            const auto in = [&](const Told& t) { return (t.pawns & square_bb(s)) != 0; };
            const int left = int(std::count_if(open.begin(), open.end(), [&](const Told* t) { return in(*t); })), total = int(std::count_if(games.begin(), games.end(), in));
            if (total >= 2 && left && (left > most || (left == most && total > all))) best = s, most = left, all = total;
        }
        if (best == NO_SQUARE || many(set) == 3) return 0;
        set |= square_bb(best);
        std::erase_if(open, [&](const Told* t) { return (t->pawns & square_bb(best)) != 0; });
    }
    return set;
}
std::vector<Happening> common(const std::vector<Told>& games) {
    std::map<std::pair<int, Square>, Happening> all;
    for (const Told& t : games)
        for (const auto& [what, ply] : t.first) {
            Happening& h = all[what];
            h.kind = Happening::Kind(what.first), h.about = what.second, ++h.times, h.when += ply;
        }
    std::vector<Happening> often;
    for (auto& [what, h] : all) if (h.when /= h.times; h.times + 1 >= int(games.size()) && 2 * h.times > int(games.size())) often.push_back(h);
    std::stable_sort(often.begin(), often.end(), [](const Happening& a, const Happening& b) { return a.when < b.when; });
    return often;
}
// Pawns on the queenside (a to d) or on the kingside.
int on_wing(const Board& b, Color c, bool kingside) {
    const Bitboard wing = kingside ? file_bb(4) | file_bb(5) | file_bb(6) | file_bb(7) : file_bb(0) | file_bb(1) | file_bb(2) | file_bb(3);
    return many(b.pieces(c, PAWN) & wing);
}
}  // namespace

CashIn cash_in(const Board& start, const std::vector<Move>& line, const std::vector<std::vector<Move>>& games) {
    CashIn out;
    const Color us = start.side_to_move(), them = opposite(us);
    if (games.size() < 3) return out;
    const int all = int(games.size()), most = all - 1;
    // What becomes of each pawn in the engine's test games.
    std::array<int, 64> gone{};
    std::array<int, 2> past{}, more{};  // on the queenside and on the kingside
    int queens_off = 0;
    for (const auto& g : games) {
        Board at = start;
        std::array<int, 64> who;  // the square where the one that stands here now started
        for (int s = 0; s < 64; ++s) who[std::size_t(s)] = s;
        std::array<bool, 2> got{};
        std::array<int, 2> queened{};
        bool off = !start.pieces(QUEEN);
        for (std::size_t i = 0; i < g.size(); ++i) {
            const Move m = g[i];
            const Color side = at.side_to_move();
            const Square taken = m.flag() == EP_CAPTURE ? make_square(file_of(m.to()), rank_of(m.from())) : m.to();
            if (m.is_capture() && type_of(at.piece_on(taken)) == PAWN && (start.pieces(PAWN) & square_bb(Square(who[taken])))) ++gone[std::size_t(who[taken])];
            const bool pawn = type_of(at.piece_on(m.from())) == PAWN;
            who[m.to()] = who[m.from()];
            at.make_move(m);
            if (pawn && type_of(at.piece_on(m.to())) != PAWN && side == us) got[file_of(m.to()) >= 4] = true, ++queened[file_of(m.to()) >= 4];
            if (i < 10 && !at.pieces(QUEEN)) off = true;
            for (Bitboard p = at.pieces(us, PAWN); p;) {
                const Square s = pop_lsb(p);
                if (relative_rank(us, s) >= 3 && is_passed(at, us, s) && !is_passed(start, us, Square(who[s]))) got[file_of(s) >= 4] = true;
            }
        }
        for (const int k : {0, 1}) past[std::size_t(k)] += got[std::size_t(k)], more[std::size_t(k)] += on_wing(at, us, k) + queened[std::size_t(k)] > on_wing(at, them, k);
        queens_off += off;
    }
    // Only those that last count.
    Bitboard fallen = 0;
    for (Bitboard p = start.pieces(PAWN); p;) if (const Square s = pop_lsb(p); gone[s] >= most) fallen |= square_bb(s);
    const Bitboard mine = start.pieces(us, PAWN) & ~fallen, theirs = start.pieces(them, PAWN) & ~fallen;
    if (many(mine) <= many(theirs)) return out;
    const Bitboard kingside = file_bb(4) | file_bb(5) | file_bb(6) | file_bb(7);
    const auto named = [&](const auto& is_one) {  // the first move of the line with one of them
        Board at = start;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (is_one(at, line[i])) {
                out.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
                return "**" + move_text(at, line[i]) + "**";
            }
            at.make_move(line[i]);
        }
        return std::string();
    };
    std::string text, go;
    Bitboard passed = 0;
    for (Bitboard p = mine; p;) if (const Square s = pop_lsb(p); is_passed(start, us, s)) passed |= square_bb(s);
    if (passed) {
        // The one that has come furthest.
        const Square s = us == WHITE ? Square(63 - std::countl_zero(passed)) : lsb(passed);
        out.squares = passed;
        std::vector<std::string> on;
        for (Bitboard p = passed; p;) on.push_back(square_to_string(pop_lsb(p)));
        const bool several = on.size() > 1;
        text = "Your " + std::string(several ? "pawns" : "pawn") + " on " + listed(on) + (several ? " decide" : " decides") + " it: no pawn of " + name_of(them) + "'s can stop " + (several ? "them" : "it") + " any more, so a piece has to, and that piece is missing elsewhere.";
        // (One that has come further is what everybody looks at first.)
        for (Bitboard p = start.pieces(us, PAWN) & fallen; p;)
            if (const Square f = pop_lsb(p); is_passed(start, us, f) && relative_rank(us, f) > relative_rank(us, s)) {
                text += " (Not the one on " + square_to_string(f) + ": " + name_of(them) + " gets that one sooner or later.)";
                break;
            }
        go = named([&](const Board&, Move m) { return m.from() == s; });
        if (!go.empty()) text += " " + go + " sends it on its way.";
    } else {
        const int q = many(mine & ~kingside) - many(theirs & ~kingside), k = many(mine & kingside) - many(theirs & kingside);
        const bool right = k > q;
        if (k == q || more[right] < most) return out;
        const Bitboard wing = right ? kingside : ~kingside;
        const int a = many(mine & wing), b = many(theirs & wing);
        out.squares = mine & wing;
        text = "On the " + std::string(right ? "kingside" : "queenside") + " you have " + number_text(a) + (a == 1 ? " pawn" : " pawns") + " against " + (b ? number_text(b) : "none");
        // ("Three against one", and who counts on the board finds two?)
        std::vector<std::string> loose;
        for (const Color c : {us, them})
            for (Bitboard p = start.pieces(c, PAWN) & fallen & wing; p;) loose.push_back(std::string(c == us ? "yours on " : name_of(them) + "'s on ") + square_to_string(pop_lsb(p)));
        if (!loose.empty()) text += " without those that won't last (" + listed(loose) + ")";
        text += ". Push them together, and ";
        text += past[right] >= most ? "one of them gets past: that happens in " + (past[right] == all ? std::string("all") : number_text(past[right])) + " of the engine's " + std::to_string(all) + " test games." : "one of them can get past. Then a piece has to stop it.";
        go = named([&](const Board& at, Move m) { return at.side_to_move() == us && type_of(at.piece_on(m.from())) == PAWN && (square_bb(m.from()) & wing) && relative_rank(us, m.to()) >= 3; });
        if (!go.empty()) text += " " + go + " starts that.";
    }
    // The queens come off on the way?
    if (start.pieces(QUEEN) && queens_off >= most) {
        const std::vector<Move> kept = out.moves;
        Square where = NO_SQUARE;
        const std::string trade = named([&](const Board& at, Move m) { Board then = at; then.make_move(m); return !then.pieces(QUEEN) && (where = m.to(), true); });
        out.moves = kept;
        text = "First the queens come off" + (trade.empty() ? "" : ", on " + square_to_string(where) + " (" + trade + ")") + ". " + text;
    }
    out.text = text;
    return out;
}

std::string origin_text(const Board& start, const std::vector<Move>& line, int first, bool mate) {
    const Color us = start.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const std::size_t n = std::min(line.size(), std::size_t(std::max(0, first)));
    const Board end = played(start, {line.begin(), line.begin() + std::ptrdiff_t(n)});
    const int gain = (material(end, us) - material(end, them)) - (material(start, us) - material(start, them));
    if (gain < 1) return "";
    // Each place where something is taken: what both sides lost there, one after the other.
    struct Taken { std::string move; int worth; bool pawn; };
    std::vector<Taken> all;
    Board at = start;
    for (std::size_t i = 0; i < n; ++i) {
        const Board before = at;
        const int had = material(at, us) - material(at, them);
        at.make_move(line[i]);
        const int change = material(at, us) - material(at, them) - had;
        if (!change) continue;
        if (i && !all.empty() && line[i - 1].to() == line[i].to() && line[i - 1].is_capture()) {
            all.back().worth += change;
            if (!all.back().worth) all.pop_back();
            else all.back().pawn = false;
        } else all.push_back({"**" + move_text(before, line[i]) + "**", change, line[i].flag() == EP_CAPTURE || (before.piece_on(line[i].to()) != NO_PIECE && type_of(before.piece_on(line[i].to())) == PAWN)});
    }
    std::vector<std::string> won, lost;
    bool pawns = true, lost_pawns = true;
    for (const Taken& t : all) {
        (t.worth > 0 ? won : lost).push_back(t.move);
        (t.worth > 0 ? pawns : lost_pawns) &= t.pawn && std::abs(t.worth) == 1;
    }
    if (won.empty() || won.size() > 3) return "";
    std::string text = mate ? they + " can only stop the mate by giving something up. " : material(start, us) > material(start, them) ? "Not all of that is there yet. " : "You don't have that yet. ";
    text += listed(won) + (pawns ? won.size() > 1 ? " win a pawn each" : " wins a pawn" : won.size() > 1 ? " win it" : " wins it");
    if (lost_pawns && !lost.empty() && lost.size() < 3) text += ", and " + they + " gets " + (lost.size() > 1 ? "two" : "one") + " back with " + listed(lost);
    return text + ".";
}

bool WholePlan::stays(const Asset& a) const { return a.now && a.times == int(games.size()); }
bool WholePlan::fades(const Asset& a) const {
    using I = Imbalance;
    const I::Kind k = a.what.kind;
    return a.now && a.times <= (k == I::MATERIAL || k == I::DEVELOPMENT || k == I::SPACE || k == I::BETTER_ROOKS ? 1 : 0);
}
const Asset* WholePlan::asset(Imbalance::Kind kind, Color good) const {
    for (const Asset& a : assets) if (a.what.kind == kind && a.what.good == good) return &a;
    return nullptr;
}
const Happening* WholePlan::find(Happening::Kind kind, Square about, bool mine) const {
    for (const Happening& h : mine ? yours : theirs) if (h.kind == kind && (about == NO_SQUARE || h.about == about)) return &h;
    return nullptr;
}

WholePlan read_games(const Board& start, std::vector<std::vector<Move>> games) {
    WholePlan w;
    w.start = start;
    const Color us = start.side_to_move();
    std::vector<Told> mine, theirs;
    for (const auto& g : games) mine.push_back(follow(start, g, us)), theirs.push_back(follow(start, g, opposite(us)));
    w.yours = common(mine), w.theirs = common(theirs);
    w.falls = falling(mine), w.lost = falling(theirs);
    std::vector<int> nets;
    int all = 0, king = 0;
    for (const Told& t : mine) nets.push_back(t.net), all += t.all, king += t.king;
    std::sort(nets.begin(), nets.end());
    if (!nets.empty()) w.net = nets[nets.size() > 1];
    w.atKing = all ? double(king) / all : 0;
    // Who has what, now and in the end.
    for (const Imbalance& i : balance_of(start).all) if (i.worth >= told_from(i.kind)) w.assets.push_back({i, true, 0});
    std::vector<Asset> later;
    for (const auto& g : games)
        for (const Imbalance& i : balance_of(played(start, to_quiet_end(start, g))).all) {
            if (i.worth < told_from(i.kind)) continue;
            const auto same = [&](const Asset& a) { return a.what.kind == i.kind && a.what.good == i.good; };
            if (const auto at = std::find_if(w.assets.begin(), w.assets.end(), same); at != w.assets.end()) ++at->times;
            else if (const auto then = std::find_if(later.begin(), later.end(), same); then != later.end()) ++then->times;
            else later.push_back({i, false, 1});
        }
    for (const Asset& a : later) if (a.times == int(games.size())) w.assets.push_back(a);
    w.games = std::move(games);
    return w;
}

bool is_head_start(const WholePlan& w) { return w.now >= 60 && w.passed <= 0.4 * w.now && !w.reply.empty() && !w.reply[0].is_capture(); }
bool is_lasting(const WholePlan& w) { return w.now >= 60 && w.passed >= 0.7 * w.now; }

namespace {
bool rook_for_pieces(const Board& b, Color c) {
    const Color o = opposite(c);
    return many(b.pieces(c, ROOK)) > many(b.pieces(o, ROOK)) && many(b.pieces(o, KNIGHT) | b.pieces(o, BISHOP)) > many(b.pieces(c, KNIGHT) | b.pieces(c, BISHOP));
}
// Does a pawn that goes there open this file, once the pawns are traded?
bool may_open(const Board& b, Color us, Square to, int file) {
    const Bitboard hit = pawn_attacks(us, to) & b.pieces(opposite(us), PAWN);
    return (hit & file_bb(file)) || (hit && file == file_of(to));
}
// (What isn't a trade of pawns, but loses one, costs too much anyway. Not with a pawn in
// front of your own king, while the queens are there: our engine called such a push as good
// as the best move, and Stockfish gave it 0.9 pawns less. And not with an edge pawn: the
// other side can leave it alone or go past it. In Stockfish's games the file was open after
// only 3 of 9 of those.)
std::vector<Move> opening_pushes(const Board& b) {
    std::vector<Move> all;
    const Color us = b.side_to_move();
    if (!rook_for_pieces(b, us) || b.in_check()) return all;
    const Square k = b.king_square(us);
    MoveList legal;
    generate_legal_moves(b, legal);
    for (const Move m : legal)
        if (type_of(b.piece_on(m.from())) == PAWN && !m.is_capture() && file_of(m.from()) % 7 && (std::abs(int(file_of(m.from())) - int(file_of(k))) > 1 || !b.pieces(opposite(us), QUEEN)) && !m.is_promotion() && (pawn_attacks(us, m.to()) & b.pieces(opposite(us), PAWN)) && int(all.size()) < WholePlanner::TRIES) all.push_back(m);
    return all;
}
// A piece (no pawn) of the side to move can be taken, and that costs at least two pawns.
bool hanging(const Board& b) {
    for (Bitboard p = men_of(b, b.side_to_move()); p;) if (exchange(b, pop_lsb(p), opposite(b.side_to_move())) >= 200) return true;
    return false;
}
}  // namespace

// ---- The games ----
WholePlanner::WholePlanner(const Board& from, const std::vector<Move>& line, int score) : start(from), score(score) {
    // Taking, taking back and getting out of check come first: that's no plan. Nor is it to
    // save a piece that is attacked. (And with a free move they would simply take it.)
    Board saving = start;  // the first moment that is good enough, if there's always one
    int other = -1;
    for (std::size_t k = 0;; k += 2) {
        if (k >= line.size() || k > FORCED) {
            if (other < 0) { finished = true; return; }
            start = saving, first = other, best = line[std::size_t(other)];
            break;
        }
        const bool taken_back = k + 1 < line.size() && line[k + 1].to() == line[k].to();
        if (!line[k].is_capture() && !start.in_check() && !taken_back) {
            if (!hanging(start)) { first = int(k), best = line[k]; break; }
            if (other < 0) other = int(k), saving = start;
        }
        start.make_move(line[k]);
        if (k + 1 < line.size()) start.make_move(line[k + 1]);
    }
    if (is_over(start) || is_over(played(start, {best}))) { finished = true; return; }
    now = pass_from(start);
    if (is_over(now) || now.in_check()) passed = score, passing = false, next_game();
}
int WholePlanner::nodes() const { return passing || (found && games.empty()) ? PASS : int(PLAY * PART[games.size() - 1]); }
double WholePlanner::progress() const {
    if (finished) return 1;
    if (passing) return 0;
    if (found) return 0.99;
    return 0.05 + 0.94 * (double(games.size() - 1) + double(games.back().size()) / PLIES) / WholePlan::GAMES;
}
void WholePlanner::next_game() {
    if (int(games.size()) == WholePlan::GAMES) { finish(); return; }
    games.push_back({best});
    now = played(start, {best});
}
void WholePlanner::finish() {
    found = read_games(start, std::move(games));
    games.clear();
    found->first = first, found->now = score, found->passed = passed, found->reply = reply;
    tries = opening_pushes(start);
    next_push();
}
void WholePlanner::next_push() {
    games.clear();
    if (tries.empty()) finished = true, std::stable_sort(found->pushes.begin(), found->pushes.end(), [](const auto& a, const auto& b) { return a.points > b.points; });
    else now = played(start, {tries.back()});
}
void WholePlanner::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    if (found) {
        // First: is it about as good? Then: is the file open after it, each time?
        const Move push = tries.back();
        if (games.empty()) {
            tried = lines.empty() ? 0 : points(flipped(lines[0].score));
            if (tried >= points(LineScore{score, 0}) - AS_GOOD) { games.push_back({push}); return; }
        } else {
            if (!lines.empty() && !lines[0].moves.empty()) {
                games.back().push_back(lines[0].moves[0]);
                now.make_move(lines[0].moves[0]);
                if (int(games.back().size()) < SHORT && !is_over(now)) return;
            }
            if (int(games.size()) < SHORT_GAMES) { games.push_back({push}), now = played(start, {push}); return; }
            for (int file = 0; file < 8; ++file)
                if (may_open(start, start.side_to_move(), push.to(), file) && std::all_of(games.begin(), games.end(), [&](const std::vector<Move>& g) { return !(file_bb(file) & played(start, g).pieces(PAWN)); })) { found->pushes.push_back({push, file, tried}); break; }
        }
        tries.pop_back();
        next_push();
        return;
    }
    if (passing) {
        passing = false, passed = score;
        if (!lines.empty()) {
            const LineScore s = lines[0].score;
            passed = -(s.mateIn ? (s.mateIn > 0 ? 3000 : -3000) : s.cp), reply = lines[0].moves;
        }
        next_game();
        return;
    }
    if (!lines.empty() && !lines[0].moves.empty()) {
        games.back().push_back(lines[0].moves[0]);
        now.make_move(lines[0].moves[0]);
        if (int(games.back().size()) < PLIES && !is_over(now)) return;
    }
    next_game();
}

// ---- In words ----
namespace {
// A piece that can neither protect `where` now nor after one safe quiet move.
bool too_far(const Board& b, Square s, Bitboard where) {
    const Color c = color_of(b.piece_on(s));
    if (sees(b, s) & where) return false;
    const Bitboard gone = b.occupied() & ~square_bb(s);
    for (Bitboard t = sees(b, s) & ~b.pieces(c); t;) {
        const Square to = pop_lsb(t);
        if (!(piece_attacks(b.piece_on(s), to, gone | square_bb(to)) & where)) continue;
        Board at = b;
        if (at.side_to_move() != c) { if (at.in_check()) return false; at.make_null_move(); }
        MoveList legal;
        generate_legal_moves(at, legal);
        for (const Move m : legal) {
            if (m.from() != s || m.to() != to) continue;
            at.make_move(m);
            if (exchange(at, to, opposite(c)) <= 0) return false;
            break;
        }
    }
    return true;
}
std::string bold(const Board& start, const std::vector<Move>& line, std::size_t i) { return "**" + move_text(played(start, {line.begin(), line.begin() + std::ptrdiff_t(i)}), line[i]) + "**"; }
std::string one_of_text(const std::vector<std::string>& all) {
    std::string s = listed(all);
    if (const std::size_t at = s.rfind(" and "); at != std::string::npos) s.replace(at, 5, " or ");
    return s;
}
// What is wrong with the pawns in front of a king: gone, or moved up. Empty if nothing is.
std::string shield_text(const Board& b, Color c, Bitboard* squares) {
    const Square k = b.king_square(c);
    if (relative_rank(c, k) > 1) return "";
    if (const int f = file_of(k); f == 3 || f == 4) {
        *squares |= square_bb(k);
        return name_of(c) + "'s king is still in the middle" + (b.pieces(c, PAWN) & file_bb(f) ? "." : ", with no pawn in front of it.");
    }
    std::vector<std::string> gone, up;
    Bitboard moved = 0;
    for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f) {
        const Bitboard own = b.pieces(c, PAWN) & file_bb(f);
        const std::string letter(1, char('a' + f));
        if (!own) gone.push_back(letter + "-pawn");
        else if (Square s = lsb(own); relative_rank(c, s) != 1 && many(own) == 1) up.push_back(letter), moved |= square_bb(s);
    }
    const std::string king = name_of(c) + "'s king";
    if (gone.empty() && up.size() < 2) return "";
    *squares |= moved | square_bb(k);
    std::string text;
    if (!gone.empty()) text = king + " has no " + one_of_text(gone) + " in front of it any more";
    if (!up.empty()) {
        for (std::string& l : up) l += "-";
        const std::string pawns = "the " + listed(up) + (up.size() > 1 ? "pawns have" : "pawn has") + " moved up";
        text += text.empty() ? capital(pawns) + " and left " + king + " behind" : ", and " + pawns;
    }
    return text + ".";
}
std::string pawns_on(Bitboard p) { return (many(p) > 1 ? "the pawns on " : "the pawn on ") + squares_text(p); }
std::string one_of(Bitboard p) {
    std::string s = squares_text(p);
    if (const std::size_t at = s.rfind(" and "); at != std::string::npos) s.replace(at, 5, " or ");
    return s;
}
// "**17... Kh7** protects it. Then **18. Nb5** attacks the queen and the pawn on a7, and
// **19. Nxa7** wins that pawn." Empty if the answer doesn't hold the pawn, or nothing is
// won for it within `soon` plies.
std::string defence_text(const Board& b, const std::vector<Move>& line, Square pawn, std::size_t soon, Bitboard& squares) {
    if (line.size() < 5) return "";
    const Color us = b.side_to_move(), them = opposite(us);
    const auto at = [&](std::size_t i) { return played(b, {line.begin(), line.begin() + std::ptrdiff_t(i)}); };
    const auto lead = [&](const Board& x) { return material(x, us) - material(x, them); };
    const Board before = at(1), after = at(2);
    const Move answer = line[1];
    const bool away = answer.from() == pawn, holds = !away && many(after.attackers_to(pawn) & after.pieces(them)) > many(before.attackers_to(pawn) & before.pieces(them));
    if (!away && !holds) return "";
    // What falls instead?
    for (std::size_t i = 2; i < line.size() && i <= soon; i += 2) {
        const Board x = at(i);
        const Move m = line[i];
        if (!m.is_capture() || m.to() == answer.to() || (i + 1 < line.size() && line[i + 1].is_capture()) || lead(at(i + 1)) <= lead(before)) continue;
        if (type_of(x.piece_on(m.to())) != PAWN && lead(at(i + 1)) < lead(before) + 1) continue;
        const std::string won = piece_on_text(x, m.to());
        squares |= square_bb(answer.to()) | square_bb(m.to());
        std::string text = "**" + move_text(before, answer) + "** " + (away ? "pushes it out of danger" : "protects it") + ". Then ";
        if (i > 2) {
            const std::string first = facts_text(move_facts(after, line[2], {line.begin() + 3, line.begin() + 4}, answer), 30, 1);
            text += "**" + move_text(after, line[2]) + "** " + (first.empty() ? "comes first" : first) + ", and ";
        }
        return text + "**" + move_text(x, m) + "** wins the " + won + ".";
    }
    return "";
}
}  // namespace

PlanText plan_text(const WholePlan& w, const std::vector<Move>& line, const KeyTarget* key, const std::vector<std::vector<Move>>& answers, const std::vector<Move>& as_good) {
    PlanText t;
    const Board& b = w.start;
    const Color us = b.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const Square k = b.king_square(them);
    const Bitboard zone = around(b, them);

    // ---- What the pieces go for ----
    Bitboard joins = 0;
    for (const Happening& h : w.yours) if (h.kind == Happening::JOINS) joins |= square_bb(h.about);
    const std::optional<TargetPlan> hunt = key ? target_plan(b, *key, line) : std::nullopt;
    const Bitboard main = hunt ? square_bb(key->square) : 0;
    const bool queens = w.find(Happening::QUEENS_STAY) != nullptr, // (In front of a king in the middle the pawns are traded anyway.)
               opens = w.find(Happening::COVER) != nullptr && b.game_phase() >= 12 && file_of(k) != 3 && file_of(k) != 4;
    const Asset* exposed = w.asset(Imbalance::KING, us);
    const bool unsafe = exposed && exposed->now;
    // (No attack without the queen: not if the games, or the line, trade it.)
    const bool trades = w.find(Happening::QUEENS_GO) || !played(b, {line.begin(), line.begin() + std::ptrdiff_t(std::min<std::size_t>(line.size(), 12))}).pieces(us, QUEEN);
    // (And a king that simply castles isn't attacked.)
    const bool leaves = w.find(Happening::CASTLES, NO_SQUARE, false) != nullptr;
    // (And early on, while it can still castle, only if the games really go for it.)
    const bool home = (b.castling_rights() & (them == WHITE ? 3 : 12)) && (w.now < 80 || w.atKing < ATTACK);
    const bool king = many(joins) >= 2 && !trades && !leaves && !home && (w.atKing >= ATTACK || ((opens || (main & zone) || unsafe) && w.atKing >= WITH_REASON) || ((main & zone) && unsafe && w.atKing >= WITH_KEY));
    const Told told = follow(b, {line.begin(), line.begin() + std::ptrdiff_t(std::min<std::size_t>(line.size(), 14))}, us);
    // With what the line wins, if it's about pawns anyway: it was looked at much longer.
    Bitboard falls = w.falls;
    if ((falls || king) && told.net >= 1) for (Bitboard p = told.pawns; p && many(falls) < 3;) falls |= square_bb(pop_lsb(p));
    // (If the line that is told never takes one of them, then one fell in only 1 of 3
    // positions; if it does, in 11 of 14.)
    if (!king && !main && !(falls & told.pawns)) falls = 0;
    const Bitboard near = falls & zone;
    const Bitboard start = main ? main : king && many(near) == 1 && ((near & told.pawns) || !(falls & told.pawns)) ? near : 0, rest = falls & ~start;
    const std::string kings = they + "'s king on " + square_to_string(k), everything = they + " can hardly hold everything";
    std::string instead = !rest ? "" : " If " + they + " holds on to it, the pawn on " + one_of(rest) + " falls instead: " + everything + ".";
    // The other side holds on to that pawn: does something else fall then?
    PlanRow defends{"If " + they + " defends", "", 0, {}};
    if (many(start) == 1 && !line.empty()) {
        std::vector<std::vector<Move>> tries;
        for (const std::vector<Move>& a : answers) if (!a.empty() && a[0] == line[0]) tries.push_back(a);
        const std::size_t longer = tries.size();  // (those were looked at much longer)
        for (const std::vector<Move>& g : w.games) if (g[0] == line[0]) tries.push_back(g);
        for (std::size_t i = 0; i < tries.size() && defends.text.empty(); ++i)
            if (defends.text = defence_text(b, tries[i], lsb(start), i < longer ? 10 : 8, defends.squares); !defends.text.empty()) defends.moves.assign(tries[i].begin(), tries[i].begin() + std::ptrdiff_t(std::min<std::size_t>(tries[i].size(), 5)));
    }
    if (!defends.text.empty()) {
        if (rest) defends.text += " " + everything + ".";
        instead.clear();
    }
    std::string aim;
    if (king && start) aim = "Go for " + kings + ", starting with " + pawns_on(start) + "." + instead;
    else if (king && many(falls) > 1) aim = "Go for " + kings + " and the weak pawns at the same time. " + everything + ": sooner or later the pawn on " + one_of(falls) + " falls.";
    else if (king && falls) aim = "Go for " + kings + ", and win " + pawns_on(falls) + " on the way.";
    else if (king) aim = opens ? "Break up the pawns in front of " + kings + ", and get at it." : "Go for " + kings + ".";
    else if (start) aim = (told.pawns & start ? "Win " : "Go for ") + pawns_on(start) + "." + instead;
    else if (many(falls) > 1) aim = "Go for " + pawns_on(falls) + " at the same time: " + they + " can hardly hold " + (many(falls) == 2 ? "both" : "them all") + ".";
    else if (falls) aim = (told.pawns & falls ? "Win " : "Go for ") + pawns_on(falls) + ".";

    // ---- Who has what, and does it last? ----
    using I = Imbalance;
    struct Side { std::vector<const Asset*> fading, staying; Bitboard squares = 0; };
    const auto side = [&](Color c) {
        Side s;
        for (const Asset& a : w.assets) {
            if (a.what.good != c) continue;
            const I::Kind kind = a.what.kind;
            const bool passing = kind == I::DEVELOPMENT || kind == I::BETTER_MINORS || kind == I::BETTER_ROOKS || kind == I::BETTER_QUEEN || kind == I::SPACE || kind == I::KING;
            if (passing && w.fades(a) && s.fading.size() < 2) s.fading.push_back(&a), s.squares |= a.what.squares;
            if ((kind == I::MATERIAL || kind == I::PASSED_PAWN || kind == I::PAWNS) && w.stays(a) && s.staying.size() < 2) s.staying.push_back(&a), s.squares |= a.what.squares;
        }
        return s;
    };
    const Side mine = side(us), other = side(them);
    const Asset *extra = w.asset(I::MATERIAL, us), *missing = w.asset(I::MATERIAL, them);
    if (extra && !extra->now) extra = nullptr;
    if (missing && !missing->now) missing = nullptr;
    const auto low = [](std::string s) { if (s.rfind("Your ", 0) == 0) s[0] = 'y'; return s; };
    const auto names = [&](const std::vector<const Asset*>& all) { std::vector<std::string> l; for (const Asset* a : all) l.push_back(a->what.kind == I::KING ? "the danger to " + (a->what.good == us ? they + "'s" : std::string("your")) + " king" : low(to_you(a->what.name, us))); return listed(l); };
    // ("Your rook and two pawns for a knight" are more than one, too; "your extra material
    // (a knight and two pawns)" isn't.)
    const auto are = [](const std::vector<const Asset*>& all) {
        const std::string& name = all[0]->what.name;
        return all.size() > 1 || all[0]->what.many || (name.find(" and ") < name.find(" for ") && name.find(" for ") != std::string::npos);
    };
    const auto has = [](const std::vector<const Asset*>& all, I::Kind kind) { return std::any_of(all.begin(), all.end(), [&](const Asset* a) { return a->what.kind == kind; }); };
    // What a piece of theirs has going for it: "Black's strong bishop" is {"Black's bishop",
    // "strong"}. If that fades, the bishop is still there, and the text must not sound as if
    // it wasn't.
    const auto apart = [](const std::string& name) {
        for (const std::string how : {"better", "more active", "strong"})
            if (const std::size_t at = name.find(" " + how + " "); at != std::string::npos) return std::pair(name.substr(0, at) + name.substr(at + how.size() + 1), how);
        return std::pair(name, std::string());
    };
    // "Your extra pawn lasts, but Black's lead in development doesn't."
    const auto lasts_but = [&](const std::string& what, bool several, const std::vector<const Asset*>& fading) {
        std::string text = what + (several ? " last" : " lasts");
        const auto [who, how] = apart(names(fading));
        if (fading.size() == 1 && !how.empty()) return text + ". " + capital(who) + (are(fading) ? " are " : " is ") + how + " only for now: in about ten moves that's over.";
        return text + ", but " + names(fading) + (are(fading) ? " don't." : " doesn't.");
    };
    // "Your extra pawn won't last: it's gone in about ten moves." But "your better rooks are
    // gone" would sound as if the rooks were.
    const auto over_soon = [&](const std::vector<const Asset*>& all) {
        const std::string name = capital(names(all));
        if (const auto [who, how] = apart(name); all.size() == 1 && !how.empty()) return who + (are(all) ? " are " : " is ") + how + " only for now: in about ten moves that's over.";
        return name + (are(all) ? " won't last: they're" : " won't last: it's") + " gone in about ten moves.";
    };
    // What is there, and what can be seen of it: "Your pieces are ready, and Black's aren't:
    // Black's bishop on c8 isn't developed yet".
    const auto ready = [&](const std::vector<const Asset*>& all, Color c) {
        const std::string own = c == us ? "Your" : they + "'s", foe = c == us ? they + "'s" : "yours";
        std::vector<std::string> first, last;
        std::string rest;
        for (const Asset* a : all) {
            std::string d = low(to_you(a->what.detail, us));
            const I::Kind kind = a->what.kind;
            if (kind == I::KING) { rest += " " + capital(to_you(a->what.name, us)) + (d.empty() ? "" : ": " + d) + "."; continue; }
            for (const char* subject : {"together they ", "they ", "it "}) if (d.rfind(subject, 0) == 0) { d.clear(); break; }  // (numbers of squares)
            if (kind == I::DEVELOPMENT || (kind == I::BETTER_MINORS && has(all, I::DEVELOPMENT))) first.insert(kind == I::DEVELOPMENT ? first.begin() : first.end(), d);
            else last.push_back(kind == I::SPACE ? (c == us ? "You have" : they + " has") + std::string(" more space") + (d.empty() ? "" : ": " + d)
                                : a->what.name.find("etter") == std::string::npos ? (d.empty() ? "" : capital(d))
                                : own + (kind == I::BETTER_MINORS ? a->what.name.find("better bishop") != std::string::npos && a->what.name.find("bishops") == std::string::npos ? " bishop does" : a->what.name.ends_with("better knight") ? " knight does" : " knights and bishops do" : kind == I::BETTER_ROOKS ? a->what.many ? " rooks do" : " rook does" : " queen does") + " more than " + foe + (d.empty() ? "" : ": " + d));
        }
        std::erase(first, "");
        // (The same piece twice: "isn't developed yet", and "can hardly move".)
        if (first.size() > 1) std::erase_if(first, [&](const std::string& d) {
            const std::size_t on = d.find(" on ");
            return &d != &first[0] && on != std::string::npos && on >= 6 && first[0].find(d.substr(on - 6, 12)) != std::string::npos;
        });
        std::string s;
        if (has(all, I::DEVELOPMENT)) {
            // (Two of your own are still at home as well? Then they aren't ready, only more.)
            const auto at_home = [&](Color side) {
                const int low = side == WHITE ? 0 : 56;
                return many((b.pieces(side, KNIGHT) & (square_bb(Square(low + 1)) | square_bb(Square(low + 6)))) | (b.pieces(side, BISHOP) & (square_bb(Square(low + 2)) | square_bb(Square(low + 5)))));
            };
            s = at_home(c) > 1 ? (c == us ? "You have" : they + " has") + std::string(" more pieces out") : own + " pieces are ready, and " + foe + " aren't";
            // (One that has an "and" itself is a sentence of its own.)
            const bool plain = std::none_of(first.begin(), first.end(), [](const std::string& d) { return d.find(", and ") != std::string::npos; });
            if (plain) s += (first.empty() ? "" : ": " + listed(first)) + ".";
            else for (std::size_t i = 0; i < first.size(); ++i) s += (i ? " " + capital(first[i]) : ": " + first[i]) + ".";
        }
        for (const std::string& l : last) if (!l.empty()) s += (s.empty() ? "" : " ") + l + ".";
        return s + (s.empty() && !rest.empty() ? rest.substr(1) : rest);
    };

    // A knight or bishop from the first rank.
    const auto gets_out = [&](const Happening& h) {
        if (h.kind != Happening::MOVES || !(square_bb(h.about) & (us == WHITE ? 0xFFULL : 0xFFULL << 56))) return false;
        const PieceType type = type_of(b.piece_on(h.about));
        return type == KNIGHT || type == BISHOP;
    };
    // A file that is open in the end, whatever is played, rooks that need it, and the push
    // that does it: one that comes in the games or in the line, or that is about as good as
    // the best move right now.
    struct Opening { Square push; int file; std::string reason; bool sure; };
    const auto opening = [&]() -> std::optional<Opening> {
        const int rooks = many(b.pieces(us, ROOK));
        if (!rooks) return std::nullopt;
        const std::string shape = !rook_for_pieces(b, us) ? "" : "You have one rook more, and " + they + " has " + (many(b.pieces(them, KNIGHT) | b.pieces(them, BISHOP)) - many(b.pieces(us, KNIGHT) | b.pieces(us, BISHOP)) > 1 ? "more knights and bishops" : "one minor piece more") + " for it. Rooks need open lines: on closed files they do nothing, and there the other pieces are stronger.";
        for (const Happening& h : w.yours)
            for (const Happening& o : w.yours)
                if (!shape.empty() && h.kind == Happening::BREAK && o.kind == Happening::OPENS && may_open(b, us, h.about, int(o.about))) return Opening{h.about, int(o.about), shape, true};
        if (!w.pushes.empty()) return Opening{w.pushes[0].move.to(), w.pushes[0].file, shape, false};
        std::vector<Square> pushes;
        const auto may = [&](const Board& at, Move m) {
            if (type_of(at.piece_on(m.from())) == PAWN && !m.is_capture() && (pawn_attacks(us, m.to()) & at.pieces(them, PAWN))) pushes.push_back(m.to());
        };
        Board at = b;
        for (std::size_t i = 0; i < line.size() && i < 9; ++i) {
            if (at.side_to_move() == us) may(at, line[i]);
            at.make_move(line[i]);
        }
        for (const Move m : as_good) if (color_of(b.piece_on(m.from())) == us) may(b, m);
        for (const Happening& h : w.yours) if (h.kind == Happening::BREAK) pushes.push_back(h.about);
        int file = -1;
        Square push = NO_SQUARE;
        for (const Square p : pushes) {
            // (The push that's on the file next to it takes the pawn there with it.)
            for (const Happening& h : w.yours)
                if (const int f = int(h.about); push == NO_SQUARE && h.kind == Happening::OPENS && may_open(b, us, p, f)) push = p, file = f;
        }
        if (push == NO_SQUARE) return std::nullopt;
        std::string reason;
        if (!shape.empty()) reason = shape;
        else if (const Asset* better = w.asset(I::BETTER_ROOKS, us); better && better->now && w.now >= 0) reason = ready({better}, us) + " Another open file helps you more than " + they + ".";
        else return std::nullopt;
        return Opening{push, file, reason, w.find(Happening::BREAK, push) != nullptr};
    };
    PlanRow goal{"", aim, falls | main | (king ? square_bb(k) : 0), {}}, built{"What it's built on", "", 0, {}}, how{"How", "", 0, {}}, now{"Why now", "", 0, {}}, end{"Where it leads", "", 0, {}};
    const auto add = [](PlanRow& row, const std::string& s) { if (!s.empty()) row.text += (row.text.empty() ? "" : " ") + s; };
    // A pawn of yours right next to their king: "Your pawn on h6 takes g7 away from it".
    const auto next_to_it = [&] {
        const auto clamp = king_clamp_of(b, us);
        if (!clamp || !clamp->mate) return;
        add(built, "Your pawn on " + square_to_string(clamp->pawn) + clamp_text(b, *clamp).substr(2) + ".");
        built.squares |= square_bb(clamp->pawn) | square_bb(clamp->takes) | clamp->guards;
    };
    const std::string down = material_text(b, us).text;  // "You're down a pawn"
    const auto uses = [&](const std::vector<const Asset*>& all) { for (const Asset* a : all) t.uses.push_back(to_you(a->what.name, us)); };
    // Is one free move enough? (Ours says that 60% of the lead goes then: Stockfish agreed
    // in 43 of 45.)
    if (is_head_start(w)) {
        now.text = they + " needs only one free move, **" + move_text(pass_from(b), w.reply[0]) + "**, and " + (w.passed < 40 ? "your lead is gone." : "most of your lead is gone.");
        now.squares = square_bb(w.reply[0].from()) | square_bb(w.reply[0].to());
    }

    // (Only "go for the king", and nothing to begin with? A file for the rooks says more.
    // And so does a push that was tested.)
    std::optional<Opening> open = opening();
    // (A passed pawn that runs in the best line is a plan already: no try with another pawn.)
    bool runs = false;
    for (std::size_t i = 0; i < line.size() && i < 10 && !runs; i += 2) {
        const Square from = line[i].from();
        runs = i + 2 < line.size() && type_of(b.piece_on(from)) == PAWN && is_passed(b, us, from) && std::any_of(line.begin() + std::ptrdiff_t(i) + 2, line.end(), [&](Move m) { return m.from() == line[i].to(); });
    }
    if (open && !open->sure && runs) open.reset();
    if (open && !main && ((king && !start && !falls) || !w.pushes.empty())) aim.clear(), goal.text.clear(), goal.squares = 0;
    // More pawns than they have, and that lasts: how do they win?
    const CashIn cashed_in = extra && w.stays(*extra) ? cash_in(b, line, w.games) : CashIn();
    const bool cashed = !cashed_in.text.empty();
    if (!aim.empty()) {
        t.kind = king ? PlanText::KING : PlanText::TARGETS, t.complete = true;
        // ---- What it's built on ----
        std::vector<const Asset*> lead;
        for (const Asset& a : w.assets)
            if (const I::Kind kind = a.what.kind; a.now && a.what.good == us && lead.size() < 2 && (kind == I::DEVELOPMENT || kind == I::BETTER_MINORS || kind == I::BETTER_ROOKS || kind == I::BETTER_QUEEN || kind == I::SPACE)) lead.push_back(&a), built.squares |= a.what.squares;
        uses(lead);
        std::string more = ready(lead, us);
        // (Two knights for a rook and two pawns is no less.)
        if (missing && material(b, them) > material(b, us)) add(built, down + (more.empty() ? "." : ", but " + low(more))), uses({missing});
        else add(built, more);
        std::vector<std::string> bare, own, held;  // nothing protects them; only the king does
        for (const KeyTarget& target : targets_of(b, us)) {
            // (What it's all about stands on the board already, with who protects it.)
            if (!(square_bb(target.square) & (start ? start : falls)) || (square_bb(target.square) & main)) continue;
            const std::string at = square_to_string(target.square);
            if (!target.guards) (target.king ? own : bare).push_back(at);
            else if (many(target.guards) == 1) (target.guards & b.pieces(KING) ? own : held).push_back(target.guards & b.pieces(KING) ? at : "only the " + piece_on_text(b, lsb(target.guards)) + " protects " + at);
            else if (target.never) held.push_back("no pawn can ever protect " + at);
            else continue;
            built.squares |= square_bb(target.square) | target.guards;
        }
        if (!own.empty()) held.insert(held.begin(), "only the king can protect " + listed(own));
        if (!bare.empty()) held.insert(held.begin(), "nothing protects " + one_of_text(bare));
        if (!held.empty()) add(built, capital(listed(held)) + ".");
        if (king) {
            const KingView v = king_view(b, them);
            Bitboard moved = 0;
            next_to_it();
            const std::string pawns = shield_text(b, them, &moved);
            if (v.weight >= KingView::ENOUGH && !v.cover.empty()) add(built, "Around the king, " + v.cover + "."), built.squares |= v.squares;
            else add(built, pawns), built.squares |= moved;
            if (unsafe) uses({exposed});
        }
        std::vector<std::string> far;
        Bitboard idle = 0;
        for (Bitboard p = men_of(b, them); p;) if (const Square s = pop_lsb(p); too_far(b, s, king ? zone : falls | main)) far.push_back(piece_on_text(b, s)), idle |= square_bb(s);
        if (far.size() >= 2) {
            static const char* const NUMBER[] = {"", "", "Two", "Three", "Four", "Five", "Six", "Seven"};
            if (far.size() <= 3) add(built, they + "'s " + listed(far) + " are too far away to help.");
            else if (far.size() + 1 < std::size(NUMBER) && int(far.size()) < many(men_of(b, them))) add(built, std::string(NUMBER[far.size()]) + " of " + they + "'s pieces are too far away to help.");
            else add(built, "None of " + they + "'s pieces is close enough to help.");
            built.squares |= idle;
        }

        // ---- How it's done: the moves of the line that serve it ----
        Bitboard moved = 0;
        if (hunt) {
            // "Win the pawn on g6. **17. Nh4** attacks it, and **20. Nxg6** takes it."
            const std::size_t at = hunt->goal.find(". ");
            std::string text = hunt->goal.substr(at + 2);
            if (const std::size_t it = text.find(" attacks it"); it != std::string::npos) text.replace(it, 11, " attacks " + square_to_string(key->square));
            add(how, text), how.moves = hunt->moves, how.squares |= hunt->squares;
            for (std::size_t i = 0; i < hunt->moves.size(); i += 2) moved |= square_bb(hunt->moves[i].from());
            for (const KeyTarget::Way& j : key->join) if (text.find(piece_on_text(b, j.from)) != std::string::npos) moved |= square_bb(j.from);
        } else {
            std::vector<std::string> steps;
            Board at = b;
            std::map<Square, Square> from;  // where a piece of the line stood at the start
            for (std::size_t i = 0; i < line.size() && i < 11; ++i) {
                const Move m = line[i];
                const Square one = from.count(m.from()) ? from[m.from()] : m.from();
                Board then = at;
                then.make_move(m);
                if (const PieceType type = type_of(at.piece_on(m.from())); at.side_to_move() == us) {
                    const Bitboard before = type == PAWN ? 0 : sees(at, m.from()), after = type == PAWN ? pawn_attacks(us, m.to()) : sees(then, m.to());
                    const bool serves = (falls & (square_bb(m.to()) | (after & ~before))) || (king && type != KING && (then.in_check() || ((after & ~before) & zone)));
                    if (serves && steps.size() < 3 && !(i && line[i - 1].to() == m.to())) {
                        // What it does at once, and not what comes of it in the end.
                        const std::vector<MoveFact> facts = move_facts(at, m, {line.begin() + std::ptrdiff_t(i) + 1, line.begin() + std::ptrdiff_t(std::min(line.size(), i + 3))}, i ? line[i - 1] : Move());
                        const std::string what = facts_text(facts, 30, 1);
                        // (There and back again: "**42. Nc7** attacks a6, **44. Nc7** attacks b5". Then only the last one.)
                        const std::string move = move_text(at, m), same = move.substr(move.find(' ')) + "** ";
                        if (!what.empty() && what.find("away from") == std::string::npos) std::erase_if(steps, [&](const std::string& s) { return s.find(same) != std::string::npos; }), steps.push_back("**" + move + "** " + what), how.squares |= square_bb(m.to()), moved |= square_bb(one), how.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
                    }
                }
                from.erase(m.to()), from[m.to()] = one;
                at = then;
            }
            std::string text;
            for (std::size_t i = 0; i < steps.size(); ++i) text += (i == 0 ? "" : i + 1 == steps.size() ? ", and " : ", ") + steps[i];
            if (!text.empty()) add(how, text + ".");
        }
        // With which move of the line does a piece get at the king? " (**20. Rf3**)", or nothing.
        const auto joins_with = [&](Square s) -> std::string {
            Board at = b;
            for (std::size_t i = 0; i < line.size() && i < 16; ++i) {
                Board then = at;
                then.make_move(line[i]);
                if (line[i].from() == s && at.side_to_move() == us) {
                    if (then.in_check() || (sees(then, line[i].to()) & zone)) return " (**" + move_text(at, line[i]) + "**)";
                    s = line[i].to();
                } else if (line[i].to() == s) return "";  // taken
                at = then;
            }
            return "";
        };
        if (king) {
            std::vector<std::string> who, storm;
            for (const Happening& h : w.yours) if (h.kind == Happening::JOINS && !(square_bb(h.about) & moved)) who.push_back(piece_on_text(b, h.about) + joins_with(h.about)), how.squares |= square_bb(h.about);
            const std::string too = how.text.empty() ? "." : ", too.";
            if (!who.empty()) add(how, "Your " + listed(who) + (who.size() > 1 ? " take part" : " takes part") + too);
            // Pawns that go at the king: with an unsafe king in front of them, Stockfish
            // pushed pawns on that wing 1.6 times as often as the other side did.
            for (const Happening& h : w.yours)
                if (h.kind == Happening::PUSH && h.times == int(w.games.size()) && std::abs(file_of(h.about) - file_of(k)) <= 2 && std::abs(file_of(h.about) - file_of(b.king_square(us))) > 1)
                    storm.push_back(std::string(1, char('a' + file_of(h.about))) + "-"), how.squares |= square_bb(h.about);
            if (!storm.empty()) add(how, "And the " + listed(storm) + (storm.size() > 1 ? "pawns go" : "pawn goes") + " forward to open lines for them.");
        }

        // ---- Why now ----
        if (now.text.empty() && !lead.empty() && std::all_of(lead.begin(), lead.end(), [&](const Asset* a) { return w.fades(*a); })) now.text = over_soon(lead);
        else if (now.text.empty() && is_lasting(w) && many(men_of(b, us)) >= 4) now.name = "No hurry", now.text = "Even if " + they + " could move twice in a row, you'd still be better. So bring up everything you have before you strike.";

        // ---- What you have in the end ----
        if (hunt && !hunt->gain.empty()) add(end, "With that pawn gone" + hunt->gain.substr(hunt->gain.find(",")));
        const int behind = material(b, them) - material(b, us);
        std::vector<std::string> all;
        // (That the pawn is won has been said: then only what is more than that.)
        if (w.net >= 1 && !(hunt && !end.text.empty() && w.net == 1 && behind >= 0)) all.push_back(behind <= 0 ? w.net <= 2 ? "you've won a pawn" : "you've won material" : w.net < behind ? "you've won back some of the material" : w.net > behind ? "you're ahead in material instead of behind" : behind == 1 ? "you've won your pawn back" : "the material is even again");
        if (opens && !(hunt && key->cover)) all.push_back(they + "'s king has lost pawns in front of it");
        if (king && queens) all.push_back("the queens are still on, so the attack goes on");
        const bool said = all.size() == 1 && all[0] == "you've won a pawn" && goal.text.find("in the pawn on") != std::string::npos;  // "win the pawn on a4"
        if (!all.empty() && !said && !(all.size() == 1 && king && queens)) add(end, "If it works, after about ten moves " + listed(all) + ".");
    } else if (missing && w.fades(*missing) && material(b, them) > material(b, us)) {
        t.kind = PlanText::WIN_BACK, uses({missing});
        goal.text = std::string("Win the ") + (material(b, them) - material(b, us) == 1 && down.find("pawn") != std::string::npos ? "pawn" : "material") + " back first.";
        goal.squares |= missing->what.squares;
        add(built, down + ", but " + they + " can't keep " + (missing->what.many ? "that." : "it."));
        add(built, ready(mine.fading, us)), uses(mine.fading);
        // The move that gets it.
        const int behind = material(b, them) - material(b, us);
        Board at = b;
        for (std::size_t i = 0; i < line.size() && i < 13; ++i) {
            Board then = at;
            then.make_move(line[i]);
            if (at.side_to_move() == us && line[i].is_capture() && material(then, them) - material(then, us) <= 0 && behind > 0 && !(i + 1 < line.size() && line[i + 1].is_capture())) {
                how.text = "**" + move_text(at, line[i]) + "** does that.", how.squares = square_bb(line[i].to()), how.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
                break;
            }
            at = then;
        }
        t.complete = !how.text.empty();
    } else if (extra && w.fades(*extra) && material(b, us) > material(b, them)) {
        t.kind = PlanText::LET_GO, uses({extra});
        goal.text = "Don't tie your pieces to the extra " + std::string(extra->what.many ? "material" : "pawn") + ".";
        goal.squares |= extra->what.squares;
        add(built, down + ", but " + they + " can win " + (extra->what.many ? "that" : "it") + " back whatever you do. What counts is what you get for the time that takes.");
    } else if (open) {
        const auto [push, file, reason, sure] = *open;
        t.kind = PlanText::OPEN_UP, t.complete = true;
        if (const Asset* rooks = w.asset(I::BETTER_ROOKS, us); rooks && rooks->now) uses({rooks});
        goal.text = std::string(sure ? "Open" : "Try to open") + " the " + file_text(file) + " for your " + (many(b.pieces(us, ROOK)) > 1 ? "rooks" : "rook") + " with the pawn push to " + square_to_string(push) + ".";
        goal.squares |= square_bb(push) | (file_bb(file) & b.pieces(PAWN));
        add(built, reason), built.squares |= b.pieces(us, ROOK);
        if (king) {
            Bitboard moved = 0;
            next_to_it();
            add(built, shield_text(b, them, &moved)), built.squares |= moved | square_bb(k);
            if (unsafe) uses({exposed});
        }
        const Bitboard hit = pawn_attacks(us, push) & b.pieces(them, PAWN);
        std::string text = "The push";
        const auto tested = std::find_if(w.pushes.begin(), w.pushes.end(), [push](const WholePlan::Push& p) { return p.move.to() == push; });
        if (tested != w.pushes.end()) text = "**" + move_text(b, tested->move) + "** is about as good as **" + move_text(b, line.empty() ? w.games[0][0] : line[0]) + "**. It", how.moves = {tested->move};
        for (std::size_t i = 0; i < line.size(); i += 2) if (line[i].to() == push && type_of(played(b, {line.begin(), line.begin() + std::ptrdiff_t(i)}).piece_on(line[i].from())) == PAWN) {
            text = "**" + move_text(played(b, {line.begin(), line.begin() + std::ptrdiff_t(i)}), line[i]) + "**", how.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
            break;
        }
        add(how, text + (hit ? " attacks " + pawns_on(hit) + "." : " offers a trade of pawns.") + (sure ? " Once" : " If") + " those pawns are traded, the " + file_text(file) + " is open, and your " + (many(b.pieces(us, ROOK)) > 1 ? "rooks get" : "rook gets") + " in there.");
        how.squares |= hit | square_bb(push);
    } else if (!mine.staying.empty() && !other.fading.empty()) {
        t.kind = PlanText::SIT_TIGHT, uses(mine.staying), uses(other.fading);
        const bool castles = w.find(Happening::CASTLES) != nullptr;
        std::string first;
        if (has(other.fading, I::KING)) first = castles ? "Castle" : "Bring your king to safety";
        else if (has(other.fading, I::DEVELOPMENT)) first = castles ? "Get your pieces out and castle" : "Get your pieces out";
        else if (w.find(Happening::QUEENS_GO)) first = "Trade the queens";
        // (One free move for them, and nothing is left of it? Then there is no time yet.)
        const std::string what = names(mine.staying), stays = lasts_but(capital(what), are(mine.staying), other.fading);
        const bool urgent = first.empty() && is_head_start(w) && !line.empty();
        t.waits = first.empty() && !urgent;
        if (urgent) {
            const std::string threat = "**" + move_text(pass_from(b), w.reply[0]) + "**";
            goal.text = "Answer the threat of " + threat + " first. " + stays;
            how.text = "**" + move_text(b, line[0]) + "** is the best answer.", how.moves = {line[0]}, how.squares = square_bb(line[0].to());
            now.text = "If " + they + " gets to play it for free, " + (w.passed < 40 ? "your lead is gone." : "most of your lead is gone.");
        } else if (cashed && first.empty()) goal.text = "Win with " + names({extra}) + (mine.staying.size() > 1 ? "." : ": " + lasts_but(are(mine.staying) ? "they" : "it", are(mine.staying), other.fading)), t.cashes_in = true;
        else goal.text = first.empty() ? stays : first + " first, and win with " + what + " later.";
        t.complete = !first.empty() || urgent || cashed || w.now >= 100;
        if (!first.empty() && cashed) end.text = cashed_in.text, end.squares = cashed_in.squares;
        if (!first.empty()) add(built, stays);
        add(built, ready(other.fading, them));
        goal.squares |= mine.squares, built.squares |= other.squares;
    } else if (!mine.fading.empty() && mine.fading[0]->what.kind != I::KING && w.now > (other.staying.empty() ? -100 : -300)) {
        const bool act = !other.staying.empty(), space = mine.fading[0]->what.kind == I::SPACE;
        t.kind = act ? PlanText::ACT : PlanText::USE, uses(mine.fading);
        if (act) uses(other.staying);
        goal.text = space && !w.find(Happening::BREAK) ? "Keep " + they + " short of space." : "Use " + names(mine.fading) + " while " + (are(mine.fading) ? "they last." : "it lasts.");
        goal.squares |= mine.squares;
        add(built, ready(mine.fading, us));
        // (Only what a player would call a lead: "your rook is better for ten moves" makes nobody hurry.)
        const I::Kind best = mine.fading[0]->what.kind;
        if (best == I::DEVELOPMENT || best == I::MATERIAL || best == I::KING) t.hurry = act ? capital(names(other.staying)) + (are(other.staying) ? " stay, but " : " stays, but ") + names(mine.fading) + (are(mine.fading) ? " are" : " is") + " gone in about ten moves." : over_soon(mine.fading);
        if (act || !space) add(built, act ? "But " + names(other.staying) + (are(other.staying) ? " stay" : " stays") + ", and what you have for it doesn't: it's gone in about ten moves." : "In about ten moves that's over.");
    } else if (const Happening* push = w.find(Happening::BREAK); push && has(other.fading, I::SPACE)) {
        t.kind = PlanText::BREAK_FREE, t.complete = true, uses(other.fading);
        goal.text = "Free yourself with the pawn push to " + square_to_string(push->about) + ".";
        goal.squares |= other.squares | square_bb(push->about);
        add(built, ready(other.fading, them) + " Once the pawns are traded, that's over.");
    } else if (has(other.fading, I::DEVELOPMENT) && w.now < 100 && (w.find(Happening::CASTLES) || std::any_of(w.yours.begin(), w.yours.end(), [&](const Happening& h) { return gets_out(h); }))) {
        std::vector<std::string> out;
        for (const Happening& h : w.yours)
            if (gets_out(h) && out.size() < 3) out.push_back(piece_on_text(b, h.about)), goal.squares |= square_bb(h.about);
        const bool castles = w.find(Happening::CASTLES) != nullptr;
        t.kind = PlanText::CATCH_UP, t.complete = true, uses(other.fading);
        goal.text = "Catch up first: " + (out.empty() ? std::string("castle") : "get your " + listed(out) + " out" + (castles ? " and castle" : "")) + ".";
        add(built, they + " is ahead in development. But once that's done, nothing is left of it.");
    } else if (!mine.staying.empty() && w.now >= 60 && !is_head_start(w)) {
        t.kind = PlanText::HOLD, t.complete = is_lasting(w) || cashed, t.waits = true, uses(mine.staying);
        if (cashed) goal.text = "Win with " + names({extra}) + ".", goal.squares |= extra->what.squares, t.cashes_in = true;
        else {
            const std::string what = names(mine.staying);
            goal.text = capital(what) + (are(mine.staying) ? " last, and " : " lasts, and ") + (!other.staying.empty() ? "that counts for more than " + names(other.staying) : they + " has nothing for " + (are(mine.staying) ? "them" : "it")) + ".", goal.squares |= mine.squares;
        }
    } else if (!other.fading.empty() && w.now > -200) {
        t.kind = PlanText::OUTLAST, uses(other.fading);
        goal.text = "Outlast " + names(other.fading) + ".", goal.squares |= other.squares;
        add(built, ready(other.fading, them) + " But in about ten moves that's over, if you don't rush.");
    } else return t;
    if (t.cashes_in) how.text = cashed_in.text, how.squares = cashed_in.squares, how.moves = cashed_in.moves;
    for (const PlanRow& row : {goal, built, how, defends, now, end}) if (!row.text.empty()) t.rows.push_back(row);
    return t;
}
