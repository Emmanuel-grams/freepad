#include "access.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QFontDatabase>
#include <QFontInfo>
#include <QHash>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QTextDocument>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "board/canvas.h"
#include "board/layerspanel.h"
#include "i18n.h"
#include "ide/terminal.h"
#include "motion.h"
#include "theme.h"
#include "widgets.h"

namespace access {
Options& opt() {
    static Options o;
    return o;
}

void load(QSettings* q) {
    Options& o = opt();
    o = Options();
    auto num = [q](const char* k, int& v, int lo, int hi) { v = qBound(lo, q->value(QLatin1String("access/") + QLatin1String(k), v).toInt(), hi); };
    auto flag = [q](const char* k, bool& v) { v = q->value(QLatin1String("access/") + QLatin1String(k), v).toBool(); };
    auto word = [q](const char* k, QString& v, std::initializer_list<const char*> allowed) {
        const QString s = q->value(QLatin1String("access/") + QLatin1String(k), v).toString();
        for (auto a : allowed)
            if (s == QLatin1String(a)) v = s;
    };
    num("scale", o.scale, 0, 300);
    word("contrast", o.contrast, {"auto", "on", "off"});
    word("contrastTheme", o.contrastTheme, {"contrast", "contrast_light"});
    word("colors", o.colors, {"", "redgreen", "blueyellow"});
    flag("reduceMotion", o.reduceMotion);
    flag("strongFocus", o.strongFocus);
    flag("tabButtons", o.tabButtons);
    flag("bigTargets", o.bigTargets);
    num("caret", o.caret, 1, 10);
    flag("blink", o.blink);
    o.readingFont = q->value("access/readingFont").toString();
    flag("uiFont", o.uiFont);
    num("lineSpacing", o.lineSpacing, 100, 250);
    num("letterSpacing", o.letterSpacing, 100, 150);
    num("wordSpacing", o.wordSpacing, 0, 20);
    word("mark", o.mark, {"none", "soft", "strong"});
    flag("dimOthers", o.dimOthers);
    num("messages", o.messages, 1, 3);
    flag("sounds", o.sounds);
    flag("announce", o.announce);
    o.voice = q->value("access/voice").toString();
    num("pace", o.pace, 25, 300);
    flag("glide", o.glide);
    num("rate", o.rate, -10, 10);
    num("volume", o.volume, 0, 100);
    flag("follow", o.follow);
}

void save(QSettings* q) {
    const Options &o = opt(), d{};
    auto put = [q](const char* k, const auto& v, const auto& usual) {
        const QString key = QLatin1String("access/") + QLatin1String(k);
        if (v == usual) q->remove(key);
        else q->setValue(key, v);
    };
    put("scale", o.scale, d.scale);
    put("contrast", o.contrast, d.contrast);
    put("contrastTheme", o.contrastTheme, d.contrastTheme);
    put("colors", o.colors, d.colors);
    put("reduceMotion", o.reduceMotion, d.reduceMotion);
    put("strongFocus", o.strongFocus, d.strongFocus);
    put("tabButtons", o.tabButtons, d.tabButtons);
    put("bigTargets", o.bigTargets, d.bigTargets);
    put("caret", o.caret, d.caret);
    put("blink", o.blink, d.blink);
    put("readingFont", o.readingFont, d.readingFont);
    put("uiFont", o.uiFont, d.uiFont);
    put("lineSpacing", o.lineSpacing, d.lineSpacing);
    put("letterSpacing", o.letterSpacing, d.letterSpacing);
    put("wordSpacing", o.wordSpacing, d.wordSpacing);
    put("mark", o.mark, d.mark);
    put("dimOthers", o.dimOthers, d.dimOthers);
    put("messages", o.messages, d.messages);
    put("sounds", o.sounds, d.sounds);
    put("announce", o.announce, d.announce);
    put("voice", o.voice, d.voice);
    put("pace", o.pace, d.pace);
    put("glide", o.glide, d.glide);
    put("rate", o.rate, d.rate);
    put("volume", o.volume, d.volume);
    put("follow", o.follow, d.follow);
}

void apply() {
    const Options& o = opt();
    static const int usualFlash = QApplication::cursorFlashTime();
    QApplication::setCursorFlashTime(o.blink ? usualFlash : 0);
    theme::setOverride(o.contrast == "on" || (o.contrast == "auto" && windowsContrast()) ? o.contrastTheme : QString());
    motion::refresh();
    static bool first = true;
    const Options usual;
    if (first && o.colors == usual.colors && !o.strongFocus && !o.bigTargets && !o.uiFont && o.tabButtons) {
        first = false;
        return;  // as everything looks already
    }
    first = false;
    theme::refresh();
}

int windowsTextScale() {
    const QSettings s(R"(HKEY_CURRENT_USER\Software\Microsoft\Accessibility)", QSettings::NativeFormat);
    return qBound(100, s.value("TextScaleFactor", 100).toInt(), 225);
}

int scaleAtStart() {
    int v = 0;
    if (qEnvironmentVariableIsSet("FREEPAD_DATA")) v = QSettings(qEnvironmentVariable("FREEPAD_DATA") + "/settings.ini", QSettings::IniFormat).value("access/scale", 0).toInt();
    else v = QSettings("Freepad", "Freepad").value("access/scale", 0).toInt();
    if (v == 0) v = windowsTextScale();
    return qBound(80, v, 300);
}

bool windowsContrast() {
    HIGHCONTRASTW h{};
    h.cbSize = sizeof(h);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(h), &h, 0) && (h.dwFlags & HCF_HIGHCONTRASTON);
}

