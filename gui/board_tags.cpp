#include "board_tags.h"

#include <algorithm>

#include "plan_story.h"
#include "words.h"

QString label_tip(const Board& b, const BoardLabel& label) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    // (A table keeps the tip from getting as wide as the screen.)
    QString tip = QString("<table width=\"330\"><tr><td><b>%1</b>: %2<br><i>%3</i>").arg(label_name(label.kind), text(label_piece(b, label)), text(label_meaning(label.kind)));
    tip += QString("<p style=\"margin-top:6px; margin-bottom:0\">%1</p>").arg(text(label.here));
    if (!label.hidden.empty()) tip += QString("<p style=\"margin-top:6px; margin-bottom:0\">%1</p>").arg(text(label.hidden));
    return tip + "</td></tr></table>";
}

std::vector<BoardTag> board_tags(const Board& b, const std::vector<BoardLabel>& labels, const std::vector<BoardLabel>& drawn, Color side, const Board& shown) {
    std::vector<BoardTag> tags;
    const auto same = [](const BoardLabel& x, const BoardLabel& y) { return x.square == y.square && x.kind == y.kind; };
    for (const BoardLabel& l : labels) {
        if (b.piece_on(l.square) != shown.piece_on(l.square)) continue;
        // Three things about one square are enough to read.
        if (std::count_if(tags.begin(), tags.end(), [&](const BoardTag& t) { return t.square == l.square; }) >= 3) continue;
        const bool sign = std::any_of(drawn.begin(), drawn.end(), [&](const BoardLabel& d) { return same(d, l); });
        tags.push_back({l.square, label_name(l.kind), l.good == side, sign, label_tip(b, l)});
    }
    return tags;
}
