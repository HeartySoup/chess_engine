#include "board_tags.h"

#include <algorithm>

#include "plan_story.h"
#include "words.h"

QString label_tip(const Board& b, const BoardLabel& label, const std::string& plan) {
    const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
    // (A table keeps the tip from getting as wide as the screen.)
    QString tip = QString("<table width=\"330\"><tr><td><b>%1</b>: %2<br><i>%3</i>").arg(label_name(label.kind), text(label_piece(b, label)), text(label_meaning(label.kind)));
    tip += QString("<p style=\"margin-top:6px; margin-bottom:0\">%1</p>").arg(text(label.here));
    if (!label.hidden.empty()) tip += QString("<p style=\"margin-top:6px; margin-bottom:0\">%1</p>").arg(text(label.hidden));
    if (!plan.empty()) tip += QString("<p style=\"margin-top:6px; margin-bottom:0\"><b>In the plan:</b> %1</p>").arg(text(plan));
    return tip + "</td></tr></table>";
}

std::vector<BoardTag> board_tags(const Board& b, const std::vector<BoardLabel>& known, const std::vector<BoardLabel>& drawn, Color side, const Board& shown, const GamePlan* plan) {
    std::vector<BoardTag> tags;
    const auto same = [](const BoardLabel& x, const BoardLabel& y) { return x.square == y.square && x.kind == y.kind; };
    // What the plan is about may have a label that only the plan knows.
    std::vector<BoardLabel> labels = known;
    for (const BoardLabel& d : drawn)
        if (std::none_of(known.begin(), known.end(), [&](const BoardLabel& l) { return same(d, l); })) labels.insert(labels.begin(), d);
    for (const BoardLabel& l : labels) {
        if (b.piece_on(l.square) != shown.piece_on(l.square)) continue;
        // Three things about one square are enough to read.
        if (std::count_if(tags.begin(), tags.end(), [&](const BoardTag& t) { return t.square == l.square; }) >= 3) continue;
        const bool sign = std::any_of(drawn.begin(), drawn.end(), [&](const BoardLabel& d) { return same(d, l); });
        tags.push_back({l.square, label_name(l.kind), l.good == side, sign, label_tip(b, l, plan ? plan_link(*plan, l).text : "")});
    }
    return tags;
}
