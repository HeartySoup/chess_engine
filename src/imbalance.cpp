#include "imbalance.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

#include "king_danger.h"
#include "king_view.h"
#include "squares.h"
#include "words.h"

using namespace terms;

namespace {

constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
int count_of(Bitboard b) { return std::popcount(b); }

// What one of each is worth, in the middlegame and in the endgame.
struct Worth { double mg, eg; };
constexpr Worth WORTH[terms::COUNT] = {
#include "imbalance_worth.inc"
};

// The squares a piece can go to without being taken by a pawn.
int room_of(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return count_of(piece_attacks(b.piece_on(s), s, b.occupied()) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c)));
}
// As many as each usually has, so that a piece counts as active only above that.
constexpr double USUAL_ROOM[] = {0, 4, 5, 6, 10, 0};

Bitboard right_ahead(Color c, Bitboard b) { return c == WHITE ? b << 8 : b >> 8; }

}  // namespace

const char* term_name(int term) {
    constexpr const char* NAMES[] = {"pawns", "knights", "bishops", "rooks", "queens", "pair", "lone bishop", "color holes", "bishop wings", "bishop fixed", "knight fixed", "bad bishop",
        "rook open", "rook half", "rook room", "minor room", "queen room", "knight outpost", "bishop outpost", "passed", "passed far", "passed guarded", "passed blocked", "passed outside",
        "weak pawn", "weak on file", "doubled", "isolated", "islands", "space", "developed", "castled", "king middle", "king bare", "king active", "king danger", "to move"};
    static_assert(std::size(NAMES) == terms::COUNT);
    return NAMES[term];
}

const char* imbalance_name(Imbalance::Kind k) {
    constexpr const char* NAMES[] = {"Material", "Two bishops", "Lone bishop", "Bad bishop", "Better rooks", "Better minor pieces", "Better queen", "Passed pawn", "Pawn structure", "Space", "Development", "King safety", "Active king"};
    static_assert(std::size(NAMES) == Imbalance::COUNT);
    return NAMES[k];
}

const char* imbalance_advice(Imbalance::Kind k) {
    switch (k) {
        case Imbalance::MATERIAL: return "Ahead in material, trade pieces, not pawns: the fewer pieces are left, the more it counts. Behind, keep the pieces on and stay active.";
        case Imbalance::BISHOP_PAIR: return "Two bishops cover squares of both colors. They want open lines: trade pawns, and keep both bishops. The other side wants to trade one of them, or keep the pawns locked.";
        case Imbalance::LONE_BISHOP: return "Nobody can oppose this bishop on its own color. So squares of that color which the pawns can't guard are the ones to go for.";
        case Imbalance::BAD_BISHOP: return "A bishop behind its own blocked pawns does little. The other side wants to keep those pawns blocked, and not to trade that bishop.";
        case Imbalance::BETTER_ROOKS: return "Rooks need open files, and squares to enter on. The better rook shouldn't be traded; the other side wants to trade it.";
        case Imbalance::BETTER_MINORS: return "The better knight or bishop shouldn't be traded for one that does less; the other side wants to trade it, or to chase it away.";
        case Imbalance::BETTER_QUEEN: return "An active queen ties the other pieces down. Avoid trading her; the other side wants to.";
        case Imbalance::PASSED_PAWN: return "No pawn can stop it any more. Support it from behind, and push it when the square in front of it is free. The other side has to put a piece there.";
        case Imbalance::PAWNS: return "A pawn that no other pawn can protect needs pieces for it. Attack it, and they are tied down. Whoever has it should move it on, or trade it.";
        case Imbalance::SPACE: return "With more space, pieces change sides faster. Keep the pieces on. The other side wants trades, or to break up the pawns in the center.";
        case Imbalance::DEVELOPMENT: return "A lead in development doesn't last. Open the position and start something before the other side has caught up.";
        case Imbalance::KING: return "Bring pieces to where the king stands, and keep the queens on. The other side wants to trade queens.";
        case Imbalance::ACTIVE_KING: return "In the endgame the king is a strong piece: it attacks pawns, and helps its own ones forward.";
        default: return "";
    }
}

