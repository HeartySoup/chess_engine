#include "structures.h"

#include <algorithm>
#include <bit>
#include <iterator>
#include <string_view>

#include "bitboard.h"
#include "king_view.h"
#include "squares.h"
#include "words.h"

namespace {

// All as if the owner played up the board.
Bitboard turned(Bitboard b) {
    Bitboard r = 0;
    for (int i = 0; i < 8; ++i) r |= ((b >> (8 * i)) & 0xFF) << (8 * (7 - i));
    return r;
}
constexpr Bitboard at(const char* list) {
    Bitboard b = 0;
    for (const char* p = list; *p; p += p[2] ? 3 : 2) b |= 1ULL << ((p[0] - 'a') + 8 * (p[1] - '1'));
    return b;
}
constexpr Bitboard file(char f) { return 0x0101010101010101ULL << (f - 'a'); }

// Which pawns make it? None: it isn't that structure.
Bitboard made_of(Structure::Kind k, Bitboard own, Bitboard foe) {
    const auto all = [](Bitboard b, const char* s) { return (b & at(s)) == at(s); };
    const auto none = [](Bitboard b, const char* files) { for (const char* f = files; *f; ++f) if (b & file(*f)) return false; return true; };
    const auto pawns = [&](const char* mine, const char* theirs) { return (own & at(mine)) | (foe & at(theirs)); };
    using S = Structure;
    switch (k) {
        case S::ISOLANI: return (own & at("d4 d5")) && none(own, "ce") && none(foe, "d") ? own & at("d4 d5") : 0;
        case S::HANGING: return all(own, "c4 d4") && none(own, "be") && none(foe, "dc") ? at("c4 d4") : 0;
        case S::CARLSBAD: return all(own, "d4") && none(own, "c") && (own & at("e2 e3")) && all(foe, "d5") && (foe & at("c6 c7")) && none(foe, "e") ? pawns("d4 e2 e3", "d5 c6 c7") : 0;
        case S::FRENCH: return all(own, "d4 e5") && all(foe, "d5 e6") ? at("d4 e5 d5 e6") : 0;
        case S::INDIAN: return all(own, "e4 d5") && all(foe, "e5 d6") ? at("e4 d5 e5 d6") : 0;
        case S::MAROCZY: return all(own, "c4 e4") && none(own, "d") && none(foe, "c") && (foe & at("d6 d7")) ? pawns("c4 e4", "d6 d7") : 0;
        case S::SMALL: return all(own, "e4") && none(own, "d") && !(own & at("c4")) && none(foe, "c") && all(foe, "d6 e6") ? at("e4 d6 e6") : 0;
        case S::HOLE: return all(own, "e4") && none(own, "d") && !(own & at("c4")) && none(foe, "c") && all(foe, "d6 e5") ? at("e4 d6 e5") : 0;
        case S::DRAGON: return all(own, "e4") && none(own, "d") && !(own & at("c4")) && none(foe, "c") && all(foe, "d6 e7 g6") ? at("e4 d6 e7 g6") : 0;
        case S::BENONI: return all(own, "d5") && none(own, "c") && all(foe, "d6 c5") && none(foe, "e") ? at("d5 d6 c5") : 0;
        case S::STONEWALL: return all(own, "d4 e3 f4") && all(foe, "d5") ? at("d4 e3 f4 d5") : 0;
        case S::CARO: return all(own, "d4") && none(own, "e") && none(foe, "d") && (foe & at("e6 e7")) && (foe & at("c6 c7")) ? pawns("d4", "e6 e7 c6 c7") : 0;
        case S::OPEN_E: return all(own, "d4") && all(foe, "d5") && none(own, "e") && none(foe, "e") ? at("d4 d5") : 0;
        case S::OPEN_D: return all(own, "e4") && all(foe, "e5") && none(own, "d") && none(foe, "d") ? at("e4 e5") : 0;
        case S::OPEN_C: return all(own, "d4") && all(foe, "d5") && none(own, "c") && none(foe, "c") && (own & at("e2 e3")) && (foe & at("e6 e7")) ? pawns("d4 e2 e3", "d5 e6 e7") : 0;
        case S::HALF_OPEN: return all(own, "e4") && none(own, "d") && (foe & at("d6 d7")) && none(foe, "e") && !none(foe, "c") ? pawns("e4", "d6 d7") : 0;
        case S::ITALIAN: return all(own, "e4 d3") && all(foe, "e5 d6") ? at("e4 d3 e5 d6") : 0;
        case S::QUEENS: return all(own, "d4 e3") && all(foe, "d5 e6") ? at("d4 e3 d5 e6") : 0;
        case S::CENTER: return all(own, "d4 e4") && !(foe & at("c5 d5 e5 f5")) ? at("d4 e4") : 0;
        default: return 0;
    }
}

// What tools/structure_check found: in one half of 24,000 games, again in the
// other half.
struct Usual { int kind, side; char piece; int to, share, elsewhere; };
constexpr Usual USUAL[] = {
#include "structure_moves.inc"
};

std::string whose(Color c, Color you) { return c == you ? "your" : name_of(c) + "'s"; }
std::string who_has(Color c, Color you) { return c == you ? "you have" : name_of(c) + " has"; }
Bitboard beside(Square s) { return (file_of(s) > 0 ? file_bb(file_of(s) - 1) : 0) | (file_of(s) < 7 ? file_bb(file_of(s) + 1) : 0); }
bool chased_there(const Board& b, Color c, Square s) { return beside(s) & ahead_of(c, s) & b.pieces(opposite(c), PAWN); }  // could a pawn of theirs ever attack it?

// Why there? Only what this board shows.
std::string why_there(const Board& b, const Structure& s, Color c, PieceType t, Square to, Bitboard& squares) {
    const Color them = opposite(c);
    const Bitboard mine = b.pieces(c, PAWN), theirs = b.pieces(them, PAWN);
    if (t == PAWN) {
        for (Bitboard hit = pawn_attacks(c, to) & theirs; hit;) {
            const Square x = pop_lsb(hit);
            squares |= square_bb(x);
            const Bitboard held = pawn_attacks(them, x) & theirs;
            squares |= held;
            return "it attacks the pawn on " + square_to_string(x) + (held ? ", which holds up the one" + std::string(std::popcount(held) > 1 ? "s" : "") + " on " + squares_text(held) : "");
        }
        if (const Bitboard held = pawn_attacks(c, to) & mine) { squares |= held; return "it protects the pawn" + std::string(std::popcount(held) > 1 ? "s" : "") + " on " + squares_text(held); }
        if (relative_rank(c, to) < 3) return "";
        const bool king = file_of(to) >= 5, queen = file_of(to) <= 2;
        const bool chain = s.kind == Structure::FRENCH || s.kind == Structure::INDIAN;
        const bool points = chain && ((s.kind == Structure::FRENCH) == (s.owner == c) ? king : queen);
        if (chain && !points) return "";
        return king ? points ? "it gains room on the kingside, where the pawn chain points" : "it gains room on the kingside" : queen ? points ? "it gains room on the queenside, where the pawn chain points" : "it gains room on the queenside" : "it takes room in the center";
    }
    if (t == ROOK || t == QUEEN) {
        const Bitboard file = file_bb(file_of(to));
        if (t == ROOK && !(file & b.pieces(PAWN))) return "it has the open " + file_text(file_of(to)) + " there";
        if (!(file & mine) && std::popcount(file & theirs) == 1) { squares |= file & theirs; return "it looks down the half-open " + file_text(file_of(to)) + " at the pawn on " + squares_text(file & theirs); }
        return "";
    }
    const Bitboard guard = pawn_attacks(them, to) & mine, front = (c == WHITE ? square_bb(to) << 8 : square_bb(to) >> 8);
    if (s.kind == Structure::ISOLANI && s.owner == them && (front & s.squares)) { squares |= front; return std::string("there it holds up the isolated pawn") + (chased_there(b, c, to) ? "" : ", and no pawn can chase it away"); }
    if (relative_rank(c, to) >= 3) {
        if (guard) squares |= guard;
        if (!chased_there(b, c, to)) return std::string("no pawn can chase it away there") + (guard ? ", and the pawn on " + square_to_string(lsb(guard)) + " protects it" : "");
        if (guard) return "the pawn on " + square_to_string(lsb(guard)) + " protects it there";
    }
    if (t == BISHOP) {
        const Square king = b.king_square(them);
        const Bitboard near = bishop_attacks(to, b.pieces(PAWN));
        if (near & (king_attacks(king) | square_bb(king))) { squares |= square_bb(king); return "it aims at " + name_of(them) + "'s king"; }
    }
    // Does it look at a pawn that matters: next to the king, or without a pawn to protect it?
    const Bitboard seen = (t == BISHOP ? bishop_attacks(to, b.pieces(PAWN)) : knight_attacks(to)) & theirs & (king_attacks(b.king_square(them)) | ~pawn_attacks_of(b, them));
    if (seen) { squares |= seen; return "it looks at the pawn" + std::string(std::popcount(seen) > 1 ? "s" : "") + " on " + squares_text(seen) + " from there"; }
    return "";
}

}  // namespace

