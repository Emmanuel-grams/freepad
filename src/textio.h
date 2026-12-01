// Reading and writing text files without losing their encoding or line endings.
#pragma once
#include <QByteArray>
#include <QString>

namespace textio {
enum class Encoding { Utf8, Utf8Bom, Utf16LE, Utf16BE, Ansi };
enum class Eol { CRLF, LF, CR };

struct Decoded {
    QString text;  // \n line endings
    Encoding encoding = Encoding::Utf8;
    Eol eol = Eol::CRLF;
    bool binary = false;  // not really text; must not be written back
};

Decoded decode(const QByteArray& data);
QByteArray encode(const QString& text, Encoding enc, Eol eol, bool* lossy = nullptr);
QString encodingName(Encoding e);
QString eolName(Eol e);
bool readFile(const QString& path, QByteArray* out, QString* err);
bool writeFile(const QString& path, const QByteArray& data, QString* err);  // all or nothing
}  // namespace textio