Terms terms_of(const Board& b, Color c) {
    Terms t{};
    const Color them = opposite(c);
    const Bitboard own = b.pieces(c, PAWN), foe = b.pieces(them, PAWN), pawns = own | foe, bishops = b.pieces(c, BISHOP);
    const int phase = b.game_phase();
    for (int i = PAWNS; i <= QUEENS; ++i) t[i] = count_of(b.pieces(c, PieceType(i)));

    // Bishops, and the pawns that suit them or not.
    t[PAIR] = (bishops & LIGHT) && (bishops & ~LIGHT);
    const bool wings = (pawns & (file_bb(0) | file_bb(1) | file_bb(2))) && (pawns & (file_bb(5) | file_bb(6) | file_bb(7)));
    t[BISHOP_WINGS] = wings ? count_of(bishops) : 0;
    const int fixed = count_of(right_ahead(c, own) & foe);
    t[BISHOP_FIXED] = fixed * count_of(bishops);
    t[KNIGHT_FIXED] = fixed * count_of(b.pieces(c, KNIGHT));
    const Bitboard blocked = own & right_ahead(them, pawns);
    for (const Bitboard color : {LIGHT, ~LIGHT}) {
        if (!(bishops & color)) continue;
        t[BAD_BISHOP] += count_of(blocked & color);
        if (b.pieces(them, BISHOP) & color) continue;
        t[LONE_BISHOP] += 1;
        t[COLOR_HOLES] += count_of(holes(b, them) & color);
    }

    for (Bitboard p = b.pieces(c) & ~own & ~b.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        const PieceType type = type_of(b.piece_on(s));
        t[type == ROOK ? ROOK_ROOM : type == QUEEN ? QUEEN_ROOM : MINOR_ROOM] += room_of(b, s) - USUAL_ROOM[type];
        if (type == ROOK) {
            const Bitboard file = file_bb(file_of(s));
            if (!(file & pawns)) t[ROOK_OPEN] += 1;
            else if (!(file & own)) t[ROOK_HALF] += 1;
        } else if (type != QUEEN && is_outpost(b, c, s)) {
            t[type == KNIGHT ? KNIGHT_OUTPOST : BISHOP_OUTPOST] += 1;
        }
    }

    for (Bitboard p = passed_pawns(b, c); p;) {
        const Square s = pop_lsb(p);
        const int steps = relative_rank(c, s) - 1, file = file_of(s);
        t[PASSED] += 1;
        t[PASSED_FAR] += steps * steps;
        if (pawn_attacks_of(b, c) & square_bb(s)) t[PASSED_GUARDED] += 1;
        if (right_ahead(c, square_bb(s)) & b.pieces(them)) t[PASSED_BLOCKED] += 1;
        const Bitboard near = file_bb(file) | file_bb(file - 1) | file_bb(file + 1) | file_bb(file - 2) | file_bb(file + 2);
        if (foe && !(near & foe) && std::abs(file_of(b.king_square(them)) - file) >= 3) t[PASSED_OUTSIDE] += 1;
    }
    for (Bitboard p = own; p;) {
        const Square s = pop_lsb(p);
        if (is_isolated(b, c, s)) t[ISOLATED] += 1;
    }
    const Bitboard heavy = b.pieces(them, ROOK) | b.pieces(them, QUEEN);
    for (Bitboard p = weak_pawns(b, c); p;) {
        t[WEAK_PAWN] += 1;
        if (file_bb(file_of(pop_lsb(p))) & heavy) t[WEAK_ON_FILE] += 1;
    }
    bool before = false;
    Bitboard behind = 0;
    for (int f = 0; f < 8; ++f) {
        const int n = count_of(own & file_bb(f));
        if (n > 1) t[DOUBLED] += n - 1;
        if (n && !before) t[ISLANDS] += 1;
        before = n > 0;
        if (f < 2 || f > 5) continue;
        for (Bitboard p = own & file_bb(f); p;) {
            const Square s = pop_lsb(p);
            behind |= file_bb(f) & ~ahead_of(c, s) & ~square_bb(s);
        }
    }
    t[terms::SPACE] = count_of(behind & ~pawn_attacks_of(b, them)) * phase / 24.0;

    const Bitboard home = c == WHITE ? RANK_1_BB : RANK_8_BB;
    const Square k = b.king_square(c);
    const bool wing = file_of(k) >= 6 || file_of(k) <= 2;
    const bool canCastle = b.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
    if (phase >= 18) t[DEVELOPED] = count_of((b.pieces(c, KNIGHT) | bishops) & ~home);
    if (phase >= 14) t[CASTLED] = wing && relative_rank(c, k) == 0;
    if (phase >= 14) t[KING_MIDDLE] = !wing && !canCastle;
    if (b.pieces(them, QUEEN)) {
        for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f)
            if (!(file_bb(f) & ahead_of(c, k) & own)) t[KING_BARE] += 1;
        t[terms::KING_DANGER] = king_danger(b, c).attack() / 10;
    }
    t[KING_ACTIVE] = std::min(file_of(k), 7 - file_of(k)) + std::min(rank_of(k), 7 - rank_of(k));
    t[TO_MOVE] = b.side_to_move() == c;
    return t;
}

