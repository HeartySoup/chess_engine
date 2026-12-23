#include "reasons.h"

#include <algorithm>
#include <cstdlib>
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

        {K::DIAGONAL, OURS, "your.laziest.bishop", 0, "Your bishop on {at} has the least room of all your pieces"},
        {K::DIAGONAL, ANYWHERE, "your.cramped.bishop", 0, "Your bishop on {at} has few squares to go to"},
        {K::DIAGONAL, EMPTY, "their.hole.bishop_there_next", 1, "Your bishop can go to {at}, a square their pawns can't guard"},

        {K::SEVENTH_RANK, OURS | ANYWHERE, "your.rook_can_seventh", 0, "Your rook on {at} can safely get to their second rank"},
        {K::SEVENTH_RANK, OURS, "your.can_enter.rook", 0, "Your rook on {at} can safely get into their camp"},
        {K::SEVENTH_RANK, OURS, "your.can_enter.queen", 0, "Your queen can safely get into their camp"},
        {K::SEVENTH_RANK, ANYWHERE, "their.camp.entry", 0, "Your rook or queen can safely get into their camp"},

        {K::OUTPOST, OURS | ANYWHERE, "your.knight_near_outpost", 0, "Your knight on {at} can reach an outpost in one move"},
        {K::OUTPOST, OURS | ANYWHERE, "your.bishop_near_outpost", 0, "Your bishop on {at} can reach an outpost in one move"},
        {K::OUTPOST, EMPTY, "their.hole.outpost", 1, "Your pawn protects {at}, and their pawns can't guard it any more"},
        {K::OUTPOST, EMPTY, "their.hole.before_weak_pawn", 1, "{at} is right in front of a weak pawn, so no pawn can chase you away"},
        {K::OUTPOST, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at}, a square their pawns can't guard"},
        {K::OUTPOST, EMPTY, "their.hole.bishop_there_next", 0, "Your bishop can go to {at}, a square their pawns can't guard"},
        {K::OUTPOST, EMPTY, "your.center.held", 2, "You control {at} more than they do"},

        {K::WEAK_SQUARE, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at} in one move"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.bishop_there_next", 0, "Your bishop can go to {at} in one move"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.outnumbered", 1, "More of your pieces than theirs look at {at}"},
        {K::WEAK_SQUARE, EMPTY, "their.hole.no_minor_guard", 1, "None of their knights or bishops guards {at}"},

        {K::INVADE, EMPTY | THEIRS, "their.camp.entry", 0, "Your rook or queen can safely go to {at}, in their camp"},
        {K::INVADE, OURS | ANYWHERE, "your.can_enter.rook", 0, "Your rook on {at} can safely get into their camp"},
        {K::INVADE, OURS | ANYWHERE, "your.can_enter.queen", 0, "Your queen can safely get into their camp"},
        {K::INVADE, EMPTY, "their.hole.no_minor_guard", 2, "None of their knights or bishops guards {at}"},

        {K::KNIGHT_CENTER, EMPTY, "their.hole.knight_there_next", 0, "Your knight can go to {at} in one move"},
        {K::KNIGHT_CENTER, THEIRS | EMPTY | ANYWHERE, "your.knight_to.hits_two", 2, "From {at} your knight attacks two things or more"},
        {K::KNIGHT_CENTER, EMPTY | ANYWHERE, "your.post.hits.knight", 2, "From {at} your knight attacks something that no pawn protects"},
        {K::KNIGHT_CENTER, ANYWHERE, "your.can_hit.knight", 2, "Your knight on {at} can attack something bigger or unprotected"},
        {K::KNIGHT_CENTER, OURS | ANYWHERE, "your.can_join_attack.knight", 2, "Your knight on {at} can go where it looks at their king"},
        {K::KNIGHT_CENTER, OURS | ANYWHERE, "your.knight_can_hit_bishop", 2, "Your knight on {at} can go and attack a bishop"},
        {K::KNIGHT_CENTER, THEIRS | EMPTY, "your.center.held", 3, "You control {at} more than they do"},
        {K::KNIGHT_CENTER, EMPTY, "their.one_guard.minor_looks", 4, "Only one pawn of theirs can ever guard {at}"},
        {K::KNIGHT_CENTER, ANYWHERE, "your.idle.knight", 5, "Your knight on {at} attacks nothing and guards nothing that needs it"},
        {K::KNIGHT_CENTER, ANYWHERE, "your.knight_to.two_moves", 0, "Your knight can get to {at} in two moves, and no pawn guards it"},
        {K::KNIGHT_CENTER, OURS | ANYWHERE, "your.knight_two_from_hole", 0, "Your knight on {at} is two moves from a square in the center that their pawns can't guard"},

        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_can_step", 2, "Your passed pawn on {at} can take a step safely"},
        {K::PUSH_PASSED, OUR_PAWNS, "your.pawn.passed_free", 2, "Nothing stands in front of your passed pawn on {at}"},

        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.one_guard_from_passed", 0, "Only one pawn of theirs stops your pawn on {at} from being passed"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.candidate", 0, "Your pawn on {at} can become passed with help from its neighbours"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.hanging", 1, "Their pawn on {at} is attacked, and nothing protects it"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.can_take_pawn", 1, "Your pawn on {at} can take a pawn"},
        {K::MAKE_PASSED, OUR_PAWNS | EMPTY | ANYWHERE, "your.king.can_take_pawn", 1, "Your king can take a pawn"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.isolated", 1, "Their pawn on {at} is isolated"},
        {K::MAKE_PASSED, THEIRS, "their.pawn.outnumbered", 1, "Their pawn on {at} has more attackers than protectors"},
        {K::MAKE_PASSED, OUR_PAWNS, "your.pawn.majority", 2, "You have more pawns than they do on this side of the board"},

        {K::STOP_PASSED, THEIRS, "their.rook_behind_own_passer", 0, "Their rook on {at} pushes the passed pawn from behind"},
        {K::STOP_PASSED, THEIRS, "their.pawn.passed_far", 1, "Their passed pawn on {at} is on your side of the board already"},
        {K::STOP_PASSED, THEIRS, "their.pawn.passed_free", 1, "Nothing stands in front of their passed pawn on {at}"},

        {K::TARGET_PAWN, OURS, "your.king.can_reach_weak", 0, "Your king is within three steps of a weak pawn"},
        {K::TARGET_PAWN, OURS, "your.can_hit_weak_pawn.knight", 0, "Your knight on {at} can attack a weak pawn in one move"},
        {K::TARGET_PAWN, OURS, "your.can_hit_weak_pawn.rook", 0, "Your rook on {at} can attack a weak pawn in one move"},
        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_outnumbered", 1, "Their weak pawn on {at} has more attackers than protectors"},
        {K::TARGET_PAWN, THEIRS, "their.pawn.weak_advanced", 2, "Their weak pawn on {at} has come past the middle, where it's hard to protect"},

        {K::WEAKEN_PAWNS, ANYWHERE, "center.tension", 0, "Pawns can take each other in the center"},
        {K::WEAKEN_PAWNS, ANYWHERE, "your.pawn.tension", 0, "Your pawn on {at} and a pawn of theirs can take each other"},
        {K::WEAKEN_PAWNS, THEIRS | ANYWHERE, "their.pawn.neighbour_attacked", 1, "The only pawn that can protect their pawn on {at} is under attack"},
        {K::WEAKEN_PAWNS, THEIRS, "their.pawn.challenged", 3, "A pawn of yours can challenge theirs on {at}"},
        {K::WEAKEN_PAWNS, THEIRS, "their.pawn.lever", 3, "Their pawn on {at} can move up and challenge a pawn of yours"},

        {K::MAKE_HOLE, ANYWHERE, "your.bishop_alone_on_color", 0, "They have no bishop to challenge yours on {at}"},
        {K::MAKE_HOLE, EMPTY, "their.one_guard.attacked", 1, "Only one pawn of theirs can still guard {at}, and you attack that pawn"},
        {K::MAKE_HOLE, THEIRS | EMPTY | ANYWHERE, "their.one_guard.minor_looks", 2, "Your knight or bishop looks at {at}, and only one pawn of theirs can guard it"},
        {K::MAKE_HOLE, THEIRS | EMPTY | ANYWHERE, "their.one_guard.outnumbered", 2, "More of your pieces than theirs look at {at}, and only one pawn can guard it"},

        {K::GUARD_PAWN, OUR_PAWNS, "your.pawn.weak_outnumbered", 0, "Your weak pawn on {at} has more attackers than protectors"},
        {K::GUARD_PAWN, OUR_PAWNS, "your.pawn.weak_can_guard", 0, "Your weak pawn on {at} is under attack, and one more piece can protect it in one move"},
        {K::GUARD_PAWN, OURS | ANYWHERE, "your.pawns.two_weak", 1, "You have two or more weak pawns"},

        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_attacked", 0, "Your weak pawn on {at} is under attack"},
        {K::FIX_PAWN, ANYWHERE, "their.king.can_reach_weak", 0, "Their king is close to a weak pawn of yours"},
        {K::FIX_PAWN, OUR_PAWNS, "your.pawn.weak_advanced", 1, "Your weak pawn on {at} has come past the middle, where it's hard to protect"},
        {K::FIX_PAWN, ANYWHERE, "your.pawns.two_weak", 2, "You have two or more weak pawns"},

        {K::TRADE_GUARD, THEIRS | ANYWHERE, "their.bishop_guards_holes", 0, "Their bishop on {at} is the only one that can guard several weak squares"},
        {K::TRADE_GUARD, ANYWHERE, "your.can_trade.bishop", 1, "Your bishop on {at} can be traded for theirs"},

        {K::ATTACK_KING, OURS | THEIRS | ANYWHERE, "their.king.attackers1", 1, "One of your pieces looks at their king already"},

        {K::PAWN_STORM, THEIRS, "their.pawn.tension", 0, "Their pawn on {at} and a pawn of yours can take each other"},
        {K::PAWN_STORM, ANYWHERE, "kings.opposite", 1, "The kings are on opposite sides, so your pawns can run at theirs without leaving your own"},
        {K::PAWN_STORM, OUR_PAWNS | ANYWHERE, "your.pawn.runner_ahead", 3, "Your pawn on {at}, in front of their king, has come far already"},
        {K::PAWN_STORM, OUR_PAWNS | ANYWHERE, "your.pawn.runner_rook", 3, "Your pawn on {at}, in front of their king, has a rook behind it"},
        {K::PAWN_STORM, OUR_PAWNS | ANYWHERE, "your.pawn.rook_pawn_near_king", 3, "Your rook pawn on {at} can run at their king's pawns"},
        {K::PAWN_STORM, OUR_PAWNS | ANYWHERE, "your.pawn.runner", 3, "Your pawn on {at} stands in front of their king, and your own king is elsewhere"},
        {K::PAWN_STORM, EMPTY, "your.pawn_step.takes_squares", 4, "From {at} your pawn takes a square away from a knight or bishop"},
        {K::PAWN_STORM, EMPTY, "your.pawn_step.held", 4, "You control {at} more than they do"},
        {K::PAWN_STORM, EMPTY, "their.hole.near_king", 5, "Their pawns can't guard {at}, next to their king"},
        {K::PAWN_STORM, THEIRS | ANYWHERE, "their.pawn.makes_air", 6, "Their king has no way off the back rank"},

        {K::TRADE_QUEENS, ANYWHERE, "your.pieces.queens_meet", 0, "The queens can take each other"},
        {K::TRADE_QUEENS, OURS | ANYWHERE, "your.can_trade.queen", 0, "Your queen can be traded for theirs"},
        {K::TRADE_QUEENS, OURS | ANYWHERE, "your.attacked.queen", 0, "Your queen is attacked"},
        {K::TRADE_QUEENS, THEIRS | ANYWHERE, "their.attacked.queen", 0, "Their queen is attacked"},
        {K::TRADE_QUEENS, THEIRS | ANYWHERE, "their.can_trade.queen", 0, "The queens can be traded"},
        {K::TRADE_QUEENS, ANYWHERE, "queens.facing", 1, "The queens stand on one line, with little between them"},

        {K::TRADE_PIECES, THEIRS, "their.can_trade.rook", 0, "Their rook on {at} can be traded for yours"},
        {K::TRADE_PIECES, THEIRS, "their.can_trade.bishop", 0, "Their bishop on {at} can be traded for yours"},
        {K::TRADE_PIECES, THEIRS, "their.can_trade.knight", 0, "Their knight on {at} can be traded for yours"},
        {K::TRADE_PIECES, OURS, "your.can_take_equal.knight", 0, "Your knight on {at} can take a piece worth as much"},
        {K::TRADE_PIECES, OURS | ANYWHERE, "your.material.pawn_up", 1, "You're a pawn ahead"},

        {K::PAWN_BREAK, OUR_PAWNS, "your.pawn.lever_at_base", 0, "Your pawn on {at} can challenge the pawn that holds up their chain"},
        {K::PAWN_BREAK, OUR_PAWNS | ANYWHERE, "your.pawn.safe_lever", 0, "Your pawn on {at} can challenge a pawn from a protected square"},
        {K::PAWN_BREAK, OUR_PAWNS | ANYWHERE, "your.pawn.lever", 0, "Your pawn on {at} can move up and challenge a pawn"},

        {K::CENTER, OUR_PAWNS, "your.pawn.can_take_pawn", 0, "Your pawn on {at} can take a pawn"},
        {K::CENTER, ANYWHERE, "center.tension", 0, "Pawns can take each other in the center"},
        {K::CENTER, THEIRS | ANYWHERE, "their.pawn.tension", 0, "Their pawn on {at} and a pawn of yours can take each other"},
        {K::CENTER, EMPTY, "your.pawn_step.hits_piece", 1, "From {at} your pawn attacks a piece"},
        {K::CENTER, EMPTY, "your.pawn_step.fixes", 1, "On {at} your pawn blocks a pawn of theirs"},
        {K::CENTER, EMPTY, "your.pawn_step.then_lever", 1, "From {at} your pawn can challenge a pawn with the next step"},
        {K::CENTER, OUR_PAWNS, "your.pawn.in_way_of_bishop", 3, "Your pawn on {at} stands in the way of your bishop or queen"},
        {K::CENTER, OUR_PAWNS | ANYWHERE, "your.pawn.center_can_advance", 4, "Your center pawn on {at} can move up safely"},
        {K::CENTER, OUR_PAWNS, "your.pawn.one_guard_from_passed", 5, "Only one pawn of theirs stops your pawn on {at} from being passed"},
        {K::CENTER, OUR_PAWNS | ANYWHERE, "your.pawn.candidate", 5, "Your pawn on {at} can become passed with help from its neighbours"},

        {K::WING_PAWNS, OUR_PAWNS, "your.pawn.can_take_pawn", 0, "Your pawn on {at} can take a pawn"},
        {K::WING_PAWNS, THEIRS, "their.pawn.can_take_pawn", 0, "Their pawn on {at} can take one of yours"},
        {K::WING_PAWNS, THEIRS | ANYWHERE, "their.pawn.tension", 0, "Their pawn on {at} and a pawn of yours can take each other"},
        {K::WING_PAWNS, OUR_PAWNS | ANYWHERE, "your.pawn.tension", 0, "Your pawn on {at} and a pawn of theirs can take each other"},
        {K::WING_PAWNS, THEIRS, "their.pawn.lever", 0, "Their pawn on {at} can move up and challenge a pawn of yours"},
        {K::WING_PAWNS, EMPTY, "your.pawn_step.hits_piece", 1, "From {at} your pawn attacks a piece"},
        {K::WING_PAWNS, THEIRS, "their.kickable.queen", 1, "A pawn of yours can attack their queen on {at}"},
        {K::WING_PAWNS, THEIRS, "their.kickable.knight", 1, "A pawn of yours can attack their knight on {at}"},

        {K::BISHOP_PAIR, OURS | ANYWHERE, "your.knight_takes_bishop", 0, "Your knight on {at} can take a bishop"},
        {K::BISHOP_PAIR, THEIRS | ANYWHERE, "their.bishop_by_knight", 0, "Your knight attacks their bishop on {at}"},
        {K::BISHOP_PAIR, THEIRS | ANYWHERE, "their.attacked.bishop", 0, "You attack their bishop on {at}"},
        {K::BISHOP_PAIR, THEIRS, "their.hanging.bishop", 1, "Their bishop on {at} can be taken for free, or by something worth less"},
        {K::BISHOP_PAIR, ANYWHERE, "their.outnumbered.bishop", 1, "Their bishop on {at} has more attackers than protectors"},

        {K::IMPROVE_PIECE, OURS | ANYWHERE, "your.shut_in.queen", 0, "Your queen on {at} is shut in by your own pawns and pieces"},
        {K::IMPROVE_PIECE, OURS | ANYWHERE, "your.cramped.knight", 0, "Your knight on {at} has few squares to go to"},
        {K::IMPROVE_PIECE, OURS, "your.cramped.queen", 0, "Your queen on {at} has few squares to go to"},
        {K::IMPROVE_PIECE, ANYWHERE, "your.at_home.queen", 0, "Your queen is still on the back rank"},
        {K::IMPROVE_PIECE, EMPTY, "their.camp.entry", 1, "Your rook or queen can safely go to {at}, in their camp"},
        {K::IMPROVE_PIECE, OURS, "your.only_passive.queen", 2, "Your queen on {at} reaches no square in their half of the board"},
        {K::IMPROVE_PIECE, OURS, "your.only_passive.rook", 2, "Your rook on {at} reaches no square in their half of the board"},
        {K::IMPROVE_PIECE, ANYWHERE, "your.only_passive.knight", 2, "Your knight on {at} reaches no square in their half of the board"},
        {K::IMPROVE_PIECE, ANYWHERE, "your.on_rim.knight", 3, "Your knight on {at} stands on the edge of the board"},
        {K::IMPROVE_PIECE, ANYWHERE, "your.on_rim.queen", 3, "Your queen on {at} stands on the edge of the board"},

        {K::ACTIVE_KING, EMPTY, "your.king_walk.hits_loose", 0, "From {at} your king attacks a pawn that nothing protects"},
        {K::ACTIVE_KING, EMPTY, "your.king_walk.hits_pawn", 0, "From {at} your king attacks a pawn that no pawn protects"},
        {K::ACTIVE_KING, EMPTY, "your.king_walk.stops_passer", 0, "On {at} your king stands in the way of their passed pawn"},
        {K::ACTIVE_KING, EMPTY, "their.before_passer", 0, "{at} is right in front of their passed pawn"},
        {K::ACTIVE_KING, THEIRS, "their.pawn.passed", 0, "Their pawn on {at} is passed, so it has to be dealt with"},
        {K::ACTIVE_KING, THEIRS, "their.pawn.outnumbered", 0, "Their pawn on {at} has more attackers than protectors"},
        {K::ACTIVE_KING, ANYWHERE, "your.king.on_edge", 1, "Your king is on the edge of the board, where it does little"},
        {K::ACTIVE_KING, ANYWHERE, "your.king.passive", 1, "Your king is still at home"},
        {K::ACTIVE_KING, EMPTY, "their.hole.no_minor_guard", 2, "No pawn, knight or bishop of theirs guards {at}"},
        {K::ACTIVE_KING, ANYWHERE, "your.king.left_alone", 2, "None of their pieces looks at your king, so it can walk"},
        {K::ACTIVE_KING, ANYWHERE, "your.king.way_to_center", 3, "Your king has a safe way to the center"},
        {K::ACTIVE_KING, EMPTY | ANYWHERE, "your.king_walk.center", 3, "Your king can walk to {at}, nearer to the center"},
        {K::ACTIVE_KING, ANYWHERE, "your.king.can_step_up", 3, "Your king can safely step forward"},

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
    };
    return RULES;
}

