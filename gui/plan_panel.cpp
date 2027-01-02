#include "plan_panel.h"

#include <algorithm>
#include <cmath>

#include <QAbstractTextDocumentLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

#include "cards.h"
#include "line_label.h"
#include "move_paths.h"
#include "notation.h"
#include "style.h"

namespace {

// A paragraph, or a row: what is on the board, an arrow, and what to do about it.
// The moves in it can be clicked, if there is a way to them (move_paths.h).
class RecapPart : public PartLabel {
public:
    std::function<void(bool)> pointed;
    std::function<void(const std::vector<Move>&)> played;

    RecapPart(const Recap::Part& of, const Recap& recap) : PartLabel(""), part(of) {
        if (!part.name.empty()) setObjectName("planLink"), setProperty("good", part.good), setProperty("key", part.key);
        if (part.key) setToolTip("The best line does something about this.");
        setTextFormat(Qt::RichText);
        setIndent(0);  // or Qt adds one, because of the border
        const MovePaths paths = move_paths(recap, part);
        ways = paths.text;
        ways.push_back(paths.name);
        setMouseTracking(true);  // to know the move under the mouse
        write();
    }
    // The board has got to this place: the move in the text stands out.
    void set_place(const std::vector<Move>& moves) {
        place = moves;
        write();
    }

