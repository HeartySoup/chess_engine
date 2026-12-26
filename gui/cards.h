#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QStyle>

#include <functional>

// The parts that the Plan tab and the Habits tab are made of: texts and cards
// that can be clicked. The style sheet (#planPart) gives them a background,
// and another one while they are the chosen one.

class PartLabel : public QLabel {
public:
    std::function<void()> clicked;

    explicit PartLabel(const QString& text) : QLabel(text) {
        setObjectName("planPart");
        setWordWrap(true);
        setTextFormat(Qt::PlainText);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && clicked) clicked();
    }
};

// A card: a few rows with a small word in front of each. Clicks on the labels
// inside come through to the card, as labels don't use them.
class RowCard : public QFrame {
public:
    std::function<void()> clicked;

    RowCard() {
        setObjectName("planPart");
        rows = new QGridLayout(this);
        rows->setContentsMargins(9, 7, 9, 7);
        rows->setHorizontalSpacing(8);
        rows->setVerticalSpacing(4);
        rows->setColumnStretch(1, 1);
        set_tag_width(58);
    }
    void set_tag_width(int width) { rows->setColumnMinimumWidth(0, width); }  // so that the texts of all cards line up
    // Without a word the text is as wide as the card.
    QLabel* add_row(const QString& word, const QString& text, const char* name) {
        auto* label = new QLabel(text);
        label->setObjectName(name);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        const int row = rows->rowCount();
        if (word.isEmpty()) {
            rows->addWidget(label, row, 0, 1, 2);
            return label;
        }
        auto* tag = new QLabel(word);
        tag->setObjectName("cardTag");
        rows->addWidget(tag, row, 0, Qt::AlignTop);
        rows->addWidget(label, row, 1);
        return label;
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && clicked) clicked();
    }

private:
    QGridLayout* rows;
};

inline void set_chosen(QWidget* part, bool chosen) {
    part->setProperty("chosen", chosen);
    part->style()->unpolish(part);  // the style sheet looks at it again
    part->style()->polish(part);
}

// Qt would show new parts one after the other, and measure them later. For a
// moment the cards would be squashed into the height that there was before. So
// after showing them all, this has them measured at once. `inside` is the
// widget they are in, the one that a scroll area scrolls.
inline void settle_parts(QWidget* inside) {
    QEvent changed(QEvent::LayoutRequest);
    QCoreApplication::sendEvent(inside, &changed);  // the scroll area listens to it, too
}
