#include "plan_why.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <map>
#include <optional>

#include "bitboard.h"
#include "board_labels.h"
#include "king_view.h"
#include "line_words.h"
#include "meanings.h"
#include "move_facts.h"
#include "search.h"
#include "tt.h"
#include "movegen.h"
#include "sacrifice.h"
#include "squares.h"
#include "words.h"

std::string number_text(int n) {
    constexpr const char* WORDS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
    return n >= 0 && n < 10 ? WORDS[n] : std::to_string(n);
}

std::string whats_on(const Board& b, Bitboard pieces) {
    std::vector<std::string> all;
    const Bitboard pawns = pieces & b.pieces(PAWN);
    if (std::popcount(pawns) > 1) pieces &= ~pawns;
    while (pieces) all.push_back("the " + piece_on_text(b, pop_lsb(pieces)));
    if (std::popcount(pawns) > 1) all.push_back("the pawns on " + squares_text(pawns));
    return listed(all);
}

std::string who_protects(const Board& b, Square s) {
    const Bitboard by = b.attackers_to(s) & b.pieces(color_of(b.piece_on(s)));
    const int n = std::popcount(by);
    if (!by) return "nothing protects it";
    return n > 2 ? number_text(n) + " pieces protect it" : (n == 1 ? "only " : "") + whats_on(b, by) + (n > 1 ? " protect it" : " protects it");
}

namespace {

constexpr int A_PAWN = 90, A_PIECE = 200;  // an exchange that wins this much wins one
constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
int count_of(Bitboard b) { return std::popcount(b); }
int value_of(const Board& b, Square s) { return VALUE[int(type_of(b.piece_on(s)))]; }
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }
std::vector<Move> first_of(const std::vector<Move>& line, std::size_t n) { return {line.begin(), line.begin() + std::min(n, line.size())}; }
std::string with_dot(std::string s) {
    if (!s.empty() && s.back() != '.' && s.back() != '!') s += '.';
    return s;
}
std::string many(int n, const char* one) { return number_text(n) + " " + one + (n == 1 ? "" : "s"); }
Bitboard reach(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }

// Material as `c` counts it.
int balance_of(const Board& b, Color c) {
    int n = 0;
    for (Bitboard p = b.occupied() & ~b.pieces(KING); p;) { const Square s = pop_lsb(p); n += color_of(b.piece_on(s)) == c ? value_of(b, s) : -value_of(b, s); }
    return n;
}
// Is `least` really won, compared to `start`, if the game goes on from `at`
// (the other side is to move)? A very short look: LOOK nodes take some 30 ms.
// Counting alone said "wins a pawn" too often. With it, that's right in 150
// of 171, and a piece in 13 of 15 (tools/break_check.cpp). 150000 nodes were no
// better: in most of the others the pawn is won, but there's play for it.
constexpr std::uint64_t LOOK = 40000;
bool really_wins(const Board& start, const Board& at, Color us, int least) {
    if (is_over(at)) return true;
    // The recap is told again whenever more is known about the position.
    thread_local std::map<std::string, bool> known;
    const std::string key = start.fen() + at.fen();
    if (const auto i = known.find(key); i != known.end()) return i->second;
    if (known.size() > 500) known.clear();
    thread_local TranspositionTable tt(4);
    tt.clear();
    SearchLimits limits;
    limits.nodes = LOOK;
    std::atomic<bool> stop{false};
    SearchReport found{};
    search(at, limits, SearchOptions{}, tt, stop, [&](const SearchReport& r) { found = r; });
    const Board end = played(at, to_quiet_end(at, found.pv));
    return known[key] = balance_of(end, us) - balance_of(start, us) >= least;
}

class Explaining {
public:
    Explaining(const Board& b_, const std::vector<Move>& line_) : b(b_), us(b_.side_to_move()), them(opposite(us)), they(name_of(them)), line(line_) {}
    PlanWhy out;

