#include "setup_dialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "pieces.h"
#include "looks.h"
#include "style.h"

namespace {

// The gap between the rows of spare pieces and the board, in squares.
constexpr double GAP = 0.22;
// The pieces in a row, after the pointer.
constexpr PieceType ROW[] = { KING, QUEEN, ROOK, BISHOP, KNIGHT, PAWN };

const QColor HOVER_FRAME(255, 255, 255, 190);  // around the square a piece would go to
const QColor UNDER_MOUSE(255, 255, 255, 40);   // a square or cell under the mouse

bool is_dark(Square s) { return (file_of(s) + rank_of(s)) % 2 == 0; }

// The pointer at the left end of a row: an arrow like the mouse's.
void draw_pointer(QPainter& painter, const QRectF& cell, const QColor& color) {
    const double u = cell.width() / 20;
    const QPointF at = cell.topLeft() + QPointF(7 * u, 4.5 * u);
    QPainterPath path;
    path.moveTo(at);
    path.lineTo(at + QPointF(0, 11 * u));
    path.lineTo(at + QPointF(2.8 * u, 8.4 * u));
    path.lineTo(at + QPointF(4.7 * u, 12.2 * u));
    path.lineTo(at + QPointF(6.3 * u, 11.4 * u));
    path.lineTo(at + QPointF(4.5 * u, 7.7 * u));
    path.lineTo(at + QPointF(8 * u, 7.7 * u));
    path.closeSubpath();
    painter.setPen(QPen(color, u * 0.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
}

// The bin at the right end: a lid, and a can with three lines down it.
void draw_bin(QPainter& painter, const QRectF& cell, const QColor& color) {
    const double u = cell.width() / 20;
    const QPointF o = cell.topLeft();
    painter.setPen(QPen(color, u * 0.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(o + QPointF(5.5 * u, 6.5 * u), o + QPointF(14.5 * u, 6.5 * u));  // the lid
    painter.drawLine(o + QPointF(8.5 * u, 6.5 * u), o + QPointF(8.5 * u, 5 * u));     // its handle
    painter.drawLine(o + QPointF(8.5 * u, 5 * u), o + QPointF(11.5 * u, 5 * u));
    painter.drawLine(o + QPointF(11.5 * u, 5 * u), o + QPointF(11.5 * u, 6.5 * u));
    QPainterPath can;
    can.moveTo(o + QPointF(6.7 * u, 6.5 * u));
    can.lineTo(o + QPointF(7.5 * u, 15.5 * u));
    can.lineTo(o + QPointF(12.5 * u, 15.5 * u));
    can.lineTo(o + QPointF(13.3 * u, 6.5 * u));
    painter.drawPath(can);
    for (double x : { 8.9, 10.0, 11.1 }) painter.drawLine(o + QPointF(x * u, 8.5 * u), o + QPointF(x * u, 13.5 * u));
}

}  // namespace

// ---------------------------------------------------------------------------
// The board
// ---------------------------------------------------------------------------

SetupBoard::SetupBoard(QWidget* parent) : QWidget(parent), theme(board_themes()[0]) {
    setMouseTracking(true);  // for the highlight under the mouse
    setFocusPolicy(Qt::StrongFocus);  // for Esc
}

void SetupBoard::set_pieces(const Setup& setup) {
    pieces = setup;
    update();
}

void SetupBoard::flip() {
    flipped = !flipped;
    update();
}

void SetupBoard::set_theme(const BoardTheme& newTheme) {
    theme = newTheme;
    update();
}

void SetupBoard::choose(int tool) {
    chosen = tool;
    update();
}

// --- Where things are ---

int SetupBoard::square_size() const {
    // Eight squares across; down, a row, the board, a row and two gaps.
    return int(std::min(width() / 8.0, height() / (10 + 2 * GAP)));
}

QPointF SetupBoard::origin() const {
    const int size = square_size();
    const double all = size * (10 + 2 * GAP);
    return { std::floor((width() - 8 * size) / 2.0), std::floor((height() - all) / 2) };
}

QRectF SetupBoard::board_rect() const {
    const int size = square_size();
    return QRectF(origin() + QPointF(0, size * (1 + GAP)), QSizeF(8 * size, 8 * size));
}

QRectF SetupBoard::square_rect(Square s) const {
    const QRectF all = board_rect();
    const double size = square_size();
    const int column = flipped ? 7 - file_of(s) : file_of(s);
    const int row = flipped ? rank_of(s) : 7 - rank_of(s);
    return QRectF(all.left() + column * size, all.top() + row * size, size, size);
}

Square SetupBoard::square_at(QPointF point) const {
    const QRectF all = board_rect();
    const double size = square_size();
    const int column = int(std::floor((point.x() - all.left()) / size));
    const int row = int(std::floor((point.y() - all.top()) / size));
    if (size <= 0 || column < 0 || column > 7 || row < 0 || row > 7) return NO_SQUARE;
    return flipped ? make_square(7 - column, row) : make_square(column, 7 - row);
}

QRectF SetupBoard::cell_rect(Color color, int cell) const {
    const double size = square_size();
    const double top = color == top_color() ? origin().y() : board_rect().bottom() + size * GAP;
    return QRectF(origin().x() + cell * size, top, size, size);
}

int SetupBoard::tool_of(Color color, int cell) {
    if (cell == 0) return MOVE;
    if (cell == 7) return ERASE;
    return make_piece(color, ROW[cell - 1]);
}

int SetupBoard::tool_at(QPointF point) const {
    for (Color color : { WHITE, BLACK })
        for (int cell = 0; cell < 8; ++cell)
            if (cell_rect(color, cell).contains(point)) return tool_of(color, cell);
    return NONE;
}

// --- Changing the pieces ---

bool SetupBoard::put(Square s, Piece piece) {
    if (type_of(piece) == PAWN && (rank_of(s) == 0 || rank_of(s) == 7)) return false;
    if (type_of(piece) == KING)  // one king per color: the old one goes
        for (Piece& other : pieces.squares)
            if (other == piece) other = NO_PIECE;
    pieces.squares[s] = piece;
    return true;
}

void SetupBoard::take(Square s) { pieces.squares[s] = NO_PIECE; }

void SetupBoard::use_tool(Square s) {
    if (s == NO_SQUARE || s == lastStroked) return;
    lastStroked = s;
    // The first square decides what the whole stroke does: a click on the
    // same piece takes it away again, so a misplaced one is one click to fix.
    if (stroke == Stroke::NONE)
        stroke = chosen == ERASE || pieces.squares[s] == Piece(chosen) ? Stroke::TAKE : Stroke::PUT;
    const Piece before = pieces.squares[s];
    if (stroke == Stroke::PUT) put(s, Piece(chosen));
    else if (chosen == ERASE || before == Piece(chosen)) take(s);  // the stroke takes only its own kind
    if (pieces.squares[s] != before) Q_EMIT changed();
    update();
}

// --- The mouse ---

void SetupBoard::mousePressEvent(QMouseEvent* event) {
    const QPointF at = event->position();
    const Square s = square_at(at);
    hoverAt = { -1, -1 };

    if (event->button() == Qt::RightButton) {
        if (held != NO_PIECE) {  // the right button cancels a drag: the piece stays where it was
            held = NO_PIECE;
            unsetCursor();
            update();
            return;
        }
        // Takes away pieces, whatever the tool.
        const int tool = chosen;
        chosen = ERASE;
        stroke = Stroke::TAKE;
        lastStroked = NO_SQUARE;
        use_tool(s);
        chosen = tool;
        return;
    }
    if (event->button() != Qt::LeftButton) return;

    pressedAt = mouseAt = at;
    dragging = false;
    if (const int tool = tool_at(at); tool != NONE) {
        if (tool == MOVE || tool == ERASE) {
            choose(tool);
        } else {  // a new piece from the row, in your hand
            held = Piece(tool);
            heldFrom = NO_SQUARE;
            copying = false;
            setCursor(Qt::ClosedHandCursor);
        }
        update();
        return;
    }
    if (s == NO_SQUARE) return;
    if (chosen == MOVE) {
        if (pieces.squares[s] == NO_PIECE) return;
        held = pieces.squares[s];
        heldFrom = s;
        copying = event->modifiers() & Qt::ControlModifier;
        setCursor(Qt::ClosedHandCursor);
        update();
    } else {
        stroke = Stroke::NONE;
        lastStroked = NO_SQUARE;
        use_tool(s);
    }
}

void SetupBoard::mouseMoveEvent(QMouseEvent* event) {
    const QPointF at = event->position();
    if (held != NO_PIECE) {
        mouseAt = at;
        if ((mouseAt - pressedAt).manhattanLength() >= QApplication::startDragDistance()) dragging = true;
        update();
        return;
    }
    if (event->buttons() & (Qt::LeftButton | Qt::RightButton)) {
        if (stroke != Stroke::NONE) {
            const int tool = chosen;
            if (event->buttons() & Qt::RightButton) chosen = ERASE;
            use_tool(square_at(at));
            chosen = tool;
        }
        return;
    }
    // No button: the hand where you can pick something up.
    hoverAt = at;
    const Square s = square_at(at);
    const int tool = tool_at(at);
    if ((tool != NONE && tool != MOVE && tool != ERASE) || (chosen == MOVE && s != NO_SQUARE && pieces.squares[s] != NO_PIECE))
        setCursor(Qt::OpenHandCursor);
    else if (tool != NONE || (chosen != MOVE && s != NO_SQUARE))
        setCursor(Qt::PointingHandCursor);
    else
        unsetCursor();
    update();
}

void SetupBoard::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton || event->button() == Qt::LeftButton) {
        stroke = Stroke::NONE;
        lastStroked = NO_SQUARE;
    }
    if (event->button() != Qt::LeftButton || held == NO_PIECE) return;

    const Piece piece = held;
    held = NO_PIECE;
    setCursor(Qt::OpenHandCursor);
    const Square to = square_at(event->position());
    if (heldFrom == NO_SQUARE) {  // from a row
        if (!dragging) choose(chosen == piece ? MOVE : piece);  // a click: that piece is the tool now
        else if (to != NO_SQUARE && put(to, piece)) Q_EMIT changed();
    } else if (to != heldFrom) {  // from the board
        const Setup before = pieces;
        if (!copying) take(heldFrom);
        // Off the board it's gone. A pawn that can't stand there goes back.
        if (to != NO_SQUARE && !put(to, piece)) pieces = before;
        if (!std::equal(std::begin(before.squares), std::end(before.squares), std::begin(pieces.squares))) Q_EMIT changed();
    }
    update();
}

void SetupBoard::keyPressEvent(QKeyEvent* event) {
    // Esc puts the tool down. Only once it's down does Esc close the window.
    if (event->key() == Qt::Key_Escape && (chosen != MOVE || held != NO_PIECE)) {
        held = NO_PIECE;
        choose(MOVE);
        unsetCursor();
        return;
    }
    QWidget::keyPressEvent(event);
}

void SetupBoard::leaveEvent(QEvent*) {
    hoverAt = { -1, -1 };
    if (held == NO_PIECE) unsetCursor();
    update();
}

// --- Drawing ---

const QPixmap& SetupBoard::piece_image(Piece piece) {
    const double ratio = devicePixelRatioF();
    const int size = int(std::round(square_size() * ratio));
    if (size != pieceImagesSize) {
        pieceImagesSize = size;
        for (int p = 0; p < PIECE_NB; ++p) {
            QPixmap image(size, size);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            draw_piece(painter, Piece(p), QRectF(0, 0, size, size));
            painter.end();
            image.setDevicePixelRatio(ratio);
            pieceImages[p] = image;
        }
    }
    return pieceImages[piece];
}

void SetupBoard::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    const double size = square_size();
    if (size <= 0) return;

    // The squares, and in the corners the letters and numbers, as on the main board.
    for (int s = 0; s < SQUARE_NB; ++s)
        painter.fillRect(square_rect(Square(s)), is_dark(Square(s)) ? theme.dark : theme.light);
    painter.setRenderHint(QPainter::Antialiasing);
    QFont font = painter.font();
    font.setPixelSize(std::max(9, int(size * 0.17)));
    font.setBold(true);
    painter.setFont(font);
    const double margin = size * 0.05;
    for (int i = 0; i < 8; ++i) {
        const Square bottom = make_square(i, flipped ? 7 : 0), left = make_square(flipped ? 7 : 0, i);
        painter.setPen(is_dark(bottom) ? theme.light : theme.dark);
        painter.drawText(square_rect(bottom).adjusted(margin, margin, -margin, -margin), Qt::AlignRight | Qt::AlignBottom, QString(QChar('a' + i)));
        painter.setPen(is_dark(left) ? theme.light : theme.dark);
        painter.drawText(square_rect(left).adjusted(margin, margin, -margin, -margin), Qt::AlignLeft | Qt::AlignTop, QString(QChar('1' + i)));
    }

    const bool dragged = held != NO_PIECE && dragging;
    const Square target = dragged ? square_at(mouseAt) : NO_SQUARE;
    const Square hovered = held == NO_PIECE ? square_at(hoverAt) : NO_SQUARE;
    if (hovered != NO_SQUARE && (chosen != MOVE || pieces.squares[hovered] != NO_PIECE))
        painter.fillRect(square_rect(hovered), UNDER_MOUSE);
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece piece = pieces.squares[s];
        if (piece == NO_PIECE || (held != NO_PIECE && s == heldFrom && !copying)) continue;
        painter.drawPixmap(square_rect(Square(s)).topLeft(), piece_image(piece));
    }
    // A piece of the tool's kind, faintly, where a click would put one.
    if (hovered != NO_SQUARE && chosen != MOVE && chosen != ERASE && pieces.squares[hovered] == NO_PIECE) {
        painter.setOpacity(0.35);
        painter.drawPixmap(square_rect(hovered).topLeft(), piece_image(Piece(chosen)));
        painter.setOpacity(1);
    }
    if (target != NO_SQUARE) {
        const QRectF square = square_rect(target);
        const double thickness = std::max(2.0, size * 0.05);
        painter.setPen(QPen(HOVER_FRAME, thickness));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(square.adjusted(thickness / 2, thickness / 2, -thickness / 2, -thickness / 2));
    }

