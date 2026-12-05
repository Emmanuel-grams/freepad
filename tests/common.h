// What the tests share.
#pragma once
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCborMap>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPainter>
#include <QMimeData>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTextBlock>
#include <QTextDocument>
#include <QToolButton>
#include <QtTest>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "board/boardpage.h"
#include "board/layerspanel.h"
#include "docking.h"
#include "findbar.h"
#include "ide/completion.h"
#include "ide/editor.h"
#include "ide/lsp.h"
#include "ide/panels.h"
#include "ide/syntax.h"
#include "ide/terminal.h"
#include "ide/tools.h"
#include "mainwindow.h"
#include "motionfx.h"
#include "palette.h"
#include "popups.h"
#include "settingsdialog.h"
#include "startpage.h"
#include "textio.h"
#include "textpage.h"
#include "theme.h"
#include "widgets.h"
#include "winapi.h"

namespace {
QTemporaryDir* dataDir = nullptr;
const QColor INK("#f4f4f6");

// Everything a test program puts in Temp (its data folders, Freepad's Temp\Freepad, what compilers, language servers
// and the PDF helper write there) goes into a folder of its own, removed when the program ends. One that a stopped
// run left behind goes a day later.
void ownTemp() {
    static QTemporaryDir* root = nullptr;
    if (root) return;
    const QString all = QDir::tempPath() + "/freepad-testruns";
    QDir().mkpath(all);
    const QDateTime old = QDateTime::currentDateTime().addDays(-1);
    for (const QFileInfo& f : QDir(all).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (f.lastModified() < old) QDir(f.filePath()).removeRecursively();
    static QTemporaryDir own(all + "/" + QCoreApplication::applicationName() + "-XXXXXX");
    root = &own;
    const QByteArray path = QDir::toNativeSeparators(own.path()).toLocal8Bit();
    qputenv("TMP", path);  // QDir::tempPath() and the programs started read it
    qputenv("TEMP", path);
}

void freshData() {
    ownTemp();
    delete dataDir;
    dataDir = new QTemporaryDir;
    qputenv("FREEPAD_DATA", dataDir->path().toUtf8());
    Canvas::opt = ToolOptions();
    Editor::look = Editor::Look();
    QSettings(dataDir->path() + "/settings.ini", QSettings::IniFormat).setValue("startWith", "note");
}

// what the next window begins with: "start", "note" or "tabs", those from last time
void startWith(const QString& s) {
    QSettings qs(dataDir->filePath("settings.ini"), QSettings::IniFormat);
    qs.setValue("startWith", s);
    qs.sync();
}

std::unique_ptr<MainWindow> window(const QStringList& files = {}) {
    auto w = std::make_unique<MainWindow>(files);
    w->show();
    if (!QTest::qWaitForWindowExposed(w.get())) qWarning("not exposed");
    QTest::qWait(60);
    return w;
}

void shot(QWidget* w, const QString& name) {
    const QString dir = qEnvironmentVariable("FREEPAD_SHOTS");
    if (dir.isEmpty()) return;
    QPixmap pm = w->grab();
    // the pop-ups above it are windows of their own
    for (auto* x : QApplication::topLevelWidgets())
        if (x != w && x->isVisible() && (x->windowType() == Qt::Popup || x->windowType() == Qt::ToolTip || x->windowType() == Qt::Tool) && w->inherits("MainWindow")) {
            QPainter p(&pm);
            p.drawPixmap(w->mapFromGlobal(x->mapToGlobal(QPoint(0, 0))), x->grab());
        }
    pm.save(dir + "/" + name + ".png");
    qInfo("%s", qPrintable(name));
}

// a command by its name, so the tests don't depend on which window is in front
void trigger(MainWindow& w, const QString& name) {
    for (auto* a : w.actions())
        if (QString(a->text()).remove('&') == name) return a->trigger();
    qFatal("no such command: %s", qPrintable(name));
}

TextPage* note(MainWindow& w) { return qobject_cast<TextPage*>(w.currentPage()); }

void drag(Canvas* c, QList<QPoint> pts, Qt::KeyboardModifiers m = {}) {
    QTest::mouseMove(c, pts.first());
    QTest::mousePress(c, Qt::LeftButton, m, pts.first());
    for (int i = 1; i < pts.size(); ++i) {
        const QPoint a = pts[i - 1], b = pts[i];
        for (int k = 1; k <= 8; ++k) {
            QMouseEvent e(QEvent::MouseMove, QPointF(a + (b - a) * k / 8.0), c->mapToGlobal(QPointF(a + (b - a) * k / 8.0)),
                          Qt::NoButton, Qt::LeftButton, m);
            QApplication::sendEvent(c, &e);
        }
    }
    QTest::mouseRelease(c, Qt::LeftButton, m, pts.last());
}

int diff(const QImage& a, const QImage& b) {  // the biggest difference of any channel
    if (a.size() != b.size()) return 999;
    int worst = 0;
    const QImage x = a.convertToFormat(QImage::Format_ARGB32_Premultiplied), y = b.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (int r = 0; r < x.height(); ++r) {
        const uchar *p = x.constScanLine(r), *q = y.constScanLine(r);
        for (int i = 0; i < x.width() * 4; ++i) worst = qMax(worst, qAbs(int(p[i]) - int(q[i])));
    }
    return worst;
}

int unlike(const QImage& a, const QImage& b) { return diff(a, b); }

// answers every question with no (the PC's user may bring the window to the front at any time)
struct SayNo {
    QTimer timer;
    SayNo() {
        QObject::connect(&timer, &QTimer::timeout, [] {
            if (auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget())) d->reject();
        });
        timer.start(30);
    }
};

ItemPtr rect(double x, double y, double w, double h, const QColor& fill) {
    auto s = std::make_shared<ShapeItem>();
    s->c = QPointF(x + w / 2, y + h / 2);
    s->w = w;
    s->h = h;
    s->fill = fill;
    s->stroke = Qt::transparent;
    s->width = 0;
    return s;
}

QImage whole(const Board& b, const QRectF& area = QRectF(-20, -20, 400, 300)) {
    return b.render(b.root(), area, 1, b.state().background);
}
}  // namespace

