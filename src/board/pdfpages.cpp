#include "pdfpages.h"

#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QProcess>
#include <QThread>
#include <cstdio>
#include <fcntl.h>
#include <initguid.h>
#include <io.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <asyncinfo.h>
#include <inspectable.h>
#include <objidl.h>
#include <roapi.h>
#include <winstring.h>

#include "../i18n.h"

// as far as they are needed; see winwords.cpp
namespace pdfpages_abi {
struct Size {
    float w, h;
};
struct Color {
    BYTE a, r, g, b;
};
struct Rect {
    float x, y, w, h;
};
struct IOperation : IInspectable {
    virtual HRESULT __stdcall put_Completed(void*) = 0;
    virtual HRESULT __stdcall get_Completed(void**) = 0;
    virtual HRESULT __stdcall GetResults(IInspectable** r) = 0;
};
struct IPdfPageRenderOptions : IInspectable {
    virtual HRESULT __stdcall get_SourceRect(Rect*) = 0;
    virtual HRESULT __stdcall put_SourceRect(Rect) = 0;
    virtual HRESULT __stdcall get_DestinationWidth(UINT32*) = 0;
    virtual HRESULT __stdcall put_DestinationWidth(UINT32) = 0;
    virtual HRESULT __stdcall get_DestinationHeight(UINT32*) = 0;
    virtual HRESULT __stdcall put_DestinationHeight(UINT32) = 0;
    virtual HRESULT __stdcall get_BackgroundColor(Color*) = 0;
    virtual HRESULT __stdcall put_BackgroundColor(Color) = 0;
    virtual HRESULT __stdcall get_IsIgnoringHighContrast(boolean*) = 0;
    virtual HRESULT __stdcall put_IsIgnoringHighContrast(boolean) = 0;
    virtual HRESULT __stdcall get_BitmapEncoderId(GUID*) = 0;
    virtual HRESULT __stdcall put_BitmapEncoderId(GUID) = 0;
};
struct IPdfPage : IInspectable {
    virtual HRESULT __stdcall RenderToStreamAsync(IInspectable* stream, IInspectable** action) = 0;
    virtual HRESULT __stdcall RenderWithOptionsToStreamAsync(IInspectable* stream, IPdfPageRenderOptions* o, IInspectable** action) = 0;
    virtual HRESULT __stdcall PreparePageAsync(IInspectable** action) = 0;
    virtual HRESULT __stdcall get_Index(UINT32* i) = 0;
    virtual HRESULT __stdcall get_Size(Size* s) = 0;
};
struct IPdfDocument : IInspectable {
    virtual HRESULT __stdcall GetPage(UINT32 i, IPdfPage** p) = 0;
    virtual HRESULT __stdcall get_PageCount(UINT32* n) = 0;
    virtual HRESULT __stdcall get_IsPasswordProtected(boolean* b) = 0;
};
struct IPdfDocumentStatics : IInspectable {
    virtual HRESULT __stdcall LoadFromFileAsync(IInspectable* file, IOperation** op) = 0;
    virtual HRESULT __stdcall LoadFromFileWithPasswordAsync(IInspectable* file, HSTRING password, IOperation** op) = 0;
    virtual HRESULT __stdcall LoadFromStreamAsync(IInspectable* stream, IOperation** op) = 0;
    virtual HRESULT __stdcall LoadFromStreamWithPasswordAsync(IInspectable* stream, HSTRING password, IOperation** op) = 0;
};
}  // namespace pdfpages_abi
using namespace pdfpages_abi;