const std::vector<ReasonPair>& reason_pairs() {
    using K = IdeaKind;
    static const std::vector<ReasonPair> PAIRS = {
        // How often the idea stayed with both, only the first, only the second, neither:
        {K::TRADE_GUARD, "their.bishop_guards_holes", "your.can_trade.bishop"},      // 53%  24%   2%   8%
        {K::MAKE_PASSED, "their.pawn.hanging", "your.pawn.one_guard_from_passed"},   // 55%  20%  28%  13%
        {K::MAKE_PASSED, "their.pawn.hanging", "your.pawn.majority"},                // 46%  28%  22%  18%
        {K::TRADE_PIECES, "your.material.pawn_up", "their.can_trade.rook"},          // 89%  60%  38%  27%
    };
    return PAIRS;
}

Bitboard idea_where(const Board& start, Color side, const Idea& idea) {
    const Bitboard pawns = start.pieces(side, PAWN), pieces = start.pieces(side) & ~pawns;
    Bitboard to = 0;
    for (Move m : idea.moves) to |= square_bb(m.to());
    return (idea.actors & pieces) | ((idea.actors | idea.about) & pawns) | ((idea.about | idea.squares | to) & ~pieces & ~pawns);
}

static int from_center(Square s) { return std::max(std::abs(2 * file_of(s) - 7), std::abs(2 * rank_of(s) - 7)) / 2; }

