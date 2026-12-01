#include "winwords.h"

#include <QElapsedTimer>
#include <QThread>
#include <initguid.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <asyncinfo.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

// The compiler's headers don't have these, so here they are, as far as they are needed. (Not in a nameless namespace: the
// compiler would conclude that nobody implements them.)
namespace winwords_abi {
struct Rect {
    float x, y, w, h;
};
struct IVector : IInspectable {
    virtual HRESULT __stdcall GetAt(UINT32 i, IInspectable** v) = 0;
    virtual HRESULT __stdcall get_Size(UINT32* n) = 0;
};
struct IOperation : IInspectable {
    virtual HRESULT __stdcall put_Completed(void*) = 0;
    virtual HRESULT __stdcall get_Completed(void**) = 0;
    virtual HRESULT __stdcall GetResults(IInspectable** r) = 0;
};
struct IOcrWord : IInspectable {
    virtual HRESULT __stdcall get_BoundingRect(Rect* r) = 0;
    virtual HRESULT __stdcall get_Text(HSTRING* s) = 0;
};
struct IOcrLine : IInspectable {
    virtual HRESULT __stdcall get_Words(IVector** w) = 0;
    virtual HRESULT __stdcall get_Text(HSTRING* s) = 0;
};
struct IOcrResult : IInspectable {
    virtual HRESULT __stdcall get_Lines(IVector** l) = 0;
};
struct IOcrEngine : IInspectable {
    virtual HRESULT __stdcall RecognizeAsync(IInspectable* bitmap, IOperation** op) = 0;
};
struct IOcrEngineStatics : IInspectable {
    virtual HRESULT __stdcall get_MaxImageDimension(UINT32* n) = 0;
    virtual HRESULT __stdcall get_AvailableRecognizerLanguages(IVector** v) = 0;
    virtual HRESULT __stdcall IsLanguageSupported(IInspectable* l, boolean* yes) = 0;
    virtual HRESULT __stdcall TryCreateFromLanguage(IInspectable* l, IOcrEngine** e) = 0;
    virtual HRESULT __stdcall TryCreateFromUserProfileLanguages(IOcrEngine** e) = 0;
};
struct ISoftwareBitmapStatics : IInspectable {
    virtual HRESULT __stdcall Copy(IInspectable*, IInspectable**) = 0;
    virtual HRESULT __stdcall Convert(IInspectable*, int, IInspectable**) = 0;
    virtual HRESULT __stdcall ConvertWithAlpha(IInspectable*, int, int, IInspectable**) = 0;
    virtual HRESULT __stdcall CreateCopyFromBuffer(IInspectable* buffer, int format, INT32 w, INT32 h, IInspectable** out) = 0;
};
struct IBuffers : IInspectable {
    virtual HRESULT __stdcall Compare(IInspectable*, IInspectable*, boolean*) = 0;
    virtual HRESULT __stdcall GenerateRandom(UINT32, IInspectable**) = 0;
    virtual HRESULT __stdcall GenerateRandomNumber(UINT32*) = 0;
    virtual HRESULT __stdcall CreateFromByteArray(UINT32 n, BYTE* b, IInspectable** out) = 0;
};
}  // namespace winwords_abi
using namespace winwords_abi;

namespace {
const GUID iidEngineStatics = {0x5bffa85a, 0x3384, 0x3540, {0x99, 0x40, 0x69, 0x91, 0x20, 0xd4, 0x28, 0xa8}};
const GUID iidBitmapStatics = {0xdf0385db, 0x672f, 0x4a9d, {0x80, 0x6e, 0xc2, 0x44, 0x2f, 0x34, 0x3e, 0x86}};
const GUID iidBuffers = {0x320b7e22, 0x3cb0, 0x4cdf, {0x86, 0x63, 0x1d, 0x28, 0x91, 0x00, 0x65, 0xeb}};
const GUID iidAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

template <class T>
struct Ref {
    T* p = nullptr;
    ~Ref() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p; }
};

struct Runtime {  // found when it is needed; older Windows doesn't have it
    decltype(&RoInitialize) init = nullptr;
    decltype(&RoUninitialize) uninit = nullptr;
    decltype(&RoGetActivationFactory) factory = nullptr;
    decltype(&WindowsCreateString) create = nullptr;
    decltype(&WindowsDeleteString) drop = nullptr;
    decltype(&WindowsGetStringRawBuffer) raw = nullptr;
    Runtime() {
        const HMODULE m = LoadLibraryExW(L"combase.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return;
        auto get = [m](const char* n) { return reinterpret_cast<void*>(GetProcAddress(m, n)); };
        init = reinterpret_cast<decltype(init)>(get("RoInitialize"));
        uninit = reinterpret_cast<decltype(uninit)>(get("RoUninitialize"));
        factory = reinterpret_cast<decltype(factory)>(get("RoGetActivationFactory"));
        create = reinterpret_cast<decltype(create)>(get("WindowsCreateString"));
        drop = reinterpret_cast<decltype(drop)>(get("WindowsDeleteString"));
        raw = reinterpret_cast<decltype(raw)>(get("WindowsGetStringRawBuffer"));
    }
    bool ok() const { return init && uninit && factory && create && drop && raw; }
};
const Runtime& rt() {
    static const Runtime r;
    return r;
}

template <class T>
bool factory(const wchar_t* name, const GUID& id, T** out) {
    HSTRING s = nullptr;
    if (FAILED(rt().create(name, UINT32(wcslen(name)), &s))) return false;
    const HRESULT r = rt().factory(s, id, reinterpret_cast<void**>(out));
    rt().drop(s);
    return SUCCEEDED(r) && *out;
}

QString text(HSTRING s) {
    UINT32 n = 0;
    const wchar_t* p = rt().raw(s, &n);
    const QString out = QString::fromWCharArray(p, int(n));
    rt().drop(s);
    return out;
}
}  // namespace

