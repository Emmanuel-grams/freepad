#include "updates.h"

#include <algorithm>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVersionNumber>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>

#include "ai.h"
#include "i18n.h"
#include "version.h"

Updates::Updates(QSettings* qs, QObject* parent) : QObject(parent), qs_(qs) {}

QString Updates::address() const {
    const QString own = qs_->value("updates/address").toString().trimmed();
    return own.isEmpty() ? QString::fromLatin1(FREEPAD_UPDATE_URL) : own;  // the one it was built with
}
void Updates::setAddress(const QString& a) { qs_->setValue("updates/address", a.trimmed()); }
bool Updates::automatic() const { return qs_->value("updates/auto", false).toBool(); }
void Updates::setAutomatic(bool on) { qs_->setValue("updates/auto", on); }

bool Updates::allowed(const QString& url) {
    const QUrl u(url);
    return u.isValid() && (u.scheme() == "https" || (u.scheme() == "http" && (u.host() == "127.0.0.1" || u.host() == "localhost")));
}

bool Updates::newer(const QString& a, const QString& b) {
    auto v = [](QString s) {
        if (s.startsWith('v', Qt::CaseInsensitive)) s.remove(0, 1);
        return QVersionNumber::fromString(s).normalized();
    };
    const QVersionNumber x = v(a), y = v(b);
    return !x.isNull() && QVersionNumber::compare(x, y) > 0;
}

Update Updates::parse(const QByteArray& json) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    Update u;
    if (o.contains("tag_name")) {  // GitHub
        if (o["draft"].toBool() || o["prerelease"].toBool()) return u;
        u.version = o["tag_name"].toString();
        u.notes = o["body"].toString();
        const QJsonArray assets = o["assets"].toArray();
        QString exe;
        for (const auto& v : assets) {
            const QJsonObject a = v.toObject();
            if (!a["name"].toString().endsWith(".exe", Qt::CaseInsensitive)) continue;
            exe = a["name"].toString();
            u.url = a["browser_download_url"].toString();
            const QString d = a["digest"].toString();
            if (d.startsWith("sha256:")) u.sha256 = d.mid(7);
            break;
        }
        for (const auto& v : assets)
            if (const QJsonObject a = v.toObject(); !exe.isEmpty() && a["name"].toString().compare(exe + ".sig", Qt::CaseInsensitive) == 0)
                u.signatureUrl = a["browser_download_url"].toString();
    } else {
        u.version = o["version"].toString();
        u.notes = o["notes"].toString();
        u.url = o["url"].toString();
        u.sha256 = o["sha256"].toString();
        u.signature = o["signature"].toString().toLatin1();
        u.signatureUrl = o["signatureUrl"].toString();
    }
    if (u.version.startsWith('v', Qt::CaseInsensitive)) u.version.remove(0, 1);
    u.sha256 = u.sha256.trimmed().toLower();
    return u;
}

void Updates::checkDaily() {
    if (!automatic() || address().isEmpty()) return;
    const QDateTime last = qs_->value("updates/last").toDateTime();
    if (last.isValid() && last.secsTo(QDateTime::currentDateTime()) < 22 * 3600) return;
    check(true);
}

void Updates::check(bool quiet) {
    if (reply_) {
        if (!fetching_) quiet_ = quiet_ && quiet;  // already looking, quietly: now somebody waits for the answer
        return;
    }
    quiet_ = quiet;
    const QString a = address();
    if (a.isEmpty()) {
        if (!quiet) emit said(tx("There is no address to look for updates at."), true);
        return;
    }
    if (!allowed(a)) {
        if (!quiet) emit said(tx("The address has to begin with https."), true);
        return;
    }
    QNetworkRequest r{QUrl(a)};
    r.setHeader(QNetworkRequest::UserAgentHeader, "Freepad");
    r.setRawHeader("Accept", "application/json");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(20000);
    QNetworkReply* reply = ai::net()->get(r);
    reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        reply_ = nullptr;
        const bool quiet = quiet_;
        if (reply->error() != QNetworkReply::NoError) {
            if (!quiet) emit said(tx("Couldn't look for updates: %1").arg(reply->errorString()), true);
            return;
        }
        qs_->setValue("updates/last", QDateTime::currentDateTime());
        const Update u = parse(reply->read(4'000'000));
        if (!u.valid()) {
            if (!quiet) emit said(tx("That address doesn't say anything about versions."), true);
            return;
        }
        if (newer(u.version, FREEPAD_VERSION)) {
            latest_ = u;
            emit found(u);
        } else {
            latest_ = {};
            if (!quiet) emit said(tx("This is the newest version."), false);
        }
    });
}

