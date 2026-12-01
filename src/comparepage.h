// Two texts side by side, with what is different between them.
#pragma once
#include <QTimer>

#include "diff.h"
#include "page.h"

class Editor;
class QLabel;
class QToolButton;
class TextPage;

class ComparePage : public Page {
    Q_OBJECT
public:
    struct Side {
        QString title, text, language;
        QPointer<TextPage> page;  // an open tab: it can be changed, and is followed
    };
    ComparePage(const Side& a, const Side& b);

    Kind kind() const override { return Compare; }
    QIcon icon() const override;
    int differences() const { return int(hunks_.size()); }
    void go(int dir);
    void take(int hunk, bool leftToRight);
    Editor* leftEditor() const { return left_; }
    Editor* rightEditor() const { return right_; }

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void refresh();
    void paintBetween(QWidget* w);
    int hunkAt(int row) const;

    Side a_, b_;
    Editor *left_, *right_;
    QWidget* between_;
    QLabel* count_;
    struct Hunk {
        diff::Piece p;
        int row = 0, rows = 0;  // where it is shown
    };
    QVector<Hunk> hunks_;
    QVector<int> lineA_, lineB_;  // per shown row; -1: nothing here
    QTimer timer_;
    bool syncing_ = false;
};