namespace winwords {
bool possible() { return rt().ok(); }

QVector<Line> read(const QImage& picture, double scale) {
    QVector<Line> out;
    if (!rt().ok() || picture.isNull()) return out;
    const HRESULT began = rt().init(RO_INIT_MULTITHREADED);
    [&] {
        Ref<IOcrEngineStatics> engines;
        Ref<ISoftwareBitmapStatics> bitmaps;
        Ref<IBuffers> buffers;
        if (!factory(L"Windows.Media.Ocr.OcrEngine", iidEngineStatics, &engines) || !factory(L"Windows.Graphics.Imaging.SoftwareBitmap", iidBitmapStatics, &bitmaps) || !factory(L"Windows.Security.Cryptography.CryptographicBuffer", iidBuffers, &buffers)) return;
        Ref<IOcrEngine> engine;
        if (FAILED(engines->TryCreateFromUserProfileLanguages(&engine)) || !engine) return;
        UINT32 most = 2600;
        engines->get_MaxImageDimension(&most);
        QImage g = picture.convertToFormat(QImage::Format_Grayscale8);
        // small text is read better when it is larger
        double k = g.height() < 200 ? scale : 1;
        k = qMin(k, qMin(double(most) / g.width(), double(most) / g.height()));
        if (k != 1) g = g.scaled(qMax(1, int(g.width() * k)), qMax(1, int(g.height() * k)), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        double shift = 0;
        if (g.width() < 40 || g.height() < 40) {  // it wants some room
            QImage r(qMax(60, g.width() + 20), qMax(60, g.height() + 20), QImage::Format_Grayscale8);
            r.fill(g.pixelColor(0, 0));
            for (int y = 0; y < g.height(); ++y) memcpy(r.scanLine(y + 10) + 10, g.constScanLine(y), size_t(g.width()));
            g = r;
            shift = 10;
        }
        QByteArray tight;
        tight.reserve(qsizetype(g.width()) * g.height());
        for (int y = 0; y < g.height(); ++y) tight.append(reinterpret_cast<const char*>(g.constScanLine(y)), g.width());
        Ref<IInspectable> buffer, bitmap;
        if (FAILED(buffers->CreateFromByteArray(UINT32(tight.size()), reinterpret_cast<BYTE*>(tight.data()), &buffer)) || !buffer) return;
        if (FAILED(bitmaps->CreateCopyFromBuffer(buffer.p, 62, g.width(), g.height(), &bitmap)) || !bitmap) return;  // 62: grey, a byte each
        Ref<IOperation> op;
        if (FAILED(engine->RecognizeAsync(bitmap.p, &op)) || !op) return;
        Ref<IAsyncInfo> info;
        if (FAILED(op.p->QueryInterface(iidAsyncInfo, reinterpret_cast<void**>(&info)))) return;
        QElapsedTimer t;
        t.start();
        AsyncStatus s = Started;
        while (SUCCEEDED(info->get_Status(&s)) && s == Started && t.elapsed() < 4000) QThread::msleep(1);
        if (s != Completed) return;
        Ref<IInspectable> result;
        if (FAILED(op->GetResults(&result)) || !result) return;
        Ref<IVector> lines;
        if (FAILED(static_cast<IOcrResult*>(result.p)->get_Lines(&lines)) || !lines) return;
        UINT32 n = 0;
        lines->get_Size(&n);
        for (UINT32 i = 0; i < n; ++i) {
            Ref<IInspectable> l;
            if (FAILED(lines->GetAt(i, &l)) || !l) continue;
            auto* line = static_cast<IOcrLine*>(l.p);
            Line r;
            HSTRING h = nullptr;
            if (SUCCEEDED(line->get_Text(&h))) r.text = text(h);
            Ref<IVector> words;
            UINT32 m = 0;
            if (SUCCEEDED(line->get_Words(&words)) && words) words->get_Size(&m);
            for (UINT32 j = 0; j < m; ++j) {
                Ref<IInspectable> w;
                Rect b{};
                if (FAILED(words->GetAt(j, &w)) || !w || FAILED(static_cast<IOcrWord*>(w.p)->get_BoundingRect(&b))) continue;
                Word one;
                one.where = QRectF((b.x - shift) / k, (b.y - shift) / k, b.w / k, b.h / k);
                HSTRING ws = nullptr;
                if (SUCCEEDED(static_cast<IOcrWord*>(w.p)->get_Text(&ws))) one.text = text(ws);
                r.where |= one.where;
                r.words << one;
            }
            out << r;
        }
    }();
    if (SUCCEEDED(began)) rt().uninit();
    return out;
}
}  // namespace winwords
