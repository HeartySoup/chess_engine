#include "reasons.h"

#include <algorithm>
#include <map>
#include <string>
#include <string_view>

#include "bitboard.h"
#include "causes.h"

// Within an idea, what says most about this one position comes first: a
// square or a piece before something about the whole board.
const std::vector<ReasonRule>& reason_rules() {
    using K = IdeaKind;
    static const std::vector<ReasonRule> RULES = {
        {K::CASTLE, OURS | EMPTY | ANYWHERE, "your.king.can_castle_now", 0, "Nothing stands between your king and your rook"},

        {K::DEVELOP, ANYWHERE, "your.at_home.knight", 0, "Your knight on {at} is still on the back rank"},
        {K::DEVELOP, ANYWHERE, "your.at_home.bishop", 0, "Your bishop on {at} is still on the back rank"},
        {K::DEVELOP, ANYWHERE, "your.rooks.not_connected", 1, "Your rooks don't protect each other yet: there are pieces between them"},
        {K::DEVELOP, ANYWHERE, "your.development.behind_one", 2, "You have one more piece at home than they do"},

        {K::OPEN_FILE, EMPTY, "file.only_open", 0, "The {file}-file is the only open file"},
        {K::OPEN_FILE, EMPTY | THEIRS, "your.file.rook_can_open", 1, "Your rook can go to the open {file}-file right away"},
        {K::OPEN_FILE, EMPTY | THEIRS, "your.file.rook_can_half_open", 1, "Your rook can go to the half-open {file}-file right away"},
        {K::OPEN_FILE, THEIRS, "file.open_empty", 0, "The {file}-file is open, and no rook or queen is on it yet"},
        {K::OPEN_FILE, EMPTY | THEIRS, "file.open", 0, "The {file}-file is open: there are no pawns on it"},
        {K::OPEN_FILE, EMPTY | THEIRS, "your.file.half_open", 0, "No pawn of yours is in the way on the {file}-file"},
        {K::OPEN_FILE, EMPTY, "their.hole.on_open_file", 2, "Their pawns can't guard {at}, a square on this file"},

        {K::DIAGONAL, OURS, "your.laziest.bishop", 0, "Your bishop on {at} has the least room of all your pieces"},
        {K::DIAGONAL, ANYWHERE, "your.cramped.bishop", 0, "Your bishop on {at} has few squares to go to"},
        {K::DIAGONAL, EMPTY, "their.hole.bishop_there_next", 1, "Your bishop can go to {at}, a square their pawns can't guard"},
        {K::DIAGONAL, ANYWHERE, "material.opposite_bishops", 2, "The bishops are on opposite colors, so theirs can't challenge yours"},

        {K::SEVENTH_RANK, OURS | ANYWHERE, "your.rook_can_seventh", 0, "Your rook on {at} can safely get to their second rank"},
        {K::SEVENTH_RANK, OURS, "your.can_enter.rook", 0, "Your rook on {at} can safely get into their camp"},
        {K::SEVENTH_RANK, OURS, "your.can_enter.queen", 0, "Your queen can safely get into their camp"},
        {K::SEVENTH_RANK, ANYWHERE, "their.camp.entry", 0, "Your rook or queen can safely get into their camp"},
        {K::SEVENTH_RANK, EMPTY | THEIRS | ANYWHERE, "your.pieces.more_active", 1, "Your pieces have much more room than theirs"},

        {K::OUTPOST, OURS | ANYWHERE, "your.knight_near_outpost", 0, "Your knight on {at} can reach an outpost in one move"},
        {K::OUTPOST, OURS | ANYWHERE, "your.bishop_near_outpost", 0, "Your bishop on {at} can reach an outpost in one move"},
        {K::OUTPOST, EMPTY, "their.hole.outpost", 1, "Your pawn protects {at}, and their pawns can't guard it any more"},
        {K::OUTPOST, EMPTY, "their.hole.before_weak_pawn", 1, "{at} is right in front of a weak pawn, so no pawn can chase you away"},
        {K::OUTPOST, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at}, a square their pawns can't guard"},
        {K::OUTPOST, EMPTY, "their.hole.bishop_there_next", 0, "Your bishop can go to {at}, a square their pawns can't guard"},
        {K::OUTPOST, EMPTY, "your.center.held", 2, "You control {at} more than they do"},

        {K::WEAK_SQUARE, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at} in one move"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.bishop_there_next", 0, "Your bishop can go to {at} in one move"},
        {K::WEAK_SQUARE, OURS, "your.near_hole.rook", 0, "Your rook on {at} can reach a weak square in one move"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.outnumbered", 1, "More of your pieces than theirs look at {at}"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.before_weak_pawn", 1, "{at} is right in front of a weak pawn of theirs"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.no_minor_guard", 1, "None of their knights or bishops guards {at}"},

        {K::INVADE, EMPTY | THEIRS, "their.camp.entry", 0, "Your rook or queen can safely go to {at}, in their camp"},
        {K::INVADE, OURS | ANYWHERE, "your.can_enter.rook", 0, "Your rook on {at} can safely get into their camp"},
        {K::INVADE, OURS | ANYWHERE, "your.can_enter.queen", 0, "Your queen can safely get into their camp"},
        {K::INVADE, OURS, "your.near_center_hole.rook", 0, "Your rook on {at} can reach a weak square in the center in one move"},
        {K::INVADE, OURS, "your.near_hole.rook", 0, "Your rook on {at} can reach a weak square in one move"},
        {K::INVADE, EMPTY, "your.file.open_held", 1, "You hold the open {file}-file, the way in"},
        {K::INVADE, OURS, "your.rook_on_open", 1, "Your rook on {at} is on an open file"},
        {K::INVADE, EMPTY, "their.hole.no_minor_guard", 2, "None of their knights or bishops guards {at}"},

        {K::KNIGHT_CENTER, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at}, a square their pawns can't guard"},
        {K::KNIGHT_CENTER, EMPTY | THEIRS, "your.center.held", 1, "You control {at} more than they do"},
        {K::KNIGHT_CENTER, ANYWHERE, "your.can_hit.knight", 2, "Your knight on {at} can attack something bigger or unprotected"},

        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_near_queening", 0, "Your passed pawn on {at} is at most two steps from queening"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_far", 0, "Your passed pawn on {at} is on their side of the board already"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_outside", 1, "Their king is far away from your passed pawn on {at}"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_king_near", 1, "Your king is next to your passed pawn on {at}"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_pair", 1, "Your passed pawns stand next to each other"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_free", 2, "Nothing stands in front of your passed pawn on {at}"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_can_step", 2, "Your passed pawn on {at} can take a step safely"},
        {K::PUSH_PASSED, ANYWHERE, "your.pawns.only_passed", 3, "Only you have a passed pawn"},

        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.one_guard_from_passed", 0, "Only one pawn of theirs stops your pawn on {at} from being passed"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.candidate", 0, "Your pawn on {at} can become passed with help from its neighbours"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.can_take_pawn", 1, "Your pawn on {at} can take a pawn"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.hanging", 1, "Their pawn on {at} is attacked, and nothing protects it"},
        {K::MAKE_PASSED, OUR_PAWNS | EMPTY | ANYWHERE, "your.king.can_take_pawn", 1, "Your king can take a pawn"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.isolated", 1, "Their pawn on {at} is isolated"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.outnumbered", 1, "Their pawn on {at} has more attackers than protectors"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.majority", 2, "You have more pawns than they do on this side of the board"},

        {K::STOP_PASSED, THEIRS, "their.rook_behind_own_passer", 0, "Their rook on {at} pushes the passed pawn from behind"},
        {K::STOP_PASSED, THEIRS, "their.pawn.passed_far", 1, "Their passed pawn on {at} is on your side of the board already"},
        {K::STOP_PASSED, THEIRS, "their.pawn.passed_free", 1, "Nothing stands in front of their passed pawn on {at}"},
        {K::STOP_PASSED, ANYWHERE, "their.pawns.only_passed", 2, "Only they have a passed pawn"},

        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_attacked", 0, "You attack their weak pawn on {at} already"},
        {K::TARGET_PAWN, OURS, "your.king.can_reach_weak", 0, "Your king is within three steps of a weak pawn"},
        {K::TARGET_PAWN, OURS, "your.can_hit_weak_pawn.knight", 0, "Your knight on {at} can attack a weak pawn in one move"},
        {K::TARGET_PAWN, OURS, "your.can_hit_weak_pawn.rook", 0, "Your rook on {at} can attack a weak pawn in one move"},
        {K::TARGET_PAWN, OURS, "your.can_hit_weak_pawn.queen", 0, "Your queen can attack a weak pawn in one move"},
        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_guarded_once", 1, "Their weak pawn on {at} has at most one protector"},
        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_heavy_file", 1, "Your rook or queen is on the file of their weak pawn on {at}"},
        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_advanced", 2, "Their weak pawn on {at} has come past the middle, where it's hard to protect"},
        {K::TARGET_PAWN, OURS | ANYWHERE, "their.pawns.two_weak", 2, "They have two or more weak pawns to look after"},

        {K::WEAKEN_PAWNS, ANYWHERE, "center.tension", 0, "Pawns can take each other in the center"},
        {K::WEAKEN_PAWNS, ANYWHERE, "your.pawn.tension", 0, "Your pawn on {at} and a pawn of theirs can take each other"},
        {K::WEAKEN_PAWNS, THEIRS, "their.pawn.backward", 1, "Their pawn on {at} is backward"},

        {K::MAKE_HOLE, ANYWHERE, "your.bishop_alone_on_color", 0, "They have no bishop to challenge yours on {at}"},
        {K::MAKE_HOLE, ANYWHERE, "your.can_enter.bishop", 0, "Your bishop on {at} can safely get into their camp"},

        {K::GUARD_PAWN, OUR_PAWNS, "your.pawn.weak_attacked", 0, "Your weak pawn on {at} is under attack"},
        {K::GUARD_PAWN, OUR_PAWNS, "your.pawn.weak_heavy_file", 0, "Their rook or queen is on the file of your weak pawn on {at}"},
        {K::GUARD_PAWN, OURS | ANYWHERE, "your.pawns.two_weak", 1, "You have two or more weak pawns"},

        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_attacked", 0, "Your weak pawn on {at} is under attack"},
        {K::FIX_PAWN, ANYWHERE, "their.king.can_reach_weak", 0, "Their king is close to a weak pawn of yours"},
        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_guarded_once", 0, "Your weak pawn on {at} has at most one protector"},
        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_heavy_file", 0, "Their rook or queen is on the file of your weak pawn on {at}"},
        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.lever", 1, "Your pawn on {at} can move up and challenge a pawn"},
        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_advanced", 1, "Your weak pawn on {at} has come past the middle, where it's hard to protect"},
        {K::FIX_PAWN, ANYWHERE, "your.pawns.two_weak", 2, "You have two or more weak pawns"},

        {K::TRADE_GUARD, THEIRS | ANYWHERE, "their.bishop_guards_holes", 0, "Their bishop on {at} is the only one that can guard several weak squares"},
        {K::TRADE_GUARD, ANYWHERE, "your.can_trade.bishop", 1, "Your bishop on {at} can be traded for theirs"},

        {K::ATTACK_KING, EMPTY, "their.hole.near_king", 0, "{at}, next to their king, can't be guarded by a pawn"},
        {K::ATTACK_KING, EMPTY, "their.hole.no_guard", 0, "No piece of theirs guards {at}, and no pawn can"},
        {K::ATTACK_KING, OURS | THEIRS | EMPTY | ANYWHERE, "their.king.attackers1", 1, "One of your pieces looks at their king already"},

        {K::PAWN_STORM, THEIRS, "their.pawn.tension", 0, "Their pawn on {at} and a pawn of yours can take each other"},
        {K::PAWN_STORM, OUR_PAWNS, "your.pawn.can_kick", 0, "Your pawn on {at} can attack a piece by moving up"},
        {K::PAWN_STORM, THEIRS, "their.file.half_open", 1, "They have no pawn on the {file}-file to stop yours"},

        {K::TRADE_QUEENS, ANYWHERE, "your.pieces.queens_meet", 0, "The queens can take each other"},
        {K::TRADE_QUEENS, OURS, "your.can_trade.queen", 0, "Your queen can be traded for theirs"},
        {K::TRADE_QUEENS, OURS, "your.attacked.queen", 0, "Your queen is attacked"},
        {K::TRADE_QUEENS, THEIRS, "their.attacked.queen", 0, "Their queen is attacked"},

        {K::TRADE_PIECES, THEIRS, "their.can_trade.rook", 0, "Their rook on {at} can be traded for yours"},
        {K::TRADE_PIECES, THEIRS, "their.can_trade.bishop", 0, "Their bishop on {at} can be traded for yours"},
        {K::TRADE_PIECES, THEIRS, "their.can_trade.knight", 0, "Their knight on {at} can be traded for yours"},
        {K::TRADE_PIECES, OURS, "your.can_take_equal.knight", 0, "Your knight on {at} can take a piece worth as much"},
        {K::TRADE_PIECES, OURS | THEIRS | ANYWHERE, "your.material.pawn_up", 1, "You're a pawn ahead"},

        {K::PAWN_BREAK, OUR_PAWNS, "your.pawn.lever_at_base", 0, "Your pawn on {at} can challenge the pawn that holds up their chain"},
        {K::PAWN_BREAK, OUR_PAWNS, "your.pawn.lever_at_king", 0, "Your pawn on {at} can challenge a pawn in front of their king"},
        {K::PAWN_BREAK, OUR_PAWNS | ANYWHERE, "your.pawn.safe_lever", 0, "Your pawn on {at} can challenge a pawn from a protected square"},
        {K::PAWN_BREAK, OUR_PAWNS | ANYWHERE, "your.pawn.lever", 0, "Your pawn on {at} can move up and challenge a pawn"},
        {K::PAWN_BREAK, ANYWHERE, "your.pawns.break_ready", 1, "Your rook stands behind a pawn that can challenge one of theirs"},
        {K::PAWN_BREAK, OUR_PAWNS, "files.none_open", 1, "There's no open file yet"},
        {K::PAWN_BREAK, THEIRS, "your.space.more", 2, "You have more space"},

        {K::CENTER, OUR_PAWNS, "your.pawn.can_take_pawn", 0, "Your pawn on {at} can take a pawn"},
        {K::CENTER, OUR_PAWNS | ANYWHERE, "your.pawn.center_can_advance", 0, "Your center pawn on {at} can safely move up"},
        {K::CENTER, EMPTY, "their.file.lever", 1, "Their pawn can challenge one of yours on the {file}-file"},

        {K::WING_PAWNS, OUR_PAWNS, "your.pawn.can_take_pawn", 0, "Your pawn on {at} can take a pawn"},
        {K::WING_PAWNS, THEIRS, "their.pawn.can_take_pawn", 0, "Their pawn on {at} can take one of yours"},

        {K::BISHOP_PAIR, THEIRS, "their.attacked.bishop", 0, "You attack their bishop on {at}"},

        {K::IMPROVE_PIECE, OURS, "your.cramped.queen", 0, "Your queen on {at} has few squares to go to"},
        {K::IMPROVE_PIECE, OURS, "your.cramped.rook", 0, "Your rook on {at} has few squares to go to"},
        {K::IMPROVE_PIECE, ANYWHERE, "your.in_front_of_passer.rook", 1, "Your rook on {at} is tied down in front of their passed pawn"},

        {K::WIN_MATERIAL, THEIRS, "their.hanging.rook", 0, "Their rook on {at} can be won"},
        {K::WIN_MATERIAL, THEIRS, "their.hanging.bishop", 0, "Their bishop on {at} can be won"},
        {K::WIN_MATERIAL, THEIRS, "their.outnumbered.rook", 0, "Their rook on {at} has more attackers than protectors"},
        {K::WIN_MATERIAL, THEIRS, "their.outnumbered.bishop", 0, "Their bishop on {at} has more attackers than protectors"},
        {K::WIN_MATERIAL, THEIRS, "their.outnumbered.knight", 0, "Their knight on {at} has more attackers than protectors"},
        {K::WIN_MATERIAL, THEIRS, "their.pawn.outnumbered", 0, "Their pawn on {at} has more attackers than protectors"},
        {K::WIN_MATERIAL, OURS, "your.can_take_up.bishop", 1, "Your bishop on {at} can take something worth more"},
        {K::WIN_MATERIAL, OURS, "your.can_take_up.knight", 1, "Your knight on {at} can take something worth more"},
        {K::WIN_MATERIAL, OURS, "your.can_take_free.knight", 1, "Your knight on {at} can take something for free"},
        {K::WIN_MATERIAL, OURS, "your.can_take_free.bishop", 1, "Your bishop on {at} can take something for free"},
        {K::WIN_MATERIAL, OURS, "your.can_take_free.rook", 1, "Your rook on {at} can take something for free"},
        {K::WIN_MATERIAL, OURS, "your.can_take_free.queen", 1, "Your queen on {at} can take something for free"},
        {K::WIN_MATERIAL, THEIRS, "their.attacked.rook", 0, "You attack their rook on {at}"},
        {K::WIN_MATERIAL, THEIRS, "their.attacked.bishop", 0, "You attack their bishop on {at}"},
        {K::WIN_MATERIAL, THEIRS, "their.attacked.knight", 0, "You attack their knight on {at}"},
        {K::WIN_MATERIAL, THEIRS, "their.pawn.loose", 2, "Nothing protects their pawn on {at}"},
    };
    return RULES;
}

