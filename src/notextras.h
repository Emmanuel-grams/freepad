// What belongs to notes besides their text: pictures in them, taking them elsewhere as PDF or web page, templates.
#pragma once
#include <QImage>
#include <QString>
#include <QVector>

class QMimeData;
class TextPage;

namespace notepics {
// a copy next to the note; what to write into it, or nothing and the reason
QString keep(const QImage& img, const QString& notePath, QString* err);
QString keepFile(const QString& picture, const QString& notePath, QString* err);
bool wants(const QMimeData* md);                      // a picture, and not text as well
bool paste(TextPage* p, const QMimeData* md);
bool insert(TextPage* p, const QString& picture);     // a picture's file
QString folderFor(const QString& notePath);
}  // namespace notepics

namespace noteexport {
QString html(TextPage* p);
QString write(TextPage* p, const QString& file);  // .pdf, .html; the error, or nothing
void ask(TextPage* p);
}  // namespace noteexport

namespace notetemplates {
struct Template {
    QString name, text;
    bool own = false;
};
QString folder();
QVector<Template> all();  // one's own before those that come with Freepad
QString fill(const QString& text, const QString& title, int* cursor = nullptr);
bool keep(const QString& name, const QString& text, QString* err);
QString today(QString* err);  // the file of today's note, made if it wasn't there
}  // namespace notetemplates
