#include "habit_book.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

HabitBook::HabitBook() {
    // (The setting is for the tests, which shouldn't touch your file.)
    path = QSettings().value("habits/file", QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/habits.txt").toString();
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) return;  // nothing studied yet
    for (StudiedGame& game : read_studies(in.readAll().toStdString()))
        if (keys.insert(game.key()).second) known.push_back(std::move(game));
}

bool HabitBook::add(const StudiedGame& game) {
    if (!keys.insert(game.key()).second) return true;
    known.push_back(game);
    QDir().mkpath(QFileInfo(path).path());
    QFile out(path);
    const std::string text = write_study(game);
    return out.open(QIODevice::WriteOnly | QIODevice::Append) && out.write(text.data(), qint64(text.size())) == qint64(text.size());
}