namespace {

// The king of `c` is the one in more danger: which, and what can be seen of it.
std::optional<Imbalance> king_row(const Board& b, Color c, double worth) {
    Imbalance i{Imbalance::KING, opposite(c), worth, "", "", square_bb(b.king_square(c))};
    const KingView view = king_view(b, c);
    i.detail = danger_text(b, c, &i.squares);
    // (Both in the middle: then it says what is in the way of castling.)
    if (i.detail.empty() && view.place == KingView::MIDDLE && view.castling != "it can still castle" && king_view(b, opposite(c)).place != KingView::MIDDLE) i.detail = view.castling;
    if (i.detail.empty()) return {};
    i.name = view.cover.empty() && view.place == KingView::HOME ? name_of(c) + "'s endangered king on " + square_to_string(view.king) : view.name();
    return i;
}

// Puts the imbalances into words.
struct Finder {
    const Board& b;
    Terms white = terms_of(b, WHITE), black = terms_of(b, BLACK);
    double mid = std::min(b.game_phase(), 24) / 24.0;
    Balance found;

    const Terms& of(Color c) const { return c == WHITE ? white : black; }
    double lead(int t, Color c) const { return of(c)[t] - of(opposite(c))[t]; }
    // What White has more of these terms, in centipawns.
    double worth(std::initializer_list<int> all) const {
        double sum = 0;
        for (int t : all) sum += lead(t, WHITE) * (WORTH[t].mg * mid + WORTH[t].eg * (1 - mid));
        return sum;
    }
    Imbalance& add(Imbalance::Kind kind, double forWhite, std::string name, Bitboard squares = 0, bool many = false) {
        found.all.push_back({kind, forWhite >= 0 ? WHITE : BLACK, std::abs(forWhite), std::move(name), "", squares, 0, many});
        return found.all.back();
    }
    static constexpr const char* NUMBERS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight"};
    // "White's a rook for a knight" -> "White's rook for a knight"
    static std::string without_article(std::string s) {
        if (const std::size_t at = s.find("'s a "); at != std::string::npos) s.erase(at + 3, 2);
        return s;
    }
    static std::string amount(PieceType t, int n) {
        return n == 1 ? std::string("a ") + word_of(t) : std::string(NUMBERS[std::min(n, 8)]) + " " + word_of(t) + "s";
    }