bool motion() {
    if (opt().reduceMotion) return false;
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on;
}

int toastTime(int usual) { return opt().messages == 1 ? usual : opt().messages == 2 ? usual * 3 : 0; }

void announce(const QString& text, QWidget* where, bool important) {
    if (!opt().announce || text.isEmpty() || !QAccessible::isActive()) return;
    if (!where) where = QApplication::activeWindow();
    if (!where) return;
    QAccessibleAnnouncementEvent e(where, text);
    e.setPoliteness(important ? QAccessible::AnnouncementPoliteness::Assertive : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&e);
}

void failed() {
    if (opt().sounds) MessageBeep(MB_ICONHAND);
}

QStringList readingFonts() {
    // not QFontInfo: it loads something else for each one that isn't there
    const QStringList here = QFontDatabase::families();
    QStringList out;
    for (const char* f : {"Atkinson Hyperlegible", "Atkinson Hyperlegible Next", "OpenDyslexic", "OpenDyslexic3", "Lexend", "Verdana", "Comic Sans MS", "Trebuchet MS", "Tahoma", "Sitka Text"}) {
        const QString n = QLatin1String(f);
        if (here.contains(n, Qt::CaseInsensitive)) out << n;
    }
    return out;
}

double lineExtra(double h) { return opt().lineSpacing <= 100 ? 0 : std::round(h * (opt().lineSpacing - 100) / 100.0); }