    // ---- A pawn attacks a pawn ----
    // `pawn`: theirs. `to`: where ours goes. `way`: how it gets there.
    void lever(Square pawn, const std::vector<Move>& way) {
        const Square to = way.back().to();
        const std::string there = square_to_string(to), name = square_to_string(pawn);
        out.goal = "Push your pawn to " + there + ", against " + they + "'s pawn on " + name + ".";

        // Play it, and see what happens.
        std::vector<Move> played_;
        const std::optional<Board> after = play_out(way, pawn, played_);
        const Board& then = after ? *after : b;

        // Why that pawn?
        const Bitboard held = pawn_attacks(them, pawn) & b.pieces(them, PAWN) & then.pieces(them, PAWN), keeps = pawn_attacks(them, pawn) & ~b.pieces(them);
        const bool doubled = count_of(b.pieces(them, PAWN) & file_bb(file_of(pawn))) > 1;
        // No pawn next to it is still behind it. (One that is level with it is past it, too.)
        const bool alone = !(b.pieces(them, PAWN) & neighbour_files(pawn) & ahead_of(us, pawn));
        out.whySquares = square_bb(pawn);
        if (alone) {
            const Bitboard by = b.attackers_to(pawn) & b.pieces(them);
            out.why = "The pawn on " + name + (doubled ? " is doubled, and" : " stands alone:") + " no other pawn can protect it, so " + they + "'s pieces have to. Right now " + who_protects(b, pawn) + ".";
            out.whySquares |= by;
        } else if (held) out.why = "The pawn on " + name + " protects " + whats_on(b, held) + ". Trade it off, and " + (count_of(held) > 1 ? "those have" : "that one has") + " one protector less.", out.whySquares |= held;
        else if (relative_rank(them, pawn) >= 3 && file_of(pawn) >= 2 && file_of(pawn) <= 5) out.why = "The pawn on " + name + " takes space from you in the center: it keeps your pieces off " + squares_text(keeps) + ".", out.whySquares |= keeps;
        else if (const Bitboard behind = b.pieces(us, ROOK) & (file_bb(file_of(to)) | file_bb(file_of(pawn)))) out.why = "The lines are still closed there, and " + whats_on(b, behind) + (count_of(behind) > 1 ? " wait" : " waits") + " behind the pawns.", out.whySquares |= behind;
        else out.why = "The lines are still closed there. Pieces can't get past pawns by themselves, so a pawn has to open the way.";

        if (!after || is_over(*after) || after->in_check()) { out.gain = "One of the pawns gets traded, and that opens lines for your pieces."; return; }
        // Each pawn that can take ours is another story.
        struct Case { std::string start, text, opens; };
        std::vector<Case> cases;
        std::vector<Move> caps;
        MoveList legal;
        generate_legal_moves(*after, legal);
        for (Move m : legal) if (m.to() == to && m.is_capture() && m.flag() != EP_CAPTURE && !m.is_promotion() && type_of(after->piece_on(m.from())) == PAWN) caps.push_back(m);
        std::stable_sort(caps.begin(), caps.end(), [&](Move x, Move y) { return (x.from() == pawn) > (y.from() == pawn); });
        const std::string costs = "that costs you a pawn, but it opens lines for your pieces";
        int free_for = 0;  // how many of them can take it for nothing
        for (Move cap : caps) {
            std::string text, opens;
            if (!taken(*after, played_, cap, pawn, text, opens) && free_for++) continue;
            if (text.empty()) text = costs, opens.clear();
            cases.push_back({"If " + they + " takes " + (caps.size() > 1 ? "with the " + std::string(1, char('a' + file_of(cap.from()))) + "-pawn" : "on " + there) + ", ", text, opens});
        }
        if (free_for > 1 && cases.size() == 1) cases[0].start = "If " + they + " takes on " + there + ", ";
        // It's left alone.
        const Board free = pass_from(*after);
        const Move take(to, pawn, CAPTURE);
        if (is_legal(free, take)) {
            const Board gone = played(free, {take});
            const int lost = exchange(gone, pawn, them);
            const std::string start = cases.empty() ? "If it stays, " : "If the pawn stays, ";
            if (100 - lost >= A_PAWN && worst_loss(gone) < A_PAWN && really_wins(b, gone, us, A_PAWN)) {
                cases.push_back({start, "you take on " + name + " and win a pawn", ""});
                std::vector<Move> all = played_;
                all.push_back(Move()), all.push_back(take);
                out.wins.push_back(all);
            } else if (100 - lost >= A_PAWN) cases.push_back({start, "you can take on " + name, files_for_rooks(*after, gone)});
            else if (lost <= 110) cases.push_back({start, "you can trade it off", files_for_rooks(*after, gone)});
            out.gainSquares |= square_bb(pawn);
        }
        if (cases.empty()) { out.gain = "It asks " + they + " a question: the pawn has to trade itself or move on, and either way lines open for your pieces."; return; }
        // The same file every time: that's said once.
        const bool same = cases.size() > 1 && !cases[0].opens.empty() && std::all_of(cases.begin(), cases.end(), [&](const Case& c) { return c.opens == cases[0].opens; });
        out.gain = caps.empty() ? "Now " + they + " has to do something about that pawn." : they + " has to decide.";
        for (const Case& c : cases) out.gain += " " + c.start + c.text + (same || c.opens.empty() ? "" : ", and that opens " + c.opens) + ".";
        if (same) out.gain += " Either way that opens " + cases[0].opens + ".";
    }
    // The most that they can take from us in one place. Winning a pawn here is
    // nothing if one is lost there.
    int worst_loss(const Board& at) const {
        int worst = 0;
        for (Bitboard p = at.pieces(us) & ~at.pieces(KING); p;) worst = std::max(worst, exchange(at, pop_lsb(p), them));
        return worst;
    }
    // What we answer when they take our pawn; false if there's nothing good to say.
    bool taken(const Board& after, const std::vector<Move>& way, Move cap, Square pawn, std::string& text, std::string& opens) {
        const Board then = played(after, {cap}), calm = pass_from(after);
        const Square to = cap.to();
        // Does it open the way to something?
        int most = 0;
        Square prize = NO_SQUARE;
        for (Bitboard p = then.pieces(them) & ~then.pieces(PAWN) & ~then.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            if (exchange(calm, s, us) >= A_PIECE) continue;  // that's there anyway
            if (const int v = exchange(then, s, us); v >= A_PIECE && v > most) most = v, prize = s;
        }
        if (prize != NO_SQUARE) {
            const std::vector<Move> with = takers(then, prize);
            if (!with.empty() && worst_loss(played(then, {with[0]})) < most - A_PIECE + 50 && really_wins(b, played(then, {with[0]}), us, std::max(A_PIECE - 20, most - 250))) {  // (they may get a pawn or two on the way)
                const bool whole = most >= value_of(then, prize) - 60;
                text = "the way is open for " + bold(then, with[0]) + ", which wins the " + (whole ? piece_on_text(then, prize) : std::string(word_of(type_of(then.piece_on(prize)))) + " for the " + word_of(type_of(then.piece_on(with[0].from()))));
                std::vector<Move> all = way;
                all.push_back(cap), all.push_back(with[0]);
                out.wins.push_back(all);
                out.gainSquares |= square_bb(prize);
                return true;
            }
        }
        const std::vector<Move> with = takers(then, to);
        if (with.empty() || exchange(after, to, them) >= A_PAWN) return false;
        const Board back = played(then, {with[0]});
        const PieceType by = type_of(then.piece_on(with[0].from()));
        text = "you take back with the " + (by == PAWN ? std::string(1, char('a' + file_of(with[0].from()))) + "-pawn" : std::string(word_of(by)));
        opens = files_for_rooks(after, back);
        if (by == PAWN && cap.from() != pawn && back.piece_on(pawn) == make_piece(them, PAWN)) text += ", and that pawn attacks " + square_to_string(pawn) + " again", opens.clear();
        else if (opens.empty() && file_of(cap.from()) >= 2 && file_of(cap.from()) <= 5) text += ", and " + they + " has one pawn less in the center";
        return true;
    }