    void material() {
        const double w = worth({PAWNS, KNIGHTS, BISHOPS, ROOKS, QUEENS, BISHOP_WINGS, BISHOP_FIXED, KNIGHT_FIXED});
        found.sum += w;
        std::vector<std::string> more[COLOR_NB];
        int pieces[COLOR_NB] = {}, only[6] = {};
        for (PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN}) {
            const int n = int(lead(t, WHITE));
            only[t] = n;
            if (n) more[n > 0 ? WHITE : BLACK].push_back(amount(t, std::abs(n)));
            if (n && t != PAWN) pieces[n > 0 ? WHITE : BLACK] += std::abs(n);
        }
        const Color up = w >= 0 ? WHITE : BLACK, down = opposite(up);
        const std::string we = name_of(up);
        const int sign = up == WHITE ? 1 : -1;
        if (more[WHITE].empty() && more[BLACK].empty()) return;
        const int minors = sign * (only[BISHOP] + only[KNIGHT]), pawns = sign * only[PAWN];
        const bool plain = !only[QUEEN] && !only[ROOK];
        if (plain && minors == 0 && pawns == 0) return;  // bishop against knight: not a matter of counting
        std::string name;
        bool many = false;
        if (plain && minors == 0 && pawns > 0) name = we + "'s " + (pawns == 1 ? "extra pawn" : std::string(NUMBERS[std::min(pawns, 8)]) + " extra pawns"), many = pawns > 1;
        else if (more[down].empty() && pieces[up] == 1 && pawns == 0) name = we + "'s extra " + more[up][0].substr(2);
        else if (more[down].empty()) name = we + "'s extra material" + (more[up].size() == 2 ? " (" + listed(more[up]) + ")" : "");
        else if (pieces[up] == 1 && !pieces[down] && more[up].size() == 1) name = we + "'s extra " + more[up][0].substr(2) + " (for " + listed(more[down]) + ")";
        else name = we + "'s " + listed(more[up]) + " for " + listed(more[down]), name = without_article(name);
        add(Imbalance::MATERIAL, w, name, 0, many).detail = listed(more[up]) + (more[down].empty() ? " more" : " for " + listed(more[down]));
    }

    void bishops() {
        const double pair = worth({PAIR}), lone = worth({terms::LONE_BISHOP, COLOR_HOLES}), bad = worth({terms::BAD_BISHOP});
        found.sum += pair + lone + bad;
        bool told = false;
        for (const Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            const int sign = c == WHITE ? 1 : -1;
            const Bitboard own = b.pieces(c, BISHOP), foe = b.pieces(them, BISHOP);
            if (lead(PAIR, c) > 0) {
                told = true;
                if (lead(BISHOPS, c) >= 2 && lead(BISHOPS, c) + lead(KNIGHTS, c) != 0) continue;  // the material says it
                add(Imbalance::BISHOP_PAIR, pair + lone, name_of(c) + "'s two bishops", own, true).good = c;
                found.all.back().detail = name_of(them) + (foe ? " has only one" : " has none");
                continue;
            }
            if (told || lead(PAIR, them) > 0) continue;
            for (const Bitboard color : {LIGHT, ~LIGHT}) {
                if (!(own & color) || (foe & color)) continue;
                const std::string shade = color == LIGHT ? "light" : "dark";
                const Bitboard weak = holes(b, them) & color;
                const double alone = WORTH[terms::LONE_BISHOP].mg * mid + WORTH[terms::LONE_BISHOP].eg * (1 - mid) + count_of(weak) * (WORTH[COLOR_HOLES].mg * mid + WORTH[COLOR_HOLES].eg * (1 - mid));
                if (alone <= 0) continue;  // (late in the game holes hardly matter)
                Imbalance& i = add(Imbalance::LONE_BISHOP, sign * alone, name_of(c) + "'s " + shade + "-squared bishop", own & color);
                i.color = color;
                i.detail = name_of(them) + " has none";
                if (count_of(weak) >= 2) i.detail += ", and no " + std::string(them == WHITE ? "white" : "black") + " pawn can guard " + squares_text(weak);
            }
        }
        if (std::abs(bad) > 0) {
            const Color c = bad > 0 ? BLACK : WHITE;  // whose bishop is the bad one
            Bitboard stuck = 0, whose = 0;
            for (const Bitboard color : {LIGHT, ~LIGHT})
                if (b.pieces(c, BISHOP) & color) {
                    const Bitboard s = b.pieces(c, PAWN) & right_ahead(opposite(c), b.pieces(PAWN)) & color;
                    if (count_of(s) > count_of(stuck)) stuck = s, whose = b.pieces(c, BISHOP) & color;
                }
            if (count_of(stuck) >= 2) {
                Imbalance& i = add(Imbalance::BAD_BISHOP, bad, name_of(c) + "'s bad bishop on " + square_to_string(lsb(whose)), whose | stuck);
                i.detail = "its own pawns on " + squares_text(stuck) + " are blocked, and stand in its way";
            }
        }
    }

    // How much room pieces of one kind have together.
    int room(Color c, Bitboard kind) const {
        int n = 0;
        for (Bitboard p = b.pieces(c) & kind; p;) n += room_of(b, pop_lsb(p));
        return n;
    }

