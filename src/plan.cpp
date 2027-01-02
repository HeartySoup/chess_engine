#include "plan.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "reasons.h"
#include "review.h"
#include "search.h"
#include "squares.h"

namespace {

// The 32 squares of the same color as s.
constexpr Bitboard square_color(Square s) {
    constexpr Bitboard DARK = 0xAA55AA55AA55AA55ULL;  // a1 is dark
    return DARK >> s & 1 ? DARK : ~DARK;
}

constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};  // by PieceType, as in explain.cpp

Bitboard attacks_from(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    switch (type_of(p)) {
        case PAWN: return pawn_attacks(color_of(p), s);
        case KNIGHT: return knight_attacks(s);
        case BISHOP: return bishop_attacks(s, b.occupied());
        case ROOK: return rook_attacks(s, b.occupied());
        case QUEEN: return queen_attacks(s, b.occupied());
        default: return king_attacks(s);
    }
}
// Squares it can go to without a pawn taking it.
int room(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return std::popcount(attacks_from(b, s) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c)));
}

Bitboard king_zone(const Board& b, Color c) { return king_attacks(b.king_square(c)) | square_bb(b.king_square(c)); }

int material(const Board& b, Color side) {
    int sum = 0;
    for (int t = PAWN; t <= QUEEN; ++t)
        sum += VALUE[t] * (std::popcount(b.pieces(side, PieceType(t))) - std::popcount(b.pieces(opposite(side), PieceType(t))));
    return sum;
}

const char* piece_word(PieceType t) {
    static const char* const WORDS[] = {"pawn", "knight", "bishop", "rook", "queen", "king"};
    return WORDS[t];
}
std::string file_name(int f) { return std::string(1, char('a' + f)) + "-file"; }

// "a", "a and b", "a, b and c"
std::string listed(const std::vector<std::string>& parts) {
    std::string s;
    for (std::size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ") + parts[i];
    return s;
}
std::string squares_listed(Bitboard b) {
    std::vector<std::string> names;
    while (b) names.push_back(square_to_string(pop_lsb(b)));
    return listed(names);
}

// One of the side's pieces, followed through the line.
struct Journey {
    Square from, now;             // at the start; at the end (NO_SQUARE: taken, or promoted)
    PieceType type;
    std::vector<int> plies;       // its moves
    int taken = -1;               // the move that took it
};

}  // namespace

const char* idea_name(IdeaKind k) {
    static const char* const NAMES[IDEA_NB] = {
        "Castle", "Develop", "Open file", "Diagonal", "Seventh rank", "Outpost", "Weak square", "Invade", "Knight in the center", "Push the passed pawn", "Make a passed pawn",
        "Stop the passed pawn", "Weak pawn", "Weaken the pawns", "Make a weak square", "Protect a weak pawn", "Get rid of a weak pawn", "Trade the guard", "Attack the king", "Pawn storm", "Trade queens",
        "Trade pieces", "Pawn break", "Center", "Wing pawns", "Bishop pair", "Active king", "Improve a piece", "Win material",
    };
    return NAMES[int(k)];
}

bool same_idea(const Idea& a, const Idea& b) {
    return a.kind == b.kind && ((a.about & b.about) || (!a.about && !b.about));
}

bool is_quiet(const Board& b) {
    if (b.in_check()) return false;
    MoveList moves;
    generate_legal_moves(b, moves);
    for (Move m : moves) if (m.is_promotion() || (m.is_capture() && see_at_least(b, m, 1))) return false;
    return true;
}

std::vector<Move> to_quiet_end(const Board& start, std::vector<Move> line) {
    Board b = start;
    std::size_t quiet = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        b.make_move(line[i]);
        MoveList moves;
        generate_legal_moves(b, moves);
        if (is_quiet(b) || moves.size() == 0) quiet = i + 1;
    }
    if (quiet) line.resize(quiet);
    return line;
}

