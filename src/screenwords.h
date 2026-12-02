// The text in a box on the screen, read by Windows' own recogniser: copied, to be corrected or put into a note.
#pragma once
#include <QImage>
#include <QPointer>

#include "popups.h"

class MainWindow;
class QLabel;
class QPlainTextEdit;

class ScreenWords : public Popup {
    Q_OBJECT
public:
    ScreenWords(MainWindow* w, QWidget* parent);
    void read(const QImage& picture, const QRect& anchor);  // on the screen
    QString text() const;
    bool working() const { return working_; }
    static std::function<QString(const QImage&)> reader;    // tests have their own

signals:
    void done();

private:
    void place();
    QPointer<MainWindow> window_;
    QLabel* title_;
    QPlainTextEdit* text_;
    QPushButton *copy_, *note_;
    QRect anchor_;
    bool working_ = false;
};