    // ---- Rooks on a file ----
    // `piece`: what goes there, a rook or the queen.
    void file(int f, bool two, PieceType piece) {
        const std::string name = "the " + file_text(f), me = word_of(piece);
        const Bitboard all = file_bb(f);
        const Bitboard theirs = all & b.pieces(them, PAWN);
        const bool open = !(all & b.pieces(PAWN));
        const Bitboard rooks = all & b.pieces(us, ROOK), foes = all & (b.pieces(them, ROOK) | b.pieces(them, QUEEN));
        out.whySquares = all;
        if (open) out.why = capital(name) + " has no pawns on it, so a " + me + " there looks all the way into " + they + "'s camp" + (foes ? ", and " + whats_on(b, foes) + (count_of(foes) > 1 ? " are" : " is") + " there already: don't leave it alone." : two ? "." : rooks ? "." : ", and " + they + " has no rook on it yet.");
        else out.why = "You have no pawn of your own on " + name + ", so nothing is in your " + me + "'s way there.";
        if (two) { out.gain = "With two on the file, one protects the other. So " + they + " can't chase you away by offering a trade of rooks."; if (const std::string in = entry(f); !in.empty()) out.gain += " " + in; return; }
        if (!open && theirs) {
            const Square at = us == WHITE ? lsb(theirs) : Square(63 - std::countl_zero(theirs));
            const bool alone = !(b.attackers_to(at) & b.pieces(them));
            out.gain = "The " + me + " attacks the pawn on " + square_to_string(at) + ", and " + who_protects(b, at) + ". So " + (alone ? they + " has to find a protector for it." : "something of " + they + "'s has to stay with it.");
            out.gainSquares = square_bb(at);
            return;
        }
        const std::string in = entry(f);
        out.gain = !in.empty() ? in : foes ? "With a " + me + " of your own on it, " + they + " can't use the file any more without trading." : "It keeps " + they + "'s rooks off the file, and every square on it that is left alone is a way in.";
    }

