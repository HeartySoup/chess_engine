#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <string>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QUrl;

// ---------------------------------------------------------------------------
// Games from an account on Chess.com or Lichess, fetched over the internet.
//
// Both sites let any program read the games of any player, without logging
// in ("public API"):
//   Chess.com: https://api.chess.com/pub/player/NAME/games/archives lists the
//              months the player has games in; each month is a page of its
//              own, with the games in it as JSON, each with its PGN inside.
//   Lichess:   https://lichess.org/api/games/user/NAME sends the newest games
//              as one PGN text.
// Only standard chess comes back: no Chess960 or other variants.
// ---------------------------------------------------------------------------

enum class Site { CHESS_COM, LICHESS };
QString site_name(Site site);  // "Chess.com"

// The parts that read what the sites send. Separate, so that the tests can
// try them without the internet.
// The addresses of the months, oldest first.
QStringList chesscom_months(const QByteArray& json);
// The PGN of each game of standard chess in a month, newest first.
std::vector<std::string> chesscom_games(const QByteArray& json);
// Is this a name the sites could have? Letters, digits, - and _.
bool valid_account_name(const QString& name);
// A PGN TimeControl as the sites show it: "600" is "Rapid 10 min", "180+2"
// (3 minutes, 2 seconds more for every move) is "Blitz 3|2". "" if unknown.
QString time_control_text(const QString& timeControl);

class OnlineGames : public QObject {
    Q_OBJECT

public:
    explicit OnlineGames(QObject* parent = nullptr);

    // Starts fetching this many of the player's newest games. Whatever was
    // being fetched before is forgotten.
    void fetch(Site site, const QString& name, int count);
    void stop();
    bool busy() const { return reply != nullptr; }
    // Whose games the last fetch was for.
    const QString& name_fetched() const { return name; }
    Site site_fetched() const { return site; }

Q_SIGNALS:
    // The games as PGN texts, newest first. Can be fewer than asked for, or none.
    void games_ready(const std::vector<std::string>& games);
    void failed(const QString& reason);

private:
    // Asks for this page, and calls `then` with what comes back.
    void get(const QUrl& url, const char* accept, std::function<void(const QByteArray&)> then);
    // Chess.com: the next month back, until there are enough games.
    void next_month();

    QNetworkAccessManager* network;
    QNetworkReply* reply = nullptr;  // the page on its way, if any
    Site site = Site::CHESS_COM;
    QString name;
    int wanted = 0;
    QStringList months;  // Chess.com's months not fetched yet, oldest first
    std::vector<std::string> found;
};
