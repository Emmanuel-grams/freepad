// Finds words on a whiteboard.
#pragma once
#include "../widgets.h"

class Board;
class Canvas;

class BoardFind : public FloatingPanel {
    Q_OBJECT
public:
    BoardFind(Board* board, Canvas* canvas, QWidget* parent);
    void open();
    void step(int by);
    QLineEdit* field() const { return what_; }
    int hits() const { return int(ids_.size()); }
    void place();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void search();
    Board* board_;
    Canvas* canvas_;
    QLineEdit* what_;
    QLabel* info_;
    QVector<int> ids_;
    int at_ = -1;
};
