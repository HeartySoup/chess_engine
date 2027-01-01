#include "theme.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "evaluate.h"
#include "movegen.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr Bitboard DARK = 0xAA55AA55AA55AA55ULL;
constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
int count_of(Bitboard b) { return std::popcount(b); }
bool is_minor(PieceType t) { return t == KNIGHT || t == BISHOP; }
bool is_heavy(PieceType t) { return t == ROOK || t == QUEEN; }

Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
// The squares a piece can go to without being taken by a pawn.
int room(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return count_of(attacks_from(b, s) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c)));
}
Bitboard ranks(Color c, int low, int high) {  // as c counts them, from 0
    Bitboard all = 0;
    for (int s = 0; s < 64; ++s) if (relative_rank(c, Square(s)) >= low && relative_rank(c, Square(s)) <= high) all |= square_bb(Square(s));
    return all;
}
// How many of c's pieces and pawns aim at these squares, together.
int aim(const Board& b, Bitboard target, Color c) {
    int n = 0;
    while (target) n += count_of(b.attackers_to(pop_lsb(target)) & b.pieces(c));
    return n;
}
// The king and the squares around it, and two ranks more towards us.
Bitboard king_zone(const Board& b, Color owner) {
    const Square k = b.king_square(owner);
    Bitboard zone = king_attacks(k) | square_bb(k);
    return zone | (owner == WHITE ? zone << 8 : zone >> 8);
}
// Own pawns on the bishop's color that can't move on.
Bitboard fixed_pawns(const Board& b, Color c, Bitboard color) {
    return b.pieces(c, PAWN) & color & (c == WHITE ? b.pieces(PAWN) >> 8 : b.pieces(PAWN) << 8);
}

// What a move does for a theme.
enum How { NOTHING, LANDS, AIMS, TAKES_GUARD, TAKES, TRADES_OFF, PUSHES, OPENS, GETS_OUT, CASTLES, IMPROVES, BREAKS, SUPPORTS };
struct Help { How how = NOTHING; double worth = 0; };