    draw_tray(painter, top_color());
    draw_tray(painter, opposite(top_color()));

    // Last, the piece in your hand: over everything. Off the board, a piece
    // from the board is see-through: let go there and it's gone.
    if (held != NO_PIECE && (dragging || heldFrom == NO_SQUARE)) {
        QRectF square(0, 0, size, size);
        square.moveCenter(mouseAt);
        if (target == NO_SQUARE && heldFrom != NO_SQUARE && !copying) painter.setOpacity(0.5);
        painter.drawPixmap(square.topLeft(), piece_image(held));
        painter.setOpacity(1);
    } else if (held != NO_PIECE) {  // pressed, not moved yet: it's still on its square, but lifted
        painter.drawPixmap(square_rect(heldFrom).topLeft(), piece_image(held));
    }
}

void SetupBoard::draw_tray(QPainter& painter, Color color) {
    const Colors& c = colors();
    const QRectF all = cell_rect(color, 0).united(cell_rect(color, 7));
    const double radius = all.height() * 0.12;
    painter.setPen(Qt::NoPen);
    painter.setBrush(!is_look(LookId::CLASSIC) && c.dark ? theme.dark : c.sunken);  // (black pieces can't be seen on a dark panel)
    painter.drawRoundedRect(all, radius, radius);
    const int hoveredTool = held == NO_PIECE ? tool_at(hoverAt) : NONE;
    for (int cell = 0; cell < 8; ++cell) {
        const QRectF rect = cell_rect(color, cell);
        const int tool = tool_of(color, cell);
        if (tool == chosen) {  // the tool in use stands out in green
            painter.setBrush(c.accent);
            painter.drawRoundedRect(rect.adjusted(2, 2, -2, -2), radius, radius);
        } else if (tool == hoveredTool) {
            painter.setBrush(c.hover);
            painter.drawRoundedRect(rect.adjusted(2, 2, -2, -2), radius, radius);
        }
        const QColor ink = tool == chosen ? c.onAccent : c.text;
        if (tool == MOVE) draw_pointer(painter, rect, ink);
        else if (tool == ERASE) draw_bin(painter, rect, ink);
        else painter.drawPixmap(rect.topLeft(), piece_image(Piece(tool)));
        painter.setPen(Qt::NoPen);
    }
}

