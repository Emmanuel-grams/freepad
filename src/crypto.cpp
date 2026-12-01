#include "crypto.h"

#include <QCborMap>
#include <QCborValue>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <bcrypt.h>

namespace {
const QByteArray MAGIC = "FREEPAD LOCKED 1\n";
constexpr int ROUNDS = 600000;

QByteArray derive(const QString& password, const QByteArray& salt, int rounds) {
    QByteArray pw = password.normalized(QString::NormalizationForm_C).toUtf8(), out(32, 0);
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) return {};
    const NTSTATUS s = BCryptDeriveKeyPBKDF2(alg, reinterpret_cast<PUCHAR>(pw.data()), ULONG(pw.size()), reinterpret_cast<PUCHAR>(const_cast<char*>(salt.constData())), ULONG(salt.size()),
                                             ULONGLONG(rounds), reinterpret_cast<PUCHAR>(out.data()), ULONG(out.size()), 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    SecureZeroMemory(pw.data(), size_t(pw.size()));
    return s < 0 ? QByteArray() : out;
}

bool gcm(bool encrypt, const QByteArray& key, const QByteArray& iv, const QByteArray& extra, const QByteArray& in, QByteArray* tag, QByteArray* out) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE h = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0) >= 0 &&
        BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0 &&
        BCryptGenerateSymmetricKey(alg, &h, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(key.constData())), ULONG(key.size()), 0) >= 0) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char*>(iv.constData()));
        info.cbNonce = ULONG(iv.size());
        info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(extra.constData()));
        info.cbAuthData = ULONG(extra.size());
        if (encrypt) tag->resize(16);
        info.pbTag = reinterpret_cast<PUCHAR>(tag->data());
        info.cbTag = ULONG(tag->size());
        out->resize(in.size());
        ULONG n = 0;
        auto* src = reinterpret_cast<PUCHAR>(const_cast<char*>(in.constData()));
        auto* dst = reinterpret_cast<PUCHAR>(out->data());
        const NTSTATUS s = encrypt ? BCryptEncrypt(h, src, ULONG(in.size()), &info, nullptr, 0, dst, ULONG(out->size()), &n, 0)
                                   : BCryptDecrypt(h, src, ULONG(in.size()), &info, nullptr, 0, dst, ULONG(out->size()), &n, 0);
        ok = s >= 0;
    }
    if (h) BCryptDestroyKey(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

bool parse(const QByteArray& file, QCborMap* m) {
    if (!file.startsWith(MAGIC)) return false;
    QCborParserError e;
    *m = QCborValue::fromCbor(file.mid(MAGIC.size()), &e).toMap();
    return e.error == QCborError::NoError;
}

QByteArray extraOf(const QCborMap& m) { return m.value(QLatin1String("kind")).toString().toUtf8() + "|" + QByteArray::number(m.value(QLatin1String("rounds")).toInteger()); }
}  // namespace

namespace crypto {
void Key::wipe() {
    if (!key.isEmpty()) SecureZeroMemory(key.data(), size_t(key.size()));
    key.clear();
    salt.clear();
}

QByteArray random(int n) {
    QByteArray b(n, 0);
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(b.data()), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return b;
}

bool isSealed(const QByteArray& f) { return f.startsWith(MAGIC); }

Key makeKey(const QString& password) {
    Key k;
    k.salt = random(16);
    k.key = derive(password, k.salt, ROUNDS);
    return k;
}

QByteArray seal(const QByteArray& plain, const Key& k, const QString& kind) {
    if (!k.isValid()) return {};
    QCborMap m;
    m[QLatin1String("kind")] = kind;
    m[QLatin1String("rounds")] = ROUNDS;
    m[QLatin1String("salt")] = k.salt;
    const QByteArray iv = random(12);
    m[QLatin1String("iv")] = iv;
    QByteArray tag, out;
    if (!gcm(true, k.key, iv, extraOf(m), plain, &tag, &out)) return {};
    m[QLatin1String("tag")] = tag;
    m[QLatin1String("data")] = out;
    return MAGIC + QCborValue(m).toCbor();
}

static bool decode(const QCborMap& m, const QByteArray& key, QByteArray* plain) {
    QByteArray tag = m.value(QLatin1String("tag")).toByteArray();
    if (tag.size() != 16 || key.size() != 32) return false;
    return gcm(false, key, m.value(QLatin1String("iv")).toByteArray(), extraOf(m), m.value(QLatin1String("data")).toByteArray(), &tag, plain);
}

bool open(const QByteArray& file, const QString& password, QByteArray* plain, Key* k, QString* kind) {
    QCborMap m;
    if (!parse(file, &m)) return false;
    const qint64 rounds = m.value(QLatin1String("rounds")).toInteger();
    if (rounds < 1000 || rounds > 20'000'000) return false;
    Key made;
    made.salt = m.value(QLatin1String("salt")).toByteArray();
    made.key = derive(password, made.salt, int(rounds));
    if (!decode(m, made.key, plain)) return false;
    // an older file with fewer rounds gets a new key when it is saved
    if (rounds != ROUNDS) made.key = derive(password, made.salt, ROUNDS);
    if (k) *k = made;
    if (kind) *kind = m.value(QLatin1String("kind")).toString();
    return true;
}

bool openWith(const QByteArray& file, const Key& k, QByteArray* plain) {
    QCborMap m;
    return parse(file, &m) && m.value(QLatin1String("salt")).toByteArray() == k.salt && decode(m, k.key, plain);
}

QString kindOf(const QByteArray& file) {
    QCborMap m;
    return parse(file, &m) ? m.value(QLatin1String("kind")).toString() : QString();
}
}  // namespace crypto