std::vector<Idea> find_ideas(const Board& start, const std::vector<Move>& line) {
    std::vector<Idea> ideas;
    if (line.empty()) return ideas;
    std::vector<Board> at = {start};  // at[i]: before line[i]
    for (Move m : line) {
        at.push_back(at.back());
        at.back().make_move(m);
    }
    const Board& end = at.back();
    const Color us = start.side_to_move(), them = opposite(us);
    const int phase = start.game_phase();

    // Follow each of our pieces through the line.
    std::vector<Journey> journeys;
    for (Bitboard b = start.pieces(us); b;) {
        const Square s = pop_lsb(b);
        journeys.push_back({s, s, type_of(start.piece_on(s)), {}, -1});
    }
    auto standing_on = [&](Square s) {
        return std::find_if(journeys.begin(), journeys.end(), [&](const Journey& j) { return j.now == s; });
    };
    for (int i = 0; i < int(line.size()); ++i) {
        const Move m = line[i];
        if (at[i].side_to_move() == us) {
            const auto j = standing_on(m.from());
            if (j == journeys.end()) continue;  // a piece that a pawn promoted to
            j->plies.push_back(i);
            j->now = m.is_promotion() ? NO_SQUARE : m.to();
            if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
                const bool king = m.flag() == KING_CASTLE;
                const auto rook = standing_on(Square(king ? m.from() + 3 : m.from() - 4));
                if (rook != journeys.end()) rook->now = Square(king ? m.from() + 1 : m.from() - 1);
            }
        } else if (m.is_capture()) {
            const Square taken = m.flag() == EP_CAPTURE ? Square(us == WHITE ? m.to() + 8 : m.to() - 8) : m.to();
            const auto j = standing_on(taken);
            if (j != journeys.end()) { j->now = NO_SQUARE; j->taken = i; }
        }
    }

    // How long a piece stays, after its move number n, on squares where `there`
    // holds: does it last? To the end, or at least two moves by each side;
    // being traded there counts too, as the piece has done its work.
    auto lasts = [&](const Journey& j, std::size_t n, Bitboard there) {
        int until = int(line.size());
        for (std::size_t m = n + 1; m < j.plies.size(); ++m)
            if (!(square_bb(line[j.plies[m]].to()) & there)) { until = j.plies[m]; break; }
        if (j.taken >= 0 && j.taken < until) return j.taken >= j.plies[n] + 3;
        return until == int(line.size()) || until >= j.plies[n] + 4;
    };

    auto san = [&](int ply) { return line_to_san(at[ply], {line[ply]}); };
    auto sans = [&](const std::vector<int>& plies) {
        std::vector<std::string> parts;
        for (int p : plies) parts.push_back(san(p));
        return listed(parts);
    };
    auto add = [&](IdeaKind kind, Bitboard about, Bitboard squares, std::vector<int> plies, const std::string& text) {
        std::sort(plies.begin(), plies.end());
        plies.erase(std::unique(plies.begin(), plies.end()), plies.end());
        Idea idea;
        idea.kind = kind;
        idea.about = about;
        idea.squares = squares;
        idea.goal = text;
        if (!plies.empty()) idea.how = sans(plies);
        idea.text = text + (plies.empty() ? "" : ": " + idea.how) + ".";
        for (int p : plies) {
            idea.moves.push_back(line[p]);
            for (const Journey& j : journeys)
                if (std::find(j.plies.begin(), j.plies.end(), p) != j.plies.end()) idea.actors |= square_bb(j.from);
        }
        ideas.push_back(std::move(idea));
    };

    // --- The king and the pieces ---
    for (int i = 0; i < int(line.size()); ++i)
        if (at[i].side_to_move() == us && (line[i].flag() == KING_CASTLE || line[i].flag() == QUEEN_CASTLE))
            add(IdeaKind::CASTLE, 0, square_bb(line[i].to()), {i}, "Bring the king to safety by castling");

    // The opening: most pieces are still there.
    if (phase >= 20) {
        const Bitboard home = us == WHITE ? RANK_1_BB : RANK_8_BB;
        Bitboard from = 0, to = 0;
        std::vector<int> plies;
        for (const Journey& j : journeys)
            if ((j.type == KNIGHT || j.type == BISHOP) && (square_bb(j.from) & home) && !j.plies.empty()) {
                from |= square_bb(j.from);
                to |= square_bb(line[j.plies[0]].to());
                plies.push_back(j.plies[0]);
            }
        if (from) add(IdeaKind::DEVELOP, from, to, plies, std::string("Get your ") + (std::popcount(from) > 1 ? "pieces" : "last pieces") + " into the game");
    }

    // Weak squares of the opponent's: the holes in its camp, and the square in
    // front of a weak pawn.
    auto weak_squares = [&](const Board& b) {
        const Bitboard pawns = weak_pawns(b, them);
        return holes(b, them) | (never_guarded(b, them) & (them == WHITE ? shift(pawns, NORTH) : shift(pawns, SOUTH)));
    };
    std::vector<bool> told(journeys.size());  // this piece's moves already have a reason
    for (std::size_t k = 0; k < journeys.size(); ++k) {
        const Journey& j = journeys[k];
        // Each idea about this piece once, at its first move that does it.
        bool onFile = false, onRank = false, onOutpost = false, onHole = false, inCamp = false, onDiagonal = false, inCenter = false;
        for (std::size_t n = 0; n < j.plies.size(); ++n) {
            const int ply = j.plies[n];
            const Board& before = at[ply];
            const Board& after = at[ply + 1];
            const Square from = line[ply].from(), s = line[ply].to();
            if (j.type == PAWN) break;
            const bool heavy = j.type == ROOK || j.type == QUEEN;
            const Bitboard file = file_bb(file_of(s)), rank = RANK_1_BB << (8 * rank_of(s));

            // Into their camp, on its third rank or its first (the second has
            // an idea of its own), and staying in there.
            const Bitboard camp = ahead_of(us, Square(us == WHITE ? 32 : 24));
            if (heavy && !inCamp && !onRank && relative_rank(us, s) >= 5 && relative_rank(us, s) != 6 && !(square_bb(j.from) & camp)
                && !(line[ply].is_capture() && type_of(before.piece_on(s)) != PAWN) && lasts(j, n, camp)) {
                add(IdeaKind::INVADE, square_bb(j.from), square_bb(s), std::vector<int>(j.plies.begin(), j.plies.begin() + n + 1),
                    std::string("Get the ") + piece_word(j.type) + " into " + (them == WHITE ? "White" : "Black") + "'s camp, to " + square_to_string(s));
                inCamp = told[k] = true;
            }
            if (heavy && !onFile && !(inCamp && j.type == QUEEN) && file_of(from) != file_of(s) && !(after.pieces(us, PAWN) & file) && lasts(j, n, file)) {
                const Bitboard theirs = after.pieces(them, PAWN) & file;
                const Bitboard there = (before.pieces(us, ROOK) | before.pieces(us, QUEEN)) & file;
                // A queen passes over many files; it counts on one that is
                // open all the way, or behind a rook.
                if (j.type == ROOK || there || !theirs) {
                    const std::string which = std::string(theirs ? "half-open " : "open ") + file_name(file_of(s));
                    add(IdeaKind::OPEN_FILE, file, file, {ply},
                        (there ? "Double up on the " + which : std::string("Put ") + (j.type == ROOK ? "a rook" : "the queen") + " on the " + which)
                            + (theirs ? ", against the pawn on " + squares_listed(theirs) : ""));
                    onFile = told[k] = true;
                }
            }
            if (heavy && !onRank && relative_rank(us, s) == 6 && relative_rank(us, from) != 6 && lasts(j, n, rank)) {
                // Only worth something with a king to cut off, or pawns to take.
                if ((after.pieces(them, PAWN) & rank) || relative_rank(us, after.king_square(them)) == 7) {
                    add(IdeaKind::SEVENTH_RANK, rank, rank, {ply},
                        std::string("Get the ") + piece_word(j.type) + " to the " + (us == WHITE ? "seventh" : "second") + " rank, behind the pawns");
                    onRank = told[k] = true;
                }
            }
            // Taking a piece is a reason of its own, wherever that happens.
            const bool takesPiece = line[ply].is_capture() && type_of(before.piece_on(s)) != PAWN && line[ply].flag() != EP_CAPTURE;
            const Bitboard here = square_bb(s);
            const std::vector<int> way(j.plies.begin(), j.plies.begin() + n + 1);  // how it got there
            const Bitboard middle = (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5))
                & (us == WHITE ? RANK_4_BB | RANK_5_BB | RANK_6_BB : RANK_5_BB | RANK_4_BB | RANK_3_BB);
            if ((j.type == KNIGHT || j.type == BISHOP) && !onOutpost && is_outpost(after, us, s) && !is_outpost(before, us, from) && lasts(j, n, here)) {
                add(IdeaKind::OUTPOST, here, here, way,
                    std::string("Put the ") + piece_word(j.type) + " on " + square_to_string(s) + ", where no pawn can chase it away");
                onOutpost = told[k] = true;
            } else if (!onOutpost && !onHole && !onFile && !onRank && !inCamp && j.type != KING && !takesPiece && (weak_squares(after) & here)
                       && !(weak_squares(before) & square_bb(from)) && lasts(j, n, here)) {
                // In front of a weak pawn it also stops the pawn.
                const Square front = Square(us == WHITE ? s + 8 : s - 8);
                const bool blocks = weak_pawns(after, them) & square_bb(front);
                add(IdeaKind::WEAK_SQUARE, here, blocks ? here | square_bb(front) : here, way,
                    std::string("Settle the ") + piece_word(j.type) + " on " + square_to_string(s)
                        + (blocks ? ", in front of the weak pawn on " + square_to_string(front) : ", a weak square that no pawn can ever guard"));
                onHole = told[k] = true;
            } else if (j.type == KNIGHT && !inCenter && !onHole && !onOutpost && (here & middle) && !(square_bb(j.from) & middle)
                       && !(pawn_attacks_of(after, them) & here) && lasts(j, n, middle)) {
                add(IdeaKind::KNIGHT_CENTER, square_bb(j.from), here, way, "Bring the knight to the center, to " + square_to_string(s));
                inCenter = told[k] = true;
            }
            const bool developed = phase >= 20 && relative_rank(us, j.from) == 0;  // told as such already
            if (j.type == BISHOP && !onDiagonal && !onOutpost && !onHole && !developed && lasts(j, n, bishop_attacks(s, 0) | here)) {
                const int was = room(start, j.from), is = room(after, s);
                if (is >= was + 3) {
                    add(IdeaKind::DIAGONAL, square_bb(j.from), here | (attacks_from(after, s) & ~after.pieces(us)), way,
                        "Give the bishop on " + square_to_string(j.from) + " an open diagonal (" + std::to_string(was) + (was == 1 ? " square" : " squares")
                            + " to go to now, " + std::to_string(is) + " then)");
                    onDiagonal = told[k] = true;
                }
            }
        }
    }

    // --- Pawns ---
    const Bitboard passedBefore = passed_pawns(start, us), passedAfter = passed_pawns(end, us);
    for (const Journey& j : journeys) {
        if (j.type != PAWN || j.plies.empty()) continue;
        const bool was = passedBefore & square_bb(j.from);
        if (was)
            add(IdeaKind::PUSH_PASSED, square_bb(j.from), square_bb(j.from) | (file_bb(file_of(j.from)) & ahead_of(us, j.from)), j.plies,
                "Push the passed pawn on " + square_to_string(j.from));
    }
    for (const Journey& j : journeys)
        if (j.type == PAWN && j.now != NO_SQUARE && !(passedBefore & square_bb(j.from)) && (passedAfter & square_bb(j.now)))
            add(IdeaKind::MAKE_PASSED, file_bb(file_of(j.now)), square_bb(j.now), j.plies,
                "Get a passed pawn on the " + file_name(file_of(j.now)));

    for (Bitboard b = passed_pawns(start, them); b;) {
        const Square p = pop_lsb(b);
        // Where it stands at the end, if it's still there.
        const Bitboard still = end.pieces(them, PAWN) & file_bb(file_of(p)) & (ahead_of(them, p) | square_bb(p));
        if (!still || !is_passed(end, them, lsb(still))) continue;
        const Square stop = Square(them == WHITE ? lsb(still) + 8 : lsb(still) - 8);
        for (std::size_t k = 0; k < journeys.size(); ++k)
            if (journeys[k].now == stop && !journeys[k].plies.empty() && journeys[k].type != PAWN) {
                add(IdeaKind::STOP_PASSED, file_bb(file_of(p)), square_bb(stop) | square_bb(p), {journeys[k].plies.back()},
                    std::string("Block the passed pawn on ") + square_to_string(p) + " with the " + piece_word(journeys[k].type));
                told[k] = true;
            }
    }

    // Weak pawns: taken, or attacked by more pieces than before.
    for (Bitboard b = weak_pawns(start, them); b;) {
        const Square p = pop_lsb(b);
        std::vector<int> plies;
        bool taken = false;
        for (int i = 0; i < int(line.size()) && !taken; ++i) {
            if (at[i].side_to_move() == us && line[i].is_capture() && line[i].to() == p && line[i].flag() != EP_CAPTURE
                && at[i].piece_on(p) == make_piece(them, PAWN)) {
                plies = {i};
                taken = true;
            }
        }
        const std::string why = is_isolated(start, them, p) ? "no pawn can protect it" : "it's backward";
        if (taken) {
            add(IdeaKind::TARGET_PAWN, square_bb(p), square_bb(p), plies, "Win the weak pawn on " + square_to_string(p) + " (" + why + ")");
            continue;
        }
        if (end.piece_on(p) != make_piece(them, PAWN)) continue;
        const Bitboard before = start.attackers_to(p) & start.pieces(us), after = end.attackers_to(p) & end.pieces(us);
        if (std::popcount(after) <= std::popcount(before)) continue;
        for (std::size_t k = 0; k < journeys.size(); ++k)
            if (journeys[k].now != NO_SQUARE && !journeys[k].plies.empty() && (after & square_bb(journeys[k].now)) && !(before & square_bb(journeys[k].from))) {
                plies.push_back(journeys[k].plies.back());
                told[k] = true;
            }
        if (!plies.empty())
            add(IdeaKind::TARGET_PAWN, square_bb(p), square_bb(p), plies, "Go after the weak pawn on " + square_to_string(p) + " (" + why + ")");
    }

    // New weaknesses. A pawn that was there before and wasn't weak, or that
    // took its way there.
    const Bitboard newWeak = weak_pawns(end, them) & ~weak_pawns(start, them);
    if (std::popcount(weak_pawns(end, them)) > std::popcount(weak_pawns(start, them)))
        add(IdeaKind::WEAKEN_PAWNS, newWeak, newWeak, {},
            "Leave " + std::string(them == WHITE ? "White" : "Black") + " with " + (std::popcount(newWeak) > 1 ? "weak pawns" : "a weak pawn") + " on " + squares_listed(newWeak));

    // New holes, in the center, that are the side's to use: a knight or bishop
    // looks at the square or is there already, and more of its pieces than
    // the opponent's do. (Pawns move all the time and leave holes behind;
    // one that nobody can use isn't worth a word.)
    if (phase >= 8) {
        const Bitboard center = file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5);
        const Bitboard minors = end.pieces(us, KNIGHT) | end.pieces(us, BISHOP);
        Bitboard made = 0;
        for (Bitboard b = holes(end, them) & ~never_guarded(start, them) & center; b;) {
            const Square s = pop_lsb(b);
            const Bitboard near = end.attackers_to(s) & ~end.pieces(them, KING);
            const bool there = minors & square_bb(s);
            if (there || ((near & minors) && std::popcount(near & end.pieces(us)) > std::popcount(near & end.pieces(them)))) made |= square_bb(s);
        }
        if (made)
            add(IdeaKind::MAKE_HOLE, made, made, {},
                "Leave " + std::string(them == WHITE ? "White" : "Black") + " with " + (std::popcount(made) > 1 ? "weak squares" : "a weak square") + " on " + squares_listed(made)
                    + ", for your pieces to use");
    }

    // The side's own weak pawns: look after them, or get rid of them.
    for (Bitboard b = weak_pawns(start, us); b;) {
        const Square p = pop_lsb(b);
        const std::string why = is_isolated(start, us, p) ? "no pawn can protect it" : "it's backward";
        const auto j = std::find_if(journeys.begin(), journeys.end(), [&](const Journey& x) { return x.from == p; });
        if (!j->plies.empty()) {
            // It moved, and it's gone (for something) or not weak any more.
            // Taking back a piece with it is no plan.
            if (std::any_of(j->plies.begin(), j->plies.end(), [&](int i) {
                    return line[i].is_capture() && line[i].flag() != EP_CAPTURE && type_of(at[i].piece_on(line[i].to())) != PAWN; })) continue;
            const bool gone = j->now == NO_SQUARE, fine = !gone && !(weak_pawns(end, us) & square_bb(j->now));
            if (fine || (gone && material(end, us) >= material(start, us)))
                add(IdeaKind::FIX_PAWN, square_bb(p), square_bb(p) | square_bb(line[j->plies.back()].to()), j->plies,
                    "Get rid of your weak pawn on " + square_to_string(p) + " (" + why + ")" + (gone ? ", by trading it" : ""));
            continue;
        }
        if (j->now == NO_SQUARE) continue;
        // More pieces protect it than before, and it needs that.
        const Bitboard before = start.attackers_to(p) & start.pieces(us), after = end.attackers_to(p) & end.pieces(us);
        if (std::popcount(after) <= std::popcount(before) || !(end.attackers_to(p) & end.pieces(them))) continue;
        std::vector<int> plies;
        for (const Journey& x : journeys)
            if (x.now != NO_SQUARE && !x.plies.empty() && (after & square_bb(x.now)) && !(before & square_bb(x.from))) plies.push_back(x.plies.back());
        if (!plies.empty()) add(IdeaKind::GUARD_PAWN, square_bb(p), square_bb(p), plies, "Protect your weak pawn on " + square_to_string(p) + " (" + why + ")");
    }

    // The bishop that guards the holes: without it, one color is weak. A
    // knight or bishop goes for it (not just taking back), and is traded.
    for (int i = 0; i < int(line.size()) && phase >= 8; ++i) {
        const Move m = line[i];
        if (at[i].side_to_move() != us || !m.is_capture() || type_of(at[i].piece_on(m.to())) != BISHOP) continue;
        const PieceType with = type_of(at[i].piece_on(m.from()));
        if ((with != KNIGHT && with != BISHOP) || (i > 0 && line[i - 1].is_capture() && line[i - 1].to() == m.to())) continue;
        const Bitboard color = square_color(m.to());
        const Bitboard weak = holes(at[i], them) & color & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5));
        const int won = material(end, us) - material(start, us);
        if (at[i].pieces(them, BISHOP) & color & ~square_bb(m.to())) continue;  // there's another one
        if (std::popcount(weak) < 2 || std::abs(won) >= 200) continue;
        add(IdeaKind::TRADE_GUARD, color, weak, {i},
            std::string("Trade off the bishop that guards the ") + (color & 1 ? "dark" : "light") + " squares: " + squares_listed(weak) + " are weak");
    }

    for (int i = 0; i < int(line.size()); ++i) {
        const Move m = line[i];
        if (at[i].side_to_move() != us || type_of(at[i].piece_on(m.from())) != PAWN || m.is_capture() || m.is_promotion()) continue;
        const Bitboard hit = pawn_attacks(us, m.to()) & at[i].pieces(them, PAWN);
        if (hit)
            add(IdeaKind::PAWN_BREAK, file_bb(file_of(m.to())), square_bb(m.to()) | hit, {i},
                "Challenge the pawn" + std::string(std::popcount(hit) > 1 ? "s" : "") + " on " + squares_listed(hit) + " with the " + file_name(file_of(m.to())).substr(0, 1) + "-pawn");
    }

    // Pawns that take space, if nothing above says why they moved.
    for (const bool center : {true, false})
        for (const int first : {0, 5}) {  // the queenside's three files, or the kingside's
            if (center && first) continue;
            std::vector<int> plies;
            Bitboard squares = 0, files = 0;
            bool far = false;  // one of them crossed the middle of the board
            for (const Journey& j : journeys) {
                const int f = file_of(j.from);
                if (j.type != PAWN || j.plies.empty() || j.now == NO_SQUARE || (passedBefore & square_bb(j.from))) continue;
                if (center ? f != 3 && f != 4 : f < first || f > first + 2) continue;
                const bool breaks = std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) {
                    return i.kind == IdeaKind::PAWN_BREAK && std::any_of(i.moves.begin(), i.moves.end(), [&](Move m) {
                        return std::any_of(j.plies.begin(), j.plies.end(), [&](int p) { return line[p] == m; }); });
                });
                if (breaks || relative_rank(us, j.now) < 3) continue;
                far = far || relative_rank(us, j.now) >= 4;
                plies.insert(plies.end(), j.plies.begin(), j.plies.end());
                squares |= square_bb(j.now);
                files |= file_bb(f);
            }
            if (plies.empty() || (!center && !far && plies.size() < 2)) continue;
            if (center) add(IdeaKind::CENTER, files, squares, plies, "Take space in the center");
            else add(IdeaKind::WING_PAWNS, file_bb(first) | file_bb(first + 1) | file_bb(first + 2), squares, plies,
                     std::string("Gain space on the ") + (first ? "kingside" : "queenside"));
        }

    // --- The enemy king ---
    if (phase >= 10) {
        const Square king = end.king_square(them);
        const Bitboard zoneBefore = king_zone(start, them), zoneAfter = king_zone(end, them);
        int before = 0, after = 0;
        std::vector<int> plies;
        for (Bitboard b = start.pieces(us) & ~start.pieces(us, PAWN) & ~start.pieces(us, KING); b;)
            if (attacks_from(start, pop_lsb(b)) & zoneBefore) ++before;
        for (Bitboard b = end.pieces(us) & ~end.pieces(us, PAWN) & ~end.pieces(us, KING); b;) {
            const Square s = pop_lsb(b);
            if (!(attacks_from(end, s) & zoneAfter)) continue;
            ++after;
            const auto j = standing_on(s);
            if (j != journeys.end() && !j->plies.empty() && !(attacks_from(start, j->from) & zoneBefore)) plies.push_back(j->plies.back());
        }
        if (after >= 2 && after > before && !plies.empty())
            add(IdeaKind::ATTACK_KING, zoneAfter, square_bb(king), plies, "Bring pieces towards the king on " + square_to_string(king));

        // Pawns on the king's side of the board, with our own king elsewhere.
        const Square ours = end.king_square(us);
        if (std::abs(file_of(ours) - file_of(king)) >= 3 && relative_rank(them, king) <= 1) {
            std::vector<int> run;
            Bitboard files = 0, squares = 0;
            for (const Journey& j : journeys)
                if (j.type == PAWN && !j.plies.empty() && std::abs(file_of(j.from) - file_of(king)) <= 1 && relative_rank(us, line[j.plies.back()].to()) >= 3) {
                    run.insert(run.end(), j.plies.begin(), j.plies.end());
                    files |= file_bb(file_of(j.from));
                    squares |= square_bb(line[j.plies.back()].to());
                }
            if (!run.empty()) add(IdeaKind::PAWN_STORM, files, squares, run, "Run your pawns at the king on " + square_to_string(king));
        }
    }

    // --- Trades ---
    const int gained = material(end, us) - material(start, us);
    const bool queensGone = start.pieces(us, QUEEN) && start.pieces(them, QUEEN) && !end.pieces(us, QUEEN) && !end.pieces(them, QUEEN);
    auto our_captures = [&](PieceType t) {
        std::vector<int> plies;
        for (int i = 0; i < int(line.size()); ++i)
            if (at[i].side_to_move() == us && line[i].is_capture() && line[i].flag() != EP_CAPTURE && type_of(at[i].piece_on(line[i].to())) == t) plies.push_back(i);
        return plies;
    };
    if (queensGone && std::abs(gained) < 200) add(IdeaKind::TRADE_QUEENS, 0, 0, our_captures(QUEEN), "Trade queens");
    if (material(start, us) >= 100 && std::abs(gained) < 200) {
        auto pieces = [](const Board& b, Color c) { return std::popcount(b.pieces(c) & ~b.pieces(c, PAWN) & ~b.pieces(c, QUEEN)); };
        if (pieces(start, us) > pieces(end, us) && pieces(start, them) > pieces(end, them)) {
            std::vector<int> plies;
            for (PieceType t : {KNIGHT, BISHOP, ROOK}) {
                const std::vector<int> found = our_captures(t);
                plies.insert(plies.end(), found.begin(), found.end());
            }
            add(IdeaKind::TRADE_PIECES, 0, 0, plies, "Trade pieces: you're ahead, and every trade makes that count for more");
        }
    }
    auto pair = [&](const Board& b) { return std::popcount(b.pieces(us, BISHOP)) >= 2 && std::popcount(b.pieces(them, BISHOP)) < 2; };
    if (pair(end) && !pair(start)) {
        const std::vector<int> plies = our_captures(BISHOP);
        if (!plies.empty()) add(IdeaKind::BISHOP_PAIR, 0, end.pieces(us, BISHOP), plies, "Take a bishop, so that only you have two");
    }
    if (gained >= 100) {
        std::vector<int> plies;
        Bitboard squares = 0;
        for (int i = 0; i < int(line.size()); ++i)
            if (at[i].side_to_move() == us && line[i].is_capture()) {
                plies.push_back(i);
                squares |= square_bb(line[i].to());
            }
        if (!plies.empty()) add(IdeaKind::WIN_MATERIAL, 0, squares, plies, "Win material");
    }

    // --- The endgame ---
    if (phase <= 8) {
        const auto king = std::find_if(journeys.begin(), journeys.end(), [](const Journey& j) { return j.type == KING; });
        auto from_center = [](Square s) {
            const int f = file_of(s), r = rank_of(s);
            return std::max(f < 4 ? 3 - f : f - 4, r < 4 ? 3 - r : r - 4);
        };
        if (king->plies.size() >= 2 && (from_center(king->now) < from_center(king->from) || relative_rank(us, king->now) > relative_rank(us, king->from) + 1))
            add(IdeaKind::ACTIVE_KING, 0, square_bb(king->now), king->plies, "Bring the king into the game, towards " + square_to_string(king->now));
    }

    // --- Pieces that got better, if nothing above says why they moved ---
    for (std::size_t k = 0; k < journeys.size(); ++k) {
        const Journey& j = journeys[k];
        if (told[k] || j.now == NO_SQUARE || j.plies.empty() || j.type == PAWN || j.type == BISHOP || j.type == KING || j.now == j.from) continue;
        const bool developed = phase >= 20 && j.type == KNIGHT && relative_rank(us, j.from) == 0;
        if (developed) continue;
        const int before = room(start, j.from), after = room(end, j.now);
        if (after >= before + 3)
            add(IdeaKind::IMPROVE_PIECE, square_bb(j.from), square_bb(j.from) | square_bb(j.now), j.plies,
                std::string("Find a better square for the ") + piece_word(j.type) + " on " + square_to_string(j.from) + " (" + std::to_string(before) + (before == 1 ? " square" : " squares") + " to go to now, " + std::to_string(after) + " then)");
    }
    return ideas;
}