// `piece`: for a PIECE theme, where that piece stands now.
Help help(const Theme& t, const Board& b, Move m, Square piece) {
    const Color us = t.side, them = opposite(us);
    const Square to = m.to();
    const PieceType mover = type_of(b.piece_on(m.from()));
    const Bitboard there = square_bb(to), T = t.target;
    const bool takesPiece = m.is_capture() && m.flag() != EP_CAPTURE && type_of(b.piece_on(to)) != PAWN;
    Board a = b;
    a.make_move(m);
    // Not if it just gives the piece away.
    const auto safe = [&] {
        const Bitboard who = a.attackers_to(to) & a.pieces(them);
        if (!who || mover == KING) return true;
        for (Bitboard w = who; w;) if (VALUE[int(type_of(a.piece_on(pop_lsb(w))))] < VALUE[int(mover)]) return false;
        return a.is_attacked(to, us);
    };
    // It trades off a knight or bishop that looked after the target.
    const auto takes_guard = [&] { return takesPiece && is_minor(type_of(b.piece_on(to))) && mover != QUEEN && mover != PAWN && mover != KING && (attacks_from(b, to) & T) && !(there & T); };
    // The mover aims at more of the target than before.
    const auto aims = [&](int least) { return count_of(attacks_from(a, to) & T) >= count_of(attacks_from(b, m.from()) & T) + least; };

    switch (t.kind) {
        case Theme::SQUARE:
            // (Not the queen: it's too easily chased away to settle anywhere.)
            if ((there & T) && (is_minor(mover) || mover == ROOK)) return safe() ? Help{LANDS, mover == ROOK ? 0.8 : 1} : Help{};
            if (takes_guard()) return {TAKES_GUARD, 0.6};
            if (is_minor(mover) && aims(1) && safe()) return {AIMS, 0.5};
            if (mover != KING && aim(a, T, us) > aim(b, T, us) && safe()) return aims(1) ? Help{AIMS, 0.3} : Help{OPENS, 0.2};
            return {};
        case Theme::COLOR:
            if ((there & T) && mover != PAWN && mover != KING) return safe() ? Help{LANDS, 1} : Help{};
            if (takes_guard()) return {TAKES_GUARD, 0.6};
            if ((mover == QUEEN || mover == KNIGHT || mover == BISHOP) && aims(2) && safe()) return {AIMS, 0.6};
            return {};
        case Theme::GOOD_KNIGHT:
            if (mover == KNIGHT && (there & T) && safe()) return {LANDS, 1};
            if (takesPiece && VALUE[int(mover)] == VALUE[int(type_of(b.piece_on(to)))] && mover != KNIGHT) return {TRADES_OFF, 0.7};
            return {};
        case Theme::BISHOPS:
            if (mover == PAWN && (m.is_capture() || (pawn_attacks(us, to) & b.pieces(them, PAWN)))) return {PUSHES, 0.8};
            if (mover == BISHOP && !m.is_capture() && room(a, to) >= room(b, m.from()) + 2) return {IMPROVES, 0.7};
            return {};
        case Theme::PAWN:
            if (m.is_capture() && (there & T)) return {TAKES, 1};
            if (takes_guard()) return {TAKES_GUARD, 0.8};
            if (aim(a, T, us) > aim(b, T, us) && safe()) return aims(1) ? Help{AIMS, 0.8} : Help{OPENS, 0.6};
            return {};
        case Theme::FILE:
            if (is_heavy(mover) && (there & T) && file_of(m.from()) != file_of(to) && safe()) return {LANDS, mover == ROOK ? 1 : 0.4};  // (the queen goes everywhere)
            return {};
        case Theme::KING:
            if (takes_guard()) return {TAKES_GUARD, 0.6};
            if (mover == PAWN && std::abs(file_of(to) - file_of(b.king_square(them))) <= 1 && relative_rank(us, to) >= 3) return {PUSHES, relative_rank(us, to) >= 4 ? 0.8 : 0.5};
            if (mover != PAWN && mover != KING && aims(1) && safe()) return {AIMS, 0.8};
            return {};
        case Theme::PASSED:
            // (The target is the way it has to go; the pawn stands right behind it.)
            if (mover == PAWN && ((square_bb(m.from()) | there) & T) && !m.is_capture()) return {PUSHES, 1};
            if (mover == PAWN && (there & T)) return {PUSHES, 1};
            if (mover != PAWN && aims(1) && safe()) return {AIMS, 0.5};
            return {};
        case Theme::BLOCKADE:
            if (mover != PAWN && (there & T) && safe()) return {m.is_capture() ? TAKES : LANDS, 1};
            if (mover != PAWN && aims(1) && safe()) return {AIMS, 0.6};
            return {};
        case Theme::DEVELOP: {
            const Bitboard home = us == WHITE ? RANK_1_BB : RANK_8_BB;
            if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) return {CASTLES, 1};
            if (is_minor(mover) && (square_bb(m.from()) & home) && !(there & home)) return {GETS_OUT, 1};
            return {};
        }
        case Theme::TRADES:
            if (takesPiece && VALUE[int(mover)] == VALUE[int(type_of(b.piece_on(to)))]) return {TRADES_OFF, 1};
            return {};
        case Theme::BREAK: {
            // The target: their pawn, and the squares next to it from where a pawn of ours attacks it.
            const Bitboard pawn = T & b.pieces(them, PAWN), from = T & ~pawn;
            if (mover == PAWN && (there & pawn) && m.is_capture() && (square_bb(m.from()) & from)) return {TAKES, 0.8};
            if (mover == PAWN && !m.is_capture() && (there & from) && (pawn_attacks(us, to) & pawn)) return {BREAKS, 1};
            if (mover == PAWN && !m.is_capture() && (file_bb(file_of(to)) & from & ahead_of(us, to))) return {PUSHES, 0.6};
            if (mover != PAWN && mover != KING && aim(a, from, us) > aim(b, from, us) && safe()) return {SUPPORTS, 0.4};
            return {};
        }
        case Theme::SPACE:
            if (mover == PAWN && !m.is_capture() && (there & T)) return {PUSHES, 1};
            return {};
        case Theme::KING_WALK: {
            if (mover != KING) return {};
            // Up the board, or towards the middle.
            const auto worth = [&](Square s) { return std::min(4, relative_rank(us, s)) * 2 + std::min(file_of(s), 7 - file_of(s)); };
            return worth(to) > worth(m.from()) ? Help{GETS_OUT, 1} : Help{};  // (it needn't stay: it walks on)
        }
        case Theme::PIECE:
            if (m.from() != piece) return {};
            return !m.is_capture() && safe() && room(a, to) >= room(b, m.from()) + 2 ? Help{IMPROVES, 1} : Help{};
        default: return {};
    }
}

// Going somewhere only counts if the piece stays there for a while.
bool must_stay(How h) { return h == LANDS || h == AIMS || h == IMPROVES || h == SUPPORTS; }

bool forced(const Board& b, Move m, Move last) { return b.in_check() || (m.is_capture() && !last.is_null() && last.is_capture() && last.to() == m.to()); }