    // ---- A square no pawn can guard ----
    void square(Square s, PieceType piece) {
        const std::string name = square_to_string(s);
        std::vector<std::string> gone, none;
        for (const int f : {file_of(s) - 1, file_of(s) + 1}) {
            if (f < 0 || f > 7) continue;
            const Bitboard pawns = b.pieces(them, PAWN) & file_bb(f);
            if (!pawns) { none.push_back("the " + file_text(f)); continue; }
            gone.push_back((count_of(pawns) > 1 ? "those on " : "the one on ") + squares_text(pawns) + (count_of(pawns) > 1 ? " have" : " has") + " gone past it");
            out.whySquares |= pawns;
        }
        if (!none.empty()) gone.insert(gone.begin(), "there's none left on " + listed(none));
        out.whySquares |= square_bb(s);
        out.why = "No pawn of " + they + "'s can ever guard " + name + ": " + listed(gone) + ".";
        const Bitboard hits = piece_attacks(make_piece(us, piece), s, b.occupied()) & b.pieces(them);
        const Bitboard big = hits & ~b.pieces(PAWN);
        const Bitboard shown = big ? big : hits;
        const std::string me = word_of(piece);
        out.gain = "A pawn can't chase the " + me + " away from there";
        if (shown && count_of(shown) <= 3) out.gain += ", and it attacks " + whats_on(b, shown) + ".", out.gainSquares = shown;
        else out.gain += ". " + they + " has to trade a piece for it, or live with it.";
    }

    // ---- A weak pawn ----
    void weak(Square s) {
        const std::string name = square_to_string(s);
        out.whySquares = square_bb(s);
        out.why = (is_isolated(b, them, s) ? "There's no pawn of " + they + "'s next to it" : "The pawns next to it have moved on") + std::string(", so only pieces can protect it. Now ") + who_protects(b, s) + ".";
        const int attack = count_attackers(b, s, us), guard = count_attackers(b, s, them);
        out.gain = attack > guard ? "You attack it more often than it's protected, so it can't be held for long." :
            "You attack it " + (attack == 0 ? std::string("not at all yet") : attack == 1 ? std::string("once") : attack == 2 ? std::string("twice") : number_text(attack) + " times") + ". Each new attacker has to be answered by a new protector, and those pieces are missing elsewhere.";
        out.gainSquares = b.attackers_to(s) & b.pieces(them);
    }

