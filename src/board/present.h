// Shows a board's frames one after the other, filling the screen.
#pragma once
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include "model.h"

class Presenter : public QWidget {
    Q_OBJECT
public:
    Presenter(Board* board, int startFrame, QWidget* parent);  // startFrame: an item's id, 0: the first
    int page() const { return at_; }
    int pages() const { return int(areas_.size()); }
    void go(int page);

signals:
    void closed(int frame);

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void resizeEvent(QResizeEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    QImage draw(int page);
    Board* board_;
    QVector<QRectF> areas_;
    QVector<int> ids_;
    QStringList names_;
    int at_ = 0;
    QImage now_, before_;
    double fade_ = 1;
    QElapsedTimer clock_, fadeClock_;
    QTimer timer_, quiet_;
    struct Dot {
        QPointF at;
        qint64 ms;
    };
    QVector<Dot> laser_;
    QPointF mouse_;
    bool laserOn_ = true, mouseIn_ = false, showBar_ = true;
};