// Goes through a line: each own move that is a choice, with what it does.
template <class See>
void walk(const Theme& t, const Board& start, const std::vector<Move>& line, See see) {
    Board b = start;
    Move last;
    Square origin[SQUARE_NB];
    for (int s = 0; s < SQUARE_NB; ++s) origin[s] = Square(s);
    Theme now = t;
    Square piece = t.kind == Theme::PIECE ? lsb(t.target) : NO_SQUARE;
    int own = 0;
    for (std::size_t i = 0; i < line.size() && i < 16; ++i) {
        const Move m = line[i];
        if (b.side_to_move() == t.side) {
            ++own;
            // What was there to be taken may be gone.
            if (t.kind == Theme::PAWN && !(b.pieces(opposite(t.side), PAWN) & t.target)) return;
            if (t.kind == Theme::KING) now.target = king_zone(b, opposite(t.side));
            // Does the piece stay for a move at least?
            const auto stays = [&] {
                Board a = b;
                a.make_move(m);
                if (i + 1 < line.size()) a.make_move(line[i + 1]);
                if (a.piece_on(m.to()) == NO_PIECE || color_of(a.piece_on(m.to())) != t.side) return i + 2 < line.size() && line[i + 2].to() == m.to();  // (another one takes its place)
                return i + 2 >= line.size() || line[i + 2].from() != m.to();
            };
            if (!forced(b, m, last)) see(now, b, m, origin[m.from()], piece, own, stays());
            if (m.from() == piece) piece = m.to();
        } else if (m.to() == piece) piece = NO_SQUARE;
        origin[m.to()] = origin[m.from()];
        last = m;
        b.make_move(m);
    }
}

struct Collector {
    const Board& b;
    Color us, them;
    int phase;
    std::vector<Theme> found;

    void add(Theme::Kind kind, std::string title, std::string because, Bitboard target) {
        Theme t{};
        t.kind = kind; t.side = us; t.title = std::move(title); t.because = std::move(because); t.target = target;
        found.push_back(std::move(t));
    }
    std::string their(const char* what) const { return name_of(them) + "'s " + what; }