// ---------------------------------------------------------------------------
// The dialog
// ---------------------------------------------------------------------------

namespace {

QLabel* named_label(const char* name, const QString& text = QString()) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
}

constexpr CastlingRight RIGHTS[4] = { WHITE_OO, WHITE_OOO, BLACK_OO, BLACK_OOO };

}  // namespace

SetupDialog::SetupDialog(const Board& start, bool flipped, const BoardTheme& theme, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Set up a position");
    setObjectName("setup");  // the style sheet gives it the window's color, and the panel stands out on it
    board = new SetupBoard;
    board->set_theme(theme);
    if (flipped) board->flip();

    sideBox = new QComboBox;
    sideBox->addItems({ "White to move", "Black to move" });
    for (int i = 0; i < 4; ++i) castlingBoxes[i] = new QCheckBox(i % 2 == 0 ? "O-O" : "O-O-O");
    castlingBoxes[0]->setToolTip("White may still castle kingside");
    castlingBoxes[1]->setToolTip("White may still castle queenside");
    castlingBoxes[2]->setToolTip("Black may still castle kingside");
    castlingBoxes[3]->setToolTip("Black may still castle queenside");
    epBox = new QComboBox;
    epBox->setToolTip("If a pawn just moved two squares and can be taken en passant, the square it passed");
    fenBox = new QLineEdit;
    fenBox->setObjectName("setupFen");
    fenBox->setToolTip("Type or paste a FEN, then press Enter");
    problemLabel = named_label("problem");
    problemLabel->setWordWrap(true);

    auto* startButton = new QPushButton("Starting position");
    auto* clearButton = new QPushButton("Clear board");
    auto* flipButton = new QPushButton("Flip board");
    auto* cancelButton = new QPushButton("Cancel");
    okButton = new QPushButton("Analyze");
    okButton->setObjectName("primary");
    okButton->setToolTip("Start analyzing from this position");
    // No button is pressed by Enter: Enter in the FEN box is for the FEN.
    for (QPushButton* button : { startButton, clearButton, flipButton, cancelButton, okButton }) {
        button->setAutoDefault(false);
        button->setDefault(false);
    }

    auto* hint = named_label("muted",
        "Drag pieces to move them, or off the board to take them away. Drag new ones in from the rows above and below "
        "the board, or click one there to put one down with every click (Esc stops). The right button takes pieces away, "
        "and Ctrl+drag copies one.");
    hint->setWordWrap(true);

    auto* castling = new QGridLayout;
    castling->setHorizontalSpacing(12);
    castling->addWidget(new QLabel("White"), 0, 0);
    castling->addWidget(castlingBoxes[0], 0, 1);
    castling->addWidget(castlingBoxes[1], 0, 2);
    castling->addWidget(new QLabel("Black"), 1, 0);
    castling->addWidget(castlingBoxes[2], 1, 1);
    castling->addWidget(castlingBoxes[3], 1, 2);
    castling->setColumnStretch(3, 1);

    auto* epRow = new QHBoxLayout;
    epRow->addWidget(new QLabel("En passant"));
    epRow->addWidget(epBox, 1);

    auto* boardButtons = new QHBoxLayout;
    boardButtons->addWidget(startButton);
    boardButtons->addWidget(clearButton);

    auto* endButtons = new QHBoxLayout;
    endButtons->addStretch();
    endButtons->addWidget(cancelButton);
    endButtons->addWidget(okButton);

    auto* side = new QFrame;
    side->setObjectName("panel");
    side->setFixedWidth(320);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(14, 12, 14, 14);
    column->setSpacing(10);
    column->addWidget(named_label("title", "Set up a position"));
    column->addWidget(hint);
    column->addSpacing(4);
    column->addWidget(sideBox);
    column->addWidget(named_label("heading", "Castling"));
    column->addLayout(castling);
    column->addLayout(epRow);
    column->addSpacing(4);
    column->addLayout(boardButtons);
    column->addWidget(flipButton);
    column->addSpacing(4);
    column->addWidget(named_label("heading", "FEN"));
    column->addWidget(fenBox);
    column->addWidget(problemLabel);
    column->addStretch();
    column->addLayout(endButtons);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(12, 12, 12, 12);
    row->setSpacing(12);
    row->addWidget(board, 1);
    row->addWidget(side);
    resize(1000, 740);

    connect(board, &SetupBoard::changed, this, &SetupDialog::update_controls);
    connect(sideBox, &QComboBox::currentIndexChanged, this, &SetupDialog::update_controls);
    for (QCheckBox* box : castlingBoxes) connect(box, &QCheckBox::toggled, this, &SetupDialog::update_controls);
    connect(epBox, &QComboBox::currentIndexChanged, this, &SetupDialog::update_controls);
    connect(fenBox, &QLineEdit::returnPressed, this, &SetupDialog::load_fen_box);
    connect(startButton, &QPushButton::clicked, this, [this] { show_setup(setup_of(Board())); });
    connect(clearButton, &QPushButton::clicked, this, [this] {
        Setup empty;
        empty.sideToMove = current().sideToMove;
        show_setup(empty);
    });
    connect(flipButton, &QPushButton::clicked, board, &SetupBoard::flip);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(okButton, &QPushButton::clicked, this, [this] { if (problem().empty()) accept(); });

    show_setup(setup_of(start));
    board->setFocus();
}

