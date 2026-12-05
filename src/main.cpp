#include <QApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPixmap>
#include <QSettings>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <shobjidl.h>

#include "access.h"
#include "appcore.h"
#include "board/pdfpages.h"
#include "pdf/pdfdoc.h"
#include "mainwindow.h"
#include "theme.h"
#include "version.h"

namespace {
// dark normally, the orange icon while Windows' taskbar is light, as in EG Player
void updateIcon() {
    QSettings s(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)", QSettings::NativeFormat);
    const bool light = s.value("SystemUsesLightTheme", 0).toInt() == 1;
    static int shown = -1;
    if (shown == int(light)) return;
    shown = light;
    // straight from the program's resources: Qt's .ico reader would load every image plugin first
    QIcon icon;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 256}) {
        auto h = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(light ? 2 : 1), IMAGE_ICON, size, size, 0));
        if (!h) continue;
        icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(h)));
        DestroyIcon(h);
    }
    qApp->setWindowIcon(icon);
}
}  // namespace

int main(int argc, char** argv) {
    SetCurrentProcessExplicitAppUserModelID(L"Freepad.Freepad");
    // only to read a PDF for another one of it
    if (argc > 1 && QByteArray(argv[1]) == "--pdf") {
        QCoreApplication a(argc, argv);
        return pdfpages::serve(a.arguments().mid(2));
    }
    // started again by an earlier one: wait until that is gone
    for (int i = 1; i < argc; ++i)
        if (const QByteArray a(argv[i]); a.startsWith("--after="))
            if (const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, a.mid(8).toUInt())) {
                WaitForSingleObject(h, 8000);
                CloseHandle(h);
            }
    if (const int scale = access::scaleAtStart(); scale != 100 && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) qputenv("QT_SCALE_FACTOR", QByteArray::number(scale / 100.0));
    QApplication app(argc, argv);
    QApplication::setApplicationName("Freepad");
    QApplication::setOrganizationName("Freepad");
    QApplication::setApplicationVersion(FREEPAD_VERSION);

    QStringList files;
    for (const QString& a : QApplication::arguments().mid(1))
        if (!a.startsWith("--after=")) files << (a.startsWith("--") ? a : QFileInfo(a).absoluteFilePath());

    // one window: a second start hands its files to the first
    const QString name = "Freepad-" + QString::fromLatin1(QCryptographicHash::hash(MainWindow::dataDir().toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    {
        QLocalSocket s;
        s.connectToServer(name);
        if (s.waitForConnected(300)) {
            AllowSetForegroundWindow(ASFW_ANY);
            s.write(QJsonDocument(QJsonArray::fromStringList(files)).toJson(QJsonDocument::Compact) + "\n");
            s.waitForBytesWritten(2000);
            s.waitForDisconnected(1000);
            return 0;
        }
    }

    theme::apply(app);
    updateIcon();
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &app, [](Qt::ApplicationState st) {
        if (st == Qt::ApplicationActive) updateIcon();
    });

    // the app ends when its last window is closed, not when the last one is hidden
    QApplication::setQuitOnLastWindowClosed(false);
    app.setProperty("main", true);
    // Freepad's folder in Temp: what an end without warning left, and what was run, checked or looked at a day ago;
    // again twice a day, for a Freepad that keeps running
    const auto tidy = [] {
        pdf::Doc::cleanTemp();
        AppCore::get()->tidyTemp();
    };
    QTimer::singleShot(8000, &app, tidy);
    auto* tidying = new QTimer(&app);
    tidying->setInterval(12 * 3600 * 1000);
    QObject::connect(tidying, &QTimer::timeout, &app, tidy);
    tidying->start();
    pdfpages::helper = QCoreApplication::applicationFilePath();
    MainWindow w(files);

    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(name);
    server.listen(name);
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&server, &app] {
        while (QLocalSocket* s = server.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::readyRead, &app, [s] {
                if (!s->canReadLine()) return;
                QStringList f;
                for (const auto& v : QJsonDocument::fromJson(s->readLine()).array()) f << v.toString();
                s->disconnectFromServer();
                MainWindow* w = AppCore::get()->front();
                if (!w) return;
                if (w->clickThrough()) w->setClickThrough(false);
                if (f.contains("--new-window")) {
                    w = AppCore::get()->newWindow();
                    f.removeAll("--new-window");
                }
                w->bringToFront();
                w->openFiles(f);
            });
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
        }
    });

    // started with Windows: wait next to the clock
    if (!files.contains("--hidden") || !AppCore::get()->tray()) w.show();
    return QApplication::exec();
}