namespace {
// "Put a rook on the open d-file: 15. Rd1 and 17... Rd2." -> "...: Rd1 and Rd2."
std::string without_numbers(const std::string& text) {
    const std::size_t colon = text.rfind(": ");
    if (colon == std::string::npos) return text;
    std::istringstream words(text.substr(colon + 2));
    std::string result = text.substr(0, colon + 1), word;
    while (words >> word)
        if (!(std::isdigit(static_cast<unsigned char>(word[0])) && word.back() == '.')) result += " " + word;
    return result;
}
}  // namespace

// How sure an idea is: a logistic regression on what the lines show, fitted
// by tools/plan_fit.py to 1,600 positions from real games, against the engine
// playing on from there with ten times the time per move. On positions left
// out of the fit, ideas it gave 70-80% were right 76% of the time, and so on
// down to those at 10% or less (9%).
namespace {
constexpr double SURE_BASE = -1.95;
constexpr double SURE_EXPECTED = 0.56;  // in the line the engine expects at first sight
constexpr double SURE_PLAYED = 2.51;    // the part of the best move's play-outs it is in: this counts most
constexpr double SURE_ALL = 0.42;       // in every one of these
constexpr double SURE_OTHERS = 0.89;    // the part of the other good moves' play-outs it is in
constexpr double SURE_PLY = -0.055;     // for each ply before its first move, up to 12: later is less sure
constexpr double SURE_KIND[IDEA_NB] = {
    -0.07, // castle
    0.75,  // develop
    -0.13, // open file
    -0.27, // diagonal
    -0.18, // seventh rank
    -0.21, // outpost
    -0.57, // weak square
    -0.47, // invade
    -0.51, // knight in the center
    0.13,  // push the passed pawn
    -0.1,  // make a passed pawn
    -0.18, // stop the passed pawn
    0.15,  // weak pawn
    0.03,  // weaken the pawns
    0.14,  // make a weak square
    -0.06, // protect a weak pawn
    0.01,  // get rid of a weak pawn
    -0.07, // trade the guard
    -0.2,  // attack the king
    -0.29, // pawn storm
    -0.01, // trade queens
    0.06,  // trade pieces
    -0.3,  // pawn break
    0.02,  // center
    -0.47, // wing pawns
    0.1,   // bishop pair
    0.11,  // active king
    -0.11, // improve a piece
    0.22,  // win material
};
}  // namespace

