// Password-protected notes: AES-256-GCM with a key made from the password by PBKDF2 (Windows' own implementations).
// Without the password the contents can't be recovered, by anybody.
#pragma once
#include <QByteArray>
#include <QString>

namespace crypto {
struct Key {
    QByteArray salt, key;
    bool isValid() const { return key.size() == 32; }
    void wipe();
};

bool isSealed(const QByteArray& file);
Key makeKey(const QString& password);                                   // a new salt; takes a moment on purpose
QByteArray seal(const QByteArray& plain, const Key& k, const QString& kind);  // kind: "text", "board"
// the contents; false with a wrong password or a damaged file
bool open(const QByteArray& file, const QString& password, QByteArray* plain, Key* k, QString* kind);
bool openWith(const QByteArray& file, const Key& k, QByteArray* plain);  // with the key that is at hand
QString kindOf(const QByteArray& file);
QByteArray random(int n);
}  // namespace crypto