    void squares() {
        const Bitboard never = never_guarded(b, them);
        for (Bitboard h = (holes(b, them) | (pawn_attacks_of(b, us) & never & ranks(us, 3, 5))) & ~b.pieces(them); h;) {
            const Square s = pop_lsb(h);
            if (file_of(s) == 0 || file_of(s) == 7) continue;  // hardly worth a plan
            const bool ours = (b.pieces(us) & square_bb(s)) != 0;
            const std::string name = square_to_string(s);
            add(Theme::SQUARE, (ours ? "Build on " : "Use the weak square ") + (ours ? the_piece(b, s).substr(4) + (the_piece(b, s).find(" on ") == std::string::npos ? " on " + name : "") : name),
                "No " + std::string(them == WHITE ? "white" : "black") + " pawn can guard " + name + " any more" + (ours ? ", so it can only be chased away by pieces." : ", so a piece there is hard to chase away."), square_bb(s));
        }
        // A whole color: only if their bishop of it is gone, and it's worse than the other one.
        const Bitboard weak = never & ranks(us, 3, 6) & ~b.pieces(them, PAWN);
        for (const Bitboard color : {DARK, ~DARK}) {
            if ((b.pieces(them, BISHOP) & color) || phase < 8) continue;
            const Bitboard mine = weak & color, other = weak & ~color;
            // Their pawns stand on the other color, so they leave this one alone.
            const int here = count_of(b.pieces(them, PAWN) & color), there = count_of(b.pieces(them, PAWN) & ~color);
            if (count_of(mine) < 5 || count_of(mine) < count_of(other) + 2 || there < here + 2) continue;
            const std::string word = color == DARK ? "dark" : "light";
            Bitboard shown = mine & ranks(us, 4, 5) & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5) | file_bb(6));
            if (count_of(shown) < 2) shown = mine;
            while (count_of(shown) > 4) shown &= shown - 1;
            add(Theme::COLOR, "Play on the " + word + " squares", name_of(them) + " has no " + word + "-squared bishop, and no pawn can guard " + squares_text(shown) + ".", mine);
        }
    }

    void minors() {
        const Bitboard bishops = b.pieces(them, BISHOP);
        if (count_of(bishops) == 1 && b.pieces(us, KNIGHT)) {
            const Bitboard color = bishops & DARK ? DARK : ~DARK;
            const Bitboard stuck = fixed_pawns(b, them, color);
            const bool same = (b.pieces(us, BISHOP) & color) != 0;
            if (count_of(stuck) >= 2 && !same && room(b, lsb(bishops)) <= 6) {
                add(Theme::GOOD_KNIGHT, "Play the knight against the bad bishop",
                    name_of(them) + "'s bishop is held back by its own pawns on " + squares_text(stuck) + ", and it can never guard the " + (color == DARK ? "light" : "dark") + " squares. A knight can.",
                    ~color & ranks(us, 3, 6) & ~pawn_attacks_of(b, them));
            }
        }
        if (count_of(b.pieces(us, BISHOP)) >= 2 && count_of(bishops) < 2)
            add(Theme::BISHOPS, "Open the position for the two bishops", name_of(us) + " has both bishops and " + name_of(them) + " doesn't. The more lines are open, the more that is worth.", b.pieces(us, BISHOP));
    }

    void pawns() {
        for (Bitboard p = weak_pawns(b, them); p;) {
            const Square s = pop_lsb(p);
            add(Theme::PAWN, "Attack the weak pawn on " + square_to_string(s), "No other pawn can protect it, so pieces have to.", square_bb(s));
        }
        for (Bitboard p = passed_pawns(b, us); p;) {
            const Square s = pop_lsb(p);
            if (relative_rank(us, s) < 3 && phase > 10) continue;
            add(Theme::PASSED, "Bring the passed pawn on " + square_to_string(s) + " forward", "No enemy pawn can stop it any more, only pieces can.", ahead_of(us, s) & file_bb(file_of(s)));
        }
        for (Bitboard p = passed_pawns(b, them); p;) {
            const Square s = pop_lsb(p);
            if (relative_rank(them, s) < 3) continue;
            const Square next = Square(them == WHITE ? s + 8 : s - 8);
            add(Theme::BLOCKADE, "Stop the passed pawn on " + square_to_string(s), "No pawn can stop it any more, so a piece has to stand in its way or take it.", square_bb(s) | square_bb(next));
        }
    }

    void files() {
        if (!b.pieces(us, ROOK)) return;
        for (int f = 0; f < 8; ++f) {
            const Bitboard file = file_bb(f);
            if (file & b.pieces(us, PAWN)) continue;
            const bool open = !(file & b.pieces(PAWN));
            const std::string name = file_text(f);
            const Bitboard pawn = file & b.pieces(them, PAWN);
            add(Theme::FILE, std::string(open ? "Take the open " : "Put pressure on the half-open ") + name,
                open ? "There are no pawns on it, so a rook there reaches into " + name_of(them) + "'s position." : "There's no pawn of " + name_of(us) + "'s own in the way, so a rook there looks at the pawn on " + squares_text(us == WHITE ? pawn & (~pawn + 1) : square_bb(Square(63 - std::countl_zero(pawn)))) + ".", file);
        }
    }

    void king() {
        if (!b.pieces(us, QUEEN) || phase < 12) return;
        const Square k = b.king_square(them);
        std::vector<std::string> why;
        std::vector<std::string> bare;
        for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f)
            if (!(file_bb(f) & ahead_of(them, k) & b.pieces(them, PAWN))) bare.push_back("the " + file_text(f));
        if (!bare.empty()) why.push_back("no pawn covers it on " + listed(bare));
        const Bitboard zone = king_zone(b, them);
        int attackers = 0, defenders = 0;
        for (Bitboard p = b.occupied() & ~b.pieces(PAWN) & ~b.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            if (!((attacks_from(b, s) | square_bb(s)) & zone)) continue;
            ++(color_of(b.piece_on(s)) == us ? attackers : defenders);
        }
        if (attackers >= 2 && attackers > defenders) why.push_back(std::to_string(attackers) + " pieces aim at it and only " + (defenders ? std::to_string(defenders) : std::string("the king itself")) + (defenders == 1 ? " defends" : defenders ? " defend" : " defends"));
        if (why.empty()) return;
        add(Theme::KING, "Attack the king on " + square_to_string(k), capital(listed(why)) + ".", zone);
    }

    // Pawn levers: from where one of our pawns could attack one of theirs, in two moves at most.
    void breaks() {
        if (phase < 8) return;
        for (Bitboard p = b.pieces(them, PAWN); p;) {
            const Square s = pop_lsb(p);
            Bitboard from = 0;
            for (Bitboard f = pawn_attacks(them, s) & ~b.pieces(PAWN); f;) {
                const Square at = pop_lsb(f);
                // The nearest pawn of ours behind it, with nothing but air in between.
                const Bitboard behind = file_bb(file_of(at)) & ~ahead_of(us, at) & b.pieces(us, PAWN);
                if (!behind) continue;
                const Square pawn = us == WHITE ? Square(63 - std::countl_zero(behind)) : lsb(behind);
                const int steps = relative_rank(us, at) - relative_rank(us, pawn);
                if (steps > (relative_rank(us, pawn) == 1 ? 3 : 2)) continue;
                from |= square_bb(at);
            }
            if (!from) continue;
            const Bitboard held = pawn_attacks(them, s) ? pawn_attacks(them, s) & b.pieces(them, PAWN) : 0;  // the pawns it protects
            std::string why;
            const std::string name = square_to_string(s);
            if (held) why = "The pawn on " + name + " holds up the one" + (count_of(held) > 1 ? "s" : "") + " on " + squares_text(held) + ". Attack it, and the whole chain gets shaky.";
            else if (file_of(s) >= 2 && file_of(s) <= 5 && relative_rank(them, s) >= 3) why = "The pawn on " + name + " takes space in the center from " + name_of(us) + ". A pawn can force it to trade or move on.";
            else why = "The pawn on " + name + " can be attacked by a pawn: that opens lines for the pieces behind.";
            add(Theme::BREAK, "Play the pawn break " + squares_text(from), why, square_bb(s) | from);
        }
        // Space, on one side: only with more pawns there than they have, or the king elsewhere.
        for (const bool queenside : {true, false}) {
            const Bitboard side = queenside ? file_bb(0) | file_bb(1) | file_bb(2) : file_bb(5) | file_bb(6) | file_bb(7);
            const int ours = count_of(b.pieces(us, PAWN) & side), theirs = count_of(b.pieces(them, PAWN) & side);
            const bool away = !(b.pieces(us, KING) & side);
            if (ours < 2 || (!away && ours <= theirs)) continue;
            const std::string wing = queenside ? "queenside" : "kingside";
            const bool atKing = (b.pieces(them, KING) & side) != 0;
            add(Theme::SPACE, (atKing ? "Push the pawns at the king on the " : "Gain space on the ") + wing,
                ours > theirs ? name_of(us) + " has " + std::to_string(ours) + " pawns there against " + std::to_string(theirs) + (atKing ? ", and the king behind them." : ": pushed on, they turn into a passed pawn or leave weak ones behind.")
                              : atKing ? name_of(us) + "'s own king is elsewhere, so the pawns are free to run at the other one." : name_of(us) + "'s own king is elsewhere, so nothing is laid open by it.",
                side & ranks(us, 3, 6));
        }
    }

    void rest() {
        if (phase <= 8 && relative_rank(us, b.king_square(us)) <= 3)
            add(Theme::KING_WALK, "Bring the king into the game", "Few pieces are left to give check, so the king is safe in the open, and it's a strong piece now.", 0);
        const Bitboard home = us == WHITE ? RANK_1_BB : RANK_8_BB;
        const Bitboard inside = (b.pieces(us, KNIGHT) | b.pieces(us, BISHOP)) & home;
        const bool canCastle = b.castling_rights() & (us == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
        if (phase >= 20 && b.fullmove_number() <= 15 && count_of(inside) + canCastle >= 2) {
            std::vector<std::string> left;
            if (inside) left.push_back(the_pieces(b, inside) + (count_of(inside) > 1 ? " are still at home" : " is still at home"));
            if (canCastle) left.push_back("the king hasn't castled");
            add(Theme::DEVELOP, "Finish development first", capital(listed(left)) + ".", home);
        }
        int lead = 0;
        for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) lead += VALUE[int(t)] * (count_of(b.pieces(us, t)) - count_of(b.pieces(them, t)));
        if (lead >= 100) add(Theme::TRADES, "Trade pieces", name_of(us) + " is ahead in material. The fewer pieces are left, the more that counts.", 0);
        if (phase >= 20 && b.fullmove_number() <= 12) return;  // that's development
        for (Bitboard p = b.pieces(us, KNIGHT) | b.pieces(us, BISHOP) | b.pieces(us, ROOK); p;) {
            const Square s = pop_lsb(p);
            const int squares = room(b, s);
            if (squares > (type_of(b.piece_on(s)) == KNIGHT ? 2 : 3)) continue;
            if (type_of(b.piece_on(s)) == ROOK && phase >= 16) continue;  // that's normal
            add(Theme::PIECE, "Find a better place for the " + piece_on_text(b, s), std::string("It does the least of all pieces: it has ") + (squares == 0 ? "no safe square" : squares == 1 ? "only one safe square" : "only " + std::to_string(squares) + " safe squares") + " to go to.", square_bb(s));
        }
    }
};