namespace {
// The same after the extra play-outs (PlanBuilder::PLAY_MORE), when no target
// was clear: fitted to 1,702 such positions by tools/theme_check --ideas.
// There, an idea of 0.7 or more was right in 79% (on positions left out of the
// fit); the likely idea that came first, after three play-outs, in 75%.
double sure_after_more(const Idea& idea) {
    constexpr double KIND[IDEA_NB] = {0.11, 0.31, -0.22, -0.28, 0.37, -0.01, -0.41, -0.21, -0.4, 0.18, -0.11, -0.26, -0.16, -0.01, 0.01, 0.34, 0.18, 0.19, -0.04, 0.11, -0.1, 0.17, -0.06, 0.02, -0.27, 0.15, 0.32, -0.19, 0.28};
    const double z = -1.65 + 2.54 * idea.inPlayed + 0.75 * idea.inOthers + 0.19 * idea.inExpected + 0.48 * (idea.inExpected && idea.inPlayed == 1)
        - 0.61 * idea.ply / 12 - 0.16 * (idea.ply == 0) + 0.32 * std::min(int(idea.because.size()), 3) / 3 - 0.64 * std::min(int(idea.moves.size()), 4) / 4 + KIND[int(idea.kind)];
    return 1 / (1 + std::exp(-z));
}

bool among(const std::vector<Idea>& ideas, const Idea& idea) {
    return std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return same_idea(i, idea); });
}
}  // namespace

