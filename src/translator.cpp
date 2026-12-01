#include "translator.h"

#include <QAbstractButton>
#include <QAction>
#include <QActionEvent>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSpinBox>

#include "i18n.h"

namespace {
bool words(const QString& s) {  // something that could be said in another language
    for (QChar c : s)
        if (c.isLetter()) return true;
    return false;
}

void visit(QWidget* w) {
    if (w->property("ownWords").toBool()) return;  // what it shows is the person's
    auto change = [](const QString& now, auto set) {
        if (!words(now)) return;
        const QString to = tx(now);
        if (to != now) set(to);
    };
    change(w->toolTip(), [w](const QString& s) { w->setToolTip(s); });
    change(w->accessibleName(), [w](const QString& s) { w->setAccessibleName(s); });
    if (w->isWindow()) change(w->windowTitle(), [w](const QString& s) { w->setWindowTitle(s); });
    if (auto* l = qobject_cast<QLabel*>(w)) {
        change(l->text(), [l](const QString& s) { l->setText(s); });
    } else if (auto* b = qobject_cast<QAbstractButton*>(w)) {
        change(b->text(), [b](const QString& s) { b->setText(s); });
    } else if (auto* e = qobject_cast<QLineEdit*>(w)) {
        change(e->placeholderText(), [e](const QString& s) { e->setPlaceholderText(s); });
    } else if (auto* p = qobject_cast<QPlainTextEdit*>(w)) {
        change(p->placeholderText(), [p](const QString& s) { p->setPlaceholderText(s); });
    } else if (auto* g = qobject_cast<QGroupBox*>(w)) {
        change(g->title(), [g](const QString& s) { g->setTitle(s); });
    } else if (auto* c = qobject_cast<QComboBox*>(w)) {
        if (!c->isEditable())
            for (int i = 0; i < qMin(60, c->count()); ++i) change(c->itemText(i), [c, i](const QString& s) { c->setItemText(i, s); });
    }
}
}  // namespace

void Translator::install() {
    if (i18n::current() == "en" && !qEnvironmentVariableIsSet("FREEPAD_COLLECT")) return;
    static Translator* t = nullptr;
    if (t) return;
    t = new Translator(qApp);
    qApp->installEventFilter(t);
}

bool Translator::eventFilter(QObject* o, QEvent* e) {
    switch (e->type()) {
    case QEvent::Polish:
    case QEvent::Show:
        if (o->isWidgetType()) visit(static_cast<QWidget*>(o));
        break;
    case QEvent::ActionAdded:
        if (qobject_cast<QMenu*>(o)) {
            QAction* a = static_cast<QActionEvent*>(e)->action();
            if (a && !a->isSeparator() && words(a->text())) {
                const QString to = tx(a->text());
                if (to != a->text()) a->setText(to);
            }
        }
        break;
    default: break;
    }
    return false;
}
