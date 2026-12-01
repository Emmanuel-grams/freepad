#include "history.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTimeZone>

#include "appcore.h"
#include "textio.h"

namespace {
QString root() { return AppCore::dataDir() + "/history"; }

QString folder(const QString& path) {
    return root() + "/" + QString::fromLatin1(QCryptographicHash::hash(QFileInfo(path).absoluteFilePath().toLower().toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

// all of today, one an hour for this week, one a day after that; never more than 80
void thin(const QString& dir) {
    auto all = QDir(dir).entryInfoList({"*.z"}, QDir::Files, QDir::Name | QDir::Reversed);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QString lastHour, lastDay;
    int kept = 0;
    for (auto& f : all) {
        const QDateTime when = QDateTime::fromMSecsSinceEpoch(f.completeBaseName().toLongLong(), QTimeZone::UTC);
        const qint64 age = when.secsTo(now);
        const QString hour = when.toString("yyyyMMddHH"), day = hour.left(8);
        bool keep = kept < 80 && age < 86400LL * 120;
        if (age > 86400 && age < 86400 * 7) keep = keep && hour != lastHour;
        else if (age >= 86400 * 7) keep = keep && day != lastDay;
        lastHour = hour;
        lastDay = day;
        if (keep) ++kept;
        else QFile::remove(f.absoluteFilePath());
    }
}
}  // namespace

namespace history {
bool enabled() { return AppCore::get()->settings()->value("history", true).toBool(); }
void setEnabled(bool on) { AppCore::get()->settings()->setValue("history", on); }

void keep(const QString& path, const QByteArray& contents, bool quiet) {
    if (path.isEmpty() || contents.isEmpty() || contents.size() > 24 * 1024 * 1024 || !enabled()) return;
    const QString dir = folder(path);
    const auto old = versions(path);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (!old.isEmpty()) {
        if (quiet && old.first().when.secsTo(now) < 300) return;
        if (read(old.first()) == contents) return;
    }
    QDir().mkpath(dir);
    qint64 stamp = now.toMSecsSinceEpoch();
    while (QFile::exists(QString("%1/%2.z").arg(dir).arg(stamp))) ++stamp;
    QString err;
    textio::writeFile(QString("%1/%2.z").arg(dir).arg(stamp), qCompress(contents, 6), &err);
    if (!QFile::exists(dir + "/path.txt")) textio::writeFile(dir + "/path.txt", path.toUtf8(), &err);
    thin(dir);
}

void keepOld(const QString& path) {
    if (!enabled() || !QFileInfo::exists(path) || !versions(path).isEmpty()) return;
    QByteArray data;
    if (textio::readFile(path, &data, nullptr)) keep(path, data);
}

QVector<Version> versions(const QString& path) {
    QVector<Version> out;
    for (auto& f : QDir(folder(path)).entryInfoList({"*.z"}, QDir::Files, QDir::Name | QDir::Reversed)) {
        Version v;
        v.file = f.absoluteFilePath();
        v.when = QDateTime::fromMSecsSinceEpoch(f.completeBaseName().toLongLong(), QTimeZone::UTC);
        QFile x(v.file);
        if (x.open(QIODevice::ReadOnly)) {  // the size comes first in what qCompress makes
            const QByteArray h = x.read(4);
            if (h.size() == 4) v.size = (quint32(quint8(h[0])) << 24) | (quint32(quint8(h[1])) << 16) | (quint32(quint8(h[2])) << 8) | quint8(h[3]);
        }
        out << v;
    }
    return out;
}

QByteArray read(const Version& v) {
    QFile f(v.file);
    return f.open(QIODevice::ReadOnly) ? qUncompress(f.readAll()) : QByteArray();
}

void forget(const QString& path) { QDir(folder(path)).removeRecursively(); }

qint64 totalSize() {
    qint64 n = 0;
    for (auto& d : QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        for (auto& f : QDir(d.absoluteFilePath()).entryInfoList(QDir::Files)) n += f.size();
    return n;
}

void clear() { QDir(root()).removeRecursively(); }
}  // namespace history