const double IDEA_LIKELY = 0.6;
const double IDEA_POSSIBLE = 0.4;

std::vector<Idea> choose_ideas(const Board& start, const PlanLines& lines) {
    // The ideas in each line, in the order that decides whose words are used:
    // the line that is shown comes first.
    std::vector<std::vector<Idea>> played, others;
    std::vector<Idea> expected;
    auto ideas_in = [&](const std::vector<Move>& line) { return find_ideas(start, to_quiet_end(start, line)); };
    for (const auto& moves : lines.played) played.push_back(ideas_in(moves));
    if (!lines.expected.empty()) expected = ideas_in(lines.expected[0].moves);
    for (const auto& moves : lines.others) others.push_back(ideas_in(moves));

    std::vector<Idea> all;
    auto known = [](const std::vector<Idea>& ideas, const Idea& idea) {
        return std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return same_idea(i, idea); });
    };
    // In ideas that aren't in the line that is shown, the move numbers would
    // point at moves that aren't there.
    auto take = [&](const std::vector<Idea>& ideas, bool shown) {
        for (const Idea& idea : ideas) {
            if (known(all, idea)) continue;
            all.push_back(idea);
            if (shown) continue;
            all.back().text = without_numbers(idea.text);
            if (!idea.how.empty()) all.back().how = all.back().text.substr(idea.goal.size() + 2, all.back().text.size() - idea.goal.size() - 3);
        }
    };
    if (!played.empty()) take(played[0], true);
    take(expected, false);
    for (std::size_t i = 1; i < played.size(); ++i) take(played[i], false);
    for (const auto& ideas : others) take(ideas, false);

    for (Idea& idea : all) {
        auto part = [&](const std::vector<std::vector<Idea>>& in) {
            int count = 0;
            for (const auto& ideas : in) count += known(ideas, idea);
            return in.empty() ? 0.0 : double(count) / in.size();
        };
        const double inPlayed = part(played);
        const bool inExpected = known(expected, idea);
        // Its first move, in the best move's play-out or the expected line.
        int ply = 12;
        auto look = [&](const std::vector<Move>& line) {
            for (int k = 0; k < std::min(ply, int(line.size())); k += 2)
                if (std::find(idea.moves.begin(), idea.moves.end(), line[k]) != idea.moves.end()) ply = k;
        };
        if (!lines.played.empty()) look(lines.played[0]);
        if (!lines.expected.empty()) look(lines.expected[0].moves);
        const double sum = SURE_BASE + SURE_EXPECTED * inExpected + SURE_PLAYED * inPlayed + SURE_ALL * (inExpected && inPlayed == 1)
            + SURE_OTHERS * part(others) + SURE_PLY * ply + SURE_KIND[int(idea.kind)];
        idea.weight = 1 / (1 + std::exp(-sum));
        idea.inPlayed = inPlayed;
        idea.inOthers = part(others);
        idea.inExpected = inExpected;
        idea.ply = ply;
    }
    std::stable_sort(all.begin(), all.end(), [](const Idea& a, const Idea& b) { return a.weight > b.weight; });
    return all;
}

