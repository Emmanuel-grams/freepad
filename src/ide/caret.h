// The text cursor that glides. It stands in for the one Qt draws, and only where that one would be.
#pragma once
#include <QApplication>
#include <QPainter>
#include <QTimer>
#include <QWidget>
#include <cmath>

#include "../access.h"
#include "../motion.h"
#include "../theme.h"
#include "editor.h"

class GlideCaret : public QWidget {
public:
    explicit GlideCaret(Editor* e) : QWidget(e->viewport()), ed_(e), way_(this, [this] { step(); }, 1) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        setObjectName("glideCaret");
        hide();
        connect(&blink_, &QTimer::timeout, this, [this] {
            lit_ = !lit_;
            update();
        });
        e->installEventFilter(this);
        e->viewport()->installEventFilter(this);
        connect(e, &QPlainTextEdit::cursorPositionChanged, this, [this] { follow(true); });
        connect(e, &QPlainTextEdit::updateRequest, this, [this](const QRect& r, int dy) {
            if (dy || r.contains(ed_->viewport()->rect())) follow(false);
        });
    }

    bool wanted() const { return motion::on() && access::opt().glide && !ed_->overwriteMode() && (ed_->textInteractionFlags() & Qt::TextEditable); }

    void refresh() {  // who draws it
        ed_->setCursorWidth(wanted() ? 0 : access::opt().caret);
        follow(false);
    }

    void follow(bool glide) {
        if (!wanted()) {
            if (isVisible()) hide();
            if (ed_->cursorWidth() == 0) ed_->setCursorWidth(access::opt().caret);
            return;
        }
        if (ed_->cursorWidth() != 0) ed_->setCursorWidth(0);
        if (!ed_->hasFocus()) return hide();
        const QRect r = ed_->cursorRect();
        const QRect to(r.x(), r.y(), access::opt().caret, r.height());
        lit_ = true;
        const int flash = QApplication::cursorFlashTime();
        if (flash > 0) blink_.start(flash / 2);
        else blink_.stop();
        const bool close = isVisible() && (to.topLeft() - geometry().topLeft()).manhattanLength() < 900;
        if (glide && close && to != to_) {
            from_ = geometry();
            to_ = to;
            way_.set(0);
            way_.to(1, motion::FASTER, motion::Ease::Enter);
        } else if (!glide || !close) {
            to_ = to;
            way_.set(1);
            setGeometry(to);
        }
        if (!isVisible()) show();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (!lit_) return;
        QPainter p(this);
        p.fillRect(rect(), theme::t().text);
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        switch (e->type()) {
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            if (o == ed_) QTimer::singleShot(0, this, [this] { follow(false); });
            break;
        case QEvent::Resize:
            if (o == ed_->viewport()) QTimer::singleShot(0, this, [this] { follow(false); });
            break;
        default: break;
        }
        return false;
    }
    void hideEvent(QHideEvent*) override { blink_.stop(); }

private:
    void step() {
        if (way_.now() >= 1) return setGeometry(to_);
        const double k = way_.now();
        auto at = [k](int a, int b) { return int(std::round(a + (b - a) * k)); };
        setGeometry(at(from_.x(), to_.x()), at(from_.y(), to_.y()), to_.width(), at(from_.height(), to_.height()));
    }
    Editor* ed_;
    QRect from_, to_;
    motion::Value way_;
    QTimer blink_;
    bool lit_ = true;
};