// Specific targets say more than general ones, when both fit.
double prior(Theme::Kind k) {
    switch (k) {
        case Theme::GOOD_KNIGHT: case Theme::PASSED: case Theme::COLOR: return 1.2;
        case Theme::PAWN: case Theme::KING: return 1.1;
        case Theme::TRADES: case Theme::PIECE: return 0.85;
        default: return 1;
    }
}

// How much a side has to do for a theme before one can say that it's after it.
double enough(Theme::Kind k) {
    switch (k) {
        case Theme::KING: case Theme::COLOR: case Theme::SPACE: return 1.6;  // one move is no attack
        case Theme::KING_WALK: return 2;
        case Theme::FILE: case Theme::BISHOPS: case Theme::GOOD_KNIGHT: return 0.7;
        default: return 0.8;
    }
}

// Fitted (a logistic regression) on 1264 positions from games and the 1187 of
// the Strategic Test Suite.
double sureness(const Theme& t) {
    if (t.often <= 0 || t.roles.empty()) return 0;
    constexpr double KIND[Theme::COUNT] = {-2.54, -3.07, -2.27, -2.30, -2.23, -2.58, -2.48, -2.16, -2.25, -2.20, -2.22, -2.28, -2.40, -2.81, -2.52};
    const double z = 3.15 * t.often - 0.09 * (t.often >= 0.999) + 0.29 * t.now + 0.59 * std::clamp(t.lift / 3, -1.0, 3.0) + KIND[t.kind];
    return 1 / (1 + std::exp(-z));
}