// ---------------------------------------------------------------------------
// Weaknesses, and which of them matter.
// ---------------------------------------------------------------------------
bool goes_for(const std::vector<Board>& at, Color owner, Square s, bool pawn) {
    const Color them = opposite(owner);
    auto theirs = [&](Piece p) { return p != NO_PIECE && color_of(p) == them; };
    auto settled = [&](Piece p) { return theirs(p) && type_of(p) != PAWN && type_of(p) != KING; };
    const Piece first = at.front().piece_on(s), last = at.back().piece_on(s);
    if (pawn) {
        for (const Board& b : at) if (theirs(b.piece_on(s))) return true;
        auto attackers = [&](const Board& b) { return std::popcount(b.attackers_to(s) & b.pieces(them)); };
        return last == first && attackers(at.back()) > attackers(at.front());
    }
    for (std::size_t i = 1; i + 1 < at.size(); ++i)
        if (settled(at[i].piece_on(s)) && at[i - 1].piece_on(s) != at[i].piece_on(s) && at[i + 1].piece_on(s) == at[i].piece_on(s)) return true;
    return settled(last) && last == first;
}

// How likely a weakness is to matter: fitted by tools/weak_fit.py to the same
// positions as the ideas above, in the same way.
namespace {
constexpr double WEAK_BASE = -4.04;
constexpr double WEAK_EXPECTED = 1.24;  // the line the engine expects at first sight goes for it
constexpr double WEAK_PLAYED = 4.22;    // the part of the best move's play-outs that do: this counts most
constexpr double WEAK_ALL = -0.15;       // every one of these
constexpr double WEAK_THERE = 1.29;     // a hole with a piece on it already
constexpr double WEAK_PAWN = 1.01;      // a pawn, not a hole

}
const double WEAKNESS_LIKELY = 0.6;

std::vector<Weakness> find_weaknesses(const Board& start, const PlanLines& lines, Color side) {
    auto replay = [&](const std::vector<Move>& line) {
        std::vector<Board> at = {start};
        for (Move m : to_quiet_end(start, line)) {
            at.push_back(at.back());
            at.back().make_move(m);
        }
        return at;
    };
    std::vector<std::vector<Board>> played;
    for (const auto& line : lines.played) played.push_back(replay(line));
    std::vector<Board> expected = {start};
    if (!lines.expected.empty()) expected = replay(lines.expected[0].moves);

    std::vector<Weakness> found;
    for (Color owner : {WHITE, BLACK})
        for (const bool pawn : {true, false})
            for (Bitboard all = pawn ? weak_pawns(start, owner) : holes(start, owner); all;) {
                Weakness w;
                w.owner = owner;
                w.pawn = pawn;
                w.square = pop_lsb(all);
                auto useful = [&](Piece p) { return p != NO_PIECE && color_of(p) != owner && type_of(p) != PAWN && type_of(p) != KING; };
                w.there = !pawn && useful(start.piece_on(w.square));
                int in = 0;
                const std::vector<Board>* shows = nullptr;  // a line where it happens
                for (const auto& at : played)
                    if (goes_for(at, owner, w.square, pawn)) { ++in; if (!shows) shows = &at; }
                const bool first = goes_for(expected, owner, w.square, pawn);
                if (first && !shows) shows = &expected;
                const double part = played.empty() ? 0 : double(in) / played.size();
                const double sum = WEAK_BASE + WEAK_EXPECTED * first + WEAK_PLAYED * part + WEAK_ALL * (first && part == 1) + WEAK_THERE * w.there + WEAK_PAWN * pawn;
                w.weight = 1 / (1 + std::exp(-sum));
                const bool likely = w.weight >= WEAKNESS_LIKELY;
                if (!pawn && !likely) continue;

                const std::string name = square_to_string(w.square), other = owner == WHITE ? "Black" : "White";
                const bool yours = owner == side;
                const std::string whose = yours ? "Your" : owner == WHITE ? "White's" : "Black's";
                if (pawn) {
                    w.text = whose + " pawn on " + name + (is_isolated(start, owner, w.square) ? " is isolated: no pawn can ever protect it" : " is backward: no pawn can protect it, and it can't safely move on")
                        + (likely ? std::string(". ") + (yours ? other + " can go after it" : "You can go after it") : "") + ".";
                } else {
                    if (shows)
                        for (const Board& b : *shows)
                            if (useful(b.piece_on(w.square))) { w.piece = type_of(b.piece_on(w.square)); break; }
                    const std::string user = (yours ? other + "'s " : "your ") + std::string(piece_word(w.piece));
                    w.text = whose + " weak square " + name + ": no pawn can guard it, " + (w.there ? "and " + user + " is there already." : "so " + user + " can settle there.");
                }
                found.push_back(std::move(w));
            }
    std::stable_sort(found.begin(), found.end(), [](const Weakness& a, const Weakness& b) { return a.weight > b.weight; });
    return found;
}

// ---------------------------------------------------------------------------
// The plan, step by step.
// ---------------------------------------------------------------------------
namespace {

bool game_over(const Board& b) {
    MoveList moves;
    generate_legal_moves(b, moves);
    return moves.size() == 0 || b.halfmove_clock() >= 100 || b.is_insufficient_material();
}

// What the parts of the evaluation gain for `side` from one position to another.
std::vector<std::pair<std::string, int>> gains_between(const Board& from, const Board& to, Color side) {
    const EvalDetails a = evaluate_details(from), b = evaluate_details(to);
    if (a.deadDraw || b.deadDraw) return {};
    const int sign = side == WHITE ? 1 : -1;
    std::vector<std::pair<std::string, int>> gains;
    for (int t = 0; t < EVAL_TERM_NB; ++t) {
        auto worth = [&](const EvalDetails& d) { return sign * taper(d.terms[t][WHITE] - d.terms[t][BLACK], d.phase); };
        const int change = worth(b) - worth(a);
        if (change) gains.push_back({EVAL_TERM_NAMES[t], change});
    }
    std::stable_sort(gains.begin(), gains.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    return gains;
}

double points_of(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp); }

}  // namespace

PlanBuilder::PlanBuilder(const Board& position, Color side, const std::optional<Board>& before, Move last) : now(position) {
    result.side = side;
    result.start = position;
    if (game_over(position)) { result.over = true; stage = DONE; return; }
    if (position.side_to_move() == side) {
        if (!last.is_null()) { beforeStart = before; lastMove = last; }
        start_plan();
    }
}

int PlanBuilder::line_count() const { return stage == FIRST_LOOK ? 3 : stage == TACTIC || stage == THREAT ? 2 : 1; }

int PlanBuilder::nodes() const {
    switch (stage) {
        case FIRST_LOOK: return LOOK;
        case SECOND: return SECOND_LOOK;
        case PLAY_OUT: return plays[playing].nodes;
        default: return CLOSER;
    }
}

double PlanBuilder::progress() const {
    switch (stage) {
        case REPLY: return 0;
        case FIRST_LOOK: return 0.03;
        case SECOND: return 0.15 + 0.05 * again.size();
        case TACTIC: return 0.3;
        case THREAT: return 0.35;
        case PLAY_OUT: {
            // The five more, which aren't always needed, are the second half.
            const std::size_t extra = std::size(PLAY_MORE), first = plays.size() - (more ? extra : 0);
            const double at = playing + double(plays[playing].moves.size()) / PLIES;
            return more ? 0.7 + 0.3 * (at - first) / extra : 0.4 + 0.3 * at / first;
        }
        default: return 1;
    }
}

