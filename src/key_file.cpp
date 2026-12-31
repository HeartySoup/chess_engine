#include "key_file.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "movegen.h"
#include "setup.h"
#include "squares.h"
#include "move_facts.h"
#include "words.h"

std::vector<Board> closed(const Board& b, int file) {
    std::vector<Board> all;
    if ((file_bb(file) & b.pieces(PAWN)) || std::popcount(b.pieces(WHITE, PAWN)) >= 8 || std::popcount(b.pieces(BLACK, PAWN)) >= 8) return all;
    for (int r = 1; r <= 5; ++r) {
        const Square white = Square(file + 8 * r), black = Square(file + 8 * (r + 1));
        if (b.piece_on(white) != NO_PIECE || b.piece_on(black) != NO_PIECE) continue;
        if ((pawn_attacks(WHITE, white) & b.pieces(BLACK)) || (pawn_attacks(BLACK, black) & b.pieces(WHITE))) continue;
        Setup s = setup_of(b);
        s.squares[white] = make_piece(WHITE, PAWN), s.squares[black] = make_piece(BLACK, PAWN);
        s.castling &= castling_possible(s), s.epSquare = NO_SQUARE;
        Board o;
        if (!setup_problem(s).empty() || !o.set_fen(setup_fen(s)) || o.in_check()) continue;
        MoveList legal;
        generate_legal_moves(o, legal);
        if (legal.size()) all.push_back(o);
    }
    return all;
}

std::vector<Board> closed(const Board& b, const KeyFile& k) {
    if (k.other < 0) return closed(b, k.file);
    std::vector<Board> all;
    for (const Board& o : closed(b, k.file)) for (const Board& x : closed(o, k.other)) all.push_back(x);
    return all;
}

FileWords file_words(const Board& b, const KeyFile& k, const std::vector<Move>& line) {
    FileWords w;
    const Color us = b.side_to_move();
    const bool mine = k.side == us;
    const std::string they = name_of(opposite(us)), who = mine ? "your" : they + "'s";
    const Bitboard files = file_bb(k.file) | (k.other >= 0 ? file_bb(k.other) : 0);
    w.squares = files;
    w.name = k.other >= 0 ? "Key files: the open " + std::string(1, char('a' + k.file)) + "- and " + file_text(k.other) : "Key file: the open " + file_text(k.file);
    if (k.other >= 0) w.why = who + " rooks have " + (k.alone ? "both to themselves" : "them") + ".";
    else {
        const Bitboard rooks = b.pieces(k.side, ROOK) & files;
        w.why = who + (std::popcount(rooks) > 1 ? " rooks have it" : " rook on " + square_to_string(k.rook) + " has it");
        const Bitboard other = files & (b.pieces(opposite(k.side), ROOK) | b.pieces(opposite(k.side), QUEEN));
        w.why += k.alone ? (std::popcount(rooks) > 1 ? " to themselves." : " to itself.") : ", and " + std::string(mine ? they + "'s " : "your ") + piece_on_text(b, lsb(other)) + " stands against it.";
    }
    w.proof = std::string(k.most() ? "Most" : "A good part") + " of " + (mine ? "your" : they + "'s") + " lead comes from that: close the " + (k.other >= 0 ? "files with pawns" : "file with a pawn") + " of each side, and it's gone.";
    // The first of our moves that has to do with it.
    Board now = b;
    for (std::size_t i = 0; i < line.size() && i <= 4; ++i) {
        const Move m = line[i];
        const PieceType type = type_of(now.piece_on(m.from()));
        const bool to = files & square_bb(m.to()), from = files & square_bb(m.from());
        if (i % 2 == 0 && to && (type == ROOK || type == QUEEN)) {
            const std::string move = "**" + move_text(now, m) + "**";
            const int in = us == WHITE ? rank_of(m.to()) : 7 - rank_of(m.to());
            if (m.is_capture()) w.how = move + (type_of(now.piece_on(m.to())) == ROOK ? " trades rooks there." : " takes the " + piece_on_text(now, m.to()) + ".");
            else if (mine) w.how = move + (in >= 5 ? " goes in along it." : from ? " stays on it and makes room behind." : " puts one more piece on it.");
            else w.how = move + " puts something against it.";
            if (mine && from && in < 5 && !m.is_capture()) w.how = move + " moves up on it" + std::string((b.pieces(us, ROOK) & ~files) ? ", so that the other rook can come in behind." : ".");
            w.moves.assign(line.begin(), line.begin() + std::ptrdiff_t(i) + 1);
            break;
        }
        now.make_move(m);
    }
    return w;
}

FileFinder::FileFinder(const Board& b) : start(b), wanted(b) {
    try { study(); finished = true; } catch (const Missing&) {}
}
void FileFinder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    const LineScore s = lines.empty() ? LineScore{} : lines[0].score;
    answers[wanted.fen() + "|" + std::to_string(size)] = s.mateIn ? (s.mateIn > 0 ? 3000 : -3000) : s.cp;
    try { study(); finished = true; } catch (const Missing&) {}
}
int FileFinder::ask(const Board& at, int nodes) {
    const auto it = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (it != answers.end()) return it->second;
    wanted = at, size = nodes;
    throw Missing{};
}
void FileFinder::study() {
    found.reset();
    if (start.in_check()) return;
    MoveList legal;
    generate_legal_moves(start, legal);
    if (!legal.size()) return;
    // Any rook on an open file at all?
    const auto rooks_on = [&](Color c, int f) { return start.pieces(c, ROOK) & file_bb(f); };
    const auto open = [&](Color c, int f) { return !(file_bb(f) & start.pieces(PAWN)) && rooks_on(c, f); };
    bool any = false;
    for (int f = 0; f < 8; ++f) any |= open(WHITE, f) || open(BLACK, f);
    if (!any) return;
    const Color us = start.side_to_move();
    const int now = ask(start, LOOK), size = std::abs(now);
    if (size > DECIDED || size < BETTER) return;
    const Color side = now > 0 ? us : opposite(us);
    const int sign = side == us ? 1 : -1;
    // The middle one of all the ways to close it: one alone may be about that pawn.
    const auto costs = [&](const KeyFile& k, int nodes) -> std::optional<int> {
        std::vector<int> each;
        for (const Board& o : closed(start, k)) each.push_back(sign * (ask(start, nodes) - ask(o, nodes)));
        if (each.empty()) return std::nullopt;
        std::sort(each.begin(), each.end());
        return each[(each.size() - 1) / 2];
    };
    const auto alone = [&](int f) { return !(file_bb(f) & (start.pieces(opposite(side), ROOK) | start.pieces(opposite(side), QUEEN))); };
    std::vector<KeyFile> all;
    for (int f = 0; f < 8; ++f) {
        if (!open(side, f)) continue;
        KeyFile k;
        k.side = side, k.file = f, k.rook = lsb(rooks_on(side, f)), k.alone = alone(f);
        all.push_back(k);
    }
    const auto take = [&](KeyFile k) { if (const auto gone = costs(k, LOOK); gone && *gone >= GAIN && (!found || *gone > found->gain)) k.gain = *gone, found = k; };
    for (const KeyFile& k : all) take(k);
    if (!found && all.size() == 2) {
        KeyFile both = all[0];
        both.other = all[1].file, both.alone = all[0].alone && all[1].alone;
        take(both);
    }
    if (!found) return;
    const auto again = costs(*found, SURE);
    if (!again || *again < GAIN) { found.reset(); return; }
    found->gain = std::min(found->gain, *again);
    found->lead = sign * ask(start, SURE);
    if (found->lead < BETTER) found.reset();
}
