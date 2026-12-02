#include "updates.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QVersionNumber>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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
        for (const auto& v : o["assets"].toArray()) {
            const QJsonObject a = v.toObject();
            if (!a["name"].toString().endsWith(".exe", Qt::CaseInsensitive)) continue;
            u.url = a["browser_download_url"].toString();
            const QString d = a["digest"].toString();
            if (d.startsWith("sha256:")) u.sha256 = d.mid(7);
            break;
        }
    } else {
        u.version = o["version"].toString();
        u.notes = o["notes"].toString();
        u.url = o["url"].toString();
        u.sha256 = o["sha256"].toString();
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
    if (reply_) return;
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
    connect(reply, &QNetworkReply::finished, this, [this, reply, quiet] {
        reply->deleteLater();
        reply_ = nullptr;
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
        if (newer(u.version, FREEPAD_VERSION)) emit found(u);
        else if (!quiet) emit said(tx("This is the newest version."), false);
    });
}

void Updates::download(const Update& u) {
    if (reply_) return;
    if (!allowed(u.url)) return (void)emit said(tx("The download's address isn't safe."), true);
    // without its fingerprint there is no telling whether it is the right file
    static const QRegularExpression hex("^[0-9a-f]{64}$");
    if (!hex.match(u.sha256).hasMatch()) return (void)emit said(tx("The download can't be checked: its fingerprint is missing."), true);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/Freepad-update";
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
    QNetworkReply* reply = ai::net()->get(r);
    reply_ = reply;
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    connect(reply, &QNetworkReply::readyRead, this, [reply, file, hash] {
        const QByteArray d = reply->readAll();
        hash->addData(d);
        file->write(d);
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 all) {
        if (all > 0) emit progress(int(got * 100 / all));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, hash, u, dir, name] {
        reply->deleteLater();
        reply_ = nullptr;
        const QByteArray rest = reply->readAll();
        hash->addData(rest);
        file->write(rest);
        file->close();
        const QString part = file->fileName(), whole = dir + "/" + name;
        file->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(part);
            return (void)emit said(tx("The download failed: %1").arg(reply->errorString()), true);
        }
        if (QString::fromLatin1(hash->result().toHex()) != u.sha256) {
            QFile::remove(part);
            return (void)emit said(tx("The download isn't what it should be, and was thrown away."), true);
        }
        QFile::rename(part, whole);
        // a signed Freepad only accepts updates signed by the same people
        const QString mine = signer(QCoreApplication::applicationFilePath());
        if (!mine.isEmpty() && signer(whole) != mine) {
            QFile::remove(whole);
            return (void)emit said(tx("The download is signed by somebody else, and was thrown away."), true);
        }
        emit ready(whole, u);
    });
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