namespace {
const GUID iidStatics = {0x433a0b5f, 0xc007, 0x4788, {0x90, 0xf2, 0x08, 0x14, 0x3d, 0x92, 0x25, 0x99}};
const GUID iidOptions = {0x3c98056f, 0xb7cf, 0x4c29, {0x9a, 0x04, 0x52, 0xd9, 0x02, 0x67, 0xf4, 0x25}};
const GUID iidRandom = {0x905a0fe1, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
const GUID iidAsync = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID bmpEncoder = {0x69be8bb4, 0xd66d, 0x47c8, {0x86, 0x5a, 0xed, 0x15, 0x89, 0x43, 0x37, 0x82}};  // a PNG would only be packed and unpacked again
const GUID iidStream = {0x0000000c, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

template <class T>
struct Ref {
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p; }
};

struct Runtime {
    decltype(&RoInitialize) init = nullptr;
    decltype(&RoUninitialize) uninit = nullptr;
    decltype(&RoGetActivationFactory) factory = nullptr;
    decltype(&RoActivateInstance) make = nullptr;
    decltype(&WindowsCreateString) create = nullptr;
    decltype(&WindowsDeleteString) drop = nullptr;
    HRESULT(WINAPI* onFile)(PCWSTR, DWORD, REFIID, void**) = nullptr;
    HRESULT(WINAPI* overRandom)(IUnknown*, REFIID, void**) = nullptr;
    Runtime() {
        const HMODULE m = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), s = LoadLibraryExW(L"shcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m || !s) return;
        auto get = [](HMODULE h, const char* n) { return reinterpret_cast<void*>(GetProcAddress(h, n)); };
        init = reinterpret_cast<decltype(init)>(get(m, "RoInitialize"));
        uninit = reinterpret_cast<decltype(uninit)>(get(m, "RoUninitialize"));
        factory = reinterpret_cast<decltype(factory)>(get(m, "RoGetActivationFactory"));
        make = reinterpret_cast<decltype(make)>(get(m, "RoActivateInstance"));
        create = reinterpret_cast<decltype(create)>(get(m, "WindowsCreateString"));
        drop = reinterpret_cast<decltype(drop)>(get(m, "WindowsDeleteString"));
        onFile = reinterpret_cast<decltype(onFile)>(get(s, "CreateRandomAccessStreamOnFile"));
        overRandom = reinterpret_cast<decltype(overRandom)>(get(s, "CreateStreamOverRandomAccessStream"));
    }
    bool ok() const { return init && uninit && factory && make && create && drop && onFile && overRandom; }
};
const Runtime& rt() {
    static const Runtime r;
    return r;
}

bool instance(const wchar_t* name, const GUID& id, void** out) {
    HSTRING s = nullptr;
    if (FAILED(rt().create(name, UINT32(wcslen(name)), &s))) return false;
    Ref<IInspectable> i;
    const HRESULT r = rt().make(s, &i);
    rt().drop(s);
    return SUCCEEDED(r) && i && SUCCEEDED(i->QueryInterface(id, out));
}

bool wait(IInspectable* op, int ms) {
    Ref<IAsyncInfo> info;
    if (!op || FAILED(op->QueryInterface(iidAsync, reinterpret_cast<void**>(&info)))) return false;
    QElapsedTimer t;
    t.start();
    AsyncStatus s = Started;
    while (SUCCEEDED(info->get_Status(&s)) && s == Started && t.elapsed() < ms) QThread::msleep(1);
    return s == Completed;
}

// with the document, while the runtime is there
bool with(const QString& file, QString* err, const std::function<bool(IPdfDocument*)>& f) {
    if (!rt().ok()) return *err = "windows", false;
    const HRESULT began = rt().init(RO_INIT_MULTITHREADED);
    const bool ok = [&] {
        Ref<IPdfDocumentStatics> st;
        HSTRING s = nullptr;
        const wchar_t* name = L"Windows.Data.Pdf.PdfDocument";
        if (FAILED(rt().create(name, UINT32(wcslen(name)), &s))) return false;
        const HRESULT r = rt().factory(s, iidStatics, reinterpret_cast<void**>(&st));
        rt().drop(s);
        if (FAILED(r) || !st) return *err = "windows", false;
        Ref<IInspectable> stream;
        if (FAILED(rt().onFile(reinterpret_cast<PCWSTR>(QDir::toNativeSeparators(file).utf16()), 0, iidRandom, reinterpret_cast<void**>(&stream))) || !stream) return *err = "open", false;
        Ref<IOperation> op;
        if (FAILED(st->LoadFromStreamAsync(stream.p, &op)) || !wait(op.p, 20000)) return *err = "pdf", false;
        Ref<IInspectable> doc;
        if (FAILED(op->GetResults(&doc)) || !doc) return *err = "pdf", false;
        return f(static_cast<IPdfDocument*>(doc.p));
    }();
    if (SUCCEEDED(began)) rt().uninit();
    return ok;
}

// one that stays open, perhaps with a password
IPdfDocument* openDoc(const QString& file, const QString& password, QString* err) {
    Ref<IPdfDocumentStatics> st;
    HSTRING s = nullptr;
    const wchar_t* name = L"Windows.Data.Pdf.PdfDocument";
    if (FAILED(rt().create(name, UINT32(wcslen(name)), &s))) return nullptr;
    const HRESULT r = rt().factory(s, iidStatics, reinterpret_cast<void**>(&st));
    rt().drop(s);
    *err = "windows";
    if (FAILED(r) || !st) return nullptr;
    *err = "open";
    Ref<IInspectable> stream;
    if (FAILED(rt().onFile(reinterpret_cast<PCWSTR>(QDir::toNativeSeparators(file).utf16()), 0, iidRandom, reinterpret_cast<void**>(&stream))) || !stream) return nullptr;
    *err = "pdf";
    Ref<IOperation> op;
    if (password.isEmpty()) {
        if (FAILED(st->LoadFromStreamAsync(stream.p, &op))) return nullptr;
    } else {
        HSTRING pw = nullptr;
        if (FAILED(rt().create(reinterpret_cast<PCWSTR>(password.utf16()), UINT32(password.size()), &pw))) return nullptr;
        const HRESULT h = st->LoadFromStreamWithPasswordAsync(stream.p, pw, &op);
        rt().drop(pw);
        if (FAILED(h)) return nullptr;
    }
    Ref<IInspectable> doc;
    if (!wait(op.p, 60000) || FAILED(op->GetResults(&doc)) || !doc) return nullptr;
    err->clear();
    IPdfDocument* d = static_cast<IPdfDocument*>(doc.p);
    d->AddRef();
    return d;
}

// a part of a page, as big as that; part is in parts of the page
QImage renderPart(IPdfDocument* d, int page, const QRectF& part, QSize size) {
    Ref<IPdfPage> p;
    if (FAILED(d->GetPage(UINT32(page), &p)) || !p) return {};
    Size whole{};
    p->get_Size(&whole);
    Ref<IPdfPageRenderOptions> o;
    if (!instance(L"Windows.Data.Pdf.PdfPageRenderOptions", iidOptions, reinterpret_cast<void**>(&o))) return {};
    if (part != QRectF(0, 0, 1, 1)) o->put_SourceRect({float(part.left() * whole.w), float(part.top() * whole.h), float(part.width() * whole.w), float(part.height() * whole.h)});
    o->put_DestinationWidth(UINT32(size.width()));
    o->put_DestinationHeight(UINT32(size.height()));
    o->put_IsIgnoringHighContrast(true);
    o->put_BitmapEncoderId(bmpEncoder);
    Ref<IInspectable> mem;
    if (!instance(L"Windows.Storage.Streams.InMemoryRandomAccessStream", iidRandom, reinterpret_cast<void**>(&mem))) return {};
    Ref<IInspectable> act;
    if (FAILED(p->RenderWithOptionsToStreamAsync(mem.p, o.p, &act)) || !wait(act.p, 60000)) return {};
    Ref<IStream> st;
    if (FAILED(rt().overRandom(mem.p, iidStream, reinterpret_cast<void**>(&st))) || !st) return {};
    STATSTG info{};
    LARGE_INTEGER zero{};
    st->Seek(zero, STREAM_SEEK_SET, nullptr);
    if (FAILED(st->Stat(&info, STATFLAG_NONAME)) || info.cbSize.QuadPart > 400'000'000) return {};
    QByteArray data(qsizetype(info.cbSize.QuadPart), Qt::Uninitialized);
    ULONG got = 0;
    qsizetype have = 0;
    while (have < data.size() && SUCCEEDED(st->Read(data.data() + have, ULONG(data.size() - have), &got)) && got) have += got;
    data.resize(have);
    return QImage::fromData(data, "BMP");
}
}  // namespace

namespace {
int countHere(const QString& file, QString* err) {
    UINT32 n = 0;
    if (!with(file, err, [&](IPdfDocument* d) { return SUCCEEDED(d->get_PageCount(&n)); })) return -1;
    return int(n);
}

bool renderHere(const QString& file, int from, int to, int width, const std::function<bool(int, const QImage&)>& ready, QString* err) {
    return with(file, err, [&](IPdfDocument* d) {
        UINT32 n = 0;
        d->get_PageCount(&n);
        for (int i = qMax(0, from); i <= to && i < int(n); ++i) {
            Ref<IPdfPage> page;
            if (FAILED(d->GetPage(UINT32(i), &page)) || !page) return *err = QString("page %1").arg(i + 1), false;
            Ref<IPdfPageRenderOptions> o;
            if (instance(L"Windows.Data.Pdf.PdfPageRenderOptions", iidOptions, reinterpret_cast<void**>(&o))) o->put_DestinationWidth(UINT32(width));
            Ref<IInspectable> mem;
            if (!instance(L"Windows.Storage.Streams.InMemoryRandomAccessStream", iidRandom, reinterpret_cast<void**>(&mem))) return false;
            Ref<IInspectable> act;
            const HRESULT r = o ? page->RenderWithOptionsToStreamAsync(mem.p, o.p, &act) : page->RenderToStreamAsync(mem.p, &act);
            if (FAILED(r) || !wait(act.p, 30000)) return *err = QString("page %1").arg(i + 1), false;
            Ref<IStream> st;
            if (FAILED(rt().overRandom(mem.p, iidStream, reinterpret_cast<void**>(&st))) || !st) return false;
            LARGE_INTEGER zero{};
            st->Seek(zero, STREAM_SEEK_SET, nullptr);
            QByteArray data;
            char buf[65536];
            ULONG got = 0;
            while (SUCCEEDED(st->Read(buf, sizeof buf, &got)) && got) data.append(buf, qsizetype(got));
            const QImage img = QImage::fromData(data);
            if (img.isNull()) return *err = QString("page %1").arg(i + 1), false;
            if (!ready(i, pdfpages::lighter(img))) return true;
        }
        return true;
    });
}

QString said(const QString& code) {
    if (code == "windows") return tx("This Windows can't read PDFs.");
    if (code == "open") return tx("The file can't be opened.");
    if (code.startsWith("page ")) return tx("Page %1 can't be read.").arg(code.mid(5));
    return tx("That isn't a PDF, or it has a password.");
}

// one line of what the helper says, and what belongs to it
bool line(QProcess& p, QByteArray* out, int ms) {
    while (!p.canReadLine())
        if (!p.waitForReadyRead(ms)) return false;
    *out = p.readLine().trimmed();
    return true;
}

bool ask(const QStringList& args, QString* code, const std::function<bool(QProcess&, const QList<QByteArray>&)>& got) {
    QProcess p;
    p.start(pdfpages::helper, QStringList{"--pdf"} + args);
    if (!p.waitForStarted(8000)) return *code = "windows", false;
    QByteArray l;
    bool ok = false;
    while (line(p, &l, 40000)) {
        const auto w = l.split(' ');
        if (w[0] == "e") {
            *code = QString::fromUtf8(l.mid(2));
            break;
        }
        if (w[0] == "done") {
            ok = true;
            break;
        }
        if (!got(p, w)) {
            ok = true;
            break;
        }
    }
    if (!ok && code->isEmpty()) *code = "pdf";
    p.kill();
    p.waitForFinished(3000);
    return ok;
}
}  // namespace

namespace pdfpages {
QString helper;

bool possible() { return rt().ok(); }

int count(const QString& file, QString* err) {
    QString code;
    int n = -1;
    if (helper.isEmpty()) n = countHere(file, &code);
    else
        ask({"count", file}, &code, [&](QProcess&, const QList<QByteArray>& w) {
            if (w[0] == "n") n = w.value(1).toInt();
            return true;
        });
    if (n < 0) *err = said(code);
    return n;
}

bool render(const QString& file, int from, int to, int width, const std::function<bool(int, const QImage&)>& ready, QString* err) {
    QString code;
    bool ok;
    if (helper.isEmpty()) ok = renderHere(file, from, to, width, ready, &code);
    else
        ok = ask({"render", file, QString::number(from), QString::number(to), QString::number(width)}, &code, [&](QProcess& p, const QList<QByteArray>& w) {
            if (w[0] != "p" || w.size() < 6) return true;
            const int wide = w[2].toInt(), high = w[3].toInt(), row = w[5].toInt();
            const auto f = QImage::Format(w[4].toInt());
            const qint64 need = qint64(row) * high;
            if (wide < 1 || high < 1 || need > 400'000'000 || (f != QImage::Format_Grayscale8 && f != QImage::Format_RGB888)) return false;
            while (p.bytesAvailable() < need)
                if (!p.waitForReadyRead(20000)) return false;
            const QByteArray data = p.read(need);
            return ready(w[1].toInt(), QImage(reinterpret_cast<const uchar*>(data.constData()), wide, high, row, f).copy());
        });
    if (!ok) *err = said(code);
    return ok;
}

int serve(const QStringList& a) {
    _setmode(_fileno(stdout), _O_BINARY);
    auto out = [](const QByteArray& b) {
        fwrite(b.constData(), 1, size_t(b.size()), stdout);
        fflush(stdout);
    };
    QString code;
    bool ok = false;
    if (a.value(0) == "stay") {
        // told what to do line by line, until nobody is there any more
        _setmode(_fileno(stdin), _O_BINARY);
        if (!rt().ok()) return 1;
        rt().init(RO_INIT_MULTITHREADED);
        QHash<int, IPdfDocument*> docs;
        char buf[16384];
        while (fgets(buf, sizeof buf, stdin)) {
            const auto w = QByteArray(buf).trimmed().split(' ');
            if (w[0] == "o" && w.size() >= 4) {
                const int key = w[1].toInt();
                if (auto* old = docs.take(key)) old->Release();
                if (auto* d = openDoc(QString::fromUtf8(QByteArray::fromHex(w[2])), QString::fromUtf8(QByteArray::fromHex(w[3].mid(1))), &code)) {
                    docs.insert(key, d);
                    UINT32 n = 0;
                    d->get_PageCount(&n);
                    out("o " + QByteArray::number(key) + ' ' + QByteArray::number(n) + "\n");
                } else {
                    out("x " + QByteArray::number(key) + ' ' + code.toUtf8() + "\n");
                }
            } else if (w[0] == "c" && w.size() >= 2) {
                if (auto* old = docs.take(w[1].toInt())) old->Release();
            } else if (w[0] == "r" && w.size() >= 10) {
                const QSize size(qBound(1, w[4].toInt(), 8000), qBound(1, w[5].toInt(), 8000));
                const QRectF part(w[6].toDouble(), w[7].toDouble(), w[8].toDouble(), w[9].toDouble());
                QImage img;
                if (auto* d = docs.value(w[2].toInt()); d && qint64(size.width()) * size.height() <= 50'000'000) img = renderPart(d, w[3].toInt(), part, size);
                if (img.isNull()) {
                    out("f " + w[1] + "\n");
                } else {
                    img = lighter(img);
                    out("i " + w[1] + QString(" %1 %2 %3 %4\n").arg(img.width()).arg(img.height()).arg(int(img.format())).arg(img.bytesPerLine()).toLatin1());
                    out(QByteArray::fromRawData(reinterpret_cast<const char*>(img.constBits()), img.sizeInBytes()));
                }
            }
            if (ferror(stdout)) break;
        }
        return 0;
    }
    if (a.value(0) == "count") {
        const int n = countHere(a.value(1), &code);
        ok = n >= 0;
        if (ok) out("n " + QByteArray::number(n) + "\n");
    } else if (a.value(0) == "render") {
        ok = renderHere(a.value(1), a.value(2).toInt(), a.value(3).toInt(), qBound(100, a.value(4).toInt(), 6000), [&](int i, const QImage& img) {
            out(QString("p %1 %2 %3 %4 %5\n").arg(i).arg(img.width()).arg(img.height()).arg(int(img.format())).arg(img.bytesPerLine()).toLatin1());
            out(QByteArray::fromRawData(reinterpret_cast<const char*>(img.constBits()), img.sizeInBytes()));
            return !ferror(stdout);
        }, &code);
    }
    out(ok ? QByteArray("done\n") : "e " + code.toUtf8() + "\n");
    return ok ? 0 : 1;
}

QImage lighter(const QImage& in) {
    QImage img(in.size(), QImage::Format_RGB888);  // each pixel is written below
    const QImage a = in.convertToFormat(QImage::Format_ARGB32);
    bool grey = true;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* s = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        uchar* d = img.scanLine(y);
        for (int x = 0; x < a.width(); ++x) {
            const int al = qAlpha(s[x]);
            auto over = [al](int c) { return uchar((c * al + 255 * (255 - al)) / 255); };
            d[3 * x] = over(qRed(s[x]));
            d[3 * x + 1] = over(qGreen(s[x]));
            d[3 * x + 2] = over(qBlue(s[x]));
            grey = grey && qAbs(d[3 * x] - d[3 * x + 1]) < 6 && qAbs(d[3 * x + 1] - d[3 * x + 2]) < 6;
        }
    }
    return grey ? img.convertToFormat(QImage::Format_Grayscale8) : img;
}
}  // namespace pdfpages