    void rooks() {
        const double w = worth({ROOK_OPEN, ROOK_HALF, ROOK_ROOM});
        found.sum += w;
        const Color c = w >= 0 ? WHITE : BLACK, them = opposite(c);
        const Bitboard own = b.pieces(c, ROOK), foe = b.pieces(them, ROOK);
        if (!own) return;
        const int mine = room(c, b.pieces(ROOK)), theirs = room(them, b.pieces(ROOK));
        std::string detail;
        for (Bitboard r = own; r && detail.empty();) {
            const Square s = pop_lsb(r);
            if (!(file_bb(file_of(s)) & b.pieces(PAWN))) detail = "the rook on " + square_to_string(s) + " has the open " + file_text(file_of(s));
        }
        for (Bitboard r = own; r && detail.empty();) {
            const Square s = pop_lsb(r);
            if (!(file_bb(file_of(s)) & b.pieces(c, PAWN))) detail = "the rook on " + square_to_string(s) + " has the half-open " + file_text(file_of(s)) + ", where no pawn of its own is in the way";
        }
        // (A few squares more are nothing that a player would notice.)
        if (detail.empty() && foe && mine < theirs + 4) return;
        if (detail.empty() && foe) detail = count_of(own) == 1 && count_of(foe) == 1 ? "it has " + std::to_string(mine) + " squares to go to, the other one " + std::to_string(theirs)
                                                                                    : count_of(own) == 1 ? "it has " + std::to_string(mine) + " squares to go to, both of " + name_of(them) + "'s together " + std::to_string(theirs)
                                                                                    : "together they have " + std::to_string(mine) + " squares to go to, " + name_of(them) + "'s " + std::to_string(theirs);
        const bool one = count_of(own) == 1;
        add(Imbalance::BETTER_ROOKS, w, name_of(c) + "'s " + (foe ? "better" : "active") + " rook" + (one ? "" : "s"), own, !one).detail = detail;
    }

    void minors() {
        const double w = worth({MINOR_ROOM, KNIGHT_OUTPOST, BISHOP_OUTPOST});
        found.sum += w;
        const Color c = w >= 0 ? WHITE : BLACK, them = opposite(c);
        const Bitboard kind = b.pieces(KNIGHT) | b.pieces(BISHOP), own = b.pieces(c) & kind, foe = b.pieces(them) & kind;
        if (!own || !foe) return;
        std::string text, detail;
        for (Bitboard p = own; p && detail.empty();) {
            const Square s = pop_lsb(p);
            if (is_outpost(b, c, s)) detail = "the " + piece_on_text(b, s) + " stands on an outpost: no pawn can ever chase it away";
        }
        const bool one = count_of(own) == 1;
        const std::string mine = one ? word_of(type_of(b.piece_on(lsb(own)))) : !(own & b.pieces(BISHOP)) ? "knights" : !(own & b.pieces(KNIGHT)) ? "bishops" : "knights and bishops";
        const bool same = one && count_of(foe) == 1 && type_of(b.piece_on(lsb(own))) == type_of(b.piece_on(lsb(foe)));
        text = name_of(c) + "'s " + (same || !one ? "better " : "strong ") + mine;
        // Which of the others does least?
        Square worst = NO_SQUARE;
        for (Bitboard p = foe; p;) {
            const Square s = pop_lsb(p);
            if (worst == NO_SQUARE || room_of(b, s) < room_of(b, worst)) worst = s;
        }
        if (detail.empty() && room_of(b, worst) <= 2) detail = name_of(them) + "'s " + piece_on_text(b, worst) + (room_of(b, worst) == 0 ? " has nowhere to go" : " can hardly move");
        if (detail.empty() && room(c, kind) < room(them, kind) + 4) return;
        if (detail.empty()) detail = std::string(one ? "it has " : "they have ") + std::to_string(room(c, kind)) + " squares to go to, " + name_of(them) + "'s " + std::to_string(room(them, kind));
        add(Imbalance::BETTER_MINORS, w, text, own, !one).detail = detail;
    }