    // Qt takes the room at the sides off twice, and then leaves an empty row.
    int heightForWidth(int width) const override {
        ensurePolished();
        const QSize sides = size() - contentsRect().size();
        QTextDocument words;
        lay_out(words, width - sides.width());
        return int(std::ceil(words.size().height())) + sides.height();
    }
    // Does it fit into one row this wide?
    bool short_enough(int width) const {
        ensurePolished();
        QTextDocument words;
        lay_out(words, 10000);
        return words.idealWidth() + 24 <= width;  // (with the room at its sides)
    }
    // Which of its moves is there; -1 for none.
    int move_at(QPointF at) const {
        QTextDocument words;
        lay_out(words, contentsRect().width());
        const QString link = words.documentLayout()->anchorAt(at - contentsRect().topLeft());
        return link.isEmpty() ? -1 : link.toInt();
    }

protected:
    void enterEvent(QEnterEvent*) override { if (pointed) pointed(true); }
    void leaveEvent(QEvent*) override { set_over(-1); if (pointed) pointed(false); }
    void mouseMoveEvent(QMouseEvent* event) override { set_over(move_at(event->position())); }
    void mousePressEvent(QMouseEvent* event) override {
        const int at = event->button() == Qt::LeftButton ? move_at(event->position()) : -1;
        if (at < 0 || !played) return PartLabel::mousePressEvent(event);
        const std::vector<Move> way = ways[at];  // (the click may be the end of this row)
        played(way);
    }

private:
    void lay_out(QTextDocument& words, int width) const {
        words.setDefaultFont(font());
        words.setDocumentMargin(0);
        words.setHtml(text());
        words.setTextWidth(std::max(1, width));
    }
    void set_over(int at) {
        if (at == over) return;
        over = at;
        write();
    }
    // "**19... Nxe3** trades": what stands between two stars becomes bold. A
    // number stays with its move, also at the end of a row.
    QString move_html(const std::string& text, int index) const {
        const QString words = "<b>" + QString::fromStdString(text).toHtmlEscaped().replace(". ", ".&nbsp;").replace("-", QChar(0x2011)) + "</b>";  // (a move stays on one line, "O-O" too)
        const std::vector<Move>& way = ways[index];
        if (way.empty()) return words;
        const Colors& c = colors();
        const QString look = way == place ? "color:" + c.onAccent.name() + ";background-color:" + c.accent.name() : index == over ? "color:" + c.text.name() + ";text-decoration:underline" : "color:" + c.text.name() + ";text-decoration:none";
        return QString("<a href=\"%1\" style=\"%2\">%3</a>").arg(index).arg(look, words);
    }
    void write() {
        QString html;
        if (!part.has.empty()) {
            html = "<b>" + QString::fromStdString(part.has).toHtmlEscaped() + "</b>";
            if (!part.detail.empty()) html += ": " + QString::fromStdString(part.detail).toHtmlEscaped();
        } else if (!part.name.empty()) {
            const std::size_t more = part.name.find(" (");
            html = move_html(part.name.substr(0, more), int(ways.size()) - 1);
            // Bold is what matters: the best line does something about it.
            if (part.kind == Recap::Part::SIGHT && !part.key) html = QString::fromStdString(part.name).toHtmlEscaped();
            if (more != std::string::npos) html += QString::fromStdString(part.name.substr(more)).toHtmlEscaped();
            if (!part.text.empty()) html += part.leads ? QString::fromUtf8(" \u2192 ") : QString(": ");
        }
        bool move = false;
        int index = 0;
        for (std::size_t from = 0;;) {
            const std::size_t to = part.text.find("**", from);
            const std::string piece = part.text.substr(from, to == std::string::npos ? to : to - from);
            html += move ? move_html(piece, index++) : QString::fromStdString(piece).toHtmlEscaped();
            if (to == std::string::npos) break;
            move = !move, from = to + 2;
        }
        if (html != text()) setText(html);
        setCursor(over >= 0 || (clicked && over < 0) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    Recap::Part part;
    std::vector<std::vector<Move>> ways;  // to the moves in the text, and to the one in the name
    std::vector<Move> place;
    int over = -1;
};

// Holds a few rows: the best move, or anything that needs room at its sides.
QVBoxLayout* rows_in(QWidget* box, int side, int above) {
    auto* rows = new QVBoxLayout(box);
    rows->setContentsMargins(side, above, side, above);
    rows->setSpacing(2);
    return rows;
}
// Who has what stands in two columns, or in one if only one side has something.
bool in_column(const Recap::Part& part) { return part.kind == Recap::Part::LINK && !part.has.empty(); }
bool has_any(const Recap& recap, bool good) { return std::any_of(recap.parts.begin(), recap.parts.end(), [&](const Recap::Part& p) { return in_column(p) && p.good == good; }); }
// What else is on the board comes after them, under its own small caption.
bool also_there(const Recap::Part& part) { return part.heading == Recap::BOARD && part.kind != Recap::Part::STAND && !in_column(part) && !part.main; }
constexpr int BETWEEN = 8;  // the two columns
constexpr int CAPTION = 18;  // about what "You have" takes
constexpr int GAP = 8;  // between two sections
constexpr int HEADING = 32;  // about what the name of a section takes, with the gap above it
constexpr int NEARLY = 12;   // if it may fit, look

}  // namespace

PlanPanel::PlanPanel() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 8, 0, 0);
    column->setSpacing(8);
    auto* buttons = new QHBoxLayout;
    sideDot = new QLabel;
    sideDot->setObjectName("planDot");
    sideDot->setFixedSize(16, 16);
    buttons->addWidget(sideDot);
    sideLabel = new QLabel;
    sideLabel->setObjectName("planSide");
    sideLabel->setToolTip("The plan is always for the side to move.");
    set_side(WHITE);
    buttons->addWidget(sideLabel, 1);
    backButton = new QPushButton;
    backButton->setObjectName("planBack");
    backButton->setToolTip("You're trying out moves. This goes back to the position that the plan is for.");
    connect(backButton, &QPushButton::clicked, this, &PlanPanel::back_wanted);
    backButton->hide();
    buttons->addWidget(backButton);
    auto* findButton = new QPushButton("Find the plan");
    findButton->setToolTip("What should the side to move do here, and why? (P)");
    connect(findButton, &QPushButton::clicked, this, &PlanPanel::plan_wanted);
    findButton->setObjectName("planFind");
    buttons->addWidget(findButton);
    labelsButton = new QPushButton("Labels");
    labelsButton->setObjectName("labels");
    labelsButton->setCheckable(true);
    labelsButton->setChecked(true);
    labelsButton->setToolTip("Signs on the pieces: what's pinned, loose, a target... Point at a piece to read what it means.");
    connect(labelsButton, &QPushButton::toggled, this, &PlanPanel::labels_wanted);
    labelsButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);  // the plan is the main thing
    buttons->addWidget(labelsButton);
    column->addLayout(buttons);

    inside = new QWidget;
    inside->setObjectName("planInside");
    rows = new QVBoxLayout(inside);
    rows->setContentsMargins(0, 0, 6, 0);
    rows->setSpacing(2);
    scroll = new QScrollArea;
    scroll->setWidget(inside);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column->addWidget(scroll, 1);
    show_hint();
}