void PlanBuilder::start_plan() {
    now = result.start;
    if (game_over(now)) { result.over = true; stage = DONE; return; }
    stage = FIRST_LOOK;
}

void PlanBuilder::answer(const std::vector<PlanLine>& found) {
    if (stage == DONE) return;
    if (found.empty() || found[0].moves.empty()) {
        // The engine has nothing to say here: leave this part out.
        if (stage == REPLY || stage == FIRST_LOOK) { result.over = true; stage = DONE; }
        else if (stage == SECOND) start_tactic();
        else if (stage == TACTIC) start_threat();
        else if (stage == THREAT) start_play();
        else { ++playing; next_play(); }
        return;
    }
    const std::optional<LineScore> second = found.size() > 1 ? std::optional(found[1].score) : std::nullopt;
    switch (stage) {
        case REPLY: {
            result.reply = found[0].moves[0];
            result.replyText = line_to_san(result.start, {result.reply});
            beforeStart = result.start;
            lastMove = result.reply;
            result.start.make_move(result.reply);
            start_plan();
            break;
        }
        case FIRST_LOOK:
            result.score = found[0].score;
            lines.expected = found;
            start_second();
            break;
        case SECOND:
            again.push_back(1 - points_of(found[0].score));
            next_second();
            break;
        case TACTIC:
            winning->answer(found[0].moves, found[0].score, second);
            if (winning->done()) answer_tactic();
            else now = winning->position();
            break;
        case THREAT:
            winning->answer(found[0].moves, found[0].score, second);
            if (winning->done()) answer_threat();
            else now = winning->position();
            break;
        case PLAY_OUT:
            plays[playing].moves.push_back(found[0].moves[0]);
            now.make_move(found[0].moves[0]);
            if (int(plays[playing].moves.size()) >= PLIES || game_over(now) || now.repetitions() >= 1) { ++playing; next_play(); }
            break;
        case DONE: break;
    }
}

void PlanBuilder::start_second() {
    const std::vector<PlanLine>& found = lines.expected;
    MoveList legal;
    generate_legal_moves(result.start, legal);
    result.onlyLegal = legal.size() == 1;
    result.puzzle = result.onlyLegal || (found[0].score.mateIn > 0 && found[0].score.mateIn <= SOON_MATE);
    if (found.size() > 1) result.ahead = points_of(found[0].score) - points_of(found[1].score);
    if (result.puzzle || result.ahead < STANDS_OUT) { start_tactic(); return; }
    stage = SECOND;
    next_second();
}

// Looks at the position after each of the best moves, one by one: together
// they had to share the time, and the second best is easily judged too low.
void PlanBuilder::next_second() {
    while (again.size() < lines.expected.size() && !lines.expected[again.size()].moves.empty()) {
        now = result.start;
        now.make_move(lines.expected[again.size()].moves[0]);
        if (!game_over(now)) return;
        MoveList legal;
        generate_legal_moves(now, legal);
        again.push_back(legal.size() == 0 && now.in_check() ? 1 : 0.5);
    }
    if (again.size() < 2) { start_tactic(); return; }
    std::size_t next = 1;
    for (std::size_t i = 2; i < again.size(); ++i) if (again[i] > again[next]) next = i;
    result.ahead = std::min(result.ahead, again[0] - again[next]);
    result.puzzle = result.ahead >= STANDS_OUT;
    start_tactic();
}

void PlanBuilder::start_tactic() {
    // Is there a clear win? Its story is told as after any other move, with
    // the last move in front (see explain.h).
    const std::vector<PlanLine>& found = lines.expected;
    if (beforeStart) winning.emplace(*beforeStart, std::vector<Move>{lastMove});
    else winning.emplace(result.start, std::vector<Move>{});
    stage = TACTIC;
    winning->answer(found[0].moves, found[0].score, found.size() > 1 ? std::optional(found[1].score) : std::nullopt);
    if (winning->done()) answer_tactic();
    else now = winning->position();
}

void PlanBuilder::answer_tactic() {
    const std::vector<Move> line = winning->line();
    const int first = beforeStart ? 1 : 0;
    result.tactic = tell(beforeStart ? *beforeStart : result.start, line, first);
    if (!result.tactic.empty()) result.tacticLine.assign(line.begin() + first, line.end());
    start_threat();
}

void PlanBuilder::start_threat() {
    // What if the side did nothing? In check it can't pass; and with a mate
    // on the board, nothing the other side wants matters.
    if (result.start.in_check() || result.tactic.mateIn) { start_play(); return; }
    // Set up anew: passing isn't a move that the engine program could be told.
    Board passed = result.start;
    passed.make_null_move();
    result.passed.set_fen(passed.fen());
    if (game_over(result.passed)) { start_play(); return; }
    winning.emplace(result.passed, std::vector<Move>{});
    now = result.passed;
    stage = THREAT;
}

void PlanBuilder::answer_threat() {
    const std::vector<Move> line = winning->line();
    result.threat = tell(result.passed, line, 0);
    if (!result.threat.empty()) result.threatLine = line;
    start_play();
}

void PlanBuilder::start_play() {
    stage = PLAY_OUT;
    const Move best = lines.expected[0].moves[0];
    for (int n : PLAY) plays.push_back({{best}, n, true});
    for (std::size_t i = 1; i < lines.expected.size(); ++i)
        if (!lines.expected[i].moves.empty() && win_chances(lines.expected[0].score) - win_chances(lines.expected[i].score) < 0.2)
            plays.push_back({{lines.expected[i].moves[0]}, PLAY_OTHER, false});
    next_play();
}

void PlanBuilder::next_play() {
    for (; playing < plays.size(); ++playing) {
        now = result.start;
        now.make_move(plays[playing].moves[0]);
        if (!game_over(now)) return;
    }
    collect();
    if (!more) {
        if (result.tactic.empty()) find_prize();
        // Nothing to say for sure yet? Then more play-outs show what most of
        // them have in common.
        if (!result.puzzle && result.tactic.empty() && result.prize.empty() && (result.themes.empty() || !is_clear(result.themes[0]))) {
            more = true;
            for (int n : PLAY_MORE) plays.push_back({{lines.expected[0].moves[0]}, n, true});
            next_play();
            return;
        }
    }
    finish();
}

void PlanBuilder::collect() {
    lines.played.clear();
    lines.others.clear();
    for (const Play& p : plays) (p.best ? lines.played : lines.others).push_back(p.moves);
    // A target has to be clear at once. Those that were only clear with the
    // extra play-outs were right in just 60%.
    if (result.puzzle || more) return;
    std::vector<std::vector<Move>> all = lines.played;
    all.insert(all.end(), lines.others.begin(), lines.others.end());
    result.themes = find_themes(result.start, result.side, all);
}

// The line that is shown should show what is told. They all start with the
// best move; of those that do, it's the one with the most time per move.
bool PlanBuilder::show_line_with(const std::function<bool(const std::vector<Move>&)>& shows) {
    std::vector<int> nodes;
    for (const Play& p : plays) if (p.best) nodes.push_back(p.nodes);
    int best = -1;
    for (std::size_t i = 0; i < lines.played.size(); ++i) {
        if (!shows(lines.played[i])) continue;
        if (i == 0) return false;  // the first one does: that will do
        if (best < 0 || nodes[i] > nodes[best]) best = int(i);
    }
    if (best < 0) return false;
    std::swap(lines.played[0], lines.played[best]);
    return true;
}

