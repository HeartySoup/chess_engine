#include "plan_why.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <map>
#include <optional>
#include <tuple>

#include "bitboard.h"
#include "build_up.h"
#include "board_labels.h"
#include "imbalance.h"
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
    std::string pawns;  // they come last
    while (pieces) {
        const Square s = lsb(pieces);
        // Several of a kind go together: "the bishops on c8 and f8".
        const Bitboard same = pieces & b.pieces(color_of(b.piece_on(s)), type_of(b.piece_on(s)));
        const std::string text = std::popcount(same) > 1 ? "the " + std::string(word_of(type_of(b.piece_on(s)))) + "s on " + squares_text(same) : "the " + piece_on_text(b, s);
        if (type_of(b.piece_on(s)) == PAWN && std::popcount(same) > 1) pawns += (pawns.empty() ? "" : " and ") + text;
        else all.push_back(text);
        pieces &= ~same;
    }
    if (!pawns.empty()) all.push_back(pawns);
    return listed(all);
}

// "your knight on b8 and bishop on f8", from whats_on
std::string yours(std::string list) {
    list = "your " + list.substr(4);
    for (const char* the : {" and the ", ", the "})
        for (std::size_t at = 0; (at = list.find(the, at)) != std::string::npos;) list.erase(at + std::string(the).size() - 4, 4);
    return list;
}
std::string who_protects(const Board& b, Square s) {
    const Bitboard by = b.attackers_to(s) & b.pieces(color_of(b.piece_on(s)));
    const int n = std::popcount(by);
    if (!by) return "nothing protects it";
    // On paper only: it can't leave the line to its king.
    const Square one = std::countr_zero(by) < 64 ? Square(std::countr_zero(by)) : s, king = b.king_square(color_of(b.piece_on(s)));
    if (n == 1 && one != king && (b.pinned_pieces(color_of(b.piece_on(s))) & by) && !(line_bb(king, one) & square_bb(s))) return "only " + whats_on(b, by) + " protects it, and that one is pinned to the king";
    return n > 2 ? number_text(n) + " pieces protect it" : (n == 1 ? "only " : "") + whats_on(b, by) + (n > 1 ? " protect it" : " protects it");
}

