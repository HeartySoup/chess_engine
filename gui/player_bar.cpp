#include "player_bar.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>

#include "looks.h"
#include "pieces.h"
#include "style.h"

namespace {

// How many of each a side starts with, and what they are worth, in pawns.
constexpr int START[5] = { 8, 2, 2, 2, 1 };
constexpr int WORTH[5] = { 1, 3, 3, 5, 9 };

}  // namespace

PlayerBar::PlayerBar(Color side, QWidget* parent) : QWidget(parent), color(side) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void PlayerBar::set_side(Color newSide) {
    color = newSide;
    update();
}

void PlayerBar::set_player(const QString& newName, const QString& newRating) {
    name = newName;
    rating = newRating;
    update();
}

void PlayerBar::set_position(const Board& board) {
    std::array<int, 5> mine{}, theirs{};  // pieces on the board, by type
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece piece = board.piece_on(Square(s));
        if (piece == NO_PIECE || type_of(piece) == KING) continue;
        (color_of(piece) == color ? mine : theirs)[type_of(piece)]++;
    }
    int material = 0;
    for (int t = 0; t < 5; ++t) {
        // A pawn that became a queen: the pawn counts as taken, the queen not.
        taken[t] = std::max(0, START[t] - theirs[t]);
        material += WORTH[t] * (mine[t] - theirs[t]);
    }
    ahead = std::max(0, material);
    toMove = board.side_to_move() == color;
    update();
}

void PlayerBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Colors& c = colors();
    const double h = height(), box = h - 6;
    // Behind this one there can be night or day: it brings its own background.
    const double round = is_look(LookId::CLASSIC) ? 4 : 12;
    if (!is_look(LookId::CLASSIC)) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(c.panel);
        // As wide as the name, or as the pieces under it.
        QFont bold = painter.font();
        bold.setPixelSize(14);
        bold.setBold(true);
        const QString words = (name.isEmpty() ? QString("White") : name) + (rating.isEmpty() ? QString() : "  (" + rating + ")");
        double pieces = 0;
        for (const int count : taken) if (count) pieces += h * 0.5 * (count * 0.45 + 0.6);
        const double wide = box + 34 + std::max<double>(QFontMetricsF(bold).horizontalAdvance(words), pieces + 24);
        painter.drawRoundedRect(QRectF(0, 0, std::min<double>(wide, width()), h), round, round);
        painter.translate(4, 0);
    }

    // The square with the letter, white or black like the player's pieces.
    const QRectF square(1.5, 3, box, box);
    painter.setPen(toMove ? QPen(c.accent, 2.5) : Qt::NoPen);
    painter.setBrush(color == WHITE ? c.evalWhite : c.evalBlack);
    const double corner = round > 10 ? 8 : 4;
    painter.drawRoundedRect(square, corner, corner);
    QFont font = painter.font();
    font.setPixelSize(int(box * 0.5));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(color == WHITE ? c.evalBlack : c.evalWhite);
    const QString shown = name.isEmpty() ? (color == WHITE ? "White" : "Black") : name;
    painter.drawText(square, Qt::AlignCenter, shown.left(1).toUpper());

    // The name, and the rating after it in grey.
    double x = square.right() + 9;
    font.setPixelSize(14);
    painter.setFont(font);
    painter.setPen(c.pageText);
    // In a pill, a name with nothing under it belongs in the middle.
    const bool alone = round > 4 && ahead <= 0 && std::ranges::all_of(taken, [](int count) { return count == 0; });
    const QRectF top(x, alone ? 0 : 2, width() - x, alone ? h : h / 2 + 1);
    const QString cut = painter.fontMetrics().elidedText(shown, Qt::ElideRight, int(width() - x - 60));
    painter.drawText(top, Qt::AlignLeft | Qt::AlignVCenter, cut);
    const double nameWidth = painter.fontMetrics().horizontalAdvance(cut);
    if (!rating.isEmpty()) {
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(c.pageMuted);
        painter.drawText(top.adjusted(nameWidth + 6, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, "(" + rating + ")");
    }

    // Under the name: the pieces taken, the same kind close together.
    const double piece = h * 0.5, row = h - piece;
    const Color their = color == WHITE ? BLACK : WHITE;
    const bool edged = their == BLACK && c.dark && !is_look(LookId::CLASSIC);
    for (int t = 0; t < 5; ++t) {
        if (taken[t] == 0) continue;
        for (int i = 0; i < taken[t]; ++i) {
            if (edged) draw_piece_edge(painter, make_piece(their, PieceType(t)), QRectF(x, row, piece, piece), c.pageMuted);
            draw_piece(painter, make_piece(their, PieceType(t)), QRectF(x, row, piece, piece));
            x += piece * 0.45;
        }
        x += piece * 0.6;
    }
    if (ahead > 0) {
        font.setPixelSize(12);
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(c.pageMuted);
        painter.drawText(QRectF(x, row, 40, piece), Qt::AlignLeft | Qt::AlignVCenter, QString("+%1").arg(ahead));
    }
}
