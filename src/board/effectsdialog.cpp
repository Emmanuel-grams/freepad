#include "effectsdialog.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "../winapi.h"
#include "boardpage.h"

EffectsDialog::EffectsDialog(Board* board, int layer, QWidget* parent) : QDialog(parent), board_(board), layer_(layer) {
    const Node* n = board->node(layer);
    fx_ = was_ = n->fx;
    setWindowTitle(tx("Layer effects"));
    setMinimumWidth(420);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(14);
    v->addWidget(theme::label(n->name, theme::Type::Title));
    timer_.setSingleShot(true);
    timer_.setInterval(25);
    connect(&timer_, &QTimer::timeout, this, &EffectsDialog::apply);

    struct Number {
        const char* name;
        double* value;
        int min, max;
    };
    auto section = [&](const char* name, bool* on, QColor* color, std::initializer_list<Number> numbers) {
        auto* head = new QHBoxLayout;
        auto* sw = new ToggleSwitch;
        sw->setChecked(*on);
        sw->setAccessibleName(tx(name));
        head->addWidget(sw);
        head->addWidget(theme::label(QString::fromUtf8(name), theme::Type::Strong));
        head->addStretch(1);
        auto* c = new ColorButton("Colour", false);
        c->setColor(*color);
        c->setFocusPolicy(Qt::StrongFocus);
        c->setAccessibleName(tx("Colour"));
        head->addWidget(c);
        v->addLayout(head);
        auto* box = new QWidget;
        auto* g = new QGridLayout(box);
        g->setContentsMargins(48, 0, 0, 0);
        g->setHorizontalSpacing(10);
        g->setVerticalSpacing(4);
        g->setColumnStretch(1, 1);
        int row = 0;
        auto add = [&](const QString& label, int lo, int hi, int now, auto set) {
            auto* s = new QSlider(Qt::Horizontal);
            s->setRange(lo, hi);
            s->setValue(now);
            s->setAccessibleName(tx(label));
            auto* b = new QSpinBox;
            b->setRange(lo, hi);
            b->setValue(now);
            b->setFixedWidth(56);
            b->setAlignment(Qt::AlignCenter);
            b->setButtonSymbols(QAbstractSpinBox::NoButtons);
            b->setAccessibleName(tx(label));
            connect(s, &QSlider::valueChanged, b, &QSpinBox::setValue);
            connect(b, &QSpinBox::valueChanged, s, &QSlider::setValue);
            connect(s, &QSlider::valueChanged, this, [this, set](int k) {
                set(k);
                timer_.start();
            });
            g->addWidget(theme::label(label, theme::Type::Body, "dim"), row, 0);
            g->addWidget(s, row, 1);
            g->addWidget(b, row, 2);
            ++row;
        };
        for (auto& k : numbers) add(QString::fromUtf8(k.name), k.min, k.max, qRound(*k.value), [p = k.value](int x) { *p = x; });
        add("Opacity", 0, 100, qRound(color->alphaF() * 100), [color](int x) { color->setAlphaF(float(x / 100.0)); });
        v->addWidget(box);
        box->setVisible(*on);
        c->setVisible(*on);
        connect(sw, &QAbstractButton::toggled, this, [this, on, box, c](bool b) {
            *on = b;
            box->setVisible(b);
            c->setVisible(b);
            timer_.start();
            QTimer::singleShot(0, this, [this] { adjustSize(); });
        });
        connect(c, &ColorButton::picked, this, [this, color](const QColor& k) {
            const float a = color->alphaF();
            *color = k;
            color->setAlphaF(a);
            timer_.start();
        });
    };
    section("Shadow", &fx_.shadow, &fx_.shadowColor, {{"Across", &fx_.shadowX, -60, 60}, {"Down", &fx_.shadowY, -60, 60}, {"Softness", &fx_.shadowBlur, 0, 60}});
    v->addWidget(hline());
    section("Glow", &fx_.glow, &fx_.glowColor, {{"Size", &fx_.glowSize, 1, 80}});
    v->addWidget(hline());
    section("Outline", &fx_.stroke, &fx_.strokeColor, {{"Width", &fx_.strokeWidth, 1, 40}});
    v->addWidget(hline());
    section("Colour over it", &fx_.overlay, &fx_.overlayColor, {});
    v->addStretch(1);

    auto* row = new QHBoxLayout;
    auto* none = new QPushButton(tx("No effects"));
    auto* cancel = new QPushButton(tx("Cancel"));
    auto* ok = new QPushButton(tx("Done"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    row->addWidget(none);
    row->addStretch(1);
    row->addWidget(cancel);
    row->addWidget(ok);
    v->addLayout(row);
    connect(none, &QPushButton::clicked, this, [this] {
        fx_ = LayerFx();
        accept();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    winapi::setCaptionColor(winId(), theme::t().panel);
}

void EffectsDialog::apply() {
    Node* n = board_->edit(layer_);
    if (!n || n->fx == fx_) return;
    n->fx = fx_;
    board_->touch();
}

void EffectsDialog::done(int r) {
    timer_.stop();
    if (Node* n = board_->edit(layer_)) {
        n->fx = r == Accepted ? fx_ : was_;
        if (r == Accepted && !(fx_ == was_)) board_->commit("Layer effects");
        else board_->touch();
    }
    QDialog::done(r);
}
