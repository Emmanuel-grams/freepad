#include "params.h"

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>
#include <QSlider>

#include "../i18n.h"
#include "../theme.h"

ParamSliders::ParamSliders(QWidget* parent) : QWidget(parent) {
    auto* g = new QGridLayout(this);
    g->setContentsMargins(0, 0, 0, 0);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(6);
    g->setColumnStretch(1, 1);
}

void ParamSliders::setValues(int kind, const adjust::Values& v) {
    auto* g = static_cast<QGridLayout*>(layout());
    if (kind == kind_ && v == v_) return;
    const auto& in = adjust::info(kind);
    v_ = v;
    if (kind != kind_) {
        kind_ = kind;
        sliders_.clear();
        numbers_.clear();
        while (QLayoutItem* i = g->takeAt(0)) {
            if (i->widget()) i->widget()->deleteLater();
            delete i;
        }
        for (int i = 0; i < in.params.size(); ++i) {
            const adjust::Param p = in.params[i];
            const bool fine = p.max - p.min <= 10;
            auto* l = theme::label(QString::fromUtf8(p.name), theme::Type::Body, "dim");
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(0, 1000);
            s->setMinimumWidth(84);
            s->setAccessibleName(tx(p.name));
            auto* n = new QDoubleSpinBox;
            n->setRange(p.min, p.max);
            n->setDecimals(fine ? 1 : 0);
            n->setSingleStep(fine ? .1 : 1);
            n->setFixedWidth(62);
            n->setKeyboardTracking(false);
            n->setButtonSymbols(QAbstractSpinBox::NoButtons);
            n->setAlignment(Qt::AlignCenter);
            n->setAccessibleName(tx(p.name));
            g->addWidget(l, i, 0);
            g->addWidget(s, i, 1);
            g->addWidget(n, i, 2);
            sliders_ << s;
            numbers_ << n;
            connect(s, &QSlider::valueChanged, this, [this, n, p, i, fine, s](int k) {
                if (busy_) return;
                busy_ = true;
                v_[i] = p.min + (p.max - p.min) * k / 1000;
                if (!fine) v_[i] = qRound(v_[i]);
                n->setValue(v_[i]);
                busy_ = false;
                emit changed(v_);
                if (!s->isSliderDown()) emit finished();
            });
            connect(n, &QDoubleSpinBox::valueChanged, this, [this, s, p, i](double k) {
                if (busy_) return;
                busy_ = true;
                v_[i] = k;
                s->setValue(qRound((k - p.min) / (p.max - p.min) * 1000));
                busy_ = false;
                emit changed(v_);
                emit finished();
            });
            connect(s, &QSlider::sliderReleased, this, &ParamSliders::finished);
        }
        if (in.params.isEmpty()) g->addWidget(theme::label("Nothing to set.", theme::Type::Caption, "hint"), 0, 0, 1, 3);
    }
    busy_ = true;
    for (int i = 0; i < sliders_.size(); ++i) {
        const auto& p = in.params[i];
        sliders_[i]->setValue(qRound((v[i] - p.min) / (p.max - p.min) * 1000));
        numbers_[i]->setValue(v[i]);
    }
    busy_ = false;
}