std::vector<Match> match_rules(const Board& start, const Idea& idea) {
    // The rules with their causes, looked up once.
    static const std::vector<std::pair<const ReasonRule*, const Cause*>> rules = [] {
        std::map<std::string, const Cause*> byKey;
        for (const Cause& c : all_causes()) byKey[c.key] = &c;
        std::vector<std::pair<const ReasonRule*, const Cause*>> all;
        for (const ReasonRule& r : reason_rules()) all.push_back({&r, byKey.count(r.cause) ? byKey[r.cause] : nullptr});
        return all;
    }();
    const Color us = start.side_to_move();
    const Bitboard where = idea_where(start, us, idea);
    const Scene scene(start);

    std::vector<Match> found;
    std::vector<int> told;
    for (const auto& [line, cause] : rules) {
        const ReasonRule& rule = *line;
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
        // Being far from the center is no reason to go to another edge.
        if (idea.kind == IdeaKind::ACTIVE_KING && idea.squares && std::string_view(rule.cause).starts_with("your.king.")
            && from_center(Square(std::countr_zero(idea.squares))) >= from_center(start.king_square(us))) continue;
        if (!at) continue;

        // One square is enough to tell: best one that the idea goes to, or
        // else one of the pieces that carry it out.
        if (at & idea.squares) at &= idea.squares;
        else if (at & idea.actors) at &= idea.actors;
        found.push_back({line, cause, cause->unit == Unit::BOARD ? NO_SQUARE : Square(std::countr_zero(at))});
        told.push_back(rule.group);
    }
    return found;
}

