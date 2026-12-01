// Sliders for the values of a filter or an adjustment layer.
#pragma once
#include <QWidget>

#include "adjust.h"

class QDoubleSpinBox;
class QSlider;

class ParamSliders : public QWidget {
    Q_OBJECT
public:
    explicit ParamSliders(QWidget* parent = nullptr);
    void setValues(int kind, const adjust::Values& v);
    int kind() const { return kind_; }
    adjust::Values values() const { return v_; }
signals:
    void changed(const adjust::Values& v);
    void finished();  // let go of

private:
    int kind_ = -1;
    adjust::Values v_{};
    QList<QSlider*> sliders_;
    QList<QDoubleSpinBox*> numbers_;
    bool busy_ = false;
};
