// Mathematics as it is set in books: fractions, roots, powers.
#pragma once
#include <QColor>
#include <QWidget>
#include <functional>

#include "syntax.h"

namespace mathtype {
struct Box {
    double w = 0, up = 0, down = 0;  // from the line it stands on
    std::function<void(QPainter&, QPointF)> draw;
    double height() const { return up + down; }
};
Box layout(const cas::T& t, double px, const QColor& c, bool decimalComma = false);
}  // namespace mathtype

class MathView : public QWidget {
    Q_OBJECT
public:
    explicit MathView(QWidget* parent = nullptr);
    void setMath(const cas::T& t, double px, bool decimalComma = false);
    void setColor(const std::function<QColor()>& c);  // asked again when the theme changes
    cas::T math() const { return t_; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    mathtype::Box box(double width) const;
    QStringList wrapped(double width) const;
    cas::T t_;
    double px_ = 18;
    bool comma_ = false;
    std::function<QColor()> color_;
};
