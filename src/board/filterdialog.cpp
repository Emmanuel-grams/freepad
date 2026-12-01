#include "filterdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../winapi.h"
#include "canvas.h"
#include "params.h"

FilterDialog::FilterDialog(Canvas* canvas, int kind, QWidget* parent) : QDialog(parent), canvas_(canvas), kind_(kind) {
    setWindowTitle(tx("Filter"));
    setMinimumWidth(360);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(12);
    auto* box = new QComboBox;
    for (auto& i : adjust::all())
        if (i.kind != adjust::None) box->addItem(tx(i.name), int(i.kind));
    box->setCurrentIndex(qMax(0, box->findData(kind)));
    box->setAccessibleName(tx("Filter"));
    v->addWidget(box);
    sliders_ = new ParamSliders;
    v->addWidget(sliders_);
    v->addStretch(1);
    auto* row = new QHBoxLayout;
    auto* see = new QCheckBox(tx("Preview"));
    see->setChecked(true);
    auto* cancel = new QPushButton(tx("Cancel"));
    auto* ok = new QPushButton(tx("Apply"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    row->addWidget(see);
    row->addStretch(1);
    row->addWidget(cancel);
    row->addWidget(ok);
    v->addLayout(row);
    timer_.setSingleShot(true);
    timer_.setInterval(30);
    connect(&timer_, &QTimer::timeout, this, [this, see] {
        if (see->isChecked()) canvas_->filterSelection(kind_, sliders_->values(), false);
        else canvas_->cancelFilter();
    });
    connect(see, &QCheckBox::toggled, this, [this] { timer_.start(); });
    connect(sliders_, &ParamSliders::changed, this, [this] { timer_.start(); });
    connect(box, &QComboBox::currentIndexChanged, this, [this, box] { pick(box->currentData().toInt()); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    pick(box->currentData().toInt());
    winapi::setCaptionColor(winId(), theme::t().panel);
}

void FilterDialog::pick(int kind) {
    kind_ = kind;
    sliders_->setValues(kind, adjust::defaults(kind));
    timer_.start();
    QTimer::singleShot(0, this, [this] { adjustSize(); });
}

void FilterDialog::done(int r) {
    timer_.stop();
    if (r == Accepted) canvas_->filterSelection(kind_, sliders_->values(), true);
    else canvas_->cancelFilter();
    QDialog::done(r);
}
