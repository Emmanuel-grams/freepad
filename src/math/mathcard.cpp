#include "mathcard.h"

#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include "../access.h"
#include "../i18n.h"
#include "../theme.h"
#include "../widgets.h"
#include "mathview.h"
#include "plotview.h"

using theme::t;

namespace {
constexpr int WIDTH = 440;
bool lastSteps = false;

const char* kindName(const QString& k) {
    static const QHash<QString, const char*> h = {
        {"value", "Calculation"}, {"solve", "Equation"}, {"system", "Equations"}, {"inequality", "Inequality"}, {"derivative", "Derivative"},
        {"integral", "Integral"}, {"limit", "Limit"}, {"simplify", "Simplified"}, {"factor", "Factored"}, {"expand", "Expanded"}, {"graph", "Graph"},
        {"definition", "Definition"}, {"check", "Check"}, {"convert", "Conversion"}, {"list", "Numbers"}};
    return h.value(k, "Math");
}
}  // namespace

MathCard::MathCard(QWidget* parent) : Popup(parent), gone_(std::make_shared<std::atomic<bool>>(false)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setAccessibleName(tx("Answer"));
    setFixedWidth(WIDTH);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 14);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    auto* icon = new QLabel;
    icon->setPixmap(theme::icon("math", theme::Tint::Accent).pixmap(16, 16));
    kind_ = theme::label("Math", theme::Type::Strong);
    top->addWidget(icon);
    top->addWidget(kind_, 1);
    auto* x = theme::iconButton("close", tx("Close"), 10);
    x->setFixedSize(26, 26);
    connect(x, &QToolButton::clicked, this, &QWidget::close);
    top->addWidget(x);
    v->addLayout(top);
    seen_ = new QLabel;
    seen_->setAlignment(Qt::AlignCenter);
    seen_->setAccessibleName(tx("What was read"));
    seen_->hide();
    v->addWidget(seen_);
    field_ = new QLineEdit;
    field_->setPlaceholderText(tx("Type a problem, such as x² − 5x + 6 = 0"));
    field_->setAccessibleName(tx("Problem"));
    field_->setFont(theme::font(theme::Type::Body));
    field_->installEventFilter(this);
    v->addWidget(field_);
    scroll_ = new QScrollArea;
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->viewport()->setAutoFillBackground(false);
    scroll_->setStyleSheet("QScrollArea { background: transparent; }");
    v->addWidget(scroll_, 1);
    auto* foot = new QHBoxLayout;
    foot->setSpacing(8);
    insert_ = new QPushButton;
    insert_->setProperty("accent", true);
    copy_ = new QPushButton(tx("Copy"));
    more_ = theme::iconButton("more", tx("More"), 15);
    more_->setFixedSize(32, 30);
    more_->setPopupMode(QToolButton::InstantPopup);
    auto* m = new QMenu(more_);
    connect(m, &QMenu::aboutToShow, this, [this, m] { fillMore(m); });
    more_->setMenu(m);
    foot->addWidget(insert_);
    foot->addWidget(copy_);
    foot->addStretch(1);
    foot->addWidget(more_);
    v->addLayout(foot);
    connect(insert_, &QPushButton::clicked, this, [this] {
        if (!answer_.ok || running_) return;
        const auto f = ask_.insert;
        const auto a = answer_;
        const QString p = field_->text();
        const bool c = changed_;
        close();
        if (f) f(a, p, c);
    });
    connect(copy_, &QPushButton::clicked, this, [this] { copy(copyText()); });
    wait_.setSingleShot(true);
    wait_.setInterval(90);
    connect(&wait_, &QTimer::timeout, this, &MathCard::work);
    connect(field_, &QLineEdit::textEdited, this, [this] {
        changed_ = true;
        running_ = true;
        wait_.start();
    });
}

MathCard::~MathCard() { *gone_ = true; }

QString MathCard::oneLine(const QString& problem) {
    QStringList l;
    for (QString s : problem.split('\n'))
        if (!(s = s.trimmed()).isEmpty()) l << s;
    return l.join("; ");
}

QString MathCard::errorText(const QString& e) {
    if (e.isEmpty()) return tx("This can't be read");
    // the name in it isn't part of what is translated
    const int a = int(e.indexOf(QChar(0x201c))), z = int(e.indexOf(QChar(0x201d)));
    if (a >= 0 && z > a) return tx(e.left(a + 1) + "%1" + e.mid(z)).arg(e.mid(a + 1, z - a - 1));
    return tx(e);
}

void MathCard::remember(bool on) { lastSteps = on; }