std::vector<Reason> find_reasons(const Board& start, const Idea& idea, int most) {
    std::vector<Match> matches = match_rules(start, idea);
    // A pair that counts together comes first, side by side.
    bool paired = false;
    auto is = [](const char* key) { return [key](const Match& m) { return std::string_view(m.rule->cause) == key; }; };
    for (const ReasonPair& pair : reason_pairs()) {
        if (pair.idea != idea.kind || most < 2) continue;
        const auto first = std::find_if(matches.begin(), matches.end(), is(pair.first));
        if (first == matches.end() || std::none_of(matches.begin(), matches.end(), is(pair.second))) continue;
        std::rotate(matches.begin(), first, first + 1);
        const auto second = std::find_if(matches.begin(), matches.end(), is(pair.second));
        std::rotate(matches.begin() + 1, second, second + 1);
        paired = true;
        break;
    }

    std::vector<Reason> found;
    for (const Match& m : matches) {
        if (int(found.size()) >= most) break;
        const bool onSquares = m.cause->unit == Unit::PIECE || m.cause->unit == Unit::SQUARE;
        Reason reason{m.rule->text, onSquares ? square_bb(m.at) : 0, paired && found.size() == 1};
        auto fill = [&](const std::string& slot, const std::string& with) {
            const std::size_t k = reason.text.find(slot);
            if (k != std::string::npos) reason.text.replace(k, slot.size(), with);
        };
        if (m.at != NO_SQUARE) {
            fill("{at}", square_to_string(m.at));
            fill("{file}", std::string(1, char('a' + file_of(m.at))));
        }
        found.push_back(std::move(reason));
    }
    return found;
}