struct Seen { Square from; How how; Square to; std::vector<Move> moves; std::string text; int when; };

std::string way_text(const std::vector<Move>& moves) {
    std::vector<std::string> by;
    for (std::size_t i = 0; i + 1 < moves.size(); ++i) by.push_back(square_to_string(moves[i].to()));
    return square_to_string(moves.back().to()) + (by.empty() ? "" : " by way of " + listed(by));
}

// "goes to d5", "goes to d1 and aims at d5"
std::string role_text(const Theme& t, const Board& b, Move m, How how, const std::string& way) {
    const bool pawn = type_of(b.piece_on(m.from())) == PAWN;
    const std::string goes = std::string(pawn ? "moves to " : "goes to ") + way;
    std::string goal;
    switch (t.kind) {
        case Theme::SQUARE: goal = squares_text(t.target); break;
        case Theme::PAWN: goal = "the pawn on " + squares_text(t.target); break;
        case Theme::KING: goal = "the king"; break;
        case Theme::COLOR: goal = "the weak squares"; break;
        case Theme::PASSED: goal = "the squares in front of the pawn"; break;
        case Theme::BLOCKADE: goal = "the passed pawn"; break;
        default: break;
    }
    switch (how) {
        case LANDS: return goes + (t.kind == Theme::BLOCKADE ? ", in front of the pawn" : t.kind == Theme::GOOD_KNIGHT ? ", where the bishop can't touch it" : "");
        case AIMS: return goes + (t.kind == Theme::PASSED ? ", to cover " : pawn && t.kind != Theme::PAWN ? ", to guard " : t.kind == Theme::KING || t.kind == Theme::PAWN || t.kind == Theme::BLOCKADE ? ", to attack " : ", to aim at ") + goal;
        case OPENS: return goes + " and opens the line to " + goal;
        case TAKES_GUARD: return "takes the " + piece_on_text(b, m.to()) + ", which looks after " + goal;
        case TAKES: return "takes the pawn";
        case TRADES_OFF: return "trades itself for the " + piece_on_text(b, m.to());
        case PUSHES: if (t.kind == Theme::BREAK) return goes + ", to get there";
            return (m.is_capture() ? "takes on " + square_to_string(m.to()) : goes) + (t.kind == Theme::BISHOPS ? ", to open lines" : t.kind == Theme::KING ? ", towards the king" : "");
        case GETS_OUT: return goes;
        case CASTLES: return "castles";
        case IMPROVES: return goes + ", where it has more to do";
        case BREAKS: return goes + ", to attack the pawn on " + squares_text(t.target & b.pieces(opposite(t.side), PAWN) & pawn_attacks(t.side, m.to()));
        case SUPPORTS: return goes + ", behind the break";
        default: return goes;
    }
}

}  // namespace

const char* theme_name(Theme::Kind k) {
    constexpr const char* NAMES[] = {"weak square", "color complex", "knight against bishop", "two bishops", "weak pawn", "file", "king", "passed pawn", "blockade", "development", "trades", "worst piece", "pawn break", "space", "active king"};
    return k < Theme::COUNT ? NAMES[k] : "";
}

