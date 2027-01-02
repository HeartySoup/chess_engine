#include "sure_things.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "line_words.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr std::size_t MOST = 3;  // to tell

Board before(const Board& start, const std::vector<Move>& line, std::size_t i) { return played(start, {line.begin(), line.begin() + std::ptrdiff_t(i)}); }

// The pawns in front of the king of `c`, where it stands at the start, or next to it.
Bitboard cover(const Board& b, Color c, Square king) {
    Bitboard zone = king_attacks(king);
    zone |= c == WHITE ? zone << 8 : zone >> 8;
    return b.pieces(c, PAWN) & zone;
}
}

std::vector<SureThing> sure_things(const WholePlan& w, const std::vector<Move>& line, std::size_t from) {
    std::vector<SureThing> all;
    if (w.games.size() < std::size_t(WholePlan::GAMES) || line.empty()) return all;
    const WholePlan here = read_games(w.start, {line});
    const Color us = w.start.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    for (const bool mine : {true, false})
        for (const Happening& h : mine ? w.yours : w.theirs) {
            if (h.times < int(w.games.size())) continue;
            const Happening* in = here.find(h.kind, h.about, mine);
            if (!in) continue;
            SureThing t;
            t.kind = h.kind, t.yours = mine, t.when = std::size_t(in->when);
            if (h.kind == Happening::COVER) {
                // When does the first of those pawns go, and how?
                const Color side = mine ? them : us;
                const Square king = w.start.king_square(side);
                t.when = 0;
                while (t.when < line.size() && std::popcount(cover(before(w.start, line, t.when + 1), side, king)) >= std::popcount(cover(w.start, side, king))) ++t.when;
            }
            if (t.when < from || t.when >= line.size()) continue;
            const Board at = before(w.start, line, t.when);
            const Move m = line[t.when];
            if (m.flag() == EP_CAPTURE) continue;  // (the pawn doesn't stand where the move goes)
            const std::string move = " (**" + move_text(at, m) + "**)";
            switch (h.kind) {
                case Happening::PAWN: {
                    // (Taken back a little later, or the answer to something taken there: pawns are traded.)
                    bool traded = false;
                    for (std::size_t i = t.when > 4 ? t.when - 4 : 0; i < line.size() && i <= t.when + 4; ++i) traded |= i != t.when && line[i].to() == m.to() && line[i].is_capture();
                    if (traded) continue;
                    // (It may have moved by then: "your f-pawn".)
                    t.text = (!mine ? they + " takes " : w.net >= 1 ? "you win " : "you take ") + (m.to() == h.about ? (mine ? "the pawn on " : "your pawn on ") + square_to_string(m.to()) : std::string(mine ? "the " : "your ") + char('a' + file_of(m.to())) + "-pawn") + move;
                    t.squares = square_bb(m.to());
                    break;
                }
                case Happening::COVER: {
                    const Color side = mine ? them : us;
                    // (With the queens gone that hardly matters.)
                    if (!at.pieces(opposite(side), QUEEN)) continue;
                    t.squares = square_bb(w.start.king_square(side)) | square_bb(m.to());
                    if (at.side_to_move() != side) t.text = (mine ? they + "'s king" : "your king") + std::string(" loses the pawn on ") + square_to_string(m.to()) + " in front of it" + move;
                    else if (mine) t.text = they + " opens up its own king" + move;
                    else continue;
                    break;
                }
                case Happening::OPENS:
                    if (!mine) continue;  // (both sides see that)
                    t.text = "the " + file_text(file_of(h.about)) + " opens" + move, t.opens = true;
                    t.squares = file_bb(file_of(h.about));
                    break;
                case Happening::QUEENS_GO:
                    if (!mine) continue;
                    t.text = "the queens come off" + move;
                    t.squares = w.start.pieces(QUEEN);
                    break;
                default: continue;
            }
            all.push_back(std::move(t));
        }
    std::stable_sort(all.begin(), all.end(), [](const SureThing& x, const SureThing& y) { return x.when < y.when; });
    // (One move that does two things: the pawn that falls is the one in front of the king, or the
    // last one on its file.)
    for (const Happening::Kind more : {Happening::COVER, Happening::OPENS})
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i].kind != more) continue;
            const SureThing also = all[i];
            const auto pawn = std::find_if(all.begin(), all.end(), [&](const SureThing& t) { return t.kind == Happening::PAWN && t.when == also.when; });
            if (pawn == all.end()) continue;
            pawn->text.insert(pawn->text.find(" (**"), more == Happening::COVER ? std::string(", right in front of ") + (pawn->yours ? they + "'s king" : "your king") + "," : ", which opens the " + also.text.substr(4, 6));
            pawn->squares |= also.squares, pawn->opens |= also.opens;
            all.erase(all.begin() + std::ptrdiff_t(i--));
        }
    // (Two commas in a row, or one right before the move.)
    for (SureThing& t : all)
        for (const auto& [bad, good] : {std::pair<std::string, std::string>{"king,, which", "king, which"}, {"king, (**", "king (**"}})
            if (const std::size_t at = t.text.find(bad); at != std::string::npos) t.text.replace(at, bad.size(), good);
    // (A file that opens without a pawn being won: right in only 15 of 26.)
    std::erase_if(all, [](const SureThing& t) { return t.kind == Happening::OPENS; });
    if (all.size() > MOST) all.resize(MOST);
    return all;
}

std::string sure_text(const std::vector<SureThing>& all) {
    std::vector<std::string> parts;
    for (const SureThing& t : all) parts.push_back(t.text);
    return parts.empty() ? "" : listed(parts);
}