const char* structure_name(Structure::Kind k) {
    constexpr const char* NAMES[] = {"isolani", "hanging", "carlsbad", "french", "indian", "maroczy", "small", "hole", "dragon", "benoni", "stonewall", "caro", "open e", "open d", "open c", "half open", "italian", "queens", "center"};
    static_assert(std::size(NAMES) == Structure::COUNT);
    return NAMES[int(k)];
}

std::vector<Structure> structure_of(const Board& b) {
    const Bitboard white = b.pieces(WHITE, PAWN), black = b.pieces(BLACK, PAWN);
    std::vector<Structure> found;
    for (int k = 0; k < Structure::COUNT && found.empty(); ++k) {
        const Bitboard w = made_of(Structure::Kind(k), white, black), s = made_of(Structure::Kind(k), turned(black), turned(white));
        if (w && s) found.push_back({Structure::Kind(k), WHITE, true, w | turned(s)});
        else if (w) found.push_back({Structure::Kind(k), WHITE, false, w});
        else if (s) found.push_back({Structure::Kind(k), BLACK, false, turned(s)});
    }
    return found;
}

std::string structure_title(const Structure& s, const Board& b, Color you) {
    using K = Structure;
    const std::string own = squares_text(s.squares & b.pieces(s.owner)), foe = squares_text(s.squares & b.pieces(opposite(s.owner)));
    const bool many = std::popcount(s.squares & b.pieces(s.owner)) > 1;
    switch (s.kind) {
        case K::ISOLANI: return capital(whose(s.owner, you)) + " isolated pawn on " + own;
        case K::HANGING: return capital(whose(s.owner, you)) + " center pawns on " + own;
        case K::FRENCH: case K::INDIAN: return "Pawn chains: " + own + " against " + foe;
        case K::HALF_OPEN: return "Half-open files";
        case K::HOLE: return "A hole on " + square_to_string(s.owner == WHITE ? square_from_string("d5") : square_from_string("d4"));
        case K::STONEWALL: case K::CENTER: case K::MAROCZY: return capital(whose(s.owner, you)) + " pawns on " + own;
        default: break;
    }
    const std::string first = s.same && you == BLACK ? foe : own, second = s.same && you == BLACK ? own : foe;
    if (s.same && !many) return "Pawns on " + first + " and " + second;
    return std::string(many ? "Pawns on " : "Pawn on ") + first + " against " + second;
}
std::string structure_detail(const Structure& s, const Board& b, Color you) {
    using K = Structure;
    const Color o = s.owner, f = opposite(o);
    // Who has which half-open file in the center?
    const auto half = [&] {
        std::string text;
        for (const Color c : {you, opposite(you)}) {
            std::vector<std::string> files;
            for (int x = 2; x <= 4; ++x) if (!(file_bb(x) & b.pieces(c, PAWN)) && (file_bb(x) & b.pieces(opposite(c), PAWN))) files.push_back(file_text(x));
            if (files.empty()) continue;
            text += (text.empty() ? who_has(c, you) + (s.kind == K::HALF_OPEN ? " the " : " the half-open ") : ", " + name_of(c) + " the ") + listed(files);
        }
        return text;
    };
    switch (s.kind) {
        case K::ISOLANI: return "no pawn can protect it, but the lines next to it are open";
        case K::HANGING: return "no pawn next to them, so they need pieces to protect them";
        case K::FRENCH: case K::INDIAN: {
            const bool kingside = (s.kind == K::FRENCH) == (o == you);
            return std::string("your chain points to the ") + (kingside ? "kingside, " : "queenside, ") + name_of(opposite(you)) + "'s to the " + (kingside ? "queenside" : "kingside");
        }
        case K::HOLE: return "no pawn of " + (f == you ? std::string("yours") : name_of(f) + "'s") + " can guard it any more";
        case K::MAROCZY: return "together they hold " + square_to_string(o == WHITE ? square_from_string("d5") : square_from_string("d4"));
        case K::STONEWALL: return "they hold " + square_to_string(o == WHITE ? square_from_string("e5") : square_from_string("e4")) + ", but no pawn can guard " + square_to_string(o == WHITE ? square_from_string("e4") : square_from_string("e5"));
        case K::CENTER: return "no pawn of " + (f == you ? std::string("yours") : name_of(f) + "'s") + " stands against them yet";
        case K::ITALIAN: return "the e-pawns block each other, the same for both sides";
        case K::QUEENS: return "the d-pawns block each other, the same for both sides";
        case K::OPEN_E: return "the e-file is open";
        case K::OPEN_D: return "the d-file is open";
        case K::OPEN_C: return "the c-file is open";
        default: return half();
    }
}

