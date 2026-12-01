#include "formulamodel.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QThread>
#include <QTimer>
#include <cmath>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace formulamodel {
namespace {
QString dir_;
QString source_ = QStringLiteral("https://huggingface.co/breezedeus/pix2text-mfr-1.5/resolve/1cef9f0bdcd6a4c63df7de1311fb0894593340cc/");

// ---------------------------------------------------------------- Windows' runtime, by the places its functions have in its table
struct Api {
    void* const* f = nullptr;
    template <class R, class... A>
    R call(int at, A... a) const {
        return reinterpret_cast<R(__stdcall*)(A...)>(f[at])(a...);
    }
};
enum { GetErrorMessage = 2, CreateEnv = 3, CreateSession = 7, Run = 9, CreateSessionOptions = 10, DisableCpuMemArena = 19, SetOptimization = 23, SetIntraOpNumThreads = 24, CreateTensor = 49, GetTensorData = 51,
       GetDimensionsCount = 61, GetDimensions = 62, GetShape = 65, CreateCpuMemoryInfo = 69, ReleaseEnv = 92, ReleaseStatus = 93, ReleaseMemoryInfo = 94, ReleaseSession = 95, ReleaseValue = 96, ReleaseShape = 99, ReleaseSessionOptions = 100 };

struct Base {
    const void*(__stdcall* getApi)(quint32 version);
    const char*(__stdcall* version)();
};

Api api() {
    static const Api a = [] {
        Api a;
        // only the one that belongs to Windows
        const HMODULE m = LoadLibraryExW(L"onnxruntime.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return a;
        const auto get = reinterpret_cast<const Base*(__stdcall*)()>(reinterpret_cast<void*>(GetProcAddress(m, "OrtGetApiBase")));
        const Base* b = get ? get() : nullptr;
        if (b) a.f = static_cast<void* const*>(b->getApi(8));
        return a;
    }();
    return a;
}

struct Failed {
    QString why;
};
void check(void* status) {
    if (!status) return;
    const QString s = QString::fromUtf8(api().call<const char*>(GetErrorMessage, static_cast<const void*>(status)));
    api().call<void>(ReleaseStatus, status);
    throw Failed{s};
}

struct Model {
    void *env = nullptr, *options = nullptr, *memory = nullptr, *encoder = nullptr, *decoder = nullptr;
    QHash<int, QByteArray> words;
    ~Model() {
        const Api a = api();
        if (decoder) a.call<void>(ReleaseSession, decoder);
        if (encoder) a.call<void>(ReleaseSession, encoder);
        if (memory) a.call<void>(ReleaseMemoryInfo, memory);
        if (options) a.call<void>(ReleaseSessionOptions, options);
        if (env) a.call<void>(ReleaseEnv, env);
    }
};
QMutex turn;
std::unique_ptr<Model> model;
std::atomic<bool> here{false};
std::atomic<qint64> used{0};

// "Ġ" is a space: each byte has a letter of its own
QByteArray bytesOf(const QString& word) {
    static const QHash<char32_t, char> back = [] {
        QHash<char32_t, char> h;
        int extra = 0;
        for (int b = 0; b < 256; ++b) {
            const bool own = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || (b >= 174 && b <= 255);
            h.insert(own ? char32_t(b) : char32_t(256 + extra++), char(b));
        }
        return h;
    }();
    QByteArray out;
    for (char32_t c : word.toUcs4()) out += back.value(c, '?');
    return out;
}

void load() {
    if (model) return;
    const Api a = api();
    if (!a.f) throw Failed{"Windows doesn't have what is needed for this"};
    auto m = std::make_unique<Model>();
    check(a.call<void*>(CreateEnv, 3, "Freepad", &m->env));  // 3: errors only
    check(a.call<void*>(CreateSessionOptions, &m->options));
    check(a.call<void*>(SetIntraOpNumThreads, m->options, qBound(1, QThread::idealThreadCount() / 2, 4)));
    check(a.call<void*>(SetOptimization, m->options, 99));
    check(a.call<void*>(DisableCpuMemArena, m->options));  // what isn't needed any more goes back
    check(a.call<void*>(CreateCpuMemoryInfo, 1, 0, &m->memory));
    const std::wstring enc = QDir::toNativeSeparators(folder() + "/encoder_model.onnx").toStdWString(), dec = QDir::toNativeSeparators(folder() + "/decoder_model.onnx").toStdWString();
    check(a.call<void*>(CreateSession, m->env, enc.c_str(), m->options, &m->encoder));
    check(a.call<void*>(CreateSession, m->env, dec.c_str(), m->options, &m->decoder));
    QFile f(folder() + "/tokenizer.json");
    if (!f.open(QIODevice::ReadOnly)) throw Failed{f.errorString()};
    const auto vocabulary = QJsonDocument::fromJson(f.readAll()).object()["model"].toObject()["vocab"].toObject();
    for (auto it = vocabulary.begin(); it != vocabulary.end(); ++it) m->words.insert(it.value().toInt(), bytesOf(it.key()));
    if (m->words.size() < 100) throw Failed{"The formula reader isn't complete"};
    model = std::move(m);
    here = true;
}

struct Value {
    void* v = nullptr;
    ~Value() {
        if (v) api().call<void>(ReleaseValue, v);
    }
    float* data() const {
        void* p = nullptr;
        check(api().call<void*>(GetTensorData, v, &p));
        return static_cast<float*>(p);
    }
    QVector<qint64> shape() const {
        void* s = nullptr;
        check(api().call<void*>(GetShape, static_cast<const void*>(v), &s));
        size_t n = 0;
        api().call<void*>(GetDimensionsCount, static_cast<const void*>(s), &n);
        QVector<qint64> d(static_cast<qsizetype>(n));
        api().call<void*>(GetDimensions, static_cast<const void*>(s), d.data(), n);
        api().call<void>(ReleaseShape, s);
        return d;
    }
};
}  // namespace

// what there is to fetch, and what it has to be
QVector<Part> parts() {
    return {{"tokenizer.json", "4ffbeb2143e6a38324bb6111b7a8109530d38a076a8439aa5777535f0a32758a", 113168},
            {"decoder_model.onnx", "917deb98e91a0453c5f234f58a0f32f9fb037de8527c7eb4ed394daf9e692f2a", 32026253},
            {"encoder_model.onnx", "080a3f660f08bc9ebcacdd96e34be6b6400f8c7e62d7cd0dd8251badc37f610b", 87510770}};
}
QString source() { return source_; }
void useSource(const QString& url) { source_ = url; }
qint64 size() {
    qint64 n = 0;
    for (auto& p : parts()) n += p.size;
    return n;
}
void setFolder(const QString& dir) { dir_ = dir; }
QString folder() { return dir_; }

bool possible() {
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    return n && QFile::exists(QString::fromWCharArray(sys, int(n)) + "/onnxruntime.dll");
}

bool installed() {
    if (dir_.isEmpty()) return false;
    for (auto& p : parts())
        if (QFileInfo(dir_ + "/" + p.name).size() != p.size) return false;
    return true;
}

void remove() {
    unload();
    for (auto& p : parts()) QFile::remove(dir_ + "/" + p.name);
    QDir().rmdir(dir_);
}

bool loaded() { return here; }

void unload() {
    QMutexLocker l(&turn);
    model.reset();
    here = false;
}

void unloadLater() {
    used = QDateTime::currentMSecsSinceEpoch();
    if (!qApp) return;
    QMetaObject::invokeMethod(qApp, [] {
        QTimer::singleShot(31'000, qApp, [] {
            if (!here || QDateTime::currentMSecsSinceEpoch() - used < 30'000 || !turn.tryLock()) return;  // the window doesn't wait for a reading
            model.reset();
            here = false;
            turn.unlock();
        });
    });
}

QString read(const QImage& picture, const std::function<bool()>& cancelled, QString* error) {
    QMutexLocker l(&turn);
    try {
        if (!installed()) throw Failed{"The formula reader isn't here"};
        load();
        const Api a = api();
        // what it was taught with: 384 x 384, dark on light, from -1 to 1
        const int S = 384;
        const QImage g = picture.convertToFormat(QImage::Format_Grayscale8).scaled(S, S, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        std::vector<float> in(size_t(3) * S * S);
        for (int y = 0; y < S; ++y) {
            const uchar* s = g.constScanLine(y);
            for (int x = 0; x < S; ++x) in[size_t(y) * S + x] = in[size_t(S + y) * S + x] = in[size_t(2 * S + y) * S + x] = float(s[x]) / 127.5f - 1;
        }
        const qint64 shape[] = {1, 3, S, S};
        Value pixels, hidden;
        check(a.call<void*>(CreateTensor, static_cast<const void*>(model->memory), static_cast<void*>(in.data()), in.size() * sizeof(float), shape, size_t(4), 1, &pixels.v));
        const char *inName[] = {"pixel_values"}, *outName[] = {"last_hidden_state"};
        const void* inValue[] = {pixels.v};
        check(a.call<void*>(Run, model->encoder, static_cast<const void*>(nullptr), inName, inValue, size_t(1), outName, size_t(1), &hidden.v));
        std::vector<qint64> ids{1};
        QByteArray out;
        for (int step = 0; step < 240; ++step) {
            if (cancelled && cancelled()) return {};
            Value tokens, logits;
            const qint64 ts[] = {1, qint64(ids.size())};
            check(a.call<void*>(CreateTensor, static_cast<const void*>(model->memory), static_cast<void*>(ids.data()), ids.size() * sizeof(qint64), ts, size_t(2), 7, &tokens.v));
            const char *dn[] = {"input_ids", "encoder_hidden_states"}, *on[] = {"logits"};
            const void* dv[] = {tokens.v, hidden.v};
            check(a.call<void*>(Run, model->decoder, static_cast<const void*>(nullptr), dn, dv, size_t(2), on, size_t(1), &logits.v));
            const auto s = logits.shape();
            const float* p = logits.data() + (ids.size() - 1) * size_t(s.last());
            const qint64 best = std::max_element(p, p + s.last()) - p;
            if (best == 2) break;
            ids.push_back(best);
            if (best > 4) out += model->words.value(int(best));
            // the same again and again
            if (ids.size() > 40 && std::equal(ids.end() - 12, ids.end(), ids.end() - 24)) break;
        }
        unloadLater();
        return QString::fromUtf8(out).simplified();
    } catch (const Failed& f) {
        if (error) *error = f.why;
        return {};
    }
}

// ---------------------------------------------------------------- fetching it
Download* download() {
    static QPointer<Download> d;
    if (!d) d = new Download(qApp);
    return d;
}

Download::Download(QObject* parent) : QObject(parent) {}
Download::~Download() { cancel(); }

void Download::start() {
    if (running_) return;
    running_ = true;
    done_ = before_ = 0;
    part_ = -1;
    if (!net_) net_ = new QNetworkAccessManager(this);
    QDir().mkpath(folder());
    next();
}

void Download::cancel() {
    if (!running_) return;
    running_ = false;
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
    }
    if (file_.isOpen()) file_.remove();
}

void Download::fail(const QString& error) {
    running_ = false;
    if (reply_) {
        reply_->disconnect(this);
        reply_->abort();
        reply_->deleteLater();
    }
    if (file_.isOpen()) file_.remove();
    emit finished(error);
}

void Download::next() {
    const auto all = parts();
    if (++part_ >= all.size()) {
        running_ = false;
        emit finished({});
        return;
    }
    const Part p = all[part_];
    if (QFileInfo(folder() + "/" + p.name).size() == p.size) {  // from last time
        before_ += p.size;
        done_ = before_;
        emit progress(done_, size());
        return next();
    }
    file_.setFileName(folder() + "/" + p.name + ".part");
    if (!file_.open(QIODevice::WriteOnly)) return fail(file_.errorString());
    hash_ = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    QNetworkRequest r{QUrl(source_ + p.name)};
    r.setHeader(QNetworkRequest::UserAgentHeader, "Freepad");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(30'000);
    reply_ = net_->get(r);
    connect(reply_, &QNetworkReply::readyRead, this, [this, p] {
        const QByteArray b = reply_->readAll();
        hash_->addData(b);
        if (file_.write(b) != b.size()) return fail(file_.errorString());
        done_ = before_ + file_.pos();
        if (file_.pos() > p.size) return fail("What was sent isn't what it should be");
        emit progress(done_, size());
    });
    connect(reply_, &QNetworkReply::finished, this, [this, p] {
        if (reply_->error() != QNetworkReply::NoError) return fail(reply_->errorString());
        const QByteArray rest = reply_->readAll();
        hash_->addData(rest);
        file_.write(rest);
        reply_->deleteLater();
        if (file_.pos() != p.size || QString::fromLatin1(hash_->result().toHex()) != p.sha256) return fail("What was sent isn't what it should be");
        file_.close();
        QFile::remove(folder() + "/" + p.name);
        if (!file_.rename(folder() + "/" + p.name)) return fail(file_.errorString());
        before_ += p.size;
        next();
    });
}
}  // namespace formulamodel