    // ---- Pieces out, king safe ----
    void develop() {
        const auto home = [&](Color c) { return b.pieces(c) & (b.pieces(KNIGHT) | b.pieces(BISHOP)) & (c == WHITE ? RANK_1_BB : RANK_8_BB); };
        const Bitboard mine = home(us);
        const bool castle = b.castling_rights() & (us == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
        out.goal = !mine ? "Castle, and get your rooks into the game." : castle ? "Get your pieces out, and castle." : count_of(mine) > 1 ? "Get your last pieces into the game." : "Get your last piece into the game.";
        if (mine) out.why = "Your " + the_pieces(b, mine).substr(4) + (count_of(mine) > 1 ? " are" : " is") + " still at home.";
        if (castle) out.why += (mine ? " And your" : "Your") + std::string(" king is still in the middle") + bare_middle() + ".";
        out.whySquares = mine | (castle ? b.pieces(us, KING) : 0);
        if (count_of(mine) > count_of(home(them))) out.why += " " + they + " has more pieces out than you, so it's too early for a fight.";
        if (castle) out.gain = "The king gets behind its pawns, and the rook comes to the middle. After that you can open the game without being the one in danger.";
        else if (mine) out.gain = "Then every piece takes part, and nothing stands between your rooks: they can take the open files.";
    }
    void castle() {
        out.whySquares = b.pieces(us, KING);
        Move how;
        for (std::size_t i = 0; i < line.size() && how.is_null(); i += 2) if (line[i].flag() == KING_CASTLE || line[i].flag() == QUEEN_CASTLE) how = line[i];
        out.goal = "Castle.";
        const std::string bare = bare_middle();
        out.why = "Your king is still in the middle" + (bare.empty() ? ", where lines open first" : bare) + ".";
        if (how.is_null()) { out.gain = "The king gets behind its pawns, and the rook comes into the game."; return; }
        const Square to = how.to();
        const Bitboard front = king_attacks(to) & ahead_of(us, to), cover = (front | (us == WHITE ? front << 8 : front >> 8)) & b.pieces(us, PAWN);
        const std::string rook = square_to_string(Square(int(to) + (how.flag() == KING_CASTLE ? -1 : 1)));
        out.gain = "On " + square_to_string(to) + (count_of(cover) > 1 ? " the king stands behind " + whats_on(b, cover) : " the king is out of the middle") + ", and with the same move your rook gets to " + rook + ".";
        out.gainSquares = cover | square_bb(to);
    }

    // ---- A piece that does too little ----
    void improve(Square s, Square to) {
        const Piece piece = b.piece_on(s);
        const std::string me = word_of(type_of(piece));
        const Bitboard way = reach(b, s) & ~b.pieces(us) & ~pawn_attacks_of(b, them), stuck = reach(b, s) & b.pieces(us);
        out.goal = "Find a better place for your " + piece_on_text(b, s) + ".";
        out.whySquares = square_bb(s) | stuck;
        const int n = count_of(way);
        out.why = "It has " + (n == 0 ? std::string("no safe square") : (n < 3 ? "only " : "") + many(n, "safe square")) + " to go to" + (stuck && count_of(stuck) <= 3 && type_of(piece) != KNIGHT ? ": " + mine_on(stuck) + (count_of(stuck) > 1 ? " are" : " is") + " in its way" : "") + ".";
        if (to == NO_SQUARE) { out.gain = "A piece that does nothing is like a piece less. Bringing it back into the game is worth more than another move with a good one."; return; }
        const Bitboard there = piece_attacks(piece, to, b.occupied() & ~square_bb(s)) & ~(b.pieces(us) & ~square_bb(s));
        const Bitboard hits = there & b.pieces(them) & ~b.pieces(KING);
        out.gain = "From " + square_to_string(to) + " it reaches " + many(count_of(there), "square") + (count_of(there) > n ? " instead of " + number_text(n) : "") + (hits && count_of(hits) <= 2 ? ", and looks at " + whats_on(b, hits) : "") + ".";
        out.gainSquares = there;
    }
    void seventh(Square to) {
        const Bitboard rank = RANK_1_BB << (8 * rank_of(to)), pawns = rank & b.pieces(them, PAWN);
        out.whySquares = square_bb(to);
        out.why = square_to_string(to) + " is free to enter: nothing of " + they + "'s can take you there.";
        out.gain = pawns ? "On that rank " + whats_on(b, pawns) + (count_of(pawns) > 1 ? " can" : " can") + " be attacked from the side, where no pawn protects " + (count_of(pawns) > 1 ? "them." : "it.") : "Behind the pawns a rook attacks everything that they were covering from the front.";
        out.gainSquares = pawns;
    }
    void middle(Square to) {
        const Bitboard hits = piece_attacks(make_piece(us, KNIGHT), to, 0), foes = hits & b.pieces(them) & ~b.pieces(KING);
        out.whySquares = square_bb(to);
        out.why = "At the edge a knight reaches three or four squares, in the middle eight" + std::string(pawn_attacks_of(b, them) & square_bb(to) ? "." : ", and no pawn attacks " + square_to_string(to) + ".");
        out.gain = foes && count_of(foes) <= 3 ? "From " + square_to_string(to) + " it attacks " + whats_on(b, foes) + "." : "From " + square_to_string(to) + " it can go to either side of the board, wherever it's needed.";
        out.gainSquares = foes ? foes : hits;
    }

    // ---- Passed pawns ----
    void passed(Square s) {
        const Square next = Square(int(s) + (us == WHITE ? 8 : -8));
        const Bitboard by = b.attackers_to(next) & b.pieces(them);
        out.whySquares = square_bb(s);
        out.goal = "Push your passed pawn on " + square_to_string(s) + ".";
        out.why = "No pawn of " + they + "'s can stop it any more: there's none in front of it, and none next to its way.";
        out.gain = b.piece_on(next) != NO_PIECE && color_of(b.piece_on(next)) == them ? "The " + piece_on_text(b, next) + " has to stay in front of it. That's a piece that can't do anything else."
            : by ? they + " needs " + whats_on(b, by) + " to hold it up, and the closer it gets to queening, the less they can do elsewhere." : "Nothing covers " + square_to_string(next) + " now. Each step ties down more of " + they + "'s pieces.";
        out.gainSquares = square_bb(next) | by;
    }
    void blockade(Square s) {
        const std::string next = square_to_string(Square(int(s) + (them == WHITE ? 8 : -8)));
        out.whySquares = square_bb(s);
        out.goal = "Stop " + they + "'s passed pawn on " + square_to_string(s) + ".";
        out.why = "No pawn of yours can stop it any more, so a piece has to.";
        out.gain = "A piece on " + next + " stops it for good, and the pawn even shields that piece from the front.";
    }

    // The files that our rooks get when `now` becomes `then`: "the e-file for your rooks".
    std::string files_for_rooks(const Board& now, const Board& then) const {
        const int rooks = count_of(then.pieces(us, ROOK));
        if (!rooks) return "";
        std::vector<std::string> open;
        for (int f = 0; f < 8; ++f) if ((file_bb(f) & now.pieces(us, PAWN)) && !(file_bb(f) & then.pieces(us, PAWN))) open.push_back("the " + file_text(f));
        return open.empty() ? "" : listed(open) + " for your rook" + (rooks > 1 ? "s" : "");
    }

    // Our moves of the line that belong to it, in order.
    void steps(const std::vector<Move>& planned, Move aim) {
        for (std::size_t i = 0; i < line.size() && i <= 10 && out.steps.size() < 3; i += 2)
            if (line[i] == aim || std::any_of(planned.begin(), planned.end(), [&](Move m) { return m.from() == line[i].from() && m.to() == line[i].to(); })) { out.steps.push_back(line[i]); at.push_back(i); if (line[i] == aim) break; }
        if (out.steps.empty()) return;
        const auto name = [&](std::size_t k) { return bold(played(b, first_of(line, at[k])), out.steps[k]); };
        if (out.steps.size() == 1) out.how = at[0] == 0 ? (!aim.is_null() && line[0] != aim ? name(0) + " gets ready for it." : name(0) + (planned.size() > 1 ? " starts it." : " does that.")) : name(0) + " is the move for it.";
        else out.how = (at[0] == 0 ? "First " : "Soon ") + name(0) + ", then " + name(1) + (out.steps.size() > 2 ? " and " + name(2) : "") + ".";
    }

private:
    const Board& b;
    const Color us, them;
    const std::string they;
    const std::vector<Move>& line;
    std::vector<std::size_t> at;

    std::string mine_on(Bitboard pieces) const {
        std::string s = whats_on(b, pieces);
        return "your own " + s.substr(4);
    }
    // ", and there's no pawn of yours left on the e-file in front of it"
    std::string bare_middle() const {
        const int f = file_of(b.king_square(us));
        if (f < 2 || f > 5 || (file_bb(f) & b.pieces(us, PAWN))) return "";
        return (file_bb(f) & b.pieces(PAWN)) ? ", and no pawn of yours is left on the " + file_text(f) + " to cover it" : ", and the " + file_text(f) + " in front of it is open";
    }
    // Where a rook on this file can go in.
    std::string entry(int f) {
        for (const int r : {6, 5}) {
            const Square in = Square(f + 8 * (us == WHITE ? r : 7 - r));
            if (b.piece_on(in) != NO_PIECE || (b.attackers_to(in) & b.pieces(them))) continue;
            // (The way there has to be free: no pawns are on the file, but a piece may be.)
            const Square start = Square(f + 8 * (us == WHITE ? 0 : 7));
            if (between_bb(start, in) & b.occupied() & ~b.pieces(us)) continue;
            const Bitboard pawns = piece_attacks(make_piece(us, ROOK), in, b.occupied()) & b.pieces(them, PAWN) & (RANK_1_BB << (8 * rank_of(in)));
            out.gainSquares = square_bb(in) | pawns;
            return "The way in is " + square_to_string(in) + ": nothing covers it" + (pawns ? ", and from there the rook attacks " + whats_on(b, pawns) + " from the side" : "") + ".";
        }
        return "";
    }
    // The position after the plan's own moves: as in the line if it has them, or
    // else played at once, and the other side does nothing in between.
    std::optional<Board> play_out(const std::vector<Move>& way, Square pawn, std::vector<Move>& moves) const {
        for (std::size_t i = 0; i < line.size() && i <= 6; i += 2)
            if (line[i].from() == way.back().from() && line[i].to() == way.back().to()) { moves = first_of(line, i + 1); return played(b, moves); }
        // The best move comes first: often it's what makes the plan work.
        if (!line.empty() && line[0].from() != way[0].from()) {
            std::vector<Move> all{line[0]};
            all.insert(all.end(), way.begin(), way.end());
            if (const std::optional<Board> then = in_turn(all, moves); then && (then->pieces(them, PAWN) & square_bb(pawn))) return then;
        }
        return in_turn(way, moves);
    }
    // Our moves one after the other, while the other side does nothing.
    std::optional<Board> in_turn(const std::vector<Move>& all, std::vector<Move>& moves) const {
        moves.clear();
        Board now = b;
        for (const Move& m : all) {
            if (!moves.empty()) {
                if (is_over(now) || now.in_check()) return std::nullopt;
                now = pass_from(now), moves.push_back(Move());
            }
            if (!is_legal(now, m)) return std::nullopt;
            now = played(now, {m}), moves.push_back(m);
        }
        return now;
    }
};

}  // namespace

