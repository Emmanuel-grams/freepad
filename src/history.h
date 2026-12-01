// Earlier versions of files saved with this app, kept on this PC.
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QVector>

namespace history {
struct Version {
    QString file;
    QDateTime when;
    qint64 size = 0;
};
bool enabled();
void setEnabled(bool on);
void keep(const QString& path, const QByteArray& contents, bool quiet = false);  // quiet: saved by itself, so not each time
void keepOld(const QString& path);  // what is there now, before it is replaced for the first time
QVector<Version> versions(const QString& path);                                  // the newest first
QByteArray read(const Version& v);
void forget(const QString& path);
qint64 totalSize();
void clear();
}  // namespace history