void Updates::download(const Update& u) {
    if (reply_) return;
    if (!allowed(u.url)) return (void)emit said(tx("The download's address isn't safe."), true);
    // without its fingerprint there is no telling whether it is the right file
    static const QRegularExpression hex("^[0-9a-f]{64}$");
    if (!hex.match(u.sha256).hasMatch()) return (void)emit said(tx("The download can't be checked: its fingerprint is missing."), true);
    // the fingerprint of what is on the disk, which is what will be started
    auto sum = [](const QString& path) {
        QFile f(path);
        QCryptographicHash h(QCryptographicHash::Sha256);
        return f.open(QIODevice::ReadOnly) && h.addData(&f) ? QString::fromLatin1(h.result().toHex()) : QString();
    };
    // asked again, for instance after Freepad couldn't close: it is here already
    if (fileFor_.version == u.version && fileFor_.sha256 == u.sha256 && sum(file_) == u.sha256) {
        QTimer::singleShot(0, this, [this, u] { emit ready(file_, u); });
        return;
    }
    // the release key's signature first, a few bytes; versions before the key don't know of it and ignore it
    const bool keyed = !releaseKey().isEmpty();
    if (keyed && u.signature.isEmpty()) {
        if (!allowed(u.signatureUrl)) return (void)emit said(tx("This update isn't signed with Freepad's release key, so it wasn't installed."), true);
        QNetworkRequest r{QUrl(u.signatureUrl)};
        r.setHeader(QNetworkRequest::UserAgentHeader, "Freepad");
        r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        r.setTransferTimeout(30000);
        QNetworkReply* reply = ai::net()->get(r);
        reply_ = reply;
        fetching_ = true;
        stopped_ = false;
        percent_ = 0;
        emit progress(0);
        connect(reply, &QNetworkReply::finished, this, [this, reply, u] {
            reply->deleteLater();
            reply_ = nullptr;
            fetching_ = false;
            if (reply->error() == QNetworkReply::OperationCanceledError && stopped_) return (void)emit said(tx("The download is stopped."), false);
            if (reply->error() != QNetworkReply::NoError) return (void)emit said(tx("The download failed: %1").arg(reply->errorString()), true);
            Update signed_ = u;
            signed_.signature = reply->read(4096).trimmed();
            if (signed_.signature.isEmpty()) return (void)emit said(tx("This update isn't signed with Freepad's release key, so it wasn't installed."), true);
            download(signed_);
        });
        return;
    }
    const QString dir = folder();
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    QString name = QUrl(u.url).fileName();
    static const QRegularExpression odd("[^A-Za-z0-9._-]");
    name.remove(odd);
    if (!name.endsWith(".exe", Qt::CaseInsensitive)) return (void)emit said(tx("The download isn't an installer."), true);
    auto* file = new QFile(dir + "/" + name + ".part", this);
    if (!file->open(QIODevice::WriteOnly)) {
        emit said(file->errorString(), true);
        file->deleteLater();
        return;
    }
    QNetworkRequest r{QUrl(u.url)};
    r.setHeader(QNetworkRequest::UserAgentHeader, "Freepad");
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    r.setTransferTimeout(60000);  // when nothing more comes for a minute
    QNetworkReply* reply = ai::net()->get(r);
    reply_ = reply;
    fetching_ = true;
    stopped_ = false;
    auto wrote = std::make_shared<bool>(true);
    connect(reply, &QNetworkReply::readyRead, this, [reply, file, wrote] {
        const QByteArray d = reply->readAll();
        *wrote = *wrote && file->write(d) == d.size();
    });
    percent_ = 0;
    emit progress(0);
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 all) {
        const int p = all > 0 ? int(std::clamp<qint64>(got * 100 / all, 0, 100)) : 0;
        if (p != percent_) emit progress(percent_ = p);  // not each time a few bytes arrive
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, wrote, u, dir, name, sum, keyed] {
        reply->deleteLater();
        reply_ = nullptr;
        fetching_ = false;
        const QByteArray rest = reply->readAll();
        *wrote = *wrote && file->write(rest) == rest.size();
        file->close();
        const QString part = file->fileName(), whole = dir + "/" + name;
        file->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError && stopped_) {
            QFile::remove(part);
            return (void)emit said(tx("The download is stopped."), false);
        }
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(part);
            return (void)emit said(tx("The download failed: %1").arg(reply->errorString()), true);
        }
        if (!*wrote) {
            QFile::remove(part);
            return (void)emit said(tx("The download couldn't be saved: there may not be enough room on the disk."), true);
        }
        if (sum(part) != u.sha256 || !QFile::rename(part, whole)) {
            QFile::remove(part);
            return (void)emit said(tx("The download isn't what it should be, and was thrown away."), true);
        }
        // the release key signed exactly this: this version, this size, this fingerprint
        if (keyed && !genuine(statement(u.version, QFileInfo(whole).size(), sum(whole)), QByteArray::fromBase64(u.signature))) {
            QFile::remove(whole);
            return (void)emit said(tx("This update isn't signed with Freepad's release key, so it wasn't installed."), true);
        }
        // a signed Freepad only accepts updates signed by the same people
        const QString mine = signer(QCoreApplication::applicationFilePath());
        if (!mine.isEmpty() && signer(whole) != mine) {
            QFile::remove(whole);
            return (void)emit said(tx("The download is signed by somebody else, and was thrown away."), true);
        }
        file_ = whole;
        fileFor_ = u;
        emit ready(whole, u);
    });
}

