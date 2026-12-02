// The pages of a PDF as pictures, by Windows' own PDF reader. Not on the window's thread: it waits.
#pragma once
#include <QImage>
#include <QString>
#include <functional>

namespace pdfpages {
bool possible();
// Windows' reader brings the graphics driver along, 80 MB that would stay. With a program to start here, it is read by
// that one, "--pdf ...", which ends right after.
extern QString helper;
int serve(const QStringList& args);  // in that program
int count(const QString& file, QString* err);  // -1 when it can't be read
// each page as it is ready; false from it stops
bool render(const QString& file, int from, int to, int width, const std::function<bool(int page, const QImage& img)>& ready, QString* err);
QImage lighter(const QImage& img);  // the same in less memory, where it has no colours
}  // namespace pdfpages
