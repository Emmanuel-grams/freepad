// Filters for the selected pictures, seen on the board while the sliders move.
#pragma once
#include <QDialog>
#include <QTimer>

#include "adjust.h"

class Canvas;
class ParamSliders;

class FilterDialog : public QDialog {
    Q_OBJECT
public:
    FilterDialog(Canvas* canvas, int kind, QWidget* parent);
    ParamSliders* sliders() const { return sliders_; }
    void done(int r) override;

private:
    void pick(int kind);
    Canvas* canvas_;
    ParamSliders* sliders_;
    QTimer timer_;
    int kind_;
};