void Updates::stop() {
    if (!reply_ || !fetching_) return;
    stopped_ = true;
    reply_->abort();
}

QString Updates::folder() { return QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/Freepad-update"; }

void Updates::tidy() { QDir(folder()).removeRecursively(); }

namespace {
QByteArray& keyInUse() {
    static QByteArray k = QByteArray::fromBase64(FREEPAD_RELEASE_KEY);  // installer\release-key.txt, when it was built
    return k;
}
}  // namespace

QByteArray Updates::releaseKey() { return keyInUse().size() == 64 ? keyInUse() : QByteArray(); }
void Updates::useKey(const QByteArray& key) { keyInUse() = key; }

QByteArray Updates::statement(const QString& version, qint64 size, const QString& sha256) {
    // tools/release-key.ps1 signs the same lines
    return "Freepad update\nversion " + version.toUtf8() + "\nsize " + QByteArray::number(size) + "\nsha256 " + sha256.toLower().toLatin1() + "\n";
}

bool Updates::genuine(const QByteArray& statement, const QByteArray& signature) {
    // ECDSA P-256 over SHA-256, the signature as r and s of 32 bytes each, as Windows makes and checks it
    const QByteArray key = releaseKey();
    if (key.size() != 64 || signature.size() != 64) return false;
    BCRYPT_ECCKEY_BLOB head{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
    QByteArray blob(reinterpret_cast<const char*>(&head), sizeof(head));
    blob += key;
    QByteArray hash = QCryptographicHash::hash(statement, QCryptographicHash::Sha256), sig = signature;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &k, reinterpret_cast<PUCHAR>(blob.data()), ULONG(blob.size()), 0) == 0) {
            ok = BCryptVerifySignature(k, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()), reinterpret_cast<PUCHAR>(sig.data()), ULONG(sig.size()), 0) == 0;
            BCryptDestroyKey(k);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

QStringList Updates::installArguments(qint64 pid, bool restore) {
    // /SILENT shows how far it is, without the wizard's pages; the waiting and opening again are in installer\Freepad.iss
    QStringList a{"/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", QString("/UPDATE=%1").arg(pid)};
    if (restore) a << "/RESTORE";
    return a;
}

bool Updates::install(const QString& installer, qint64 pid, bool restore) {
    const QFileInfo f(installer);
    return f.isFile() && QProcess::startDetached(f.absoluteFilePath(), installArguments(pid, restore), f.absolutePath());
}

QString Updates::signer(const QString& path) {
    const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
    WINTRUST_FILE_INFO fi{};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = file.c_str();
    WINTRUST_DATA d{};
    d.cbStruct = sizeof(d);
    d.dwUIChoice = WTD_UI_NONE;
    d.fdwRevocationChecks = WTD_REVOKE_NONE;
    d.dwUnionChoice = WTD_CHOICE_FILE;
    d.pFile = &fi;
    d.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG ok = WinVerifyTrust(nullptr, &action, &d);
    QString name;
    if (ok == ERROR_SUCCESS)
        if (CRYPT_PROVIDER_DATA* p = WTHelperProvDataFromStateData(d.hWVTStateData))
            if (CRYPT_PROVIDER_SGNR* s = WTHelperGetProvSignerFromChain(p, 0, FALSE, 0))
                if (CRYPT_PROVIDER_CERT* c = WTHelperGetProvCertFromChain(s, 0); c && c->pCert) {
                    wchar_t buf[512] = {};
                    CertGetNameStringW(c->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, buf, 512);
                    name = QString::fromWCharArray(buf);
                }
    d.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &d);
    return name;
}