Service service(const Theme& t, const Board& start, const std::vector<Move>& line) {
    Service s;
    bool main = t.kind != Theme::SQUARE && t.kind != Theme::BREAK;  // these need the piece on the square, or the break
    walk(t, start, line, [&](const Theme& now, const Board& b, Move m, Square, Square piece, int own, bool stays) {
        const Help h = help(now, b, m, piece);
        const double here = must_stay(h.how) && !stays ? 0 : h.worth, weight = std::max(0.4, 1.1 - 0.1 * own);
        main |= here > 0 && (h.how == LANDS || h.how == BREAKS);
        MoveList legal;
        generate_legal_moves(b, legal);
        double sum = 0, squares = 0;
        for (Move o : legal) { const double w = help(now, b, o, piece).worth; sum += w; squares += w * w; }
        const double mean = sum / legal.size();
        s.served += here;
        s.early += weight * here;
        s.chance += weight * mean;
        s.spread += weight * weight * (squares / legal.size() - mean * mean);
    });
    // A piece that is on the square already only has to stay there.
    if (t.kind == Theme::SQUARE && (start.pieces(t.side) & t.target)) {
        Board b = start;
        for (std::size_t i = 0; i < line.size() && i < 8; ++i) b.make_move(line[i]);
        main = (b.pieces(t.side) & t.target) != 0;
    }
    s.goes_for = main && s.served >= enough(t.kind);
    return s;
}

std::vector<Theme> find_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& lines) {
    Collector c{start, side, opposite(side), start.game_phase(), {}};
    c.squares(); c.minors(); c.pawns(); c.files(); c.king(); c.breaks(); c.rest();
    for (Theme& t : c.found) {
        double served = 0, chance = 0, spread = 0;
        int with = 0;
        for (const auto& line : lines) {
            const Service s = service(t, start, line);
            served += s.early; chance += s.chance; spread += s.spread;
            with += s.goes_for;
        }
        t.often = lines.empty() ? 0 : double(with) / lines.size();
        t.lift = (served - chance) / std::sqrt(spread + 0.5) * prior(t.kind);

        // Who does what: each piece with what it does most often.
        std::vector<Seen> all;
        for (const auto& line : lines) {
            std::vector<std::pair<Square, std::vector<Move>>> ways;  // of each piece, up to now
            std::vector<Square> had;
            walk(t, start, line, [&](const Theme& now, const Board& b, Move m, Square from, Square piece, int own, bool stays) {
                auto way = std::find_if(ways.begin(), ways.end(), [&](const auto& w) { return w.first == from; });
                if (way == ways.end()) way = ways.insert(ways.end(), {from, {}});
                way->second.push_back(m);
                const Help h = help(now, b, m, piece);
                if (h.how == NOTHING || (must_stay(h.how) && !stays) || std::find(had.begin(), had.end(), from) != had.end()) return;
                // On its way to the square itself: the arrival is what is told.
                if (m.to() == from) return;  // back where it was
                if (way->second.size() > 3) return;  // that has little to do with where it started
                had.push_back(from);
                const std::string text = role_text(t, b, m, h.how, way_text(way->second));
                all.push_back({from, h.how, m.to(), way->second, text, own});
            });
        }
        // The break that is really played, if there are two ways to do it.
        if (t.kind == Theme::BREAK) {
            int count[SQUARE_NB] = {}, most = 0;
            Bitboard played = 0;
            for (const Seen& s : all) if (s.how == BREAKS) most = std::max(most, ++count[s.to]);
            for (int s = 0; s < SQUARE_NB; ++s) if (most && count[s] == most) played |= square_bb(Square(s));
            if (played) t.title = "Play the pawn break " + squares_text(played & (~played + 1));
        }
        while (!all.empty()) {
            const Square from = all[0].from;
            int best = 0, total = 0;
            std::size_t pick = 0;
            double when = 0;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i].from != from) continue;
                ++total; when += all[i].when;
                const int same = int(std::count_if(all.begin(), all.end(), [&](const Seen& o) { return o.from == from && o.text == all[i].text; }));
                if (same > best) { best = same; pick = i; }
            }
            const PieceType type = type_of(start.piece_on(from));
            Theme::Role r{from, capital(word_of(type)) + (type == KING ? "" : " " + square_to_string(from)), all[pick].text, all[pick].moves, double(total) / lines.size(), when / total};
            t.roles.push_back(std::move(r));
            std::erase_if(all, [&](const Seen& o) { return o.from == from; });
        }
        std::stable_sort(t.roles.begin(), t.roles.end(), [](const auto& x, const auto& y) { return x.lines > y.lines; });
        std::erase_if(t.roles, [](const auto& r) { return r.lines < 0.3; });
        if (t.roles.size() > 4) t.roles.resize(4);
        std::stable_sort(t.roles.begin(), t.roles.end(), [](const auto& x, const auto& y) { return x.when < y.when; });
        if (!lines.empty() && !lines[0].empty() && start.side_to_move() == side) {
            const Move first = lines[0][0];
            t.now = help(t, start, first, t.kind == Theme::PIECE ? lsb(t.target) : NO_SQUARE).how != NOTHING;
        }
        // Who helps already, without moving.
        if (t.kind == Theme::SQUARE || t.kind == Theme::PAWN)
            for (Bitboard p = start.attackers_to(lsb(t.target)) & start.pieces(side) & ~start.pieces(side, KING); p;) {
                const Square s = pop_lsb(p);
                if (std::none_of(t.roles.begin(), t.roles.end(), [&](const auto& r) { return r.from == s; })) t.helpers |= square_bb(s);
            }
    }
    for (Theme& t : c.found) t.sure = sureness(t);
    std::stable_sort(c.found.begin(), c.found.end(), [](const Theme& a, const Theme& b) { return a.sure > b.sure; });
    return c.found;
}