std::vector<UsualMove> usual_moves(const Board& b, const Structure& s, Color side) {
    std::vector<UsualMove> all;
    const int part = s.same ? 2 : s.owner == side ? 0 : 1;
    const Bitboard mine = b.pieces(side, PAWN), pawns = b.pieces(PAWN);
    for (const Usual& u : USUAL) {
        if (u.kind != int(s.kind) || u.side != part || u.to < 0) continue;
        const Square to = side == WHITE ? Square(u.to) : Square(u.to ^ 56);
        const PieceType t = PieceType(std::string_view("PNBRQ").find(u.piece));
        if (pawns & square_bb(to) & (t == PAWN ? pawns : mine)) continue;
        if (t == PAWN) {
            const int back = side == WHITE ? -8 : 8;
            const Square one = Square(int(to) + back);
            const bool near = mine & square_bb(one), far = relative_rank(side, to) >= 3 && !(pawns & square_bb(one)) && (mine & square_bb(Square(int(to) + 2 * back)));
            if (!near && !far) continue;
        } else {
            const Bitboard men = b.pieces(side, t);
            constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
            if (!men || (men & square_bb(to)) || (t == BISHOP && !(men & (square_bb(to) & LIGHT ? LIGHT : ~LIGHT)))) continue;
        }
        UsualMove m{t, to, u.share, u.elsewhere, "", square_bb(to)};
        m.why = why_there(b, s, side, t, to, m.squares);
        all.push_back(std::move(m));
    }
    std::stable_sort(all.begin(), all.end(), [](const UsualMove& x, const UsualMove& y) { return x.share * x.times() > y.share * y.times(); });
    return all;
}

std::string usual_text(const UsualMove& u) { return std::string(u.piece == QUEEN ? "the " : "a ") + word_of(u.piece) + " on " + square_to_string(u.to); }
const UsualMove* usual_move(const std::vector<UsualMove>& all, const Board& at, Move m) {
    const PieceType t = type_of(at.piece_on(m.from()));
    if (t == PAWN && m.is_capture()) return nullptr;
    for (const UsualMove& u : all) if (u.piece == t && u.to == m.to()) return &u;
    return nullptr;
}