void PlanPanel::set_side(Color side) {
    sideLabel->setText(side == WHITE ? "Plan for White" : "Plan for Black");
    sideDot->setProperty("side", side == WHITE ? "white" : "black");
    sideDot->style()->unpolish(sideDot);  // the style sheet looks at it again
    sideDot->style()->polish(sideDot);
}

void PlanPanel::clear() {
    while (QLayoutItem* item = rows->takeAt(0)) {
        // Later, not now: this can be called from a click on one of them.
        if (QWidget* w = item->widget()) {
            for (QWidget* part : w->findChildren<QWidget*>()) part->hide();
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    into = rows;
    beside = nullptr;
    parts.clear();
    content.clear();
    told.clear();
    planningLabel = nullptr;
    filled = false;
    if (chosen >= 0) Q_EMIT marks_wanted(0, {});
    chosen = -1;
}

void PlanPanel::show_message(const QString& text) {
    clear();
    add_text(text, "hint");
    rows->addStretch();
    settle_parts(inside);
}

void PlanPanel::show_hint() {
    show_message("What is going on here? Explains the position like a recap, in the order to think in a game. First look at what's on the board, then ask what the other side wants, and only then choose a move.\n\nThe signs on the board say what stands out already. Point at any piece to see what's known about it.");
}

void PlanPanel::show_progress(double done) {
    show_message(QString("Thinking it through... %1%").arg(int(done * 100)));
}

void PlanPanel::show_planning(double done) {
    if (planningLabel) planningLabel->setText(QString("Working out the longer plan... %1%").arg(int(done * 100)));
}

void PlanPanel::add_text(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    label->setIndent(0);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    into->addWidget(label);
    label->show();
}

void PlanPanel::set_labels_on(bool on) {
    const QSignalBlocker quiet(labelsButton);
    labelsButton->setChecked(on);
}

void PlanPanel::set_place(const std::vector<Move>& played, const QString& back) {
    backButton->setVisible(!back.isEmpty());
    if (!back.isEmpty()) backButton->setText(back);
    if (played == place) return;
    place = played;
    for (QWidget* row : told) static_cast<RecapPart*>(row)->set_place(place);
}

void PlanPanel::mark_chosen() {
    if (chosen >= 0) Q_EMIT marks_wanted(content[chosen].squares, content[chosen].moves);
    else Q_EMIT marks_wanted(0, {});
}

void PlanPanel::add_part(const Recap::Part& part) {
    auto* label = new RecapPart(part, shown);
    told.push_back(label);
    label->played = [this](const std::vector<Move>& way) { Q_EMIT line_clicked(way, int(way.size())); };
    if (part.squares || !part.moves.empty()) {
        const int index = int(parts.size());
        parts.push_back(label);
        content.push_back(part);
        label->setCursor(Qt::PointingHandCursor);
        label->pointed = [this, part](bool on) {
            if (on) Q_EMIT marks_wanted(part.squares, part.moves);
            else mark_chosen();
        };
        label->clicked = [this, index] {
            const int before = chosen;
            if (before >= 0) set_chosen(parts[before], false);
            chosen = before == index ? -1 : index;  // a second click takes it away again
            if (chosen >= 0) set_chosen(parts[index], true);
            mark_chosen();
        };
    }
    label->set_place(place);
    // Short rows about the board stand next to each other, two and two.
    label->setParent(inside);
    const bool narrow = part.kind == Recap::Part::SIGHT && label->short_enough(inside->width() / 2);
    if (narrow && beside) {
        beside->addWidget(label, 1);
        beside = nullptr;
    } else if (narrow) {
        auto* box = new QWidget;
        beside = new QHBoxLayout(box);
        beside->setContentsMargins(0, 0, 0, 0);
        beside->setSpacing(4);
        beside->addWidget(label, 1);
        into->addWidget(box);
        box->show();
    } else {
        beside = nullptr;
        into->addWidget(label);
    }
    label->show();
}

void PlanPanel::add_columns(const Recap& recap) {
    beside = nullptr;
    auto* const before = into;
    auto* box = new QWidget;
    auto* columns = new QHBoxLayout(box);
    columns->setContentsMargins(0, 2, 0, 2);
    columns->setSpacing(BETWEEN);
    before->addWidget(box);
    for (const bool good : {true, false}) {
        if (!has_any(recap, good)) continue;
        auto* column = new QVBoxLayout;
        column->setSpacing(rows->spacing());
        columns->addLayout(column, 1);
        into = column;
        add_text(good ? "You have" : recap.start.side_to_move() == WHITE ? "Black has" : "White has", "planHas");
        for (const Recap::Part& part : recap.parts) if (in_column(part) && part.good == good) add_part(part);
        column->addStretch();
    }
    into = before;
    box->show();
}

void PlanPanel::show_recap(const Recap& recap, bool planning, const QString& above) {
    // The same again (something else got ready): leave what is chosen alone.
    const auto text = [](const Recap& r) { std::string all = r.title; for (const Recap::Part& p : r.parts) all += "|" + p.name + p.text + p.has + p.detail + (p.key ? "*" : ""); return all; };
    if (filled && waiting == planning && note == above && text(shown) == text(recap)) return;
    shown = recap;
    waiting = planning;
    note = above;
    fit();
}

int PlanPanel::needs() const {
    return rows->hasHeightForWidth() ? rows->heightForWidth(inside->width()) : rows->sizeHint().height();
}
bool PlanPanel::fits() const { return needs() <= scroll->viewport()->height(); }

// Building all rows takes long, and most of a recap stays the same when a part of
// it goes. So each row is measured once, and the rest is adding up.
int PlanPanel::about(const Recap& recap) {
    const int width = inside->width();
    if (sizesWidth != width) sizes.clear(), sizesWidth = width;
    const int between = std::max(0, rows->spacing());
    int all = 0;
    std::string heading;
    bool open = false;  // a short row with room next to it
    const auto section = [&](const std::string& name) { if (name != heading) heading = name, all += HEADING + between; };
    // (The next moves come last, with the line.)
    std::vector<const Recap::Part*> parts;
    for (const Recap::Part& p : recap.parts) if (p.kind != Recap::Part::NEXT) parts.push_back(&p);
    for (const Recap::Part& p : recap.parts) if (p.kind == Recap::Part::NEXT) parts.push_back(&p);
    const int sides = int(has_any(recap, true)) + int(has_any(recap, false));
    int column[2] = {};
    for (const Recap::Part* each : parts) {
        const Recap::Part& part = *each;
        if (in_column(part)) {
            section(part.heading);
            const std::string key = std::string(sides == 2 ? "half" : "whole") + part.has + "|" + part.detail;
            auto size = sizes.find(key);
            if (size == sizes.end()) {
                RecapPart label(part, shown);
                label.setParent(inside);
                size = sizes.emplace(key, std::pair{label.heightForWidth(sides == 2 ? (width - BETWEEN) / 2 : width), false}).first;
            }
            column[part.good] += size->second.first + between;
            open = false;
            continue;
        }
        section(part.kind == Recap::Part::NEXT ? Recap::GOES_ON : part.heading);
        const std::string key = std::to_string(int(part.kind)) + (part.key ? "*" : "") + part.name + "|" + part.text;
        auto size = sizes.find(key);
        if (size == sizes.end()) {
            RecapPart label(part, shown);
            label.setParent(inside);
            size = sizes.emplace(key, std::pair{label.heightForWidth(width), part.kind == Recap::Part::SIGHT && label.short_enough(width / 2)}).first;
        }
        const auto [height, narrow] = size->second;
        if (narrow && open) { open = false; continue; }
        open = narrow;
        all += height + between;
    }
    if (sides) all += std::max(column[0], column[1]) + CAPTION + between + 4;
    if (sides && std::any_of(recap.parts.begin(), recap.parts.end(), also_there)) all += CAPTION + between;
    if (!recap.line.empty()) section(Recap::GOES_ON), all += HEADING;
    return all;
}

void PlanPanel::fit() {
    if (layout()) layout()->activate();  // the room there is now, and not the one before a tab was changed
    Recap recap = shown;
    // Always in the same size: rather a part less than smaller letters.
    fill(recap);
    // What isn't a row (the title, the card) is the difference to what it really needs.
    int more_than = 0;
    const auto room = [&](const Recap& r) { return about(r) + more_than <= scroll->viewport()->height() + NEARLY; };
    if (isVisible()) more_than = needs() - about(recap);
    while (isVisible() && !fits()) {
        bool less = false;
        do { if (!shorten(recap)) break; less = true; } while (!room(recap));
        if (!less) break;
        fill(recap);
        more_than = needs() - about(recap);
    }
    const auto in = [](const Recap& r, const Recap::Part& p) { return std::any_of(r.parts.begin(), r.parts.end(), [&](const Recap::Part& q) { return q.kind == p.kind && q.name == p.name && q.text == p.text; }); };
    // One part again, if there is room: after the last one of those before it that
    // is still there.
    const auto put_back = [&](std::size_t i) {
        Recap more = recap;
        std::size_t place = 0;
        for (std::size_t k = 0; k < more.parts.size(); ++k)
            for (std::size_t before = 0; before < i; ++before)
                if (shown.parts[before].kind == more.parts[k].kind && shown.parts[before].name == more.parts[k].name && shown.parts[before].text == more.parts[k].text) place = k + 1;
        more.parts.insert(more.parts.begin() + std::ptrdiff_t(place), shown.parts[i]);
        if (!room(more)) return;
        fill(more);
        if (fits()) recap = more; else fill(recap);
    };
    // Every part of one sort that fits. What matters most comes first.
    using P = Recap::Part;
    const auto put_all = [&](const auto& wanted) {
        for (std::size_t i = 0; i < shown.parts.size(); ++i) if (wanted(shown.parts[i]) && !in(recap, shown.parts[i])) put_back(i);
    };
    if (isVisible() && fits()) {
        // Who has what: it's what the plan is built on. One on each side.
        const auto one_each = [&] { put_all([&](const P& p) { return in_column(p) && !has_any(recap, p.good); }); };
        one_each();
        const auto one_missing = [&] { return (has_any(shown, true) && !has_any(recap, true)) || (has_any(shown, false) && !has_any(recap, false)); };
        if (one_missing()) {
            // Still not? What looks good but fails can be told without first
            // saying on the board that it looks good.
            const Recap before = recap;
            std::erase_if(recap.parts, [&](const P& p) { return p.kind == P::NOTICE && !p.moves.empty() && std::any_of(before.parts.begin(), before.parts.end(), [&](const P& q) { return q.kind == P::ALTERNATIVE && !q.moves.empty() && q.moves[0] == p.moves[0]; }); });
            one_each();
            if (one_missing()) fill(recap = before);
        }
        // What the plan builds on, and the pawn that it's all about, and what the move
        // does with it.
        put_all([](const P& p) { return p.whole && p.kind != P::PLAN; });
        put_all([](const P& p) { return p.main; });
        // The reasons for the plan.
        for (int rank = 9; rank >= 0; --rank) put_all([&](const P& p) { return p.kind == P::PLAN && !p.strength && !p.none && plan_rank(p) == rank; });
        // What the move does with what is there. (Not if it's about something that
        // isn't on the list any more.)
        put_all([&](const P& p) { return p.kind == P::USE && std::none_of(shown.parts.begin(), shown.parts.end(), [&](const P& q) { return (q.kind == P::NOTICE || q.kind == P::LINK) && !in_column(q) && q.name.substr(0, q.name.find(" (")) == p.name && !in(recap, q); }); });
        // The pawn or piece that matters most here (key_pieces.h).
        put_all([](const P& p) { return p.kind == P::NOTICE && p.tested; });
        // Which moves put a strength to work.
        put_all([](const P& p) { return p.kind == P::PLAN && p.strength && p.concrete; });
        // Trades that were tested, what else each side has, and what is generally
        // good with it.
        put_all([](const P& p) { return p.kind == P::PLAN && p.strength && !p.leads; });
        put_all(in_column);
        put_all([](const P& p) { return p.kind == P::PLAN && p.strength; });
        // Why there is no plan.
        put_all([](const P& p) { return p.none; });
        // And the moves: they go early, but there may be room again.
        if (recap.line.empty() && !shown.line.empty()) {
            recap.line = shown.line;
            if (!room(recap)) recap.line.clear();
            else if (fill(recap); !fits()) recap.line.clear(), fill(recap);
        }
    }
    filled = true;
}

void PlanPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (filled && event->size() != event->oldSize()) fit();
}
void PlanPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (filled) fit();
    // What's around it may still move when a tab is changed.
    QTimer::singleShot(0, this, [this] { if (filled && isVisible() && !fits()) fit(); });
}