Bitboard idea_where(const Board& start, Color side, const Idea& idea) {
    const Bitboard pawns = start.pieces(side, PAWN), pieces = start.pieces(side) & ~pawns;
    Bitboard to = 0;
    for (Move m : idea.moves) to |= square_bb(m.to());
    return (idea.actors & pieces) | ((idea.actors | idea.about) & pawns) | ((idea.about | idea.squares | to) & ~pieces & ~pawns);
}

std::vector<Reason> find_reasons(const Board& start, const Idea& idea, int most) {
    // The rules with their causes, looked up once.
    static const std::vector<std::pair<ReasonRule, const Cause*>> rules = [] {
        std::map<std::string, const Cause*> byKey;
        for (const Cause& c : all_causes()) byKey[c.key] = &c;
        std::vector<std::pair<ReasonRule, const Cause*>> all;
        for (const ReasonRule& r : reason_rules()) all.push_back({r, byKey.count(r.cause) ? byKey[r.cause] : nullptr});
        return all;
    }();
    const Color us = start.side_to_move();
    const Bitboard where = idea_where(start, us, idea);
    const Scene scene(start);

    std::vector<Reason> found;
    std::vector<int> told;
    for (const auto& [rule, cause] : rules) {
        if (int(found.size()) >= most) break;
        if (rule.idea != idea.kind || !cause || std::find(told.begin(), told.end(), rule.group) != told.end()) continue;
        const Bitboard there = cause->find(scene);
        Bitboard kinds = 0;
        if (rule.about & OURS) kinds |= start.pieces(us) & ~start.pieces(us, PAWN);
        if (rule.about & OUR_PAWNS) kinds |= start.pieces(us, PAWN);
        if (rule.about & THEIRS) kinds |= start.pieces(opposite(us));
        if (rule.about & EMPTY) kinds |= ~start.occupied();
        Bitboard at = there & where & kinds;
        const bool onSquares = cause->unit == Unit::PIECE || cause->unit == Unit::SQUARE;
        // (A cause about one piece has to be about one of the idea's: that
        // the e-pawn can do something doesn't explain a move of the h-pawn.)
        if (!at && (rule.about & ANYWHERE)) at = onSquares ? there & where : there;
        // "It can take something" is no reason to do something else with it.
        if (std::string_view(rule.cause).find(".can_take_") != std::string_view::npos && rule.about & (OURS | OUR_PAWNS) && onSquares) {
            Bitboard takes = 0;
            for (Move m : idea.moves) if (m.is_capture()) takes |= square_bb(m.from());
            at &= takes;
        }
        if (!at) continue;

        // One square is enough to tell: best one that the idea goes to, or
        // else one of the pieces that carry it out.
        if (at & idea.squares) at &= idea.squares;
        else if (at & idea.actors) at &= idea.actors;
        const Square s = Square(std::countr_zero(at));
        Reason reason{rule.text, onSquares ? square_bb(s) : 0};
        auto fill = [&](const std::string& slot, const std::string& with) {
            const std::size_t k = reason.text.find(slot);
            if (k != std::string::npos) reason.text.replace(k, slot.size(), with);
        };
        fill("{at}", square_to_string(s));
        fill("{file}", std::string(1, char('a' + file_of(s))));
        found.push_back(std::move(reason));
        told.push_back(rule.group);
    }
    return found;
}
