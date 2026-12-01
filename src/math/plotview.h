// Graphs of functions: dragged, zoomed, with the points that matter.
#pragma once
#include <QImage>
#include <QWidget>

#include "engine.h"

class PlotView : public QWidget {
    Q_OBJECT
public:
    explicit PlotView(QWidget* parent = nullptr);
    void setCurves(const QVector<cas::Curve>& c, double from = 0, double to = 0);
    QImage picture(const QSize& size, double scale) const;  // for a whiteboard
    QSize sizeHint() const override { return {400, 220}; }
    QRectF range() const { return QRectF(QPointF(x0_, y0_), QPointF(x1_, y1_)); }
    struct Mark {
        double x, y;
        QString what;
    };
    const QVector<Mark>& marks() const { return marks_; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    void home();
    void fitHeight();
    void findMarks();
    double value(int curve, double x) const;
    void draw(QPainter& p, const QSizeF& size, bool hover) const;
    static QColor color(int curve);
    QVector<cas::Curve> curves_;
    double from_ = 0, to_ = 0;
    double x0_ = -10, x1_ = 10, y0_ = -6, y1_ = 6;
    QVector<Mark> marks_;
    QPointF drag_, hover_;
    bool dragging_ = false, over_ = false;
};
