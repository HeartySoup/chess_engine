#include "online.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

#include "pgn.h"

QString site_name(Site site) { return site == Site::CHESS_COM ? "Chess.com" : "Lichess"; }

QStringList chesscom_months(const QByteArray& json) {
    QStringList months;
    for (const QJsonValue& month : QJsonDocument::fromJson(json).object()["archives"].toArray()) months << month.toString();
    return months;
}

std::vector<std::string> chesscom_games(const QByteArray& json) {
    std::vector<std::string> games;
    for (const QJsonValue& value : QJsonDocument::fromJson(json).object()["games"].toArray()) {
        const QJsonObject game = value.toObject();
        if (game["rules"].toString() != "chess") continue;  // chess960, crazyhouse, ...
        games.push_back(game["pgn"].toString().toStdString());
    }
    std::reverse(games.begin(), games.end());  // a month lists its games oldest first
    return games;
}

bool valid_account_name(const QString& name) {
    static const QRegularExpression ALLOWED("^[A-Za-z0-9_-]{2,30}$");
    return ALLOWED.match(name).hasMatch();
}

QString time_control_text(const QString& timeControl) {
    if (timeControl.contains('/')) return "Daily";  // "1/86400": a move in at most a day
    static const QRegularExpression CLOCK("^(\\d+)(?:\\+(\\d+))?$");
    const QRegularExpressionMatch match = CLOCK.match(timeControl);
    if (!match.hasMatch()) return QString();  // "-" or "?": no clock
    const int base = match.captured(1).toInt(), increment = match.captured(2).toInt();
    // Lichess's way to sort games by speed: as if the game had 40 moves.
    const int estimate = base + 40 * increment;
    const char* speed = estimate < 180 ? "Bullet" : estimate < 480 ? "Blitz" : estimate < 1500 ? "Rapid" : "Classical";
    const QString minutes = base % 60 == 0 ? QString::number(base / 60) : QString::number(base / 60.0, 'g', 2);
    if (match.captured(2).isEmpty()) return QString("%1 %2").arg(speed, base < 60 ? QString("%1 s").arg(base) : minutes + " min");
    return QString("%1 %2|%3").arg(speed, minutes).arg(increment);
}

OnlineGames::OnlineGames(QObject* parent) : QObject(parent), network(new QNetworkAccessManager(this)) {}

void OnlineGames::fetch(Site newSite, const QString& newName, int count) {
    stop();
    site = newSite;
    name = newName;
    wanted = count;
    found.clear();
    months.clear();

    if (site == Site::CHESS_COM) {
        // Chess.com writes names in small letters in its addresses.
        get(QUrl("https://api.chess.com/pub/player/" + name.toLower() + "/games/archives"), "application/json",
            [this](const QByteArray& json) {
                months = chesscom_months(json);
                next_month();
            });
    } else {
        QUrl url("https://lichess.org/api/games/user/" + name);
        QUrlQuery query;
        query.addQueryItem("max", QString::number(count));
        query.addQueryItem("perfType", "ultraBullet,bullet,blitz,rapid,classical,correspondence");  // no variants
        query.addQueryItem("clocks", "false");
        query.addQueryItem("evals", "false");
        query.addQueryItem("opening", "true");
        url.setQuery(query);
        get(url, "application/x-chess-pgn", [this](const QByteArray& text) {
            Q_EMIT games_ready(split_pgn(QString::fromUtf8(text).remove('\r').toStdString()));
        });
    }
}

void OnlineGames::next_month() {
    if (int(found.size()) >= wanted || months.isEmpty()) {
        found.resize(std::min(found.size(), std::size_t(wanted)));
        Q_EMIT games_ready(found);
        return;
    }
    get(QUrl(months.takeLast()), "application/json", [this](const QByteArray& json) {
        for (std::string& game : chesscom_games(json)) found.push_back(std::move(game));
        next_month();
    });
}

void OnlineGames::stop() {
    if (!reply) return;
    QNetworkReply* old = reply;
    reply = nullptr;  // first, so that its end doesn't count as a failure
    old->abort();
    old->deleteLater();
}

void OnlineGames::get(const QUrl& url, const char* accept, std::function<void(const QByteArray&)> then) {
    QNetworkRequest request(url);
    // Chess.com turns away programs that don't say who they are. This says
    // which program it is, and nothing about who uses it.
    request.setHeader(QNetworkRequest::UserAgentHeader, "ChessAnalysis/0.1 (desktop app)");
    request.setRawHeader("Accept", accept);
    request.setTransferTimeout(30000);  // ms: give up if nothing comes for this long

    // The answer comes later, while the window goes on working. Qt calls
    // this lambda when it's complete (or failed).
    QNetworkReply* sent = network->get(request);
    reply = sent;
    connect(sent, &QNetworkReply::finished, this, [this, sent, then] {
        sent->deleteLater();
        if (sent != reply) return;  // stopped, or a newer fetch took its place
        reply = nullptr;
        const int status = sent->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) {
            Q_EMIT failed(site_name(site) + " has no player called " + name);
        } else if (status == 429) {
            Q_EMIT failed(site_name(site) + " wants a break: try again in a minute");
        } else if (sent->error() != QNetworkReply::NoError) {
            Q_EMIT failed("Couldn't reach " + site_name(site) + ": " + sent->errorString());
        } else {
            then(sent->readAll());
        }
    });
}