void MathCard::open(const Ask& ask, const QRect& anchor) {
    ask_ = ask;
    anchor_ = anchor;
    stepsOn_ = lastSteps;
    field_->setText(oneLine(ask.problem));
    insert_->setVisible(bool(ask.insert));
    insert_->setText(ask.insertText.isEmpty() ? tx("Write it down") : ask.insertText);
    if (!ask.seen.isNull()) {  // small, to compare
        const double dpr = devicePixelRatioF();
        QPixmap pm = QPixmap::fromImage(ask.seen.scaled(QSizeF(QSizeF(ask.seen.size()).scaled(QSizeF(qMin(WIDTH - 34.0, ask.seen.width() / ask.seen.devicePixelRatio()), 92), Qt::KeepAspectRatio) * dpr).toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(dpr);
        QPixmap round(pm.size());
        round.setDevicePixelRatio(dpr);
        round.fill(Qt::transparent);
        QPainter p(&round);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QBrush(pm));
        p.setPen(QPen(t().border, 1));
        p.drawRoundedRect(QRectF(QPointF(0, 0), pm.deviceIndependentSize()).adjusted(.5, .5, -.5, -.5), 6, 6);
        p.end();
        seen_->setPixmap(round);
        seen_->show();
    }
    if (ask.readIt) {
        readFirst();
        show();
    } else if (ask.answer.ok) {
        setAnswer(ask.answer);
        show();
    } else if (field_->text().isEmpty()) {
        setAnswer(cas::Answer());
        show();
    } else {  // it opens with its answer, which takes a moment at most
        work();
    }
    if (isVisible()) field_->setFocus();
}

void MathCard::readFirst() {
    running_ = true;
    setAnswer(cas::Answer());
    const int g = ++generation_;
    QPointer<MathCard> self(this);
    QThreadPool::globalInstance()->start([self, g, gone = gone_, readIt = ask_.readIt, o = ask_.options] {
        const reader::Reading r = readIt([gone] { return gone->load(); });
        if (gone->load()) return;
        // several lines: those that belong together, or the first that has an answer
        QString problem = r.text;
        if (r.ok() && r.text.contains('\n')) {
            const auto l = cas::answers(r.text.split('\n'), o, true, [gone] { return gone->load(); });
            if (!l.isEmpty()) problem = l.first().found.problem;
            for (auto& a : l)
                if (a.answer.kind == "system") problem = a.found.problem;
        }
        QMetaObject::invokeMethod(qApp, [self, g, r, problem] {
            if (!self || self->generation_ != g || self->changed_) return;
            self->reading_ = r;
            self->ask_.latex = r.latex;
            if (!r.ok()) {
                self->running_ = false;
                cas::Answer a;
                a.error = r.error.isEmpty() ? QStringLiteral("Nothing could be read here") : r.error;
                self->setAnswer(a);
                return;
            }
            QString s = oneLine(problem);
            if (s.endsWith('=')) s.chop(1);
            self->field_->setText(s.trimmed());
            self->work();
        });
    });
}

void MathCard::work() {
    const QString problem = field_->text().trimmed();
    const int g = ++generation_;
    if (problem.isEmpty()) {
        running_ = false;
        return setAnswer(cas::Answer());
    }
    running_ = true;
    QPointer<MathCard> self(this);
    QThreadPool::globalInstance()->start([self, g, problem, o = ask_.options, names = ask_.names] {
        cas::Engine e;
        e.options = o;
        if (names) e.names = names();
        const cas::Answer a = e.answer(problem);
        QMetaObject::invokeMethod(qApp, [self, g, a] {
            if (!self || self->generation_ != g) return;
            self->running_ = false;
            if (!self->changed_) self->ask_.answer = a;
            self->setAnswer(a);
            if (!self->isVisible()) {
                self->show();
                self->field_->setFocus();
            }
        });
    });
}

cas::T MathCard::mainMath() const { return answer_.results.isEmpty() ? nullptr : answer_.results.first().math; }

void MathCard::setAnswer(const cas::Answer& a) {
    answer_ = a;
    kind_->setText(tx(kindName(a.ok ? a.kind : QString())));
    copy_->setEnabled(a.ok);
    insert_->setEnabled(a.ok);
    more_->setEnabled(a.ok);
    plot_ = nullptr;
    steps_ = nullptr;
    stepsBtn_ = nullptr;
    const bool comma = ask_.options.decimalComma;
    auto* body = new QWidget;
    body->setObjectName("mathBody");
    body->setStyleSheet("QWidget#mathBody { background: transparent; }");
    auto* v = new QVBoxLayout(body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(10);
    auto math = [&](const cas::T& what, double px, std::function<QColor()> c = {}) {
        auto* w = new MathView;
        w->setMath(what, px, comma);
        if (c) w->setColor(c);
        return w;
    };
    if (a.ok) {
        // as it was understood
        if (a.problem && a.kind != "definition") v->addWidget(math(a.problem, 17, [] { return t().text2; }));
        const bool known = !ask_.shown.isEmpty() && !changed_ && ask_.shown != a.text && ask_.shown != a.fill;
        if (!a.results.isEmpty()) {
            auto* box = new QFrame;
            box->setObjectName("mathAnswer");
            box->setStyleSheet(QString("QFrame#mathAnswer { background: %1; border-radius: 8px; }").arg(t().accentSoft.name(QColor::HexArgb)));
            auto* h = new QVBoxLayout(box);
            h->setContentsMargins(14, 9, 14, 11);
            h->setSpacing(2);
            const auto& r = a.results.first();
            auto* l = theme::label(tx(r.label), theme::Type::Caption, "dim");
            h->addWidget(l);
            h->addWidget(math(known ? cas::tree(cas::Tree::Text, ask_.shown) : r.math, 25));
            v->addWidget(box);
        }
        if (a.results.size() > 1) {
            auto* g = new QGridLayout;
            g->setHorizontalSpacing(14);
            g->setVerticalSpacing(8);
            g->setColumnStretch(1, 1);
            for (int i = 1; i < a.results.size() && i < 14; ++i) {
                auto* l = theme::label(tx(a.results[i].label), theme::Type::Caption, "dim");
                g->addWidget(l, i, 0, Qt::AlignLeft | Qt::AlignVCenter);
                g->addWidget(math(a.results[i].math, 16), i, 1);
            }
            v->addLayout(g);
        }
        if (!a.curves.isEmpty()) {
            plot_ = new PlotView;
            plot_->setFixedHeight(210);
            plot_->setCurves(a.curves, a.from, a.to);
            plot_->setToolTip(tx("Drag to move, turn the wheel to zoom, double-click to see everything"));
            v->addWidget(plot_);
        }
        if (!a.steps.isEmpty()) {
            stepsBtn_ = new QToolButton;
            stepsBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            stepsBtn_->setIconSize(QSize(10, 10));
            connect(stepsBtn_, &QToolButton::clicked, this, [this] {
                lastSteps = !stepsOn_;
                showSteps(lastSteps);
            });
            v->addWidget(stepsBtn_, 0, Qt::AlignLeft);
            steps_ = new QWidget;
            auto* g = new QGridLayout(steps_);
            g->setContentsMargins(0, 0, 0, 0);
            g->setHorizontalSpacing(10);
            g->setVerticalSpacing(4);
            g->setColumnStretch(1, 1);
            int row = 0;
            for (int i = 0; i < a.steps.size(); ++i) {
                auto* n = theme::label(QString::number(i + 1), theme::Type::Caption, "dim");
                n->setFixedWidth(18);
                g->addWidget(n, row, 0, Qt::AlignRight | Qt::AlignTop);
                auto* l = theme::label(tx(a.steps[i].text), theme::Type::Caption, "dim");
                l->setWordWrap(true);
                g->addWidget(l, row, 1);
                ++row;
                if (a.steps[i].math || a.steps[i].tree) {
                    g->addWidget(math(a.steps[i].tree ? a.steps[i].tree : cas::fromEx(a.steps[i].math), 17), row, 1);
                    ++row;
                }
                if (i + 1 < a.steps.size()) g->setRowMinimumHeight(row++, 4);
            }
            v->addWidget(steps_);
        }
    } else {
        const bool reading = running_ && ask_.readIt && field_->text().isEmpty(), empty = field_->text().trimmed().isEmpty() && a.error.isEmpty() && !reading;
        auto* l = theme::label(reading ? tx("Reading…") : empty ? tx("Numbers, units, equations, derivatives, integrals, limits, graphs.") : errorText(a.error), theme::Type::Body, "dim");
        l->setWordWrap(true);
        v->addWidget(l);
        if (empty) {
            auto* g = theme::label("12.5 % of 80\nx^2 - 5x + 6 = 0\nx + y = 5; x - y = 1\nd/dx sin(x^2)\nintegral of x e^x\nplot x^3 - 3x\n5 mi in km", theme::Type::Body, "hint");
            v->addWidget(g);
        }
    }
    v->addStretch(1);
    body_ = body;
    scroll_->setWidget(body);
    showSteps(stepsOn_);
    if (a.ok) access::announce(a.text.left(400), this);
    emit answered();
}

void MathCard::showSteps(bool on) {
    stepsOn_ = on;
    if (stepsBtn_) {
        stepsBtn_->setIcon(theme::icon(on ? "up" : "down", theme::Tint::Dim));
        const int n = int(answer_.steps.size());
        stepsBtn_->setText(" " + (on ? tx("Hide the steps") : n == 1 ? tx("Show the step") : tx("Show the %1 steps").arg(n)));
        stepsBtn_->setAccessibleName(stepsBtn_->text().trimmed());
    }
    if (steps_) steps_->setVisible(on);
    place();
}

void MathCard::place() {
    const QRect area = (QGuiApplication::screenAt(anchor_.center()) ? QGuiApplication::screenAt(anchor_.center()) : QGuiApplication::primaryScreen())->availableGeometry();
    ensurePolished();
    const int inner = WIDTH - 32;
    int need = 0;
    if (body_) {
        body_->layout()->activate();
        need = body_->layout()->hasHeightForWidth() ? body_->layout()->totalHeightForWidth(inner) : body_->sizeHint().height();
    }
    const int most = std::min(560, int(area.height() * .62));
    if (need > most && body_) need = std::max(most, body_->layout()->totalHeightForWidth(inner - scroll_->verticalScrollBar()->sizeHint().width()) > most ? most : need);
    scroll_->setFixedHeight(std::min(need, most));
    layout()->activate();
    const int h = layout()->totalMinimumSize().height();
    resize(WIDTH, h);
    if (!shownOnce_) {
        shownOnce_ = true;
        above_ = anchor_.bottom() + 6 + h > area.bottom() && anchor_.top() - 6 - h > area.top();
    }
    QPoint p(qBound(area.left() + 4, anchor_.left(), qMax(area.left() + 4, area.right() - WIDTH - 4)), above_ ? anchor_.top() - 6 - h : anchor_.bottom() + 6);
    p.setY(qBound(area.top() + 4, p.y(), qMax(area.top() + 4, area.bottom() - h - 4)));
    move(p);
}

// ---------------------------------------------------------------- taking it elsewhere
QString MathCard::copyText() const { return answer_.ok ? (changed_ || ask_.shown.isEmpty() ? answer_.text : ask_.shown) : QString(); }

QString MathCard::copySteps() const {
    QStringList l;
    if (answer_.problem) l << cas::plain(answer_.problem, ask_.options);
    int n = 0;
    for (auto& s : answer_.steps) l << QString("%1. %2").arg(++n).arg(tx(s.text)) + (s.tree ? ": " + cas::plain(s.tree, ask_.options) : s.math ? ": " + cas::plain(s.math, ask_.options) : QString());
    l << "= " + answer_.text;
    return l.join('\n');
}

void MathCard::copy(const QString& s) {
    QGuiApplication::clipboard()->setText(s);
    close();
}

QImage MathCard::picture(const cas::T& math, double px, const QColor& c, double scale, bool comma) {
    if (!math) return {};
    const auto b = mathtype::layout(math, px, c, comma);
    const double pad = px * .15;
    QImage img(QSize(int(std::ceil((b.w + 2 * pad) * scale)), int(std::ceil((b.height() + 2 * pad) * scale))), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(scale, scale);
    b.draw(p, QPointF(pad, pad + b.up));
    return img;
}

void MathCard::fillMore(QMenu* m) {
    m->clear();
    if (!answer_.ok) return;
    const auto main = mainMath();
    if (main) m->addAction(tx("Copy as LaTeX"), this, [this, main] { copy(cas::latex(main)); });
    if (answer_.problem) m->addAction(tx("Copy the problem as LaTeX"), this, [this] { copy(cas::latex(answer_.problem)); });
    if (!answer_.steps.isEmpty()) m->addAction(tx("Copy with the steps"), this, [this] { copy(copySteps()); });
    if (main)
        m->addAction(tx("Copy as a picture"), this, [this, main] {
            QGuiApplication::clipboard()->setImage(picture(main, 28, Qt::black, 2, ask_.options.decimalComma));
            close();
        });
    if (!ask_.latex.isEmpty() && !changed_) m->addAction(tx("Copy what was read as LaTeX"), this, [this] { copy(QString(ask_.latex).replace('\n', "\n")); });
    for (auto& [name, f] : ask_.more)
        m->addAction(name, this, [this, f = f] {
            const auto a = answer_;
            const QString p = field_->text();
            close();
            f(a, p);
        });
    if (ask_.place) {
        m->addSeparator();
        if (main)
            m->addAction(tx("Put the answer on the board"), this, [this, main] {
                const auto f = ask_.place;
                const auto img = picture(main, 30, ask_.ink.isValid() ? ask_.ink : t().text, 2, ask_.options.decimalComma);
                close();
                f(img, "answer");
            });
        if (plot_)
            m->addAction(tx("Put the graph on the board"), this, [this] {
                const auto f = ask_.place;
                const auto img = plot_->picture(QSize(480, 320), 2);
                close();
                f(img, "graph");
            });
    }
}

void MathCard::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        close();
        return;
    }
    Popup::keyPressEvent(e);
}

bool MathCard::eventFilter(QObject* o, QEvent* e) {
    if (o == field_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && answer_.ok && !running_) {
            if (insert_->isVisible()) insert_->click();
            else copy_->click();
            return true;
        }
    }
    return Popup::eventFilter(o, e);
}