void PlanPanel::fill(const Recap& recap) {
    clear();
    // In the order in which to think: look at the board, ask what they want, and
    // only then choose a move. So the move isn't given away before its turn. It
    // has the only card, so the eye finds it all the same.
    const auto& all = recap.parts;
    using P = Recap::Part;
    const QString line = QString::fromStdString(Recap::GOES_ON);
    QString above;
    const auto new_section = [&] {
        into = rows;
        if (rows->count()) rows->addSpacing(GAP);
    };
    const auto head = [&](const P& part) {
        const QString heading = QString::fromStdString(part.heading);
        if (heading == above) return;
        above = heading;
        new_section();
        if (part.kind != P::MOVE) return add_text(heading, "planHeading");
        auto* card = new QFrame;
        card->setObjectName("planBest");
        rows->addWidget(card);
        card->show();
        into = rows_in(card, 0, 5);
        add_text(QString::fromStdString(recap.title), "planHeadline");
    };
    if (!note.isEmpty()) add_text(note, "planNote");
    // Nothing but a title: the game is over.
    if (std::none_of(all.begin(), all.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; })) add_text(QString::fromStdString(recap.title), "planHeadline");
    // The next moves come last, together with the line to click through.
    const Recap::Part* next = nullptr;
    bool columns = false, listed = false;
    for (const Recap::Part& part : all) {
        if (part.kind == Recap::Part::NEXT) { next = &part; continue; }
        head(part);
        if (in_column(part)) {
            if (!listed) add_columns(recap);
            columns = listed = true;
            continue;
        }
        if (columns && also_there(part)) add_text("Also there", "planHas"), columns = false;
        if (part.kind == Recap::Part::STAND) add_text(QString::fromStdString(part.text), "planKind");
        else add_part(part);
    }
    if (waiting) {
        new_section();
        add_text("", "planBalance");
        planningLabel = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_planning(0);
    }
    if (next || !recap.line.empty()) new_section(), add_text(line, "planHeading");
    if (next) add_part(*next);
    if (!recap.line.empty()) {
        auto* moves = new LineLabel(2);
        moves->setObjectName("line");
        // (Five moves of each side: nobody sees further than that anyway.)
        const std::vector<Move> soon(recap.line.begin(), recap.line.begin() + std::min<std::size_t>(recap.line.size(), 10));
        moves->setText(QString::fromStdString(line_to_san(recap.start, soon)));
        moves->setToolTip("The engine's line. Click a move to play up to it.");
        moves->clicked = [this, line = recap.line](int count) { Q_EMIT line_clicked(line, count); };
        auto* box = new QWidget;  // so that it starts where the texts do
        rows_in(box, 8, 0)->addWidget(moves);
        rows->addWidget(box);
        box->show();
    }
    into = rows;
    rows->addStretch();
    settle_parts(inside);
}