namespace {

constexpr int A_PAWN = 90, A_PIECE = 200;  // an exchange that wins this much wins one
constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
int count_of(Bitboard b) { return std::popcount(b); }
unsigned kind_bit(PieceType t) { return 1u << int(t); }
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
SearchReport short_look(const Board& at) {
    // The recap is told again whenever more is known about the position.
    thread_local std::map<std::string, SearchReport> known;
    const std::string key = at.fen();
    if (const auto i = known.find(key); i != known.end()) return i->second;
    if (known.size() > 500) known.clear();
    thread_local TranspositionTable tt(4);
    tt.clear();
    SearchLimits limits;
    limits.nodes = LOOK;
    std::atomic<bool> stop{false};
    SearchReport found{};
    search(at, limits, SearchOptions{}, tt, stop, [&](const SearchReport& r) { found = r; });
    return known[key] = found;
}
bool really_wins(const Board& start, const Board& at, Color us, int least) {
    if (is_over(at)) return true;
    const Board end = played(at, to_quiet_end(at, short_look(at).pv));
    return balance_of(end, us) - balance_of(start, us) >= least;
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
        // It goes past: "13. a4 b4" closes what you wanted to open. That's told if it's a
        // mistake, or if it's what happens in the best line.
        if (const auto past = goes_past(*after, pawn)) {
            const std::size_t n = played_.size();
            const bool happens = line.size() > n && first_of(line, n) == played_ && line[n] == past->past;
            if (past->loses || happens) {
                cases.push_back({"If it goes past with " + bold(*after, past->past) + ", ", past->loses ? "you win that pawn" : "no line opens there, and that's what the best line expects", ""});
                out.gainSquares |= square_bb(past->past.to());
            }
        }
        if (cases.empty()) { out.gain = "It asks " + they + " a question: the pawn has to trade itself or move on, and either way lines open for your pieces."; return; }
        // The same file every time: that's said once. (What opens nothing comes after that.)
        const auto lines = std::count_if(cases.begin(), cases.end(), [](const Case& c) { return !c.opens.empty(); });
        const auto some = std::find_if(cases.begin(), cases.end(), [](const Case& c) { return !c.opens.empty(); });
        const std::string which = some == cases.end() ? "" : some->opens;
        const bool same = lines > 1 && std::all_of(cases.begin(), cases.end(), [&](const Case& c) { return c.opens.empty() || c.opens == which; });
        if (same) std::stable_partition(cases.begin(), cases.end(), [](const Case& c) { return !c.opens.empty(); });
        out.gain = caps.empty() ? "Now " + they + " has to do something about that pawn." : they + " has to decide.";
        for (std::ptrdiff_t i = 0; i < std::ptrdiff_t(cases.size()); ++i) {
            const Case& c = cases[std::size_t(i)];
            out.gain += " " + c.start + c.text + (same || c.opens.empty() ? "" : ", and that opens " + c.opens) + ".";
            if (same && i + 1 == lines) out.gain += " Either way that opens " + cases[0].opens + ".";
        }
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
            if (!with.empty() && worst_loss(played(then, {with[0]})) < most - A_PIECE + 50 && really_wins(b, played(then, {with[0]}), us, std::max(A_PIECE - 20, most - 350))) {  // (they may get a pawn or two on the way)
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
        // What it does there is about the board at that moment: something may
        // have been traded on the way.
        const Board then = arrives(f, piece, two);
        if (two) { out.gain = "With two on the file, one protects the other. So " + they + " can't chase you away by offering a trade of rooks."; std::string in = entry(then, f); if (in.empty()) in = guarded_entry(then, f, true); if (!in.empty()) out.gain += " " + in; return; }
        if (const Bitboard left = all & then.pieces(them, PAWN); !open && left) {
            const Square at = us == WHITE ? lsb(left) : Square(63 - std::countl_zero(left));
            const bool alone = !(then.attackers_to(at) & then.pieces(them));
            // (A pawn that isn't there yet: say how it gets there.)
            std::string comes;
            if (!(theirs & square_bb(at)))
                for (std::size_t i = 1; i < line.size() && i <= 10; i += 2) if (line[i].to() == at) { comes = " (it's there after " + bold(played(b, first_of(line, i)), line[i]) + ")"; break; }
            out.gain = "The " + me + " attacks the pawn on " + square_to_string(at) + comes + ", and " + who_protects(then, at) + ". So " + (alone ? they + " has to find a protector for it." : "something of " + they + "'s has to stay with it.");
            out.gainSquares = square_bb(at);
            return;
        }
        std::string in = entry(then, f);
        if (in.empty()) in = guarded_entry(then, f, false);
        out.gain = !in.empty() ? (foes ? "Then " + they + " can't use the file any more without trading. " : "") + in : foes ? "With a " + me + " of your own on it, " + they + " can't use the file any more without trading." : "It keeps " + they + "'s rooks off the file, and every square on it that is left alone is a way in.";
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
        const Board then = when(s);
        const Bitboard hits = piece_attacks(make_piece(us, piece), s, then.occupied()) & then.pieces(them);
        const Bitboard big = hits & ~then.pieces(PAWN);
        const Bitboard shown = big ? big : hits;
        const std::string me = word_of(piece);
        out.gain = "A pawn can't chase the " + me + " away from there";
        if (shown && count_of(shown) <= 3) out.gain += ", and it attacks " + whats_on(then, shown) + ".", out.gainSquares = shown;
        else out.gain += ". " + they + " has to trade a piece for it, or live with it.";
    }

    // ---- A weak pawn ----
    void weak(Square s) {
        const std::string name = square_to_string(s);
        out.whySquares = square_bb(s);
        out.why = (is_isolated(b, them, s) ? "There's no pawn of " + they + "'s next to it" : "The pawns next to it have moved on") + std::string(", so only pieces can protect it. Now ") + who_protects(b, s) + ".";
        const int attack = count_attackers(b, s, us), guard = count_attackers(b, s, them);
        out.gain = attack > guard ? "You attack it more often than it's protected, so it can't be held for long." :
            (attack == 0 ? std::string("Nothing of yours attacks it yet") : "You attack it " + (attack == 1 ? std::string("once") : attack == 2 ? std::string("twice") : number_text(attack) + " times")) + ". Each new attacker has to be answered by a new protector, and those pieces are missing elsewhere.";
        out.gainSquares = b.attackers_to(s) & b.pieces(them);
    }

    // ---- Pieces out, king safe ----
    // `planned`: what the engine's games had in common. The line says it better:
    // every move that brings a piece out counts, and so does castling.
    void develop(std::vector<Move> planned) {
        const Bitboard first = us == WHITE ? RANK_1_BB : RANK_8_BB, last = us == WHITE ? RANK_8_BB : RANK_1_BB, minors = b.pieces(KNIGHT) | b.pieces(BISHOP);
        const Bitboard mine = minors & b.pieces(us) & first;
        std::vector<Move> told;
        std::size_t when = 0;  // our own castling, not theirs
        while (when < line.size() && !is_castling(line[when])) when += 2;
        const bool castles = when < line.size() && when <= 10;
        // (The king goes somewhere else in the line: then it never castles.)
        bool walks = false;
        Square king = b.king_square(us);
        for (std::size_t i = 0; i < std::min(line.size(), when); i += 2) walks |= line[i].from() == king;
        const bool castle = !walks && (b.castling_rights() & (us == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO));
        Bitboard still = mine;  // where one of them hasn't moved yet
        for (std::size_t i = 0; i < line.size() && i <= 10 && told.size() < (castles ? 2u : 3u); i += 2) {
            if ((still & square_bb(line[i].from())) && !line[i].is_capture()) told.push_back(line[i]);
            still &= ~square_bb(line[i].from());
            if (i + 1 < line.size()) still &= ~square_bb(line[i + 1].to());  // taken at home
        }
        if (castles) told.push_back(line[when]);
        // (Taking back isn't bringing a piece out: "24. Nxe3", after the queens were traded there.)
        const auto takes_back = [&](std::size_t i) { return i && line[i].is_capture() && line[i - 1].to() == line[i].to(); };
        std::erase_if(planned, [&](Move m) {
            for (std::size_t i = 0; i < line.size(); i += 2) if (line[i].from() == m.from() && line[i].to() == m.to() && takes_back(i)) return true;
            return !(mine & square_bb(m.from())) && !is_castling(m);
        });
        steps(told.empty() ? planned : told, Move());
        // Only later? It's still better with the move than without one.
        settled = true;
        if (out.steps.empty() && !castle)
            for (std::size_t i = 12; i < line.size() && late.empty(); i += 2)
                if ((still & square_bb(line[i].from())) && !line[i].is_capture()) late = bold(played(b, first_of(line, i)), line[i]) + " is the move for it.";
                else still &= ~square_bb(line[i].from());
        // The best line never does it: then it's no plan.
        if (out.steps.empty() && late.empty() && !castle && line.size() >= 8) return;
        out.goal = !mine ? "Castle, and get your rooks into the game." : castle ? "Get your pieces out, and castle." : count_of(mine) > 1 ? "Get your last pieces into the game." : "Get your last piece into the game.";

        // Who isn't developed yet, and what that costs.
        if (mine) out.why = capital(yours(whats_on(b, mine))) + not_developed(b, mine) + ".";
        out.whySquares = mine;
        if (castle) out.why += (mine ? " " : "") + king_waits();
        const int in = count_of(minors & b.pieces(us) & ~first), theirs = count_of(minors & b.pieces(them) & ~last);
        if (theirs > in) out.why += " " + they + " has " + number_text(theirs) + (theirs > 1 ? " knights and bishops" : " of those pieces") + " out already, you " + (in ? "only " + number_text(in) : "none") + ".";

        // What each of them does where it goes.
        std::vector<std::string> said;
        for (std::size_t k = 0; k < out.steps.size(); ++k) {
            const Board before = played(b, first_of(line, at[k]));
            const std::string does = is_castling(out.steps[k]) ? castled(before, out.steps[k]) : brought_out(before, out.steps[k]);
            if (!does.empty()) said.push_back(does);
        }
        for (const std::string& t : said) out.gain += (out.gain.empty() ? "" : " ") + t;
        if (!out.steps.empty() && !said.empty()) {
            const Board then = played(b, first_of(line, at.back() + 1));
            const Bitboard left = then.pieces(us) & (then.pieces(KNIGHT) | then.pieces(BISHOP)) & first & mine;
            const Bitboard rooks = then.pieces(us, ROOK) & first;
            if (count_of(left) == 1 && count_of(mine) > 1) out.gain += " Then only " + whats_on(then, left) + not_developed(then, left) + ".";
            else if (!left && count_of(rooks) == 2 && !(between_bb(lsb(rooks), Square(63 - std::countl_zero(rooks))) & then.occupied())) out.gain += " Then nothing stands between your rooks any more, so they protect each other.";
        }
        if (out.gain.empty()) out.gain = castle ? "The king gets behind its pawns, and the rook comes to the middle." : "Then every piece takes part, and nothing stands between your rooks.";
    }
    // What is wrong with the king in the middle, and what keeps it there.
    std::string king_waits() {
        const Square k = b.king_square(us);
        const KingView v = king_view(b, us);
        // (Who looks at it says more than that a pawn is missing.)
        const bool seen = v.place == KingView::MIDDLE && v.cover.rfind("the ", 0) == 0;
        std::string text = "Your king is still in the middle" + (seen ? ": " + v.cover : bare_middle()) + ".";
        out.whySquares |= square_bb(k) | (seen ? v.squares : 0);
        const Bitboard way = between_bb(k, castling_rook(k)) & b.pieces(us);
        const bool queenside = file_of(castling_rook(k)) == 0;
        if (way) return text + " Before it can castle" + (queenside ? " on the queenside" : "") + ", " + whats_on(b, way) + (count_of(way) > 1 ? " have" : " has") + " to move.";
        if (b.in_check()) return text;
        // The way is free, but one of the squares it has to cross is covered.
        for (const int step : {1, 2}) {
            const Square over = Square(int(k) + (queenside ? -step : step));
            const Bitboard by = b.attackers_to(over) & b.pieces(them);
            if (!by) continue;
            out.whySquares |= by | square_bb(over);
            return text + " It can't castle " + (queenside ? "on the queenside" : "on the kingside") + " yet: " + whats_on(b, by) + (count_of(by) > 1 ? " cover " : " covers ") + square_to_string(over) + ".";
        }
        return text;
    }
    // Two pawns in the middle that can take each other: it can open at any moment.
    std::string tension() {
        for (Bitboard p = b.pieces(us, PAWN) & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)); p;) {
            const Square s = pop_lsb(p);
            const Bitboard foes = pawn_attacks(us, s) & b.pieces(them, PAWN) & (file_bb(3) | file_bb(4));
            if (!foes) continue;
            out.whySquares |= square_bb(s) | foes;
            return " The pawns on " + square_to_string(s) + " and " + square_to_string(lsb(foes)) + " can take each other, so lines can open there at any moment.";
        }
        return "";
    }
    static bool is_castling(Move m) { return m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE; }
    // The rook that it castles with: as in the line, or else on the short side if that's possible.
    Square castling_rook(Square k) const {
        for (std::size_t i = 0; i < line.size(); i += 2) if (is_castling(line[i])) return Square(int(k) + (line[i].flag() == KING_CASTLE ? 3 : -4));
        return Square(int(k) + (b.castling_rights() & (us == WHITE ? WHITE_OO : BLACK_OO) ? 3 : -4));
    }
    // "On c6 the knight attacks the pawn on d4."
    std::string brought_out(const Board& before, Move m) {
        const Board after = played(before, {m});
        const Square to = m.to();
        const PieceType piece = type_of(before.piece_on(m.from()));
        if (piece == PAWN) return "";
        const std::string where = "On " + square_to_string(to) + " the " + word_of(piece);
        const Bitboard is = reach(after, to), was = reach(before, m.from());
        const Bitboard hits = is & ~was & after.pieces(them) & ~after.pieces(KING), center = is & ~was & ((RANK_1_BB << 24 | RANK_1_BB << 32) & (file_bb(3) | file_bb(4)));
        std::string does;
        // (Pinned to the king: everybody sees that one first.)
        const Bitboard pins = after.pinned_pieces(them) & ~before.pinned_pieces(them) & is;
        if (pins) does = "pins " + whats_on(after, pins) + " to the king", out.gainSquares |= pins;
        else if (hits && count_of(hits) <= 2) does = "attacks " + whats_on(after, hits), out.gainSquares |= hits;
        else if (center) does = "covers " + squares_text(center) + " in the center", out.gainSquares |= center;
        else if (const int now = count_of(is & ~after.pieces(us)), then = count_of(was & ~before.pieces(us)); now >= then + 3) does = "has " + many(now, "square") + " to go to instead of " + (then ? number_text(then) : "none");
        // Was it the last one in the way?
        const Square k = before.king_square(us);
        const Bitboard way = k == b.king_square(us) && (after.castling_rights() & (us == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO)) ? between_bb(k, castling_rook(k)) : 0;
        const bool clears = (way & square_bb(m.from())) && !(way & after.occupied());
        if (does.empty()) return clears ? "**" + move_text(before, m) + "** clears the way for castling." : "";
        out.gainSquares |= square_bb(to);
        return where + " " + does + (clears ? ", and the way is clear for castling." : ".");
    }
    // "f7, g7 and h6": from left to right.
    static std::string by_file(Bitboard squares) {
        std::vector<std::string> all;
        for (int f = 0; f < 8; ++f) for (Bitboard s = squares & file_bb(f); s;) all.push_back(square_to_string(pop_lsb(s)));
        return listed(all);
    }
    // Where the king ends up, and what stands in front of it.
    std::string castled(const Board& before, Move how) {
        const Square to = how.to();
        const Bitboard front = king_attacks(to) & ahead_of(us, to), cover = (front | (us == WHITE ? front << 8 : front >> 8)) & before.pieces(us, PAWN);
        const Square rook = Square(int(to) + (how.flag() == KING_CASTLE ? -1 : 1));
        const Bitboard file = file_bb(file_of(rook));
        out.gainSquares |= cover | square_bb(to);
        return "On " + square_to_string(to) + (count_of(cover) > 1 ? " the king stands behind the pawns on " + by_file(cover) : " the king is out of the middle") + ", and with the same move your rook gets to " + square_to_string(rook) +
            (file & before.pieces(us, PAWN) ? "" : file & before.pieces(PAWN) ? ", on the half-open " + file_text(file_of(rook)) : ", on the open " + file_text(file_of(rook))) + ".";
    }
    void castle() {
        out.whySquares = b.pieces(us, KING);
        Move how;
        for (std::size_t i = 0; i < line.size() && how.is_null(); i += 2) if (line[i].flag() == KING_CASTLE || line[i].flag() == QUEEN_CASTLE) how = line[i];
        out.goal = "Castle.";
        out.why = king_waits();
        // Nothing wrong with it yet? Then what could go wrong, or else the rook that waits.
        if (out.why == "Your king is still in the middle.") {
            const Square rook = castling_rook(b.king_square(us));
            const int squares = count_of(reach(b, rook) & ~b.pieces(us));
            if (const std::string open = tension(); !open.empty()) out.why += open;
            else if (type_of(b.piece_on(rook)) == ROOK && squares <= 3) out.why += " And until you castle, the rook on " + square_to_string(rook) + (squares ? " has only " + many(squares, "square") + " to go to." : " can't move at all."), out.whySquares |= square_bb(rook);
            else out.why = "Your king is still in the middle, where lines open first.";
        }
        if (how.is_null()) { out.gain = "The king gets behind its pawns, and the rook comes into the game."; return; }
        std::size_t i = 0;
        while (line[i] != how) i += 2;
        out.gain = castled(played(b, first_of(line, i)), how);
    }

    // ---- Their king ----
    // `because`: what the theme says about it, if there's nothing better.
    // No goal at all if the line doesn't really go for the king: then it's no
    // such plan, whatever the engine's games had in common.
    void king(const std::vector<Move>& planned, const std::string& because) {
        const Square k = b.king_square(them);
        const KingView v = king_view(b, them);
        std::vector<Move> attack;
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) {
            const Board before = played(b, first_of(line, i));
            // Whoever trades queens isn't attacking any more.
            if (!before.pieces(us, QUEEN) || !played(b, first_of(line, i + 2)).pieces(us, QUEEN)) { if (i <= 6) return; break; }
            if (std::any_of(planned.begin(), planned.end(), [&](Move m) { return m.from() == line[i].from() && m.to() == line[i].to(); }) && !joins(before, line[i]).empty()) attack.push_back(line[i]);
        }
        if (attack.empty()) return;
        out.gainSquares = 0;
        steps(attack, Move());
        out.goal = "Go for " + they + "'s king on " + square_to_string(k) + ".";

        // What is wrong with it, and who is there.
        // (Who aims at it is counted below.)
        out.why = !v.cover.empty() ? with_dot(capital(v.cover)) : because.find("pieces aim") == std::string::npos ? with_dot(because) : "";
        const Bitboard ours = near_king(b, us), guards = near_king(b, them);
        const int attackers = count_of(ours), defenders = count_of(guards);
        const auto who = [&](Bitboard p) { return count_of(p) > 3 ? number_text(count_of(p)) + " pieces" : whats_on(b, p); };
        // (The reason above may have named that piece already.)
        const bool named = attackers == 1 && v.cover.find(piece_on_text(b, lsb(ours))) != std::string::npos;
        if (named && defenders > 1) out.why += " But " + they + " has " + number_text(defenders) + " pieces there to defend, so more of yours have to join in.";
        else if (ours && !named) {
            out.why += (out.why.empty() ? "" : " ") + (attackers > 3 ? capital(number_text(attackers)) + " of your pieces" : capital(yours(whats_on(b, ours)))) + (attackers > 1 ? " already aim" : " already aims") + " at the squares around it";
            // More defenders than attackers is no reason to attack yet: it's why the others have to come.
            if (!guards) out.why += ", and no piece is there to defend it.";
            else if (defenders <= attackers) out.why += std::string(", and ") + (defenders == 1 ? "only " : "") + who(guards) + (defenders > 1 ? " defend." : " defends.");
            else out.why += ". But " + they + " has " + number_text(defenders) + " pieces there to defend, so more of yours have to join in.";
        }
        out.whySquares = v.squares | ours | guards | square_bb(k);

        // What each move adds.
        std::vector<std::string> said;
        for (std::size_t i = 0; i < out.steps.size(); ++i)
            if (const std::string does = joins(played(b, first_of(line, at[i])), out.steps[i], at[i] + 1 < line.size() ? line[at[i] + 1] : Move()); !does.empty()) {
                const std::string text = "**" + move_text(played(b, first_of(line, at[i])), out.steps[i]) + "** " + does;
                // The same check twice is said once.
                const auto after_name = [](const std::string& t) { return t.substr(t.find(' ') + 1); };
                if (std::none_of(said.begin(), said.end(), [&](const std::string& t) { return after_name(t) == after_name(text); })) said.push_back(text);
            }
        for (const std::string& t : said) out.gain += (out.gain.empty() ? "" : " ") + t + ".";
        // And what that threatens.
        if (!out.steps.empty()) {
            const std::vector<Move> way = first_of(line, at.back() + 1);
            const Board then = played(b, way);
            const int now_in = is_over(then) ? 0 : count_of(near_king(then, us));
            const int still = is_over(then) ? 0 : count_of(near_king(then, them));
            // (Said only if it's enough of them.)
            if (now_in > attackers && now_in > 1 && now_in >= still) {
                out.gain += " That makes " + number_text(now_in) + " pieces around the king, against " + (still ? number_text(still) + (still > 1 ? " defenders." : " defender.") : "none that defends it.");
            }
            std::string next = threat(way);
            if (next.empty() && !is_over(then)) {
                const KingView now = king_view(then, them);
                if (now.spot != NO_SQUARE) next = "Then " + spot_text(then, now) + ".", out.gainSquares |= now.squares;
            }
            // A check that leads to nothing else is no plan.
            if (next.empty() && said.size() <= 1 && then.in_check() && !out.steps.back().is_capture() && out.gain.find("castle") == std::string::npos) { out = PlanWhy{}; return; }
            if (!next.empty()) out.gain += (out.gain.empty() ? "" : " ") + next;
        }
        if (out.gain.empty()) out.gain = v.spot != NO_SQUARE ? "The place to break in is " + square_to_string(v.spot) + ": " + spot_text(b, v) + "." : with_dot(capital(attack_plan(b, v)));
        if (!out.gainSquares) out.gainSquares = v.squares;
    }
    // The pieces of one side that look at the squares around their king.
    Bitboard near_king(const Board& now, Color c) const {
        const Bitboard ring = king_attacks(now.king_square(them)) | square_bb(now.king_square(them));
        Bitboard all = 0;
        for (Bitboard p = now.pieces(c) & ~now.pieces(PAWN) & ~now.pieces(KING); p;) { const Square s = pop_lsb(p); if (reach(now, s) & ring) all |= square_bb(s); }
        return all;
    }
    // What a move does against their king: "aims the rook at g7, next to the king".
    // `reply`: what the line answers.
    std::string joins(const Board& before, Move m, Move reply = Move()) {
        const Board after = played(before, {m});
        const Square k = after.king_square(them), to = m.to();
        const Bitboard ring = king_attacks(k);
        const PieceType piece = type_of(before.piece_on(m.from()));
        out.gainSquares |= square_bb(to);
        const std::string takes = m.is_capture() && m.flag() != EP_CAPTURE ? "takes the " + piece_on_text(before, to) : "";
        if (after.in_check()) {
            const std::string check = takes.empty() ? "gives check" : takes + " with check";
            const int rights = them == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO;
            if (!reply.is_null() && reply.from() == k) {
                if ((after.castling_rights() & rights)) return check + ", and after **" + move_text(after, reply) + "** the king can't castle any more";
                return check + ", and the king goes to " + square_to_string(reply.to());
            }
            // The squares it can't go to any more.
            Bitboard lost = reach(after, to) & ring & ~after.pieces(them);
            for (Bitboard p = lost; p;) { const Square s = pop_lsb(p); if (before.attackers_to(s) & before.pieces(us)) lost &= ~square_bb(s); }
            return check + (lost && count_of(lost) <= 3 ? ", and " + squares_text(lost) + (count_of(lost) > 1 ? " are" : " is") + " no longer free for the king" : "");
        }
        if (!takes.empty() && (ring & square_bb(to))) return takes + ", right next to the king";
        if (!takes.empty() && type_of(before.piece_on(to)) != PAWN && (reach(before, to) & ring)) return takes + ", which was defending the king";
        if (piece == PAWN) {
            const Bitboard hit = pawn_attacks(us, to) & after.pieces(them, PAWN) & (file_bb(file_of(k)) | neighbour_files(k));
            if (!hit) return "";
            // If it's taken, does a file open?
            const Bitboard file = file_bb(file_of(to)), rooks = file & after.pieces(us, ROOK);
            const bool taken = after.attackers_to(to) & after.pieces(them, PAWN), opens = taken && rooks && !(file & after.pieces(us, PAWN) & ~square_bb(to));
            return "attacks " + whats_on(after, hit) + " in front of the king" + (opens ? " (if " + they + " takes it, the " + file_text(file_of(to)) + " is open for your rook)" : "");
        }
        const Bitboard fresh = reach(after, to) & ring & ~(reach(before, m.from()) & ring);
        if (piece != KING && fresh) return (takes.empty() ? "" : takes + " and ") + std::string("aims the ") + word_of(piece) + " at " + (count_of(fresh) > 3 ? number_text(count_of(fresh)) + " squares" : squares_text(fresh)) + (count_of(fresh) > 3 ? " next to the king" : ", next to the king");
        for (Bitboard p = after.pieces(us) & ~after.pieces(PAWN) & ~after.pieces(KING) & ~square_bb(to); p;) {
            const Square s = pop_lsb(p);
            if (const Bitboard more = reach(after, s) & ring & ~reach(before, s)) return "opens the way for the " + piece_on_text(after, s) + " to " + squares_text(more) + ", next to the king";
        }
        return "";
    }
    // What we would play next if they did nothing: only a mate, or a piece that's simply won.
    // Right in 13 of 13 mates and 47 of 48 pieces (tools/attack_check.cpp).
    std::string threat(const std::vector<Move>& way) {
        const Board then = played(b, way);
        if (is_over(then) || then.in_check()) return "";
        // (If the piece that went there can simply be taken, that comes first.)
        if (exchange(then, way.back().to(), them) >= A_PAWN) return "";
        const Board free = pass_from(then);
        if (is_over(free)) return "";
        const SearchReport r = short_look(free);
        if (r.pv.empty()) return "";
        const Move m = r.pv[0];
        const int mate = is_mate_score(r.score) ? mate_in_moves(r.score) : 0;
        out.threat = way;
        out.threat.push_back(Move()), out.threat.push_back(m);
        out.threatMate = mate > 0 && mate <= 3 ? mate : 0;
        if (out.threatMate == 1) return "Then the threat is " + bold(free, m) + ", and that's checkmate.";
        if (out.threatMate) return "Then the threat is mate in " + number_text(mate) + ", starting with " + bold(free, m) + ".";
        if (m.is_capture() && m.flag() != EP_CAPTURE && type_of(free.piece_on(m.to())) != PAWN && exchange(free, m.to(), us) >= A_PIECE && really_wins(then, played(free, {m}), us, A_PIECE - 20))
            return "Then the threat is " + bold(free, m) + ", which wins the " + piece_on_text(free, m.to()) + ".";
        out.threat.clear();
        return "";
    }

    // ---- A piece that does too little ----
    void improve(Square s, Square to) {
        const Piece piece = b.piece_on(s);
        const std::string me = word_of(type_of(piece));
        const Bitboard way = reach(b, s) & ~b.pieces(us) & ~pawn_attacks_of(b, them), stuck = reach(b, s) & b.pieces(us);
        out.goal = "Find a better place for your " + piece_on_text(b, s) + ".";
        out.whySquares = square_bb(s) | stuck;
        const int n = count_of(way);
        out.why = "It has " + (n == 0 ? std::string("no safe square") : (n < 3 ? "only " : "") + many(n, "safe square")) + " to go to" + (stuck && count_of(stuck) <= 3 && type_of(piece) != KNIGHT ? ": " + mine_on(stuck) + (count_of(stuck) > 1 ? " are" : " is") + " in its way" : "") + (reach(b, s) & b.pieces(them) ? "." : ", and from there it attacks nothing.");
        if (to == NO_SQUARE) { out.gain = "A piece that does nothing is like a piece less. Bringing it back into the game is worth more than another move with a good one."; return; }
        const Board then = when(to);
        const Bitboard there = piece_attacks(piece, to, then.occupied() & ~square_bb(s)) & ~(then.pieces(us) & ~square_bb(s));
        const Bitboard hits = there & then.pieces(them) & ~then.pieces(KING);
        // A square or two more is no plan.
        if (count_of(there) < n + 3) { out.goal.clear(); return; }
        // (After the next five moves, so steps() doesn't tell it.)
        for (std::size_t i = 12; i < line.size(); i += 2)
            if (line[i].from() == s && line[i].to() == to) { late = bold(played(b, first_of(line, i)), line[i]) + " is where it goes in the best line."; break; }
        out.gain = "From " + square_to_string(to) + " it reaches " + many(count_of(there), "square") + (count_of(there) > n ? " instead of " + (n ? number_text(n) : "none") : "") + (hits && count_of(hits) <= 2 ? ", and looks at " + whats_on(then, hits) : "") + ".";
        out.gainSquares = there;
    }
    void seventh(Square to) {
        const Board then = when(to);
        const Bitboard rank = RANK_1_BB << (8 * rank_of(to)), pawns = rank & then.pieces(them, PAWN);
        out.whySquares = square_bb(to);
        out.why = square_to_string(to) + " is free to enter: nothing of " + they + "'s can take you there.";
        out.gain = pawns ? "On that rank " + whats_on(then, pawns) + (count_of(pawns) > 1 ? " can" : " can") + " be attacked from the side, where no pawn protects " + (count_of(pawns) > 1 ? "them." : "it.") : "";
        // No pawns there: then what does it do?
        if (!pawns) {
            const Bitboard hits = piece_attacks(make_piece(us, ROOK), to, then.occupied()) & then.pieces(them) & ~then.pieces(KING);
            const Square king = then.king_square(them);
            if (hits) out.gain = "There it attacks " + whats_on(then, hits) + ".", out.gainSquares = hits;
            else if (relative_rank(them, king) == 0) out.gain = "There it shuts the king on " + square_to_string(king) + " in on its back rank.", out.gainSquares = square_bb(king) | rank;
            return;
        }
        out.gainSquares = pawns;
    }
    void middle(Square to) {
        const Board then = when(to);
        const Bitboard hits = piece_attacks(make_piece(us, KNIGHT), to, 0), foes = hits & then.pieces(them) & ~then.pieces(KING);
        out.whySquares = square_bb(to);
        out.why = "At the edge a knight reaches three or four squares, in the middle eight" + std::string(pawn_attacks_of(b, them) & square_bb(to) ? "." : ", and no pawn attacks " + square_to_string(to) + ".");
        out.gain = foes && count_of(foes) <= 3 ? "From " + square_to_string(to) + " it attacks " + whats_on(then, foes) + "." : "From " + square_to_string(to) + " it covers " + squares_text(hits & (us == WHITE ? ~0ULL << 32 : ~0ULL >> 32)) + " in " + they + "'s half.";
        out.gainSquares = foes ? foes : hits;
    }

    // ---- A knight against a bishop that can't touch it ----
    void good_knight(Bitboard target) {
        const Bitboard bishops = b.pieces(them, BISHOP);
        if (count_of(bishops) != 1) return;
        const Square bishop = lsb(bishops);
        const Bitboard color = ((file_of(bishop) + rank_of(bishop)) % 2 ? 0x55AA55AA55AA55AAULL : ~0x55AA55AA55AA55AAULL);
        const Bitboard stuck = pawns_on(color);
        const int n = count_of(reach(b, bishop) & ~b.pieces(them));
        out.why = they + "'s bishop on " + square_to_string(bishop) + (stuck ? " stands behind its own pawns on " + squares_text(stuck) + ", and" : "") + " has " + (n ? (n < 4 ? "only " : "") + many(n, "square") : std::string("no square")) + " to go to.";
        out.whySquares = square_bb(bishop) | stuck;
        const auto [to, now] = lands(target & ~color, kind_bit(KNIGHT));
        const std::string shade = color & 1 ? "light" : "dark";  // (a1 is dark: if the bishop has it, the knight wants light ones)
        if (to == NO_SQUARE) { out.gain = "It can never cover a " + shade + " square. So a knight on one of those can't be attacked by it, or traded for it."; return; }
        out.goal = "Bring your knight to " + square_to_string(to) + ", where that bishop can't touch it.";
        out.gain = "On a " + shade + " square like " + square_to_string(to) + " the bishop can never attack it, or trade itself for it." + stays(now, to) + from_there(now, to);
    }

    // ---- The squares of one color ----
    void color(Bitboard target, const std::string& because) {
        out.why = with_dot(because), out.whySquares = target;
        const Square king = b.king_square(them);
        if (const Bitboard near = piece_attacks(make_piece(them, KING), king, 0) & target) out.why += (count_of(near) > 1 ? " The squares " : " The square ") + squares_text(near) + (count_of(near) > 1 ? " are" : " is") + " right next to the king on " + square_to_string(king) + ".", out.whySquares |= near;
        // (A knight or a bishop can stay there. The others get chased sooner.)
        auto [to, now] = lands(target, kind_bit(KNIGHT) | kind_bit(BISHOP));
        if (to == NO_SQUARE) std::tie(to, now) = lands(target, kind_bit(ROOK) | kind_bit(QUEEN));
        if (to != NO_SQUARE) {
            const std::string piece = word_of(type_of(now.piece_on(to)));
            out.goal = "Bring your " + piece + " to " + square_to_string(to) + ".";
            const std::string more = stays(now, to) + from_there(now, to);
            if (!more.empty()) { out.gain = more.substr(1); return; }
        }
        // Who can still cover them? Those are the pieces to trade.
        const Bitboard center = target & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5) | file_bb(6));
        Bitboard by = 0;
        for (Bitboard s = center; s;) by |= b.attackers_to(pop_lsb(s)) & b.pieces(them) & ~b.pieces(KING) & ~b.pieces(PAWN);
        if (!by) out.gain = "Right now no piece covers them either, so yours can settle there.";
        else if (count_of(by) <= 2) out.gain = "Only " + whats_on(b, by) + (count_of(by) > 1 ? " still cover" : " still covers") + " some of them. Trade " + (count_of(by) > 1 ? "those" : "that one") + " off, and only the king is left to look after them.";
        else if (count_of(by) == 3) out.gain = capital(whats_on(b, by)) + " still cover some of them. Each one that you trade off makes them weaker.";
        out.gainSquares = by;
    }

    // ---- The king in the endgame ----
    void walk() {
        const Square king = b.king_square(us);
        std::vector<Move> own;
        Square to = king;
        std::size_t end = 0;
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2)
            if (const Board now = played(b, first_of(line, i)); now.king_square(us) == line[i].from() && !now.in_check() && !(i && line[i].is_capture() && line[i - 1].to() == line[i].to()))
                own.push_back(line[i]), to = line[i].to(), end = i + 1;  // (stepping out of a check, or taking back, is no plan)
        const Bitboard pieces = b.pieces(them) & ~b.pieces(PAWN) & ~b.pieces(KING);
        out.goal = "Bring your king into the game.";
        int force = 0;
        for (Bitboard p = pieces; p;) force += value_of(b, pop_lsb(p));
        out.why = pieces ? (force <= 800 ? they + " has only " + army_of(b, them) + " left besides the pawns. That's too little to go after a king, so yours doesn't have to hide any more."
                                         : they + "'s queen is gone, and she's the piece that a king in the open has to fear most.")
                         : they + " has only pawns left, so nothing can go after your king any more.";
        out.whySquares = pieces | square_bb(king);
        const Board then = played(b, first_of(line, end));
        const Bitboard around = piece_attacks(make_piece(us, KING), to, 0);
        const auto steps_to = [](Square a, Bitboard all) { int least = 9; while (all) { const Square s = pop_lsb(all); least = std::min(least, std::max(std::abs(file_of(a) - file_of(s)), std::abs(rank_of(a) - rank_of(s)))); } return least; };
        std::string does;
        if (to != king) {
            out.goal = "Bring your king to " + square_to_string(to) + ".";
            if (const Bitboard prey = around & then.pieces(them, PAWN)) does = "attacks " + whats_on(then, prey), out.gainSquares |= prey;
            if (const Bitboard own_ = around & then.pieces(us, PAWN) & ~(piece_attacks(make_piece(us, KING), king, 0) & b.pieces(us, PAWN))) does += (does.empty() ? "" : " and ") + std::string("protects ") + yours(whats_on(then, own_)), out.gainSquares |= own_;
            if (does.empty())
                for (Bitboard p = then.pieces(them, PAWN); p && does.empty();) {
                    const Square s = pop_lsb(p);
                    if (is_passed(then, them, s) && file_of(s) == file_of(to) && (them == WHITE ? s < to : s > to)) does = "stands in the way of the passed pawn on " + square_to_string(s), out.gainSquares |= square_bb(s);
                }
            if (does.empty())
                if (const Bitboard shut = around & piece_attacks(make_piece(them, KING), then.king_square(them), 0) & ~then.pieces(us)) does = "keeps " + they + "'s king out of " + squares_text(shut), out.gainSquares |= shut;
            if (does.empty()) {
                const Bitboard prey = then.pieces(them, PAWN);
                const int now = steps_to(to, prey), before = steps_to(king, prey);
                if (prey && now < before) does = "is closer to " + they + "'s pawns: " + many(now, "step") + " to the nearest one, instead of " + number_text(before);
            }
        }
        // The king goes nowhere: then it's no plan.
        if (does.empty()) { out = {}; return; }
        out.gain = "On " + square_to_string(to) + " it " + does + ".";
        steps(own, Move());
    }

    // ---- Queens off ----
    // What it's good for, if neither the kings, the material nor the queens
    // themselves say so: what is there once they're gone.
    void queens_off() {
        for (std::size_t i = 0; i < line.size() && i <= 8; ++i) {
            const Board now = played(b, first_of(line, i));
            if (!line[i].is_capture() || type_of(now.piece_on(line[i].to())) != QUEEN) continue;
            std::size_t end = i + 1;
            while (end < line.size() && line[end].is_capture() && line[end].to() == line[i].to()) ++end;
            const Board then = played(b, first_of(line, end));
            if (then.pieces(QUEEN)) return;
            const Balance was = ::balance_of(b);
            for (const Imbalance& x : ::balance_of(then).all) {
                if (x.good != us || x.worth < 15 || x.detail.empty() || x.kind == Imbalance::MATERIAL || x.kind == Imbalance::KING) continue;
                const bool there = std::any_of(was.all.begin(), was.all.end(), [&](const Imbalance& o) { return o.kind == x.kind && o.good == us && o.name == x.name; });
                out.why = there ? "What you have doesn't need the queens: " + x.name + " (" + x.detail + ")." : "It's about what the trade leaves behind: " + x.name + " (" + x.detail + ").";
                out.whySquares = x.squares;
                break;
            }
            // What is left then, in any case.
            const std::string you = army(then, us), other = army(then, them);
            if (!you.empty() && !other.empty()) out.gain = "Then you have " + you + " left, and " + they + " has " + other + ".";
            return;
        }
    }
    // What they have left to attack with then: "a rook and a knight".
    std::string left_after_queens() const {
        const std::string rest = army_of(b, them, QUEEN);
        return rest.empty() ? "nothing but the king and pawns" : count_of(b.pieces(them) & ~b.pieces(PAWN) & ~b.pieces(KING) & ~b.pieces(QUEEN)) <= 4 ? "only " + rest : "";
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

    // ---- Trades ----
    // Which pieces go off the board in the line, and what is left then.
    // Says nothing if the line doesn't trade any.
    void trade(bool queens) {
        std::vector<Move> own;
        std::size_t end = 0;
        for (std::size_t i = 0; i < line.size() && i <= 11; ++i) {
            const Move m = line[i];
            if (!m.is_capture() || m.flag() == EP_CAPTURE) continue;
            const Board now = played(b, first_of(line, i));
            const PieceType takes = type_of(now.piece_on(m.to()));
            if (takes == PAWN || (queens && takes != QUEEN)) continue;
            // The move that offers it counts, or else the one that takes.
            if (i % 2 && line[i - 1].to() == m.to()) own.push_back(line[i - 1]);
            else if (i % 2 == 0 && (i < 2 || line[i - 1].to() != m.to() || own.empty() || own.back() != line[i - 2])) own.push_back(m);
            end = i + 1;
            if (queens && i % 2 && i + 1 < line.size() && line[i + 1].to() == m.to()) break;
        }
        if (own.empty()) return;
        if (queens) { steps({own[0]}, Move()); return; }
        while (end < line.size() && line[end].is_capture()) ++end;
        const Board then = played(b, first_of(line, end));
        // What went off on both sides.
        std::vector<std::string> gone;
        std::string rest[2];
        int left[2] = {};
        for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT}) {
            const int mine = count_of(b.pieces(us, t)) - count_of(then.pieces(us, t)), other = count_of(b.pieces(them, t)) - count_of(then.pieces(them, t)), both = std::min(mine, other);
            if (mine < 0 || other < 0) return;  // a pawn has become a queen: that's another story
            if (both) gone.push_back(t == QUEEN && both == 1 ? "the queens" : both == 1 ? std::string("a pair of ") + word_of(t) + "s" : "two pairs of " + std::string(word_of(t)) + "s");
            for (const int side : {0, 1}) if (const int n = (side ? other : mine) - both; n) left[side] += n, rest[side] = n == 1 && rest[side].empty() ? std::string("a ") + word_of(t) : "-";
        }
        if (left[0] > 1 || left[1] > 1 || left[0] != left[1]) return;  // more is going on than a trade
        if (left[0]) {
            if ((rest[0] == "a rook" || rest[0] == "a queen") != (rest[1] == "a rook" || rest[1] == "a queen")) return;
            if (rest[0] == "a queen" || rest[1] == "a queen") return;
            gone.push_back(rest[0] + " of yours for " + rest[1]);
        }
        if (gone.empty()) return;
        steps(own, Move());
        if (out.steps.empty()) return;
        out.gain = "That takes " + listed(gone) + " off the board.";
        const std::string you = army(then, us), other = army(then, them);
        if (!you.empty() && !other.empty()) out.gain += " Then you have " + you + " left, and " + they + " has " + other + ".";
        else out.gain += " The fewer pieces " + they + " has left, the harder it is to fight back.";
    }
    // The same without the pawns, and without one kind of piece.
    static std::string army_of(const Board& now, Color c, PieceType but = KING) {
        std::vector<std::string> all;
        for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
            if (const int n = t == but ? 0 : count_of(now.pieces(c, t))) all.push_back(n > 1 ? number_text(n) + " " + word_of(t) + "s" : std::string("a ") + word_of(t));
        return listed(all);
    }
    // "a rook, a bishop and three pawns". Nothing if it's too many to be of use.
    static std::string army(const Board& now, Color c) {
        if (count_of(now.pieces(c) & ~now.pieces(PAWN)) > 4) return "";
        std::vector<std::string> all;
        for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN})
            if (const int n = count_of(now.pieces(c, t))) all.push_back(n > 1 ? number_text(n) + " " + word_of(t) + "s" : std::string("a ") + word_of(t));
        return all.empty() ? "only the king" : listed(all);
    }

    // ---- Space ----
    // `side`: where. What each pawn that moves up covers there.
    void space(Bitboard side, const std::string& because) {
        out.why = with_dot(because), out.whySquares = side & b.pieces(us, PAWN);
        std::vector<Move> own;
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2)
            if (type_of(played(b, first_of(line, i)).piece_on(line[i].from())) == PAWN && !line[i].is_capture() && !line[i].is_promotion() && (side & file_bb(file_of(line[i].to())))) own.push_back(line[i]);
        steps(own, Move());
        for (const Move m : out.steps) {
            const Bitboard covers = pawn_attacks(us, m.to());
            out.gain += (out.gain.empty() ? "" : " ") + std::string("On ") + square_to_string(m.to()) + " the pawn takes " + squares_text(covers) + " away from " + they + "'s pieces.";
            out.gainSquares |= covers;
        }
        if (out.gain.empty()) out.gain = "Pawns that move up take squares away from " + they + "'s pieces, and one of them may get through in the end.";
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
    std::string late;  // the move for it if that's more than five moves away: only if there's no other
    void steps(const std::vector<Move>& planned, Move aim) {
        if (!at.empty() || settled) return;  // done already
        for (std::size_t i = 0; i < line.size() && i <= 10 && out.steps.size() < 3; i += 2)
            if (line[i] == aim || std::any_of(planned.begin(), planned.end(), [&](Move m) { return m.from() == line[i].from() && m.to() == line[i].to(); })) { out.steps.push_back(line[i]); at.push_back(i); if (line[i] == aim) break; }
        // (Going there, away and there again is one step.)
        for (std::size_t k = 1; k < out.steps.size();) {
            const auto piece = [&](std::size_t n) { return type_of(played(b, first_of(line, at[n])).piece_on(out.steps[n].from())); };
            const bool again = !out.steps[k].is_capture() && std::any_of(out.steps.begin(), out.steps.begin() + std::ptrdiff_t(k), [&](Move m) { return m.to() == out.steps[k].to(); }) && piece(k) == piece(k - 1);
            if (again) out.steps.erase(out.steps.begin() + std::ptrdiff_t(k)), at.erase(at.begin() + std::ptrdiff_t(k));
            else ++k;
        }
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
    bool settled = false;  // it's known which moves belong to it, even if there are none

    Bitboard pawns_on(Bitboard color) const {
        Bitboard all = 0;
        for (Bitboard p = b.pieces(them, PAWN) & color; p;) { const Square s = pop_lsb(p); if (b.piece_on(Square(int(s) + (them == WHITE ? 8 : -8))) != NO_PIECE) all |= square_bb(s); }
        return all;
    }
    // The first of our pieces that goes to one of these squares in the line and
    // isn't simply taken there, and the board then. `kinds`: a bit for each kind.
    std::pair<Square, Board> lands(Bitboard target, unsigned kinds) {
        for (std::size_t i = 0; i < line.size() && i <= 8; i += 2) {
            const Board then = played(b, first_of(line, i + 1));
            const Square to = line[i].to();
            if (!(target & square_bb(to)) || !(kinds & kind_bit(type_of(then.piece_on(to)))) || type_of(then.piece_on(to)) == KING || exchange(then, to, them) >= A_PAWN) continue;
            if (line[i].is_capture() || (i + 1 < line.size() && line[i + 1].to() == to)) continue;  // it only takes something, or is traded at once
            steps({line[i]}, Move());
            return {to, then};
        }
        return {NO_SQUARE, b};
    }
    // " No pawn can chase it away from there."
    std::string stays(const Board& now, Square to) const { return never_guarded(now, them) & square_bb(to) ? " On " + square_to_string(to) + " no pawn can ever chase it away." : ""; }
    // " From there it attacks the pawns on b7 and f7."
    std::string from_there(const Board& now, Square to) {
        const Bitboard hits = reach(now, to), foes = hits & now.pieces(them) & ~now.pieces(KING);
        const Bitboard near = hits & piece_attacks(make_piece(them, KING), now.king_square(them), 0) & ~now.pieces(us);
        out.gainSquares |= square_bb(to) | (foes ? foes : near);
        if (foes && count_of(foes) <= 3) return " There it attacks " + whats_on(now, foes) + ".";
        if (near) return " There it covers " + squares_text(near) + ", right next to the king.";
        return "";
    }
    // The board when one of our pieces gets to this square in the line. If none
    // does, as it is now.
    Board when(Square to) const {
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) if (line[i].to() == to) return played(b, first_of(line, i + 1));
        return b;
    }
    // The same for a rook or the queen that goes to a file and isn't taken there
    // at once (`last`: the last one that does).
    Board arrives(int f, PieceType piece, bool last) const {
        Board found = b;
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) {
            if (file_of(line[i].to()) != f || file_of(line[i].from()) == f) continue;
            const Board then = played(b, first_of(line, i + 1));
            if (type_of(then.piece_on(line[i].to())) != piece || (i + 1 < line.size() && line[i + 1].to() == line[i].to())) continue;
            found = then;
            if (!last) break;
        }
        return found;
    }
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
    // The same if something covers it: who, and what to do about that.
    // `two`: the plan brings two pieces already.
    std::string guarded_entry(const Board& now, int f, bool two) {
        for (const int r : {6, 5}) {
            const Square in = Square(f + 8 * (us == WHITE ? r : 7 - r));
            const Bitboard by = now.attackers_to(in) & now.pieces(them);
            if (now.piece_on(in) != NO_PIECE || !by || (by & now.pieces(PAWN)) || count_of(by) > 2) continue;
            const bool more = !two && count_of(now.pieces(us, ROOK) | now.pieces(us, QUEEN)) > 1;
            out.gainSquares = square_bb(in) | by;
            // (One that stands on the file itself is what your rook is up against.)
            if (!(by & ~(file_bb(f) & (now.pieces(ROOK) | now.pieces(QUEEN)))) && count_of(by) == 1) return "The way in is " + square_to_string(in) + ", and only " + whats_on(now, by) + " covers it: once that one is traded, the file is yours.";
            return "The way in is " + square_to_string(in) + ", but " + whats_on(now, by) + (count_of(by) > 1 ? " cover" : " covers") + " it. So " + (more ? "bring a second heavy piece to the file, or trade off what covers it." : "what covers it has to be traded off or chased away first.");
        }
        return "";
    }
    // Where a rook on this file can go in.
    std::string entry(const Board& now, int f) {
        for (const int r : {6, 5}) {
            const Square in = Square(f + 8 * (us == WHITE ? r : 7 - r));
            if (now.piece_on(in) != NO_PIECE || (now.attackers_to(in) & now.pieces(them))) continue;
            // (The way there has to be free: no pawns are on the file, but a piece may be.)
            const Square start = Square(f + 8 * (us == WHITE ? 0 : 7));
            if (between_bb(start, in) & now.occupied() & ~now.pieces(us)) continue;
            const Bitboard pawns = piece_attacks(make_piece(us, ROOK), in, now.occupied()) & now.pieces(them, PAWN) & (RANK_1_BB << (8 * rank_of(in)));
            out.gainSquares = square_bb(in) | pawns;
            return "The way in is " + square_to_string(in) + ": nothing covers it" + (pawns ? ", and from there the rook attacks " + whats_on(now, pawns) + " from the side" : "") + ".";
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

bool only_saves(const Board& start, const std::vector<Move>& line, std::size_t i) {
    const Color them = opposite(start.side_to_move());
    const Board now = played(start, first_of(line, i));
    if (now.in_check()) return true;
    const Square s = line[i].from();
    if (exchange(now, s, them) < A_PAWN) return false;
    if (i == 0) return true;
    // (It was attacked before, and could stay? Then it's their last move that changed that.)
    const Board before = played(start, first_of(line, i - 1));
    return before.piece_on(s) != now.piece_on(s) || exchange(before, s, them) < A_PAWN;
}

std::optional<GoesPast> goes_past(const Board& after, Square pawn) {
    const Color them = after.side_to_move(), us = opposite(them);
    if (after.piece_on(pawn) != make_piece(them, PAWN) || relative_rank(them, pawn) >= 6) return std::nullopt;
    const Move past(pawn, Square(int(pawn) + (them == WHITE ? 8 : -8)));
    if (!is_legal(after, past)) return std::nullopt;
    return GoesPast{past, exchange(played(after, {past}), past.to(), us) >= A_PAWN};
}

PlanWhy why_king(const Board& b, const std::vector<Move>& line) {
    Explaining e(b, line);
    std::vector<Move> own;
    for (std::size_t i = 0; i < line.size() && i <= 6; i += 2) own.push_back(line[i]);
    e.king(own, "");
    return e.out.steps.size() < 2 ? PlanWhy{} : e.out;
}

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
    const auto to_file = [&](int f) {
        for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) {
            const Board now = played(b, first_of(line, i));
            const PieceType piece = type_of(now.piece_on(line[i].from()));
            if ((piece == ROOK || piece == QUEEN) && file_of(line[i].to()) == f && file_of(line[i].from()) != f &&
                std::none_of(planned.begin(), planned.end(), [&](Move m) { return m.from() == line[i].from() && m.to() == line[i].to(); })) planned.push_back(line[i]);
        }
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
                    // (In the line it may be the queen that goes there first.)
                    for (std::size_t i = 0; i < line.size() && i <= 10; i += 2) {
                        const PieceType moves = type_of(played(b, first_of(line, i)).piece_on(line[i].from()));
                        if ((moves != ROOK && moves != QUEEN) || file_of(line[i].to()) != file_of(lsb(t.target)) || file_of(line[i].from()) == file_of(line[i].to())) continue;
                        piece = moves;
                        break;
                    }
                    e.file(file_of(lsb(t.target)), false, piece);
                    to_file(file_of(lsb(t.target)));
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
            case Theme::DEVELOP: e.develop(planned); if (e.out.goal.empty()) return {}; break;
            case Theme::PIECE: if (first && t.target) { e.improve(lsb(t.target), first->moves.empty() ? NO_SQUARE : first->moves.back().to()); if (e.out.goal.empty()) return {}; } break;
            case Theme::PASSED: {
                const Square s = !t.target ? NO_SQUARE : Square(us == WHITE ? int(lsb(t.target)) - 8 : 63 - std::countl_zero(t.target) + 8);
                if (s != NO_SQUARE && (b.pieces(us, PAWN) & square_bb(s))) e.passed(s);
                break;
            }
            case Theme::BLOCKADE: if (const Bitboard p = pawns_there(t.target)) e.blockade(lsb(p)); break;
            case Theme::KING: e.king(planned, t.because); if (e.out.goal.empty()) return {}; break;
            case Theme::TRADES: e.out.why = "You're ahead in material."; e.out.gain = "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts."; e.trade(false); break;
            case Theme::SPACE: {
                // Is one of them through already? Then it's about that one.
                Bitboard free = 0;
                for (Bitboard p = t.target & b.pieces(us, PAWN); p;) if (const Square s = pop_lsb(p); is_passed(b, us, s)) free |= square_bb(s);
                if (free && relative_rank(us, us == WHITE ? Square(63 - std::countl_zero(free)) : lsb(free)) >= 3) e.passed(us == WHITE ? Square(63 - std::countl_zero(free)) : lsb(free));
                else e.space(t.target, t.because);
                break;
            }
            // (With their queen on the board it isn't safe out there: then there's no such plan.)
            case Theme::KING_WALK: if (b.pieces(them, QUEEN)) return {}; e.walk(); if (e.out.goal.empty()) return {}; break;
            case Theme::BISHOPS: e.out.why = "You have both bishops, and " + they + " doesn't."; e.out.gain = "Each pawn that is traded opens a diagonal. Two bishops cover squares of both colors, and " + they + " can only answer on one."; e.out.whySquares = b.pieces(us, BISHOP); break;
            case Theme::GOOD_KNIGHT: e.good_knight(t.target); if (e.out.why.empty()) e.out.why = with_dot(t.because); break;
            case Theme::COLOR:
                e.color(t.target, t.because);
                if (e.out.gain.empty()) e.out.gain = "Your pieces can settle there, and " + they + " has nothing of that color to chase them away with.";
                break;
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
            case IdeaKind::OPEN_FILE: if (!last.is_null()) e.file(file_of(last.to()), story.title.rfind("Double", 0) == 0, piece == QUEEN ? QUEEN : ROOK), to_file(file_of(last.to())); break;
            case IdeaKind::CASTLE: e.castle(); break;
            case IdeaKind::DEVELOP: e.develop(planned); if (e.out.goal.empty()) return {}; break;
            case IdeaKind::ATTACK_KING: case IdeaKind::PAWN_STORM: e.king(planned, story.because.text); if (e.out.goal.empty()) return {}; break;
            case IdeaKind::SEVENTH_RANK: if (!last.is_null()) e.seventh(last.to()); break;
            case IdeaKind::OUTPOST: case IdeaKind::WEAK_SQUARE: if (!last.is_null() && piece != PAWN && (never_guarded(b, them) & square_bb(last.to()))) e.square(last.to(), piece); break;
            case IdeaKind::KNIGHT_CENTER: if (!last.is_null()) e.middle(last.to()); break;
            case IdeaKind::TARGET_PAWN: if (const Bitboard p = pawns_there(i.about)) e.weak(lsb(p)); break;
            case IdeaKind::IMPROVE_PIECE: case IdeaKind::DIAGONAL: if (!last.is_null() && piece != PAWN) { e.improve(from, last.to()); if (e.out.goal.empty()) return {}; } break;
            case IdeaKind::PUSH_PASSED: if (from != NO_SQUARE && piece == PAWN && is_passed(b, us, from)) e.passed(from); break;
            case IdeaKind::TRADE_PIECES: e.out.goal = "Trade pieces."; e.out.why = "You're ahead in material."; e.out.gain = "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts."; e.trade(false); break;
            case IdeaKind::TRADE_QUEENS: {
                const Square q = b.pieces(us, QUEEN) ? lsb(b.pieces(us, QUEEN)) : NO_SQUARE, x = b.pieces(them, QUEEN) ? lsb(b.pieces(them, QUEEN)) : NO_SQUARE;
                if (q == NO_SQUARE || x == NO_SQUARE) break;
                const auto material = [&](Color c) { int n = 0; for (Bitboard p = b.pieces(c) & ~b.pieces(KING); p;) n += value_of(b, pop_lsb(p)); return n; };
                const int mine = count_of(reach(b, q) & ~b.pieces(us)), other = count_of(reach(b, x) & ~b.pieces(them));
                e.out.goal = "Trade queens.";
                e.trade(true);
                if (const KingView v = king_view(b, us); v.weight >= KingView::ENOUGH) {
                    const std::string rest = e.left_after_queens();
                    e.out.why = (v.cover.empty() ? v.name() + " is easy to attack." : v.name() + ": " + v.cover + ".") + " The queen is the piece that makes the most of that.";
                    e.out.gain = rest.empty() ? "Without her, " + they + "'s attack loses most of its strength." : "Without her, " + they + " has " + rest + " left to attack with.";
                    e.out.whySquares = v.squares;
                }
                else if (material(us) >= material(them) + 200) {
                    const std::string rest = e.left_after_queens();
                    e.out.why = "You're ahead in material, and the queen is the piece that could still make trouble for you.";
                    e.out.gain = rest.empty() ? "The fewer pieces " + they + " has left, the harder it is to fight back, and the more your extra material counts." : "Without her, " + they + " has " + rest + " left to fight back with.";
                }
                else if (other >= mine + 4) e.out.why = they + "'s queen does more than yours: she reaches " + std::to_string(other) + " squares, yours " + std::to_string(mine) + ".", e.out.gain = "You give your less active queen for a better one.", e.out.whySquares = square_bb(q) | square_bb(x);
                else e.queens_off();
                // (That trades queens is no reason by itself.)
                if (e.out.why.empty() && e.out.gain.empty()) return {};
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
    // How it comes about.
    const bool target = story.about == PlanStory::TARGET;
    const Theme::Kind theme = target ? plan.themes[0].kind : Theme::BREAK;
    const IdeaKind kind = !target && plan.purpose >= 0 ? plan.ideas[plan.purpose].kind : IdeaKind::COUNT;
    const auto keep = [&](const BuildUp& u) { e.out.build = u.steps, e.out.buildSquares = u.squares, e.out.buildMoves = u.moves, e.out.wait = u.wait, e.out.waitSquares = u.waitSquares; };
    const Bitboard pawn = target && theme == Theme::PAWN ? pawns_there(plan.themes[0].target) : kind == IdeaKind::TARGET_PAWN ? pawns_there(plan.ideas[plan.purpose].about) : 0;
    if (pawn) {
        const BuildUp u = pressure_on(b, line, lsb(pawn));
        // (It says more than "that does it", and than what is true for any weak pawn.)
        if (!u.steps.empty()) e.out.how = u.steps + (u.count.empty() ? "" : " " + u.count), e.out.steps = u.moves, e.out.whySquares |= u.squares;
        if (!u.count.empty()) e.out.gain.clear();
    }
    // (Getting the pieces out says by itself what each move is for, and so does the king.)
    else if (!e.out.steps.empty() && (target ? theme == Theme::BREAK || theme == Theme::FILE || theme == Theme::SQUARE || theme == Theme::PIECE || theme == Theme::PASSED || theme == Theme::SPACE || theme == Theme::COLOR || theme == Theme::GOOD_KNIGHT
                                             : kind == IdeaKind::PAWN_BREAK || kind == IdeaKind::OPEN_FILE || kind == IdeaKind::SEVENTH_RANK || kind == IdeaKind::OUTPOST || kind == IdeaKind::WEAK_SQUARE || kind == IdeaKind::KNIGHT_CENTER || kind == IdeaKind::IMPROVE_PIECE || kind == IdeaKind::DIAGONAL || kind == IdeaKind::PUSH_PASSED)) {
        // What it's about is the last of its moves.
        const std::size_t goal = std::size_t(std::find(line.begin(), line.end(), e.out.steps.back()) - line.begin());
        keep(build_up(b, line, goal));
    }
    if (e.out.how.empty()) e.out.how = e.late;
    return e.out;
}
