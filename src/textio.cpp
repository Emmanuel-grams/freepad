#include "textio.h"

#include <QFile>
#include <QSaveFile>
#include <QStringDecoder>
#include <QStringEncoder>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace textio {
namespace {
QString fromAnsi(const QByteArray& d) {
    if (d.isEmpty()) return {};
    const int n = MultiByteToWideChar(CP_ACP, 0, d.constData(), int(d.size()), nullptr, 0);
    QString s(n, Qt::Uninitialized);
    MultiByteToWideChar(CP_ACP, 0, d.constData(), int(d.size()), reinterpret_cast<wchar_t*>(s.data()), n);
    return s;
}

QByteArray toAnsi(const QString& s, bool* lossy) {
    if (s.isEmpty()) return {};
    const auto* w = reinterpret_cast<const wchar_t*>(s.utf16());
    BOOL bad = FALSE;
    const int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, w, int(s.size()), nullptr, 0, nullptr, &bad);
    QByteArray out(n, Qt::Uninitialized);
    WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, w, int(s.size()), out.data(), n, nullptr, &bad);
    if (lossy) *lossy = bad;
    return out;
}

QString fromUtf16(const QByteArray& d, bool le, int skip) {
    QStringDecoder dec(le ? QStringConverter::Utf16LE : QStringConverter::Utf16BE, QStringConverter::Flag::Stateless);
    return dec.decode(QByteArrayView(d).sliced(skip));
}
}  // namespace

Decoded decode(const QByteArray& data) {
    Decoded out;
    QString s;
    const auto u = [&](int i) { return uchar(data[i]); };
    if (data.size() >= 3 && u(0) == 0xEF && u(1) == 0xBB && u(2) == 0xBF) {
        out.encoding = Encoding::Utf8Bom;
        s = QString::fromUtf8(QByteArrayView(data).sliced(3));
    } else if (data.size() >= 2 && u(0) == 0xFF && u(1) == 0xFE) {
        out.encoding = Encoding::Utf16LE;
        s = fromUtf16(data, true, 2);
    } else if (data.size() >= 2 && u(0) == 0xFE && u(1) == 0xFF) {
        out.encoding = Encoding::Utf16BE;
        s = fromUtf16(data, false, 2);
    } else {
        const qsizetype probe = qMin<qsizetype>(data.size(), 8192);
        int odd = 0, even = 0;
        for (qsizetype i = 0; i < probe; ++i)
            if (data[i] == 0) (i & 1 ? odd : even)++;
        if (odd + even > 0) {
            if (data.size() % 2 == 0 && odd > probe / 4 && even == 0) {  // UTF-16 without a BOM
                out.encoding = Encoding::Utf16LE;
                s = fromUtf16(data, true, 0);
            } else {
                out.binary = true;
                s = QString::fromLatin1(data);
                s.replace(QChar(0), QChar(0x2400));
            }
        } else {
            QStringDecoder dec(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
            s = dec.decode(data);
            if (dec.hasError()) {
                out.encoding = Encoding::Ansi;
                s = fromAnsi(data);
            }
        }
    }
    // the first line ending decides
    const qsizetype lf = s.indexOf('\n'), cr = s.indexOf('\r');
    if (lf < 0 && cr < 0)
        out.eol = Eol::CRLF;
    else if (cr >= 0 && (lf < 0 || cr < lf - 1))
        out.eol = Eol::CR;
    else
        out.eol = cr >= 0 && cr == lf - 1 ? Eol::CRLF : Eol::LF;
    if (cr >= 0) {
        s.replace("\r\n", "\n");
        s.replace('\r', '\n');
    }
    out.text = s;
    return out;
}

QByteArray encode(const QString& text, Encoding enc, Eol eol, bool* lossy) {
    if (lossy) *lossy = false;
    QString s = text;
    if (eol == Eol::CRLF)
        s.replace('\n', "\r\n");
    else if (eol == Eol::CR)
        s.replace('\n', '\r');
    switch (enc) {
    case Encoding::Utf8:
        return s.toUtf8();
    case Encoding::Utf8Bom:
        return QByteArray("\xEF\xBB\xBF") + s.toUtf8();
    case Encoding::Utf16LE: {
        QStringEncoder e(QStringConverter::Utf16LE, QStringConverter::Flag::Stateless);
        return QByteArray("\xFF\xFE", 2) + QByteArray(e.encode(s));
    }
    case Encoding::Utf16BE: {
        QStringEncoder e(QStringConverter::Utf16BE, QStringConverter::Flag::Stateless);
        return QByteArray("\xFE\xFF", 2) + QByteArray(e.encode(s));
    }
    case Encoding::Ansi:
        return toAnsi(s, lossy);
    }
    return s.toUtf8();
}

QString encodingName(Encoding e) {
    switch (e) {
    case Encoding::Utf8: return "UTF-8";
    case Encoding::Utf8Bom: return "UTF-8 with BOM";
    case Encoding::Utf16LE: return "UTF-16 LE";
    case Encoding::Utf16BE: return "UTF-16 BE";
    case Encoding::Ansi: return "ANSI";
    }
    return {};
}

QString eolName(Eol e) {
    switch (e) {
    case Eol::CRLF: return "Windows (CRLF)";
    case Eol::LF: return "Unix (LF)";
    case Eol::CR: return "Macintosh (CR)";
    }
    return {};
}

bool readFile(const QString& path, QByteArray* out, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    *out = f.readAll();
    return true;
}

bool writeFile(const QString& path, const QByteArray& data, QString* err) {
    QSaveFile f(path);
    f.setDirectWriteFallback(true);  // folders where only the file itself may be written
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}
}  // namespace textio