bool is_clear(const Theme& t) { return t.sure >= THEME_CLEAR; }

bool goes_for(const Theme& t, const Board& start, const std::vector<Move>& line) {
    const Service s = service(t, start, line);
    return s.goes_for && s.early > s.chance * 1.3;
}
std::vector<Counted> count_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& games) {
    std::vector<Counted> all;
    for (const Theme& t : find_themes(start, side, games)) {
        if (t.often <= 0) continue;
        Counted c{t, {}, 0};
        for (const std::vector<Move>& g : games) c.in.push_back(goes_for(t, start, g)), c.count += c.in.back();
        all.push_back(std::move(c));
    }
    std::stable_sort(all.begin(), all.end(), [](const Counted& x, const Counted& y) { return x.count > y.count; });
    return all;
}
std::optional<TwoThemes> two_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& games) {
    const int n = int(games.size());
    if (n < ENOUGH_GAMES) return std::nullopt;
    std::vector<Counted> all = count_themes(start, side, games);
    std::erase_if(all, [n](const Counted& c) { return c.theme.kind == Theme::DEVELOP || c.theme.kind == Theme::PIECE || c.theme.kind == Theme::SPACE || 14 * c.count < 3 * n; });
    if (all.size() < 2) return std::nullopt;
    // The second one: what the other games go for.
    const Counted& first = all[0];
    const Counted* second = nullptr;
    int more = 0;
    for (std::size_t i = 1; i < all.size(); ++i) {
        if (all[i].theme.title == first.theme.title) continue;
        int alone = 0;
        for (int g = 0; g < n; ++g) alone += all[i].in[g] && !first.in[g];
        if (!second || alone > more) second = &all[i], more = alone;
    }
    if (!second || 10 * (first.count + more) < 7 * n) return std::nullopt;
    return TwoThemes{first.theme, second->theme, first.count + more, n};
}
Theme as_in(const Theme& t, const Board& start, const std::vector<Move>& line) {
    for (const Theme& here : find_themes(start, t.side, {line}))
        if (here.kind == t.kind && (here.target == t.target || here.title == t.title) && !here.roles.empty()) {
            Theme told = t;
            told.roles = here.roles, told.title = here.title, told.now = here.now;
            return told;
        }
    return t;
}
std::optional<Theme> shared_theme(const Board& start, Color side, const std::vector<std::vector<Move>>& games, const std::vector<std::vector<Move>>& longer, const std::vector<Move>& line) {
    if (games.empty() || longer.empty() || line.empty()) return std::nullopt;
    std::vector<std::vector<Move>> all = games;
    all.insert(all.end(), longer.begin(), longer.end());
    const auto part = [&](const Theme& t, const std::vector<std::vector<Move>>& some) {
        return double(std::count_if(some.begin(), some.end(), [&](const std::vector<Move>& g) { return goes_for(t, start, g); })) / double(some.size());
    };
    // Fitted (a logistic regression, each part tested on the others) on the 648 positions.
    constexpr double KIND[Theme::COUNT] = {-1.48, -1.60, -1.31, -0.86, -0.68, -1.20, -1.46, 0.00, -0.96, 0.18, -0.86, -1.35, -1.08, -1.95, -1.64};
    std::optional<Theme> best;
    for (const Theme& t : find_themes(start, side, all)) {
        if (t.often <= 0 || !goes_for(t, start, line)) continue;
        const double longs = part(t, longer);
        if (t.kind == Theme::BREAK && (longs < 1 || !t.now)) continue;
        const double z = KIND[t.kind] + 0.88 * longs + 0.95 * part(t, games) + 0.34 * (longs == 1) + 0.52 * t.now, sure = 1 / (1 + std::exp(-z));
        if (sure < SHARED_CLEAR || (best && sure <= best->sure)) continue;
        best = t, best->sure = sure;
    }
    return best ? std::optional<Theme>(as_in(*best, start, line)) : std::nullopt;
}
