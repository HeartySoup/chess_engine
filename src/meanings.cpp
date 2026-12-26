#include "meanings.h"

Meaning meaning_of(Theme::Kind k) {
    switch (k) {
        case Theme::SQUARE: return {"A weak square is one that the other side can't guard with a pawn any more. A piece that settles there can only be driven away by pieces.",
            "a knight or bishop can get there, and a pawn or another piece protects it there.", "the other side can simply trade that piece off, or if nothing useful can be attacked from there."};
        case Theme::COLOR: return {"Many weak squares of one color, and the bishop that would guard them is gone.",
            "the attacker still has a bishop of that color, or a queen and knight that can get in.", "the pieces that could use these squares are traded."};
        case Theme::GOOD_KNIGHT: return {"A knight can go to squares of both colors, a bishop only to one. If the pawns stand on the bishop's own color, it has nothing to do.",
            "the position stays closed, and the knight has a square where nothing can chase it away.", "the position opens up: then the bishop is faster."};
        case Theme::BISHOPS: return {"Two bishops cover squares of both colors, and get stronger the more open the position is.",
            "pawns are traded and lines open up.", "the pawns lock each other, or one of the bishops gets traded."};
        case Theme::PAWN: return {"A weak pawn can't be protected by another pawn, so pieces have to do it. Attack it, and they are tied down.",
            "more pieces can attack it than can protect it, or the defenders are needed elsewhere, too.", "the pawn can move on or be traded, or if the attackers leave something undone at home."};
        case Theme::FILE: return {"A file without pawns is the way for the rooks into the other camp.",
            "a rook gets there first, and has a square to enter on at the far end.", "the other side can put a rook there as well: then the rooks only get traded."};
        case Theme::KING: return {"Bring more pieces to the king than there are to defend it.",
            "the pawns around the king are gone or have moved, and at least three pieces can join in.", "the center can be opened against you, or the attackers can be traded one by one."};
        case Theme::PASSED: return {"No enemy pawn can stop a passed pawn. Pieces have to, and they are missing elsewhere.",
            "it's supported by a rook behind it or by the king, and the square in front of it is free.", "a knight or king settles in front of it, or if it runs too far from its helpers."};
        case Theme::BLOCKADE: return {"The best way to stop a passed pawn is a piece right in front of it. There, the pawn even shields that piece.",
            "a knight, a bishop or the king does the job.", "a rook or queen has to do it, or the piece can be chased away."};
        case Theme::DEVELOP: return {"Get every piece into the game before starting anything.",
            "nothing is under attack, and each move brings out another piece.", "there's a threat to deal with, or something to win right now."};
        case Theme::TRADES: return {"With more material, every trade of pieces makes the difference count for more.",
            "pieces are traded, but not pawns: those are needed to win in the end.", "the trade gives the other side an active piece or a passed pawn in return."};
        case Theme::PIECE: return {"One piece does less than the others. Bringing it to a better square is worth more than a move with a good one.",
            "there's time for it: nothing is under attack.", "the other side can start something in the meantime."};
        case Theme::BREAK: return {"A pawn move that attacks an enemy pawn, to open lines or to break up its pawns.",
            "your own pieces are ready to use the lines that open.", "it opens lines for the other side's pieces, or leaves weak pawns behind."};
        case Theme::SPACE: return {"Pawns that move up take squares away from the other side's pieces.",
            "pieces stand behind the pawns to support them.", "the pawns run ahead alone: they can't go back, and leave holes behind them."};
        case Theme::KING_WALK: return {"In the endgame the king is a strong piece. It belongs in the middle, or next to the pawns.",
            "the queens are gone, so nothing can mate it on the way.", "there are still enough pieces to attack it."};
        default: return {"", "", ""};
    }
}

Meaning meaning_of(IdeaKind k) {
    switch (k) {
        case IdeaKind::CASTLE: return {"The king goes behind its pawns, and a rook comes into the game.", "the pawns there haven't moved.", "the other side is attacking on just that side."};
        case IdeaKind::DEVELOP: return meaning_of(Theme::DEVELOP);
        case IdeaKind::OPEN_FILE: return meaning_of(Theme::FILE);
        case IdeaKind::DIAGONAL: return {"A bishop is as good as its diagonal is long.", "no pawn can close the diagonal easily.", "the other side can put a protected pawn or piece in its way."};
        case IdeaKind::SEVENTH_RANK: return {"On the other side's second rank a rook attacks pawns from the side, and keeps the king on the edge.", "there are pawns left on it.", "the rook can be driven away at once, or is missed at home."};
        case IdeaKind::OUTPOST: case IdeaKind::WEAK_SQUARE: case IdeaKind::MAKE_HOLE: return meaning_of(Theme::SQUARE);
        case IdeaKind::INVADE: return {"A rook or queen inside the other camp attacks what the pawns can't protect any more.", "it has more than one thing to attack there, and a way back.", "it can be trapped, or is needed for the own king."};
        case IdeaKind::KNIGHT_CENTER: return {"In the middle a knight reaches eight squares, at the edge only three or four.", "no pawn can chase it away.", "it's traded there at once for a lesser piece."};
        case IdeaKind::PUSH_PASSED: case IdeaKind::MAKE_PASSED: return meaning_of(Theme::PASSED);
        case IdeaKind::STOP_PASSED: return meaning_of(Theme::BLOCKADE);
        case IdeaKind::TARGET_PAWN: case IdeaKind::WEAKEN_PAWNS: return meaning_of(Theme::PAWN);
        case IdeaKind::GUARD_PAWN: return {"A weak pawn of your own needs looking after before the other side attacks it with everything.", "one piece can do it and still do something else.", "all pieces get tied to it: then it's better to give it up or trade it."};
        case IdeaKind::FIX_PAWN: return {"A weak pawn that is traded, or gets next to another one, isn't weak any more.", "it can move without being lost.", "moving it leaves another weakness behind."};
        case IdeaKind::TRADE_GUARD: return {"The weak squares of one color are guarded by one bishop. Without it, they are free.", "you have pieces that can use those squares afterwards.", "the trade costs you your own best piece."};
        case IdeaKind::ATTACK_KING: return meaning_of(Theme::KING);
        case IdeaKind::PAWN_STORM: return {"Pawns run at the king to open lines in front of it.", "your own king is on the other side of the board, or the center is closed.", "the other side can hit back in the center: then your own king is open."};
        case IdeaKind::TRADE_QUEENS: return {"Without queens a king is safe, and small lasting advantages count for more.", "you are ahead in material, or your king is the one in danger.", "you are the one attacking."};
        case IdeaKind::TRADE_PIECES: return meaning_of(Theme::TRADES);
        case IdeaKind::PAWN_BREAK: return meaning_of(Theme::BREAK);
        case IdeaKind::CENTER: case IdeaKind::WING_PAWNS: return meaning_of(Theme::SPACE);
        case IdeaKind::BISHOP_PAIR: return meaning_of(Theme::BISHOPS);
        case IdeaKind::ACTIVE_KING: return meaning_of(Theme::KING_WALK);
        case IdeaKind::IMPROVE_PIECE: return meaning_of(Theme::PIECE);
        default: return {"", "", ""};
    }
}