// ---------------------------------------------------------------- what screen readers see
namespace {
QString kindName(const ItemPtr& i) {
    switch (i->kind()) {
    case Item::Stroke: return std::static_pointer_cast<const StrokeItem>(i)->highlighter ? tx("Highlighter stroke") : tx("Stroke");
    case Item::Image: return tx("Picture");
    case Item::Frame: return tx("Frame") + ": " + std::static_pointer_cast<const FrameItem>(i)->title;
    case Item::Text: {
        const auto x = std::static_pointer_cast<const TextItem>(i);
        return (x->sticky ? tx("Sticky note") : tx("Text")) + ": " + x->doc()->toPlainText().simplified().left(200);
    }
    case Item::Shape: {
        static const char* names[] = {"Rectangle", "Rounded rectangle", "Ellipse", "Triangle", "Diamond", "Line", "Arrow", "Star", "Hexagon", "Parallelogram", "Speech bubble", "Cylinder"};
        return tx(names[qBound(0, int(std::static_pointer_cast<const ShapeItem>(i)->type), 11)]);
    }
    }
    return {};
}

// One object on a whiteboard.
class BoardObject : public QAccessibleInterface {
public:
    BoardObject(Canvas* c, int id) : canvas_(c), id_(id) {}
    bool isValid() const override { return canvas_ && canvas_->board()->find(id_); }
    QObject* object() const override { return nullptr; }
    QWindow* window() const override { return canvas_ ? canvas_->window()->windowHandle() : nullptr; }
    QAccessibleInterface* childAt(int, int) const override { return nullptr; }
    QAccessibleInterface* parent() const override { return canvas_ ? QAccessible::queryAccessibleInterface(canvas_.data()) : nullptr; }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int childCount() const override { return 0; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }
    QString text(QAccessible::Text t) const override {
        const auto r = canvas_ ? canvas_->board()->find(id_) : Board::Ref();
        if (!r) return {};
        if (t == QAccessible::Name) return kindName(r.item);
        if (t == QAccessible::Description) {
            const QRectF b = r.item->outline().boundingRect();
            const Node* n = canvas_->board()->node(r.layer);
            return tx("At %1, %2; %3 by %4; on %5").arg(qRound(b.x())).arg(qRound(b.y())).arg(qRound(b.width())).arg(qRound(b.height())).arg(n ? n->name : QString());
        }
        return {};
    }
    void setText(QAccessible::Text, const QString&) override {}
    QRect rect() const override {
        const auto r = canvas_ ? canvas_->board()->find(id_) : Board::Ref();
        if (!r) return {};
        const QRectF b = r.item->bounds();
        return QRectF(canvas_->mapToGlobal(canvas_->toWidget(b.topLeft())), canvas_->mapToGlobal(canvas_->toWidget(b.bottomRight()))).normalized().toRect();
    }
    QAccessible::Role role() const override {
        const auto r = canvas_ ? canvas_->board()->find(id_) : Board::Ref();
        return r && r.item->kind() == Item::Text ? QAccessible::StaticText : QAccessible::Graphic;
    }
    QAccessible::State state() const override {
        QAccessible::State s;
        s.selectable = true;
        s.selected = canvas_ && canvas_->selection().contains(id_);
        s.focusable = true;
        s.focused = s.selected && canvas_->hasFocus() && canvas_->selection().size() == 1;
        return s;
    }

private:
    QPointer<Canvas> canvas_;
    int id_;
};

class CanvasInterface : public QAccessibleWidget {
public:
    explicit CanvasInterface(Canvas* c) : QAccessibleWidget(c, QAccessible::Canvas) {}
    ~CanvasInterface() override {
        for (auto id : std::as_const(made_)) QAccessible::deleteAccessibleInterface(id);
    }
    Canvas* canvas() const { return static_cast<Canvas*>(widget()); }
    QVector<int> ids() const {
        QVector<int> l;
        Board* b = canvas()->board();
        b->walk(b->root(), [&](const Node& n) {
            if (b->isShown(n.id))
                for (auto& i : n.items) l << i->id;
        });
        return l;
    }
    QString text(QAccessible::Text t) const override {
        if (t == QAccessible::Name) return tx("Whiteboard, %1 objects").arg(ids().size());
        if (t == QAccessible::Description) return tx("Tab moves from object to object, the arrow keys move the selected one, Enter edits text.");
        return QAccessibleWidget::text(t);
    }
    int childCount() const override { return int(ids().size()); }
    QAccessibleInterface* child(int i) const override {
        const auto l = ids();
        if (i < 0 || i >= l.size()) return nullptr;
        if (!made_.contains(l[i])) made_[l[i]] = QAccessible::registerAccessibleInterface(new BoardObject(canvas(), l[i]));
        return QAccessible::accessibleInterface(made_[l[i]]);
    }
    int indexOfChild(const QAccessibleInterface* c) const override {
        for (int i = 0; i < childCount(); ++i)
            if (child(i) == c) return i;
        return -1;
    }
    QAccessibleInterface* childAt(int x, int y) const override {
        const auto r = canvas()->board()->topItemAt(canvas()->toWorld(canvas()->mapFromGlobal(QPointF(x, y))), 4 / canvas()->zoom());
        const int i = r ? int(ids().indexOf(r.item->id)) : -1;
        return i >= 0 ? child(i) : nullptr;
    }
    QAccessibleInterface* focusChild() const override {
        return canvas()->selection().size() == 1 ? child(int(ids().indexOf(canvas()->selection().first()))) : nullptr;
    }

private:
    mutable QHash<int, QAccessible::Id> made_;
};

// The layers: a list whose rows are drawn.
class LayerRow : public QAccessibleInterface {
public:
    LayerRow(LayerList* l, int id) : list_(l), id_(id) {}
    bool isValid() const override { return list_ && list_->board()->node(id_); }
    QObject* object() const override { return nullptr; }
    QWindow* window() const override { return list_ ? list_->window()->windowHandle() : nullptr; }
    QAccessibleInterface* childAt(int, int) const override { return nullptr; }
    QAccessibleInterface* parent() const override { return list_ ? QAccessible::queryAccessibleInterface(list_.data()) : nullptr; }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int childCount() const override { return 0; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }
    QString text(QAccessible::Text t) const override {
        const Node* n = list_ ? list_->board()->node(id_) : nullptr;
        if (!n) return {};
        if (t != QAccessible::Name) return {};
        QStringList s{n->name, n->group ? tx("group") : n->adjust ? tx("adjustment layer") : tx("layer")};
        if (!n->visible) s << tx("hidden");
        if (n->locked) s << tx("locked");
        if (n->clip) s << tx("clipped");
        if (n->hasMask) s << tx("with a mask");
        if (n->fx.any()) s << tx("with effects");
        if (n->opacity < .999) s << tx("%1 percent").arg(qRound(n->opacity * 100));
        return s.join(", ");
    }
    void setText(QAccessible::Text, const QString&) override {}
    QRect rect() const override {
        if (!list_) return {};
        const QRect r = list_->partOf(id_, "row");
        return QRect(list_->viewport()->mapToGlobal(r.topLeft()), r.size());
    }
    QAccessible::Role role() const override { return QAccessible::ListItem; }
    QAccessible::State state() const override {
        QAccessible::State s;
        s.selectable = s.focusable = true;
        s.selected = list_ && list_->board()->active() == id_;
        s.focused = s.selected && list_->hasFocus();
        return s;
    }

private:
    QPointer<LayerList> list_;
    int id_;
};

class LayersInterface : public QAccessibleWidget {
public:
    explicit LayersInterface(LayerList* l) : QAccessibleWidget(l, QAccessible::List) {}
    ~LayersInterface() override {
        for (auto id : std::as_const(made_)) QAccessible::deleteAccessibleInterface(id);
    }
    LayerList* list() const { return static_cast<LayerList*>(widget()); }
    QString text(QAccessible::Text t) const override { return t == QAccessible::Name ? tx("Layers") : QAccessibleWidget::text(t); }
    int childCount() const override { return int(list()->shownIds().size()); }
    QAccessibleInterface* child(int i) const override {
        const auto l = list()->shownIds();
        if (i < 0 || i >= l.size()) return nullptr;
        if (!made_.contains(l[i])) made_[l[i]] = QAccessible::registerAccessibleInterface(new LayerRow(list(), l[i]));
        return QAccessible::accessibleInterface(made_[l[i]]);
    }
    int indexOfChild(const QAccessibleInterface* c) const override {
        for (int i = 0; i < childCount(); ++i)
            if (child(i) == c) return i;
        return -1;
    }
    QAccessibleInterface* childAt(int x, int y) const override {
        const auto l = list()->shownIds();
        for (int i = 0; i < l.size(); ++i)
            if (child(i)->rect().contains(x, y)) return child(i);
        return nullptr;
    }
    QAccessibleInterface* focusChild() const override { return child(int(list()->shownIds().indexOf(list()->board()->active()))); }

private:
    mutable QHash<int, QAccessible::Id> made_;
};

// The terminal: its text, with the cursor's place.
class TerminalInterface : public QAccessibleWidget, public QAccessibleTextInterface {
public:
    explicit TerminalInterface(Terminal* t) : QAccessibleWidget(t, QAccessible::Terminal) {}
    Terminal* term() const { return static_cast<Terminal*>(widget()); }
    void* interface_cast(QAccessible::InterfaceType t) override {
        if (t == QAccessible::TextInterface) return static_cast<QAccessibleTextInterface*>(this);
        return QAccessibleWidget::interface_cast(t);
    }
    QString all() const { return term()->screenText(); }
    QString text(QAccessible::Text t) const override {
        if (t == QAccessible::Name) return tx("Terminal") + ", " + term()->title();
        if (t == QAccessible::Value) return all().right(4000);
        return QAccessibleWidget::text(t);
    }
    void selection(int, int* a, int* b) const override { *a = *b = 0; }
    int selectionCount() const override { return 0; }
    void addSelection(int, int) override {}
    void removeSelection(int) override {}
    void setSelection(int, int, int) override {}
    int cursorPosition() const override { return term()->textCursorPosition(); }
    void setCursorPosition(int) override {}
    QString text(int a, int b) const override { return all().mid(a, b - a); }
    int characterCount() const override { return int(all().size()); }
    QRect characterRect(int) const override { return rect(); }
    int offsetAtPoint(const QPoint&) const override { return 0; }
    void scrollToSubstring(int, int) override {}
    QString attributes(int offset, int* a, int* b) const override {
        *a = offset;
        *b = characterCount();
        return {};
    }
};

// A switch says whether it is on.
class SwitchInterface : public QAccessibleWidget {
public:
    explicit SwitchInterface(QWidget* w) : QAccessibleWidget(w, QAccessible::CheckBox) {}
    QAccessible::State state() const override {
        QAccessible::State s = QAccessibleWidget::state();
        auto* b = static_cast<QAbstractButton*>(widget());
        s.checkable = true;
        s.checked = b->isChecked();
        return s;
    }
    QString text(QAccessible::Text t) const override {
        const QString s = QAccessibleWidget::text(t);
        return t == QAccessible::Name && s.isEmpty() ? widget()->toolTip() : s;
    }
    QStringList actionNames() const override { return {pressAction(), toggleAction()}; }
    void doAction(const QString& a) override {
        if (a == pressAction() || a == toggleAction()) static_cast<QAbstractButton*>(widget())->click();
        else QAccessibleWidget::doAction(a);
    }
};

QAccessibleInterface* factory(const QString& cls, QObject* o) {
    if (!o || !o->isWidgetType()) return nullptr;
    if (cls == "Canvas") return new CanvasInterface(static_cast<Canvas*>(o));
    if (cls == "LayerList") return new LayersInterface(static_cast<LayerList*>(o));
    if (cls == "Terminal") return new TerminalInterface(static_cast<Terminal*>(o));
    if (cls == "ToggleSwitch") return new SwitchInterface(static_cast<QWidget*>(o));
    return nullptr;
}
}  // namespace

void installInterfaces() { QAccessible::installFactory(factory); }
}  // namespace access
