// What is asked about a PDF.
#pragma once
#include <QImage>
#include <QPolygonF>
#include <QString>
#include <QVector>
#include "pdfdoc.h"

class QWidget;

namespace pdf::dialogs {
// "1-3, 7, 9-": the pages, from 0; nothing when it can't be read
QVector<int> pagesOf(const QString& text, int count, bool* ok);
QString pagesText(const QVector<int>& pages);
bool askPages(QWidget* w, const QString& title, const QString& text, int count, const QString& suggestion, QVector<int>* out);
bool askSplit(QWidget* w, int count, bool headings, QVector<QVector<int>>* parts, bool* atHeadings);
QString askPassword(QWidget* w, const QString& name, bool wrong, bool* ok);

struct Numbers {
    int place = 4;          // 0-2 above, 3-5 below: left, middle, right
    QString form = "%1";    // %1 the page, %2 how many
    int start = 1;
    bool skipFirst = false;
    double size = 10;
};
bool askNumbers(QWidget* w, int count, Numbers* n);

struct Water {
    QString text;
    QColor color = QColor(200, 40, 40);
    double opacity = .18;
    bool slanted = true, behind = false;
    QVector<int> pages;
};
bool askWatermark(QWidget* w, int count, Water* x);

struct Protect {
    QString user, owner;
    int permissions = -4;
};
bool askProtect(QWidget* w, Protect* p);
bool askProperties(QWidget* w, const Doc& d, const State& s, const QString& path, QMap<QByteArray, QString>* info, bool* remove);
int askSmaller(QWidget* w);                          // 0: not at all; -1: keep the pictures; else dots an inch
bool askLink(QWidget* w, int count, QString* target);  // an address, or "#" and a page from 0

struct Pictures {
    QString format = "png";
    int dpi = 150;
    QVector<int> pages;
};
bool askPictures(QWidget* w, int count, const QString& suggestion, Pictures* p);

// a signature, drawn, written or from a picture; as marks around zero
bool askSignature(QWidget* w, QVector<Mark>* out);
QVector<Mark> keptSignature();
void forgetSignature();
}  // namespace pdf::dialogs