PlanWhy why_plan(const GamePlan& plan, const PlanStory& story, const std::vector<Move>& line) {
    const Board& b = plan.start;
    const Color us = plan.side, them = opposite(us);
    const std::string they = name_of(them);
    Explaining e(b, line);
    std::vector<Move> planned;
    Move aim;
    const auto pawns_there = [&](Bitboard squares) { return squares & b.pieces(them, PAWN); };
    // The way of a pawn that ends next to theirs. The line comes first: it may
    // do it with another pawn than most of the engine's games.
    const auto lever = [&](Bitboard target, std::vector<std::vector<Move>> ways) {
        for (std::size_t i = 0; i < line.size() && i <= 6; i += 2) {
            std::vector<Move> way{line[i]};
            for (std::size_t k = i; k >= 2; k -= 2) if (line[k - 2].to() == way.front().from()) way.insert(way.begin(), line[k - 2]);
            ways.insert(ways.begin() + std::ptrdiff_t(i / 2), way);
        }
        for (const std::vector<Move>& way : ways) {
            if (way.empty() || way.back().is_capture() || way.back().is_promotion() || type_of(b.piece_on(way.front().from())) != PAWN || color_of(b.piece_on(way.front().from())) != us) continue;
            const Bitboard hit = pawn_attacks(us, way.back().to()) & pawns_there(target);
            if (!hit) continue;
            aim = way.back();
            e.lever(lsb(hit), way);
            return true;
        }
        return false;
    };
    const auto title = [&] { if (e.out.goal.empty()) e.out.goal = with_dot(story.title); };

    if (story.about == PlanStory::TARGET) {
        const Theme& t = plan.themes[0];
        std::vector<std::vector<Move>> ways;
        for (const Theme::Role& r : t.roles) { ways.push_back(r.moves); planned.insert(planned.end(), r.moves.begin(), r.moves.end()); }
        const Theme::Role* first = t.roles.empty() ? nullptr : &t.roles[0];
        switch (t.kind) {
            case Theme::BREAK: lever(t.target, ways); break;
            case Theme::FILE:
                if (t.target) {
                    PieceType piece = ROOK;
                    for (const Theme::Role& r : t.roles) if (!r.moves.empty() && b.piece_on(r.from) != NO_PIECE && type_of(b.piece_on(r.from)) == QUEEN && planned.front() == r.moves.front()) piece = QUEEN;
                    e.file(file_of(lsb(t.target)), false, piece);
                }
                break;
            case Theme::SQUARE:
                if (t.target)
                    for (const Theme::Role& r : t.roles)
                        if (!r.moves.empty() && (square_bb(r.moves.back().to()) & t.target) && type_of(b.piece_on(r.from)) != PAWN) {
                            e.square(r.moves.back().to(), type_of(b.piece_on(r.from)));
                            planned = r.moves;
                            e.out.goal = "Bring your " + std::string(word_of(type_of(b.piece_on(r.from)))) + " to " + square_to_string(r.moves.back().to()) + ", and keep it there.";
                            break;
                        }
                break;
            case Theme::PAWN: if (const Bitboard p = pawns_there(t.target)) e.weak(lsb(p)); break;
            case Theme::DEVELOP: e.develop(); break;
            case Theme::PIECE: if (first && t.target) e.improve(lsb(t.target), first->moves.empty() ? NO_SQUARE : first->moves.back().to()); break;
            case Theme::PASSED: {
                const Square s = !t.target ? NO_SQUARE : Square(us == WHITE ? int(lsb(t.target)) - 8 : 63 - std::countl_zero(t.target) + 8);
                if (s != NO_SQUARE && (b.pieces(us, PAWN) & square_bb(s))) e.passed(s);
                break;
            }
            case Theme::BLOCKADE: if (const Bitboard p = pawns_there(t.target)) e.blockade(lsb(p)); break;
            case Theme::KING: {
                e.out.goal = "Go for " + they + "'s king on " + square_to_string(b.king_square(them)) + ".";
                const KingView v = king_view(b, them);
                e.out.why = with_dot(t.because), e.out.whySquares = t.target;
                e.out.gain = v.weight >= KingView::ENOUGH ? with_dot(capital(attack_plan(b, v))) : "Each piece that joins in needs one more to defend. Once " + they + " runs out of them, something falls.";
                e.out.gainSquares = v.squares;
                break;
            }
            case Theme::TRADES: e.out.why = "You're ahead in material."; e.out.gain = "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts."; break;
            case Theme::SPACE: e.out.why = with_dot(t.because), e.out.whySquares = t.target & b.pieces(us, PAWN), e.out.gain = "Pawns that move up take squares away from " + they + "'s pieces, and one of them may get through in the end."; break;
            // (With their queen on the board it isn't safe out there: then there's no such plan.)
            case Theme::KING_WALK: if (b.pieces(them, QUEEN)) return {}; e.out.goal = "Bring your king into the game."; e.out.why = "Few pieces are left that could attack it, so it's safe in the open."; e.out.gain = "In an endgame the king is a strong piece: it can attack pawns, and help your own forward."; break;
            case Theme::BISHOPS: e.out.why = "You have both bishops, and " + they + " doesn't."; e.out.gain = "Each pawn that is traded opens a diagonal. Two bishops cover squares of both colors, and " + they + " can only answer on one."; e.out.whySquares = b.pieces(us, BISHOP); break;
            case Theme::GOOD_KNIGHT: e.out.why = with_dot(t.because), e.out.gain = "On those squares the bishop can never attack your knight, or trade itself for it."; break;
            case Theme::COLOR: e.out.why = with_dot(t.because), e.out.whySquares = t.target, e.out.gain = "Your pieces can settle there, and " + they + " has nothing of that color to chase them away with."; break;
            default: break;
        }
    } else if (story.about == PlanStory::IDEA && plan.purpose >= 0) {
        const Idea& i = plan.ideas[plan.purpose];
        planned = i.moves;
        // The line may do the same with other moves than most of the games did.
        for (const Idea& same : find_ideas(b, line)) if (same_idea(same, i)) for (Move m : same.moves) if (std::find(planned.begin(), planned.end(), m) == planned.end()) planned.push_back(m);
        const Move last = i.moves.empty() ? Move() : i.moves.back();
        const Square from = i.moves.empty() ? NO_SQUARE : i.moves.front().from();
        const PieceType piece = from == NO_SQUARE || b.piece_on(from) == NO_PIECE ? PAWN : type_of(b.piece_on(from));
        switch (i.kind) {
            case IdeaKind::PAWN_BREAK: lever(b.pieces(them, PAWN), {i.moves}); break;
            case IdeaKind::OPEN_FILE: if (!last.is_null()) e.file(file_of(last.to()), story.title.rfind("Double", 0) == 0, piece == QUEEN ? QUEEN : ROOK); break;
            case IdeaKind::CASTLE: e.castle(); break;
            case IdeaKind::DEVELOP: e.develop(); break;
            case IdeaKind::SEVENTH_RANK: if (!last.is_null()) e.seventh(last.to()); break;
            case IdeaKind::OUTPOST: case IdeaKind::WEAK_SQUARE: if (!last.is_null() && piece != PAWN && (never_guarded(b, them) & square_bb(last.to()))) e.square(last.to(), piece); break;
            case IdeaKind::KNIGHT_CENTER: if (!last.is_null()) e.middle(last.to()); break;
            case IdeaKind::TARGET_PAWN: if (const Bitboard p = pawns_there(i.about)) e.weak(lsb(p)); break;
            case IdeaKind::IMPROVE_PIECE: case IdeaKind::DIAGONAL: if (!last.is_null() && piece != PAWN) e.improve(from, last.to()); break;
            case IdeaKind::PUSH_PASSED: if (from != NO_SQUARE && piece == PAWN && is_passed(b, us, from)) e.passed(from); break;
            case IdeaKind::TRADE_PIECES: e.out.goal = "Trade pieces."; e.out.why = "You're ahead in material."; e.out.gain = "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts."; break;
            case IdeaKind::TRADE_QUEENS: {
                const Square q = b.pieces(us, QUEEN) ? lsb(b.pieces(us, QUEEN)) : NO_SQUARE, x = b.pieces(them, QUEEN) ? lsb(b.pieces(them, QUEEN)) : NO_SQUARE;
                if (q == NO_SQUARE || x == NO_SQUARE) break;
                const auto material = [&](Color c) { int n = 0; for (Bitboard p = b.pieces(c) & ~b.pieces(KING); p;) n += value_of(b, pop_lsb(p)); return n; };
                const int mine = count_of(reach(b, q) & ~b.pieces(us)), other = count_of(reach(b, x) & ~b.pieces(them));
                e.out.goal = "Trade queens.";
                if (const KingView v = king_view(b, us); v.weight >= KingView::ENOUGH) e.out.why = "Your king is easy to attack, and the queen is the piece that does it best.", e.out.gain = "Without her, " + they + "'s attack loses most of its strength.", e.out.whySquares = v.squares;
                else if (material(us) >= material(them) + 200) e.out.why = "You're ahead in material.", e.out.gain = "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts.";
                else if (other >= mine + 4) e.out.why = they + "'s queen does more than yours: she reaches " + std::to_string(other) + " squares, yours " + std::to_string(mine) + ".", e.out.gain = "You give your less active queen for a better one.", e.out.whySquares = square_bb(q) | square_bb(x);
                break;
            }
            default: break;
        }
    }
    title();
    // What is known about it in general, if the board says nothing more.
    if (e.out.why.empty()) e.out.why = with_dot(story.because.text), e.out.whySquares = story.because.squares;
    if (e.out.gain.empty()) {
        const Meaning m = story.about == PlanStory::TARGET ? meaning_of(plan.themes[0].kind) : plan.purpose >= 0 ? meaning_of(plan.ideas[plan.purpose].kind) : Meaning{"", "", ""};
        e.out.gain = m.what;
    }
    // "2 pawns against 0" reads better in words.
    for (int n = 0; n < 10; ++n)
        for (std::size_t at = 0; (at = e.out.why.find(" " + std::to_string(n) + (n ? " " : ":"), at)) != std::string::npos;) e.out.why.replace(at + 1, 1, n ? number_text(n) : "none");
    e.steps(planned, aim);
    return e.out;
}