std::string SetupDialog::fen() const { return setup_fen(current()); }
std::string SetupDialog::problem() const { return setup_problem(current()); }
bool SetupDialog::is_flipped() const { return board->is_flipped(); }

Setup SetupDialog::current() const {
    Setup setup = board->setup();
    setup.sideToMove = sideBox->currentIndex() == 0 ? WHITE : BLACK;
    setup.castling = NO_CASTLING;
    for (int i = 0; i < 4; ++i)
        if (castlingBoxes[i]->isChecked()) setup.castling |= RIGHTS[i];
    setup.epSquare = epBox->currentIndex() > 0 ? Square(epBox->currentData().toInt()) : NO_SQUARE;
    return setup;
}

void SetupDialog::show_setup(const Setup& setup) {
    updating = true;
    board->set_pieces(setup);
    sideBox->setCurrentIndex(setup.sideToMove == WHITE ? 0 : 1);
    for (int i = 0; i < 4; ++i) {
        castlingBoxes[i]->setEnabled(true);  // update_controls disables those that can't be
        castlingBoxes[i]->setChecked(setup.castling & RIGHTS[i]);
    }
    epBox->clear();
    epBox->addItem("None");
    if (setup.epSquare != NO_SQUARE) epBox->addItem(QString::fromStdString(square_to_string(setup.epSquare)), int(setup.epSquare));
    epBox->setCurrentIndex(epBox->count() - 1);
    updating = false;
    update_controls();
}