void PlanBuilder::rank_ideas() {
    result.ideas = choose_ideas(result.start, lines);
    for (Idea& idea : result.ideas) idea.because = find_reasons(result.start, idea);
    if (more) {
        for (Idea& idea : result.ideas) idea.weight = sure_after_more(idea);
        std::stable_sort(result.ideas.begin(), result.ideas.end(), [](const Idea& a, const Idea& b) { return a.weight > b.weight; });
    }
    // (With a tactic, what is won has been said already.)
    std::erase_if(result.ideas, [&](const Idea& i) {
        return i.weight < (more ? IDEA_POSSIBLE / 2 : IDEA_POSSIBLE) || (i.kind == IdeaKind::WIN_MATERIAL && !result.tactic.empty());
    });
}

// The plan when no target is clear: the surest idea, if it's sure enough. A bit
// less will do for one that came up every time (75% of those were right).
void PlanBuilder::choose_purpose() {
    const auto good = [](const Idea& i) { return (i.weight >= PURPOSE_SURE || (i.inPlayed == 1 && i.weight >= IDEA_LIKELY)) && i.ply < PLIES && i.kind != IdeaKind::WIN_MATERIAL && i.kind != IdeaKind::WEAK_SQUARE; };
    const auto found = std::find_if(result.ideas.begin(), result.ideas.end(), good);
    if (found == result.ideas.end()) return;
    const Idea chosen = *found;
    result.purpose = int(found - result.ideas.begin());
    result.purposeNow = chosen.ply == 0;
    if (!show_line_with([&](const std::vector<Move>& line) { return among(find_ideas(result.start, to_quiet_end(result.start, line)), chosen); })) return;
    // Another line is shown now: the ideas are told with its moves.
    rank_ideas();
    for (std::size_t i = 0; i < result.ideas.size(); ++i)
        if (same_idea(result.ideas[i], chosen)) { result.purpose = int(i); result.ideas[i].weight = chosen.weight; return; }
    result.ideas.insert(result.ideas.begin(), chosen);
    result.purpose = 0;
}

// Does the best move win something, however the position is played out? If it
// takes back, what was lost before counts too: that alone wins nothing.
void PlanBuilder::find_prize() {
    const Move best = lines.played[0][0];
    const bool takesBack = beforeStart && lastMove.is_capture() && best.to() == lastMove.to();
    const int first = beforeStart && (takesBack || !lastMove.is_capture()) ? 1 : 0;
    if (result.score.mateIn > 0 && result.score.mateIn <= SOON_MATE) {
        result.prize = tell(result.start, lines.expected[0].moves, 0);
        result.prizeLine = lines.expected[0].moves;
        if (!result.prize.mateIn) result.prize = {};
        return;
    }
    std::vector<Move> shown;
    for (const auto& played : lines.played) {
        std::vector<Move> line = played;
        if (line.size() > 9) line.resize(9);  // soon, or it's not what the move is for
        line = to_quiet_end(result.start, line);
        if (first) line.insert(line.begin(), lastMove);
        if (material_won(first ? *beforeStart : result.start, line, first) < PRIZE) return;
        if (shown.empty()) shown = line;
    }
    if (shown.empty()) return;
    result.prize = tell(first ? *beforeStart : result.start, shown, first);
    if (!result.prize.empty()) result.prizeLine.assign(shown.begin() + first, shown.end());
}

void PlanBuilder::finish() {
    const bool clear = !result.themes.empty() && is_clear(result.themes[0]);
    if (clear && !result.puzzle && result.tactic.empty() && result.prize.empty())
        show_line_with([&](const std::vector<Move>& line) { return service(result.themes[0], result.start, line).goes_for; });
    rank_ideas();
    if (more) choose_purpose();
    result.line = lines.played[0];
    result.played = lines.played;
    // What is the best move for? With a tactic, that is the answer.
    int soonest = PLIES;
    for (std::size_t i = 0; i < result.ideas.size() && result.tactic.empty() && !more; ++i) {
        const Idea& idea = result.ideas[i];
        if (idea.weight < IDEA_LIKELY) break;
        for (int ply = 0; ply < std::min(soonest, int(result.line.size())); ply += 2)
            if (std::find(idea.moves.begin(), idea.moves.end(), result.line[ply]) != idea.moves.end()) { soonest = ply; result.purpose = int(i); }
    }
    if (!more) result.purposeNow = soonest == 0;
    // What an idea is about needn't be said twice.
    result.weaknesses = find_weaknesses(result.start, lines, result.side);
    std::erase_if(result.weaknesses, [&](const Weakness& w) {
        return std::any_of(result.ideas.begin(), result.ideas.end(), [&](const Idea& i) {
            const bool target = w.owner != result.side && (i.kind == IdeaKind::TARGET_PAWN || i.kind == IdeaKind::WEAK_SQUARE || i.kind == IdeaKind::OUTPOST);
            const bool care = w.owner == result.side && (i.kind == IdeaKind::GUARD_PAWN || i.kind == IdeaKind::FIX_PAWN);
            return (target || care) && (i.about & square_bb(w.square));
        });
    });
    Board end = result.start;
    for (Move m : to_quiet_end(result.start, result.line)) end.make_move(m);
    result.gains = gains_between(result.start, end, result.side);
    stage = DONE;
}

std::string in_names(const std::string& text, Color you) {
    const std::string us = you == WHITE ? "White" : "Black", them = you == WHITE ? "Black" : "White";
    // Longer ones first, where one begins with another.
    const std::pair<std::string, std::string> WORDS[] = {
        {"you have", us + " has"}, {"you control", us + " controls"}, {"you attack", us + " attacks"}, {"you're", us + " is"}, {"you are", us + " is"},
        {"only you have", "only " + us + " has"}, {"yours", us + "'s"}, {"your", us + "'s"}, {"you", us},
        {"they have", them + " has"}, {"they do", them + " does"}, {"theirs", them + "'s"}, {"their", them + "'s"},
    };
    std::string low = text, out;
    for (char& c : low) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    const auto letter = [&](std::size_t i) { return i < low.size() && low[i] >= 'a' && low[i] <= 'z'; };
    for (std::size_t i = 0; i < text.size();) {
        const std::pair<std::string, std::string>* found = nullptr;
        if (i == 0 || !letter(i - 1))
            for (const auto& w : WORDS)
                if (low.compare(i, w.first.size(), w.first) == 0 && !letter(i + w.first.size())) { found = &w; break; }
        if (found) { out += found->second; i += found->first.size(); }
        else out += text[i++];
    }
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z' && text[0] >= 'A' && text[0] <= 'Z') out[0] = char(out[0] - 'a' + 'A');
    return out;
}

std::string plan_headline(const GamePlan& plan) {
    const std::string us = plan.side == WHITE ? "White" : "Black", them = plan.side == WHITE ? "Black" : "White";
    if (plan.over) return "The game is over here: there's nothing to plan.";
    if (plan.score.mateIn) return (plan.score.mateIn > 0 ? us : them) + " has a forced mate in " + std::to_string(std::abs(plan.score.mateIn)) + ".";
    const int cp = plan.score.cp;
    const std::string who = cp > 0 ? us : them;
    const int size = std::abs(cp);
    // Our scores are about half of Stockfish's (see SCORE_SCALE in
    // explain.cpp), so these are its 0.6, 1.5 and 3 pawns.
    if (size < 30) return "The position is about equal.";
    if (size < 75) return who + " is a little better.";
    if (size < 150) return who + " is clearly better.";
    return who + " is winning.";
}
