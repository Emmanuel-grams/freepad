// The lines one is inside of, kept at the top while scrolling.
#pragma once
#include <QWidget>

class Editor;

class StickyLines : public QWidget {
public:
    explicit StickyLines(Editor* e);
    void place();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    Editor* ed_;
    QVector<int> lines_;
};