    void queens() {
        const double w = worth({QUEEN_ROOM});
        found.sum += w;
        const Color c = w >= 0 ? WHITE : BLACK;
        if (b.pieces(WHITE, QUEEN) && b.pieces(BLACK, QUEEN))
            add(Imbalance::BETTER_QUEEN, w, name_of(c) + "'s more active queen", b.pieces(c, QUEEN)).detail =
                "it has " + std::to_string(room(c, b.pieces(QUEEN))) + " squares to go to, " + name_of(opposite(c)) + "'s " + std::to_string(room(opposite(c), b.pieces(QUEEN)));
    }

    void pawns() {
        const double passed = worth({PASSED, PASSED_FAR, PASSED_GUARDED, PASSED_BLOCKED, PASSED_OUTSIDE});
        found.sum += passed;
        Color c = passed >= 0 ? WHITE : BLACK;
        if (const Bitboard own = passed_pawns(b, c)) {
            // The one that is furthest.
            Square best = lsb(own);
            for (Bitboard p = own; p;) { const Square s = pop_lsb(p); if (relative_rank(c, s) > relative_rank(c, best)) best = s; }
            Imbalance& i = add(Imbalance::PASSED_PAWN, passed, name_of(c) + (count_of(own) > 1 ? "'s passed pawns on " : "'s passed pawn on ") + squares_text(own), own, count_of(own) > 1);
            i.detail = "no enemy pawn can stop " + std::string(count_of(own) > 1 ? "them" : "it");
            if (relative_rank(c, best) >= 5) i.detail = "the one on " + square_to_string(best) + " is close to becoming a queen";
            else if (pawn_attacks_of(b, c) & square_bb(best)) i.detail = count_of(own) > 1 ? "another pawn protects the one on " + square_to_string(best) : "another pawn protects it";
            if (count_of(own) == 1 && relative_rank(c, best) >= 5) i.detail = "it's close to becoming a queen";
        }
        const double shape = worth({WEAK_PAWN, WEAK_ON_FILE, DOUBLED, ISOLATED, ISLANDS});
        found.sum += shape;
        c = shape >= 0 ? BLACK : WHITE;  // whose pawns are worse
        Bitboard weak = weak_pawns(b, c), lonely = 0, doubled = 0;
        for (Bitboard p = b.pieces(c, PAWN); p;) {
            const Square s = pop_lsb(p);
            if (is_isolated(b, c, s)) lonely |= square_bb(s);
            if (count_of(b.pieces(c, PAWN) & file_bb(file_of(s))) > 1) doubled |= square_bb(s);
        }
        std::string text, detail;
        Bitboard shown = weak;
        if (weak && count_of(weak) <= 3) {
            text = name_of(c) + (count_of(weak) > 1 ? "'s weak pawns on " : "'s weak pawn on ") + squares_text(weak);
            detail = std::string("no other pawn can protect ") + (count_of(weak) > 1 ? "them" : "it");
        } else if (doubled && lead(DOUBLED, c) > 0) {
            text = name_of(c) + "'s doubled pawns", detail = "on " + files_text(doubled), shown = doubled;
        } else if (lonely && lead(ISOLATED, c) > 0) {
            text = name_of(c) + (count_of(lonely) > 1 ? "'s isolated pawns on " : "'s isolated pawn on ") + squares_text(lonely), detail = std::string("there is no pawn next to ") + (count_of(lonely) > 1 ? "them" : "it"), shown = lonely;
        } else if (lead(ISLANDS, c) > 0) {
            text = name_of(c) + "'s scattered pawns", detail = "they stand in " + std::to_string(int(of(c)[ISLANDS])) + " groups, " + name_of(opposite(c)) + "'s in " + std::to_string(int(of(opposite(c))[ISLANDS])), shown = b.pieces(c, PAWN);
        }
        if (!text.empty()) add(Imbalance::PAWNS, shape, text, shown, count_of(shown) > 1).detail = detail;
    }

    // "the c-file and the f-file"
    static std::string files_text(Bitboard squares) {
        std::vector<std::string> all;
        for (int f = 0; f < 8; ++f) if (squares & file_bb(f)) all.push_back("the " + file_text(f));
        return listed(all);
    }