void SetupDialog::update_controls() {
    if (updating) return;
    updating = true;
    Setup setup = current();

    // A right whose king or rook isn't at home can't be had: its box is grey.
    // When they're back, the box is there again, empty: you say whether it
    // has moved in between.
    const int possible = castling_possible(setup);
    for (int i = 0; i < 4; ++i) {
        const bool can = possible & RIGHTS[i];
        if (!can) castlingBoxes[i]->setChecked(false);
        castlingBoxes[i]->setEnabled(can);
    }

    // The en passant squares there are now. The chosen one stays chosen if
    // it's still one of them.
    const Square chosen = setup.epSquare;
    epBox->clear();
    epBox->addItem("None");
    for (Square s : en_passant_squares(setup)) {
        epBox->addItem(QString::fromStdString(square_to_string(s)), int(s));
        if (s == chosen) epBox->setCurrentIndex(epBox->count() - 1);
    }
    epBox->setEnabled(epBox->count() > 1);

    setup = current();
    fenBox->setText(QString::fromStdString(setup_fen(setup)));
    fenBox->setCursorPosition(0);
    const std::string problem = setup_problem(setup);
    problemLabel->setText(QString::fromStdString(problem));
    problemLabel->setVisible(!problem.empty());
    okButton->setEnabled(problem.empty());
    updating = false;
}

void SetupDialog::load_fen_box() {
    if (const std::optional<Setup> setup = read_setup(fenBox->text().trimmed().toStdString())) {
        show_setup(*setup);
    } else {
        problemLabel->setText("That isn't a FEN that can be read");
        problemLabel->setVisible(true);
    }
}