    // Which pawns take the space, and which squares the others can't use because of them.
    std::string space_text(Color c) const {
        Bitboard taking = 0, taken = 0;
        for (Bitboard p = b.pieces(c, PAWN) & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)); p;) {
            const Square s = pop_lsb(p);
            const Bitboard hits = pawn_attacks(c, s) & ~b.pieces(c);
            if (relative_rank(c, s) < 3 || (taking && relative_rank(c, s) < relative_rank(c, lsb(taking)))) continue;
            if (taking && relative_rank(c, s) > relative_rank(c, lsb(taking))) taking = taken = 0;
            taking |= square_bb(s), taken |= hits;
        }
        if (!taking || !taken) return "its center pawns are further up";
        return std::string(count_of(taking) > 1 ? "the pawns on " : "the pawn on ") + squares_text(taking) + (count_of(taking) > 1 ? " take " : " takes ") + squares_text(taken) + " away from " + name_of(opposite(c)) + "'s pieces";
    }

    void rest() {
        const double space = worth({terms::SPACE}), out = worth({DEVELOPED, CASTLED}), active = worth({KING_ACTIVE});
        const bool endgame = b.game_phase() <= 10;  // in the middlegame a king in the middle is in danger, later it's strong
        const double king = worth({KING_MIDDLE, KING_BARE, terms::KING_DANGER}) + (endgame ? 0 : active);
        found.sum += space + out + king + (endgame ? active : 0) + worth({TO_MOVE});
        add(Imbalance::SPACE, space, name_of(space >= 0 ? WHITE : BLACK) + "'s extra space").detail = space_text(space >= 0 ? WHITE : BLACK);
        const Color ahead = out >= 0 ? WHITE : BLACK;
        std::vector<std::string> how;
        const Color late = opposite(ahead);
        const Bitboard home = b.pieces(late) & (b.pieces(KNIGHT) | b.pieces(BISHOP)) & (late == WHITE ? RANK_1_BB : RANK_8_BB);
        if (lead(DEVELOPED, ahead) > 0 && home) {
            std::vector<std::string> names;
            for (Bitboard p = home; p;) names.push_back(piece_on_text(b, pop_lsb(p)));
            how.push_back(name_of(late) + "'s " + listed(names) + not_developed(b, home));
        }
        if (lead(CASTLED, ahead) > 0) how.push_back(name_of(ahead) + "'s king has castled already");
        add(Imbalance::DEVELOPMENT, out, name_of(ahead) + "'s lead in development").detail = how.size() == 2 ? how[0] + ", and " + how[1] : listed(how);
        const double lead = king_danger(b, BLACK).sum - king_danger(b, WHITE).sum;
        if (std::abs(lead) > KingDanger::CLEAR && lead * king > 0)
            if (const auto i = king_row(b, lead > 0 ? BLACK : WHITE, std::abs(king))) found.all.push_back(*i);
        if (endgame) add(Imbalance::ACTIVE_KING, active, name_of(active >= 0 ? WHITE : BLACK) + "'s more active king", square_bb(b.king_square(active >= 0 ? WHITE : BLACK)));
    }
};

}  // namespace

Balance balance_of(const Board& b) {
    Finder f{b};
    f.material();
    f.bishops();
    f.rooks();
    f.minors();
    f.queens();
    f.pawns();
    f.rest();
    std::erase_if(f.found.all, [](const Imbalance& i) { return i.worth < 1; });
    std::stable_sort(f.found.all.begin(), f.found.all.end(), [](const Imbalance& x, const Imbalance& y) { return x.worth > y.worth; });
    return f.found;
}

void judge_kings(Balance& balance, const Board& b, std::optional<double> queens) {
    const auto is_king = [](const Imbalance& i) { return i.kind == Imbalance::KING; };
    const auto had = std::find_if(balance.all.begin(), balance.all.end(), is_king);
    const double worth = had == balance.all.end() ? 0 : had->worth;
    constexpr double TOLD = 16;  // (it was put to the test, so it's told, whatever the count makes of it)
    const std::optional<Color> safer = safer_king(b, queens);
    std::erase_if(balance.all, is_king);
    if (!safer) return;
    if (auto i = king_row(b, opposite(*safer), std::max({worth, queens ? 100 * std::abs(*queens) : 0.0, TOLD}))) balance.all.push_back(*i);
    std::stable_sort(balance.all.begin(), balance.all.end(), [](const Imbalance& x, const Imbalance& y) { return x.worth > y.worth; });
}
