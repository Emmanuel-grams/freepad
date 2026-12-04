#include "settingsdialog.h"

#include "motionfx.h"

#include <QFileInfo>
#include <QCoreApplication>
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QSettings>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "appcore.h"
#include "speech.h"
#include "access.h"
#include "ai.h"
#include "updates.h"
#include "board/boardpage.h"
#include "docking.h"
#include "ide/snippets.h"
#include "ide/editor.h"
#include "ide/syntax.h"
#include "ide/terminal.h"
#include "ide/tools.h"
#include "i18n.h"
#include "mainwindow.h"
#include "math/formulamodel.h"
#include "math/screenbox.h"
#include "history.h"
#include "notes.h"
#include "spell.h"
#include "theme.h"
#include "version.h"
#include "widgets.h"
#include "winapi.h"

using theme::t;

namespace {
// A picture of the window in another theme.
class ThemeCard : public QAbstractButton {
public:
    ThemeCard(const QString& id, const QString& name) : id_(id), name_(name) {
        setCheckable(true);
        setAutoExclusive(true);
        setFixedSize(124, 104);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName(name);
    }
    QString id() const { return id_; }

protected:
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }
    void paintEvent(QPaintEvent*) override {
        struct C {
            const char *win, *panel, *text;
        };
        const C c = id_ == "light" ? C{"#eeeef1", "#ffffff", "#1d1d22"} : id_ == "midnight" ? C{"#000000", "#0c0c0e", "#e6e6ea"} : id_ == "graphite" ? C{"#24252a", "#1f2024", "#e9e9ee"} : C{"#151517", "#111113", "#e6e6ea"};
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r(2.5, 2.5, width() - 5, 72);
        QPainterPath path;
        path.addRoundedRect(r, 9, 9);
        p.fillPath(path, QColor(QLatin1String(c.win)));
        QPainterPath in;
        in.addRoundedRect(QRectF(r.left() + 26, r.top() + 14, r.width() - 26, r.height() - 14), 4, 4);
        p.fillPath(in.intersected(path), QColor(QLatin1String(c.panel)));
        p.setPen(Qt::NoPen);
        p.setBrush(t().accent);
        p.drawRoundedRect(QRectF(r.left() + 30, r.top() + 5, 24, 5), 2.5, 2.5);
        QColor tx(QLatin1String(c.text));
        for (int i = 0; i < 4; ++i) {
            tx.setAlpha(i == 0 ? 220 : 110);
            p.setBrush(tx);
            p.drawRoundedRect(QRectF(r.left() + 34, r.top() + 24 + i * 11, i == 0 ? 46 : 62 - i * 9, 4), 2, 2);
        }
        for (int i = 0; i < 3; ++i) {
            tx.setAlpha(70);
            p.setBrush(tx);
            p.drawRoundedRect(QRectF(r.left() + 8, r.top() + 18 + i * 14, 9, 9), 2.5, 2.5);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(isChecked() ? t().accent : underMouse() ? t().text3 : t().border, isChecked() ? 2 : 1));
        p.drawPath(path);
        p.setFont(theme::font(isChecked() ? theme::Type::Strong : theme::Type::Body));
        p.setPen(isChecked() ? t().text : t().text2);
        p.drawText(QRect(0, 78, width(), 24), Qt::AlignCenter, name_);
    }

private:
    QString id_, name_;
};

class AccentDot : public QAbstractButton {
public:
    AccentDot(const QString& id, const QString& name, const QColor& c) : id_(id), c_(c) {
        setCheckable(true);
        setAutoExclusive(true);
        setFixedSize(34, 34);
        setToolTip(name);
        setAccessibleName(name);
        setCursor(Qt::PointingHandCursor);
    }
    QString id() const { return id_; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(c_);
        p.drawEllipse(QRectF(6, 6, 22, 22));
        if (isChecked()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c_, 2));
            p.drawEllipse(QRectF(2, 2, 30, 30));
            theme::paintIcon(&p, QRectF(11, 11, 12, 12), "check", t().dark ? QColor("#17120f") : QColor(Qt::white));
        }
    }

private:
    QString id_;
    QColor c_;
};

// The pages. Getting the keyboard doesn't choose one while none is chosen, which is while something is looked for.
class NavList : public QListWidget {
protected:
    void focusInEvent(QFocusEvent* e) override {
        const bool none = currentRow() < 0;
        const QSignalBlocker b(this);
        QListWidget::focusInEvent(e);
        if (none) setCurrentRow(-1);
    }
};

// While something is looked for: how much of it is on each page.
class NavRows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const QVariant count = i.data(Qt::UserRole + 1);
        p->save();
        if (count.isValid() && !count.toInt()) p->setOpacity(t().dark ? .45 : .5);
        QStyledItemDelegate::paint(p, o, i);
        if (count.toInt()) {
            p->setFont(theme::font(theme::Type::Caption));
            p->setPen(t().accentText);
            p->drawText(o.rect.adjusted(0, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, QString::number(count.toInt()));
        }
        p->restore();
    }
};
}  // namespace

SettingsDialog::SettingsDialog(MainWindow* w, const QString& page) : QDialog(w), w_(w) {
    setWindowTitle("Settings");
    resize(access::opt().uiFont || access::opt().bigTargets ? 900 : 840, 620);
    setMinimumSize(420, 360);
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* side = new QWidget;
    side->setObjectName("sidebar");
    side->setAttribute(Qt::WA_StyledBackground);
    side->setFixedWidth(200);
    auto* sv = new QVBoxLayout(side);
    sv->setContentsMargins(8, 16, 8, 8);
    auto* title = theme::label("Settings", theme::Type::Title);
    title->setContentsMargins(10, 0, 0, 8);
    sv->addWidget(title);
    field_ = new SearchField("Find a setting");
    field_->setAccessibleName(tx("Find a setting"));
    field_->setToolTip(theme::tip("Find a setting", "Ctrl+F"));
    field_->installEventFilter(this);
    sv->addWidget(field_);
    sv->addSpacing(2);
    nav_ = new NavList;
    nav_->setObjectName("navList");
    nav_->setItemDelegate(new NavRows(nav_));
    nav_->setFrameShape(QFrame::NoFrame);
    nav_->setIconSize(QSize(16, 16));
    nav_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sv->addWidget(nav_, 1);
    h->addWidget(side);
    stack_ = new QStackedWidget;
    h->addWidget(stack_, 1);
    pages_ = {{"Appearance", "palette", &SettingsDialog::appearance}, {"Accessibility", "accessibility", &SettingsDialog::accessibility}, {"Notes", "note", &SettingsDialog::notes},
              {"Code", "code", &SettingsDialog::code},             {"Languages", "puzzle", &SettingsDialog::languages},                   {"Whiteboard", "board", &SettingsDialog::boards},
              {"Window", "monitor", &SettingsDialog::window},      {"Keyboard", "keyboard", &SettingsDialog::keyboard},                   {"Assistant", "spark", &SettingsDialog::assistant},    {"About", "info", &SettingsDialog::about}};
    holder_ = new QWidget(this);
    holder_->hide();
    for (auto& x : pages_) {
        auto* it = new QListWidgetItem(theme::icon(x.icon, theme::Tint::Dim), tx(x.name));
        it->setData(Qt::UserRole, x.name);
        nav_->addItem(it);
        stack_->addWidget(new QWidget);
    }
    connect(nav_, &QListWidget::currentRowChanged, this, [this](int row) {
        placeMark();
        if (row < 0) return;
        QWidget* hit = nullptr;  // the first one there
        if (searching_) {
            for (int i : std::as_const(shown_))
                if (!hit && settings_[i].page == row && settings_[i].home->parentWidget() != holder_) hit = settings_[i].row;
            endSearch(false);
        }
        build(row);
        if (hit) stack_->setCurrentIndex(row);
        else motion::switchTo(stack_, stack_->widget(row), motion::Way::Up);
        if (hit) go(hit, row);
    });
    mark_ = new motion::SlideMark(nav_->viewport(), Qt::Vertical);
    connect(nav_->verticalScrollBar(), &QScrollBar::valueChanged, this, &SettingsDialog::placeMark);
    results_ = new QScrollArea;
    results_->setObjectName("found");
    results_->setWidgetResizable(true);
    results_->setFrameShape(QFrame::NoFrame);
    results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    stack_->addWidget(results_);
    say_ = new QTimer(this);
    say_->setSingleShot(true);
    say_->setInterval(600);
    connect(say_, &QTimer::timeout, this, [this] { access::announce(said_, field_); });
    connect(field_, &QLineEdit::textChanged, this, &SettingsDialog::find);
    auto* key = new QAction(this);
    key->setShortcut(QKeySequence::Find);
    connect(key, &QAction::triggered, this, [this] {
        field_->setFocus(Qt::ShortcutFocusReason);
        field_->selectAll();
    });
    addAction(key);
    nav_->setCurrentRow(0);
    if (!page.isEmpty()) showPage(page);
    auto chrome = [this] { winapi::setCaptionColor(winId(), t().panel); };
    connect(theme::notifier(), &theme::Notifier::changed, this, chrome);
    connect(theme::notifier(), &theme::Notifier::changed, this, &SettingsDialog::mark);
    chrome();
    field_->setFocus();
}

void SettingsDialog::placeMark() {
    if (!mark_) return;
    QTimer::singleShot(0, mark_, [this] {
        const QRect r = nav_->currentRow() < 0 ? QRect() : nav_->visualItemRect(nav_->currentItem());
        mark_->moveTo(r.isValid() ? QRect(r.x() + 1, r.y() + 9, 3, r.height() - 18) : QRect());
    });
}

void SettingsDialog::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    placeMark();
}

void SettingsDialog::build(int page) {
    if (pages_[page].built) return;
    pages_[page].built = true;
    const int was = building_;
    building_ = page;
    (this->*pages_[page].build)();
    building_ = was;
}

void SettingsDialog::showPage(const QString& name) {
    if (searching_) endSearch(false);
    for (int i = 0; i < nav_->count(); ++i)
        if (nav_->item(i)->data(Qt::UserRole).toString() == name) nav_->setCurrentRow(i);
}

QVBoxLayout* SettingsDialog::addPage(const QString& name, const QString& icon, const QString& title, const QString& text) {
    Q_UNUSED(name);
    Q_UNUSED(icon);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(28, 20, 28, 28);
    v->setSpacing(12);
    v->addWidget(theme::label(title, theme::Type::Title));
    if (!text.isEmpty()) {
        auto* l = theme::label(text, theme::Type::Body, "dim");
        l->setWordWrap(true);
        v->addWidget(l);
    }
    v->addSpacing(4);
    scroll->setWidget(page);
    QWidget* empty = stack_->widget(building_);
    stack_->removeWidget(empty);
    delete empty;
    stack_->insertWidget(building_, scroll);
    return v;
}

QVBoxLayout* SettingsDialog::card(QVBoxLayout* page, const QString& title) {
    if (!title.isEmpty()) {
        auto* l = theme::label(title, theme::Type::Strong, "dim");
        l->setContentsMargins(2, 6, 0, 0);
        page->addWidget(l);
    }
    auto* c = new Card;
    auto* v = new QVBoxLayout(c);
    v->setContentsMargins(16, 4, 16, 4);
    v->setSpacing(0);
    page->addWidget(c);
    cardTitles_.insert(v, title);
    return v;
}

SettingsDialog::Setting& SettingsDialog::add(QWidget* row, QVBoxLayout* home, const QString& title, const QString& text, QLabel* titleLabel, QLabel* textLabel) {
    Setting s{row, home, building_, title, text, cardTitles_.value(home), settingssearch::synonyms(title), titleLabel, textLabel};
    s.head = heads_.value(home);
    settings_ << s;
    return settings_.last();
}

void SettingsDialog::row(QVBoxLayout* c, const QString& title, const QString& text, QWidget* control) {
    if (c->count()) c->addWidget(hline());
    QLabel *tl = nullptr, *xl = nullptr;
    QWidget* w = makeRow(title, text, control, &tl, &xl);
    c->addWidget(w);
    add(w, c, title, text, tl, xl);
}

QWidget* SettingsDialog::makeRow(const QString& title, const QString& text, QWidget* control, QLabel** titleLabel, QLabel** textLabel) {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 10, 0, 10);
    h->setSpacing(16);
    auto* words = new QVBoxLayout;
    words->setSpacing(1);
    *titleLabel = theme::label(title);
    words->addWidget(*titleLabel);
    if (!text.isEmpty()) {
        *textLabel = theme::label(text, theme::Type::Caption, "dim");
        (*textLabel)->setWordWrap(true);
        words->addWidget(*textLabel);
    }
    h->addLayout(words, 1);
    h->addWidget(control, 0, Qt::AlignVCenter);
    QWidget* named = control->focusProxy() ? control->focusProxy() : control;
    if (named->accessibleName().isEmpty()) named->setAccessibleName(tx(title));
    if (named->accessibleDescription().isEmpty()) named->setAccessibleDescription(tx(text));
    return w;
}

ToggleSwitch* SettingsDialog::toggle(QVBoxLayout* c, const QString& title, const QString& text, bool on, const std::function<void(bool)>& f) {
    auto* s = new ToggleSwitch;
    s->setChecked(on);
    s->setAccessibleName(tx(title));
    connect(s, &QAbstractButton::toggled, this, f);
    row(c, title, text, s);
    return s;
}

void SettingsDialog::appearance() {
    auto* p = addPage("Appearance", "palette", "Appearance", {});
    auto* c = card(p, "Theme");
    auto* tw = new QWidget;
    auto* th = new QHBoxLayout(tw);
    th->setContentsMargins(0, 12, 0, 8);
    th->setSpacing(10);
    for (auto& i : theme::themes()) {
        if (i.id.startsWith("contrast")) continue;  // under accessibility
        auto* b = new ThemeCard(i.id, i.name);
        b->setChecked(i.id == theme::themeId());
        connect(b, &QAbstractButton::clicked, this, [this, id = i.id] { w_->setTheme(id, theme::accentId()); });
        th->addWidget(b);
    }
    th->addStretch(1);
    c->addWidget(tw);
    add(tw, c, "Theme", {}, nullptr, nullptr);
    auto* aw = new QWidget;
    auto* ah = new QHBoxLayout(aw);
    ah->setContentsMargins(0, 0, 0, 0);
    ah->setSpacing(2);
    for (auto& i : theme::accents()) {
        auto* b = new AccentDot(i.id, i.name, i.color);
        b->setChecked(i.id == theme::accentId());
        connect(b, &QAbstractButton::clicked, this, [this, id = i.id] { w_->setTheme(theme::themeId(), id); });
        ah->addWidget(b);
    }
    row(c, "Accent colour", "Marks what is selected or active.", aw);
    auto* lc = card(p, "Language");
    auto* lang = new QComboBox;
    lang->addItem(tx("The same as Windows"), "");
    for (auto& x : i18n::languages()) lang->addItem(x.name, x.id);
    lang->setCurrentIndex(qMax(0, lang->findData(AppCore::get()->settings()->value("language").toString())));
    row(lc, "Language", "Takes effect after a restart.", lang);
    QWidget* again = nullptr;
    restartRow(lc, &again);
    connect(lang, &QComboBox::activated, this, [lang, again] {
        AppCore::get()->settings()->setValue("language", lang->currentData().toString());
        again->show();
    });
    auto* mo = card(p, "Motion");
    auto* an = animations_ = new Segmented;
    for (auto& [name, id] : std::initializer_list<std::pair<const char*, const char*>>{{"Off", "off"}, {"Quick", "60"}, {"Normal", "100"}, {"Relaxed", "160"}}) an->addOption(name, id);
    auto& ao = access::opt();
    an->setCurrent(ao.reduceMotion ? "off" : ao.pace < 80 ? "60" : ao.pace > 130 ? "160" : "100");
    connect(an, &Segmented::picked, this, [this](const QString& id) {
        access::opt().reduceMotion = id == "off";
        if (id != "off") access::opt().pace = id.toInt();
        access::save(AppCore::get()->settings());
        access::apply();
        w_->applyLook();
        if (lessMotion_) {
            const QSignalBlocker b(lessMotion_);
            lessMotion_->setChecked(id == "off");
            lessMotion_->update();
        }
    });
    row(mo, "Animations", "How quickly things slide and fade. They are off when Windows' own are.", an);
    toggle(mo, "The text cursor glides", {}, ao.glide, [this](bool on) {
        access::opt().glide = on;
        access::save(AppCore::get()->settings());
        w_->applyLook();
    });
    auto* l = card(p, "Layout");
    toggle(l, "Menu bar", "Off: the menus are behind the button at the top left, and appear when you press Alt.", w_->menuShown(), [this](bool on) { w_->setMenuShown(on); });
    toggle(l, "Status bar", {}, w_->statusShown(), [this](bool on) { w_->setStatusShown(on); });
    auto* seg = new Segmented;
    seg->addOption("When small", "0");
    seg->addOption("Always", "1");
    seg->addOption("Never", "2");
    seg->setCurrent(QString::number(w_->compactMode()));
    connect(seg, &Segmented::picked, this, [this](const QString& id) { w_->setCompactMode(id.toInt()); });
    row(l, "Compact layout", "Folds panels and bars away to make room.", seg);
    p->addStretch(1);
}

static QPushButton* fontButton(QWidget* parent, QString* fam, double* size, MainWindow* w) {
    auto* b = new QPushButton(QString("%1, %2").arg(*fam).arg(*size));
    QObject::connect(b, &QPushButton::clicked, parent, [=] {
        QFont f(*fam);
        f.setPointSizeF(*size);
        bool ok = false;
        f = QFontDialog::getFont(&ok, f, parent, "Font");
        if (!ok) return;
        *fam = f.family();
        *size = f.pointSizeF();
        b->setText(QString("%1, %2").arg(*fam).arg(*size));
        w->applyLook();
    });
    return b;
}

void SettingsDialog::notes() {
    auto* p = addPage("Notes", "note", "Notes", {});
    auto* c = card(p);
    auto& L = Editor::look;
    row(c, "Font", {}, fontButton(this, &L.noteFont, &L.noteSize, w_));
    toggle(c, "Line numbers", {}, L.noteLineNumbers, [this](bool on) {
        Editor::look.noteLineNumbers = on;
        w_->applyLook();
    });
    toggle(c, "Keep what isn't saved", "When Freepad closes, unsaved notes are kept and wait on the start page. Otherwise it asks about each.", w_->restores(), [this](bool on) { w_->setRestores(on); });
    auto* wr = card(p, "Writing");
    auto flag = [&](const QString& title, const QString& text, bool* v) {
        toggle(wr, title, text, *v, [this, v](bool on) {
            *v = on;
            w_->applyLook();
        });
    };
    flag("Check spelling", spell::available() ? "Right-click a marked word for suggestions." : "Windows has no spelling dictionary for your languages. Add one in Windows' language settings.", &L.spelling);
    flag("Correct common mistakes while typing", "Ctrl+Z brings back what you typed.", &L.autocorrect);
    flag("Check comments in code too", {}, &L.spellCode);
    flag("Show links", "Ctrl+Click opens them.", &L.links);
    auto* langs = new QPushButton(tx("Choose…"));
    auto names = [] {
        QStringList l;
        for (const QString& x : spell::languages()) l << QLocale(x).nativeLanguageName() + (QLocale(x).territory() != QLocale::AnyTerritory ? " (" + QLocale(x).nativeTerritoryName() + ")" : QString());
        return l.join(", ");
    };
    langs->setText(names().isEmpty() ? tx("Choose…") : names());
    connect(langs, &QPushButton::clicked, this, [this, langs, names] {
        QMenu m(this);
        QStringList now = spell::languages();
        for (const QString& x : spell::installed()) {
            QAction* a = m.addAction(QLocale(x).nativeLanguageName() + " (" + x + ")");
            a->setCheckable(true);
            a->setChecked(now.contains(x));
            a->setData(x);
        }
        QAction* a = m.exec(langs->mapToGlobal(QPoint(0, langs->height())));
        if (!a) return;
        if (a->isChecked()) now << a->data().toString();
        else now.removeAll(a->data().toString());
        spell::setLanguages(now);
        AppCore::get()->settings()->setValue("write/languages", now);
        langs->setText(names().isEmpty() ? tx("Choose…") : names());
        w_->applyLook();
    });
    row(wr, "Languages", "A word counts as right if it is right in one of them.", langs);
    auto* ma = card(p, "Math");
    auto* show = new Segmented;
    show->addOption("Never", "0");
    show->addOption("After “=”", "1");
    show->addOption("Everywhere", "2");
    show->setCurrent(QString::number(L.math));
    connect(show, &Segmented::picked, this, [this](const QString& id) {
        Editor::look.math = id.toInt();
        w_->refreshMath();
    });
    row(ma, "Show answers", "In notes and in a whiteboard's text. Everywhere: equations and formulas too, not only what ends with an equals sign. Tab writes the answer, a click shows the steps.", show);
    auto* hand = new Segmented;
    hand->addOption("Off", "0");
    hand->addOption("When selected", "1");
    hand->addOption("While writing", "2");
    hand->setCurrent(QString::number(L.handwriting));
    connect(hand, &Segmented::picked, this, [this](const QString& id) {
        Editor::look.handwriting = id.toInt();
        w_->refreshMath();
    });
    row(ma, "Handwritten math", "On whiteboards. Read on this PC, when the pen rests; a drawing isn't taken for math.", hand);
    auto* box = new QPushButton(tx("Try it"));
    connect(box, &QPushButton::clicked, this, [this] {
        hide();
        ScreenBox::start(w_, true);
        QTimer::singleShot(0, this, &QDialog::accept);
    });
    row(ma, "Read math on the screen", "Drag a box around it, in any program. Its keys are under Window. The picture isn't kept or sent.", box);
    formulaRow(ma);
    auto* angle = new Segmented;
    angle->addOption("Radians", "rad");
    angle->addOption("Degrees", "deg");
    angle->setCurrent(L.mathDegrees ? "deg" : "rad");
    connect(angle, &Segmented::picked, this, [this](const QString& id) {
        Editor::look.mathDegrees = id == "deg";
        w_->refreshMath();
    });
    row(ma, "Angles without a sign", "sin 30 means 30 of these. sin 30° is always in degrees.", angle);
    auto* digits = new QSpinBox;
    digits->setRange(1, 15);
    digits->setValue(L.mathDigits);
    digits->setFixedWidth(74);
    connect(digits, &QSpinBox::valueChanged, this, [this](int n) {
        Editor::look.mathDigits = n;
        w_->refreshMath();
    });
    row(ma, "Decimal places", "At most. Exact answers, such as 1/3 and √2, are shown as well.", digits);
    auto* keep = card(p, "Keeping");
    toggle(keep, "Keep earlier versions", "Each time a file is saved. Notes › Earlier versions shows them.", history::enabled(), [](bool on) { history::setEnabled(on); });
    auto* clear = new QPushButton(tx("Delete them"));
    connect(clear, &QPushButton::clicked, this, [this, clear] {
        if (QMessageBox::question(this, "Freepad", tx("Delete all earlier versions that were kept? This can't be undone.")) != QMessageBox::Yes) return;
        history::clear();
        clear->setEnabled(false);
    });
    row(keep, tx("Earlier versions take up %1").arg(QLocale().formattedDataSize(history::totalSize())), {}, clear);
    auto* la = new Segmented;
    for (auto& [name, id] : std::initializer_list<std::pair<const char*, const char*>>{{"5 min", "5"}, {"10 min", "10"}, {"30 min", "30"}, {"Never", "0"}}) la->addOption(name, id);
    la->setCurrent(QString::number(AppCore::get()->settings()->value("lockAfter", 10).toInt()));
    connect(la, &Segmented::picked, this, [](const QString& id) { AppCore::get()->settings()->setValue("lockAfter", id.toInt()); });
    row(keep, "Lock protected notes when unused", {}, la);
    auto* nf = new QPushButton(QDir::toNativeSeparators(AppCore::get()->notes()->folder()));
    connect(nf, &QPushButton::clicked, this, [this, nf] {
        const QString d = QFileDialog::getExistingDirectory(this, tx("Notes folder"), AppCore::get()->notes()->folder());
        if (d.isEmpty()) return;
        AppCore::get()->notes()->setFolder(d);
        nf->setText(QDir::toNativeSeparators(d));
    });
    row(keep, "Notes folder", "Notes › All notes searches it, with tags and links.", nf);
    auto* as = new Segmented;
    as->addOption("Off", "off");
    as->addOption("After a pause", "delay");
    as->addOption("When you leave", "focus");
    as->setCurrent(w_->autosave());
    connect(as, &Segmented::picked, this, [this](const QString& id) { w_->setAutosave(id); });
    row(c, "Save files by itself", "Files that have a name, code and whiteboards too. Unnamed tabs are always kept.", as);
    auto* seg = new Segmented;
    seg->addOption("Start page", "start");
    seg->addOption("Blank note", "note");
    seg->addOption("Last tabs", "tabs");
    seg->setCurrent(w_->startWith());
    connect(seg, &Segmented::picked, this, [this](const QString& id) { w_->setStartWith(id); });
    row(c, "When Freepad starts", "The tabs from last time are always one click away on the start page.", seg);
    p->addStretch(1);
}

void SettingsDialog::code() {
    auto* p = addPage("Code", "code", "Code", {});
    auto& L = Editor::look;
    auto* c = card(p, "Text");
    row(c, "Font", {}, fontButton(this, &L.codeFont, &L.codeSize, w_));
    auto* tab = new QSpinBox;
    tab->setRange(1, 16);
    tab->setFixedWidth(64);
    tab->setAlignment(Qt::AlignCenter);
    tab->setValue(L.tab);
    connect(tab, &QSpinBox::valueChanged, this, [this](int v) {
        Editor::look.tab = v;
        w_->applyLook();
    });
    row(c, "Tab width", "Files that already use another width keep theirs.", tab);
    auto flag = [&](QVBoxLayout* cc, const QString& title, const QString& text, bool* v) {
        toggle(cc, title, text, *v, [this, v](bool on) {
            *v = on;
            w_->applyLook();
        });
    };
    flag(c, "Indent with spaces", {}, &L.spaces);
    flag(c, "Show spaces and tabs", {}, &L.whitespace);
    auto* h = card(p, "Help while typing");
    flag(h, "Suggestions", "From the language server, the language and the file itself.", &L.complete);
    flag(h, "Close brackets and quotes", {}, &L.pairs);
    auto* snip = new QPushButton(tx("Edit…"));
    connect(snip, &QPushButton::clicked, this, [this] { SnippetsDialog(this).exec(); });
    row(h, "Your snippets", "Short words that become more text, in code and in notes.", snip);
    flag(h, "Information on hover", {}, &L.hover);
    flag(h, "Colours in code", "A square before each one. Click it to pick another.", &L.swatches);
    auto* e = card(p, "Editor");
    flag(e, "Line numbers", {}, &L.lineNumbers);
    flag(e, "Minimap", "The whole file, very small, at the right edge.", &L.minimap);
    flag(e, "Folding", {}, &L.folding);
    flag(e, "Indent guides", {}, &L.guides);
    flag(e, "Keep headers in view", "The function and class you are in stay at the top while scrolling.", &L.sticky);
    flag(h, "Colours from the language server", "Types, parameters and constants are told apart.", &L.semantic);
    flag(h, "Hints between words", "Parameter names and types, where the language server knows them.", &L.inlays);
    flag(h, "Format when saving", "With Ctrl+S, if the language server can.", &L.formatOnSave);
    flag(e, "Who changed the line", "From Git, after the line you are on.", &L.blame);
    auto* tcard = card(p, "Terminal");
    auto* shell = new QComboBox;
    shell->setMinimumWidth(170);
    shell->addItem("PowerShell", "");
    shell->addItem("Command Prompt", "cmd.exe");
    for (const char* b : {"bash", "nu"}) {
        const QString f = tools::find(QLatin1String(b));
        if (!f.isEmpty()) shell->addItem(QString(b) == "bash" ? "Bash" : "Nushell", "\"" + f + "\"" + (QString(b) == "bash" ? " -i" : ""));
    }
    shell->setCurrentIndex(qMax(0, shell->findData(Terminal::shell)));
    connect(shell, &QComboBox::activated, this, [shell] { Terminal::shell = shell->currentData().toString(); });
    row(tcard, "Shell", "For new terminals.", shell);
    p->addStretch(1);
}

void SettingsDialog::languages() {
    auto* p = addPage("Languages", "puzzle", "Languages", QString("%1 languages are coloured and folded out of the box. Running them needs their compiler or interpreter; suggestions, errors and “go to definition” need their language server.").arg(syntax::count()));
    auto* box = new QHBoxLayout;
    box->setSpacing(16);
    auto* left = new QVBoxLayout;
    left->setSpacing(8);
    auto* filter = new SearchField("Find a language");
    left->addWidget(filter);
    auto* list = langList_ = new QListWidget;
    list->setFrameShape(QFrame::NoFrame);
    list->setMinimumHeight(300);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (auto& n : syntax::names()) {
        auto* it = new QListWidgetItem(syntax::title(n), list);
        it->setData(Qt::UserRole, n);
    }
    left->addWidget(list, 1);
    auto* lw = new QWidget;
    lw->setLayout(left);
    lw->setFixedWidth(200);
    left->setContentsMargins(0, 0, 0, 0);
    box->addWidget(lw);

    langBox_ = new QWidget;
    auto* r = new QVBoxLayout(langBox_);
    r->setContentsMargins(0, 0, 0, 0);
    r->setSpacing(10);
    langTitle_ = theme::label({}, theme::Type::Subtitle);
    r->addWidget(langTitle_);
    auto part = [&](const QString& title, QLabel** state, QLineEdit** edit, QLabel** hint, const QString& placeholder) {
        auto* c = new Card;
        auto* cv = new QVBoxLayout(c);
        cv->setContentsMargins(16, 12, 16, 14);
        cv->setSpacing(6);
        auto* hh = new QHBoxLayout;
        hh->addWidget(theme::label(title, theme::Type::Strong), 1);
        *state = theme::label({}, theme::Type::Caption);
        hh->addWidget(*state);
        cv->addLayout(hh);
        *edit = new QLineEdit;
        (*edit)->setPlaceholderText(placeholder);
        QFont f(theme::monoFamily());
        f.setPixelSize(12);
        (*edit)->setFont(f);
        cv->addWidget(*edit);
        *hint = theme::label({}, theme::Type::Caption, "dim");
        (*hint)->setWordWrap(true);
        (*hint)->setTextInteractionFlags(Qt::TextSelectableByMouse);
        cv->addWidget(*hint);
        r->addWidget(c);
    };
    part("Run", &runState_, &runEdit_, &runHint_, "A command; {file} is the file");
    part("Language server", &lspState_, &lspEdit_, &lspHint_, "A command, or “off”");
    connect(runEdit_, &QLineEdit::editingFinished, this, [this] {
        tools::setCustom("run", lang_, runEdit_->text() == tools::runTemplate(lang_) && tools::custom("run", lang_).isEmpty() ? QString() : runEdit_->text());
        showLanguage(lang_);
    });
    connect(lspEdit_, &QLineEdit::editingFinished, this, [this] {
        tools::setCustom("lsp", lang_, lspEdit_->text());
        showLanguage(lang_);
    });
    auto* note = theme::label("Anything missing? Put a Kate syntax file (.xml) into %LOCALAPPDATA%\\Freepad\\syntax, or choose “General code” for a file.", theme::Type::Caption, "hint");
    note->setWordWrap(true);
    r->addWidget(note);
    r->addStretch(1);
    box->addWidget(langBox_, 1);
    p->addLayout(box, 1);
    connect(filter, &QLineEdit::textChanged, this, [list](const QString& s) {
        for (int i = 0; i < list->count(); ++i) {
            auto* it = list->item(i);
            it->setHidden(!s.isEmpty() && !it->text().contains(s, Qt::CaseInsensitive) && !it->data(Qt::UserRole).toString().contains(s, Qt::CaseInsensitive));
        }
    });
    connect(list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) { if (it) showLanguage(it->data(Qt::UserRole).toString()); });
    const QString now = w_->currentLanguage().isEmpty() ? QString("Python") : w_->currentLanguage();
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole).toString() == now) {
            list->setCurrentRow(i);
            list->scrollToItem(list->item(i), QAbstractItemView::PositionAtCenter);
        }
}

void SettingsDialog::showLanguage(const QString& name) {
    if (name.isEmpty()) return;
    lang_ = name;
    langTitle_->setText(syntax::title(name));
    auto state = [](QLabel* l, const QString& text, const QColor& c) {
        l->setText(QString("<span style='color:%1'>●</span> %2").arg(c.name(), text.toHtmlEscaped()));
    };
    tools::forget();
    const auto r = tools::runFor(name, "x." + syntax::lang(name).suffix());
    runEdit_->setText(tools::runTemplate(name));
    if (!r.known) {
        state(runState_, "Not set", t().text3);
        runHint_->setText("There is no usual way to run this. Enter a command to make the Run button work.");
    } else if (r.openInBrowser) {
        state(runState_, "Opens in your browser", t().good);
        runHint_->clear();
    } else if (!r.command.isEmpty()) {
        state(runState_, r.custom ? QString("Your command") : r.tool + " found", t().good);
        runHint_->setText("{file}, {name}, {dir}, {exe} and {out} are filled in. Empty the field for the standard command.");
    } else {
        state(runState_, r.tool + " not found", t().warn);
        const QString h = tools::installHint(r.tool);
        runHint_->setText(h.isEmpty() ? QString("Install %1 and make sure it is on PATH.").arg(r.tool) : "Install it with:  " + h);
    }
    const auto s = tools::serverFor(name);
    lspEdit_->setText(tools::custom("lsp", name));
    if (!s.program.isEmpty()) {
        state(lspState_, s.name + " found", t().good);
        lspHint_->clear();
    } else if (!s.missing.isEmpty()) {
        state(lspState_, "Not installed", t().warn);
        const QString h = tools::installHint(s.missing);
        lspHint_->setText(h.isEmpty() ? QString("Uses %1 when it is installed.").arg(s.missing) : "Install it with:  " + h);
    } else {
        state(lspState_, tools::custom("lsp", name) == "off" ? "Off" : "None known", t().text3);
        lspHint_->setText("Until there is one, suggestions come from the language's words and the file itself.");
    }
}

void SettingsDialog::boards() {
    auto* p = addPage("Whiteboard", "board", "Whiteboard", {});
    auto* c = card(p);
    toggle(c, "Select from any layer", "Clicking picks objects on every layer; off, only on the active one.", Canvas::opt.autoSelect, [](bool on) { Canvas::opt.autoSelect = on; });
    toggle(c, "New text boxes get their own layer", "As in Photoshop.", Canvas::opt.textOnNewLayer, [](bool on) { Canvas::opt.textOnNewLayer = on; });
    toggle(c, "Pen pressure", "With a tablet: press harder for a thicker line.", Canvas::opt.pressure, [](bool on) { Canvas::opt.pressure = on; });
    auto* sm = new QSlider(Qt::Horizontal);
    sm->setRange(0, 100);
    sm->setFixedWidth(150);
    sm->setValue(Canvas::opt.smoothing);
    connect(sm, &QSlider::valueChanged, this, [](int v) { Canvas::opt.smoothing = v; });
    row(c, "Line smoothing", {}, sm);
    p->addStretch(1);
}

void SettingsDialog::window() {
    auto* p = addPage("Window", "monitor", "Window", {});
    auto* c = card(p, "Above everything");
    toggle(c, "Always on top", "Ctrl+Alt+T", w_->onTop(), [this](bool on) { w_->setOnTop(on); });
    auto* op = new QSlider(Qt::Horizontal);
    op->setRange(10, 100);
    op->setFixedWidth(150);
    op->setValue(w_->opacityPercent());
    connect(op, &QSlider::valueChanged, w_, &MainWindow::setOpacityPercent);
    row(c, "Opacity", "Ctrl+Alt+= and Ctrl+Alt+-", op);
    toggle(c, "Solid while I'm using the window", {}, w_->fades(), [this](bool on) { w_->setFade(on); });
    auto* th = new QSlider(Qt::Horizontal);
    th->setRange(10, 95);
    th->setFixedWidth(150);
    th->setValue(w_->throughOpacity());
    connect(th, &QSlider::valueChanged, w_, &MainWindow::setThroughOpacity);
    row(c, "Opacity while clicks go through", "Window menu › Let clicks through", th);
    AppCore* core = AppCore::get();
    auto* n = card(p, "In the background");
    toggle(n, "Icon next to the clock", {}, core->tray(), [core](bool on) { core->setTray(on); });
    toggle(n, "Keep running when the window is closed", "It stays next to the clock. File › Exit ends it.", core->keepsRunning(), [core](bool on) { core->setKeepsRunning(on); });
    toggle(n, "Start with Windows", "Hidden, next to the clock.", AppCore::startsWithWindows(), [core](bool on) {
        AppCore::setStartsWithWindows(on);
        if (on) core->setTray(true);
    });
    auto* k = card(p, "Keys that work in every program");
    for (auto& h : core->hotkeys()) hotkeyRow(k, h.id);
    auto* d = card(p, "Corners");
    auto* size = new QComboBox;
    size->setMinimumWidth(170);
    for (auto& s : CornerDock::presets()) size->addItem(s.label, s.key);
    size->addItem("Custom", "custom");
    size->setCurrentIndex(qMax(0, size->findData(w_->dock()->sizeKey())));
    connect(size, &QComboBox::activated, this, [this, size] { w_->dock()->setSizeKey(size->currentData().toString()); });
    row(d, "Size in a corner", "Ctrl+Alt+Q, W, A and S send the window there.", size);
    toggle(d, "Leave a small gap at the edges", {}, w_->dock()->gap(), [this](bool on) { w_->dock()->setGap(on); });
    toggle(d, "Snap when dragged near a corner", {}, w_->dock()->magnet(), [this](bool on) { w_->dock()->setMagnet(on); });
    p->addStretch(1);
}

// the larger formula reader: there, not there, or on its way
void SettingsDialog::formulaRow(QVBoxLayout* c) {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto* state = theme::label({}, theme::Type::Caption);
    auto* b = new QPushButton;
    h->addWidget(state);
    h->addWidget(b);
    auto* d = formulamodel::download();
    auto show = [=](const QString& error = {}) {
        const bool there = formulamodel::installed();
        b->setEnabled(there || formulamodel::possible());
        b->setText(d->running() ? tx("Cancel") : there ? tx("Remove") : tx("Download (%1)").arg(QLocale().formattedDataSize(formulamodel::size(), 0, QLocale::DataSizeSIFormat)));
        state->setText(d->running() ? QString("%1 %").arg(d->done() * 100 / qMax<qint64>(1, formulamodel::size())) : !error.isEmpty() ? QString("<span style='color:%1'>%2</span>").arg(t().warn.name(), tx(error).toHtmlEscaped()) : !formulamodel::possible() ? tx("not on this version of Windows") : QString());
    };
    show();
    connect(d, &formulamodel::Download::progress, w, [show] { show(); });
    connect(d, &formulamodel::Download::finished, w, [show](const QString& e) { show(e); });
    connect(b, &QPushButton::clicked, w, [=, this] {
        if (d->running()) d->cancel();
        else if (formulamodel::installed()) formulamodel::remove();
        else {
            d->start();
            connect(d, &formulamodel::Download::finished, w_, [w = w_](const QString& e) {
                if (e.isEmpty()) w->notify("The formula reader is ready", "check");
                else w->notify("The formula reader couldn't be fetched", "warning");
            }, Qt::SingleShotConnection);
        }
        show();
    });
    row(c, "Better reading of formulas", "For complicated ones in pictures and on the screen. Pix2Text MFR 1.5 (MIT licence), from huggingface.co. It works on this PC and takes about 150 MB of memory while it reads.", w);
}

void SettingsDialog::hotkeyRow(QVBoxLayout* c, const QString& id) {
    AppCore* core = AppCore::get();
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(12);
    auto* state = theme::label({}, theme::Type::Caption);
    auto* field = new KeyField({});
    auto* on = new ToggleSwitch;
    h->addWidget(state);
    h->addWidget(field);
    h->addWidget(on);
    QString title;
    for (auto& x : core->hotkeys())
        if (x.id == id) title = x.title;
    on->setAccessibleName(tx(title));
    auto show = [=] {
        for (auto& x : core->hotkeys())
            if (x.id == id) {
                field->setKeys(x.keys);
                const QSignalBlocker b(on);
                if (on->isChecked() != x.on) on->setChecked(x.on);
                const bool taken = x.on && !x.ok && x.always && !x.keys.isEmpty();
                state->setText(taken ? QString("<span style='color:%1'>%2</span>").arg(t().warn.name(), tx("used by another program")) : QString());
            }
    };
    show();
    connect(field, &KeyField::picked, w, [=](const QKeySequence& k) { core->setHotkey(id, k, !k.isEmpty()); });
    connect(on, &QAbstractButton::toggled, w, [=](bool v) { core->setHotkey(id, field->keys(), v); });
    connect(core, &AppCore::changed, w, show);
    row(c, title, {}, w);
}

void SettingsDialog::keyboard() {
    auto* p = addPage("Keyboard", "keyboard", "Keyboard", "Click a shortcut to change it.");
    auto* top = new QHBoxLayout;
    auto* f = keyFilter_ = new SearchField("Find a command");
    top->addWidget(f, 1);
    auto* reset = new QPushButton(tx("Reset all"));
    top->addWidget(reset);
    p->addLayout(top);
    auto* c = card(p);
    auto rows = std::make_shared<QList<QWidget*>>();
    AppCore* core = AppCore::get();
    for (auto& cmd : w_->commands()) {
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 3, 0, 3);
        const QString title = cmd.menu.isEmpty() ? tx(cmd.title) : tx(cmd.menu) + ": " + tx(cmd.title);
        auto* words = theme::label(title);
        h->addWidget(words, 1);
        auto* back = theme::iconButton("undo", "As it was", 12);
        auto* field = new KeyField({});
        field->setAccessibleName(title);
        h->addWidget(back);
        h->addWidget(field);
        const QString id = cmd.id;
        const auto def = cmd.def;
        auto show = [=] {
            const auto k = core->keys(id, def);
            field->setKeys(k.isEmpty() ? QKeySequence() : k.first());
            back->setVisible(k != def);
        };
        show();
        connect(core, &AppCore::keysChanged, w, show);
        connect(back, &QToolButton::clicked, w, [=] { core->setKeys(id, def, def); });
        connect(field, &KeyField::picked, w, [=, this](const QKeySequence& k) {
            // who has it already?
            QAction* mine = w_->command(id);
            if (!k.isEmpty())
                for (auto& o : w_->commands()) {
                    if (o.id == id || !(w_->modesOf(o.action) & w_->modesOf(mine))) continue;
                    auto keys = core->keys(o.id, o.def);
                    if (!keys.contains(k)) continue;
                    if (QMessageBox::question(this, "Freepad", tx("%1 is used for “%2”. Use it for “%3” instead?").arg(k.toString(QKeySequence::NativeText), tx(o.title), tx(id))) != QMessageBox::Yes) return;
                    keys.removeAll(k);
                    core->setKeys(o.id, keys, o.def);
                }
            auto keys = core->keys(id, def);
            if (k.isEmpty()) keys.clear();
            else if (keys.isEmpty()) keys << k;
            else keys[0] = k;
            core->setKeys(id, keys, def);
        });
        w->setProperty("title", title + " " + cmd.title);
        c->addWidget(w);
        *rows << w;
        Setting& found = add(w, c, title, {}, words, nullptr);
        found.also = cmd.menu + ": " + cmd.title;
        found.keys = field;
        found.command = true;
    }
    connect(reset, &QPushButton::clicked, this, [this, core] {
        if (QMessageBox::question(this, "Freepad", tx("Give every command its original keys?")) != QMessageBox::Yes) return;
        for (auto& cmd : w_->commands()) core->setKeys(cmd.id, cmd.def, cmd.def);
    });
    auto* m = card(p, "Always the same");
    auto fixed = [&](const QString& title, const QString& keys) {
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 6, 0, 6);
        auto* words = theme::label(title);
        h->addWidget(words, 1);
        h->addWidget(new KeyCaps(keys));
        w->setProperty("title", title);
        m->addWidget(w);
        *rows << w;
        Setting& found = add(w, m, title, {}, words, nullptr);
        found.fixedKeys = keys;
        found.command = true;
    };
    const std::pair<const char*, const char*> more[] = {
        {"Whiteboard: select", "V"}, {"Whiteboard: lasso", "Q"}, {"Whiteboard: pen", "B"}, {"Whiteboard: highlighter", "M"}, {"Whiteboard: eraser", "E"}, {"Whiteboard: text", "T"}, {"Whiteboard: sticky note", "N"},
        {"Whiteboard: rectangle", "R"}, {"Whiteboard: ellipse", "O"}, {"Whiteboard: line", "L"}, {"Whiteboard: arrow", "A"}, {"Whiteboard: frame", "F"}, {"Whiteboard: fill", "G"}, {"Whiteboard: laser pointer", "K"},
        {"Whiteboard: pick a colour", "I"}, {"Whiteboard: move around", "Space"}, {"Whiteboard: smaller, larger brush", "[+]"},
        {"Code: one more cursor", "Alt+Click"}, {"Code: select a block of columns", "Alt+Drag"}, {"Code: go to definition", "Ctrl+Click"}};
    for (auto& [title, keys] : more) fixed(title, keys);
    connect(f, &QLineEdit::textChanged, this, [rows](const QString& s) {
        for (auto* w : *rows) w->setVisible(s.isEmpty() || w->property("title").toString().contains(s, Qt::CaseInsensitive));
    });
    p->addStretch(1);
}

void SettingsDialog::restartRow(QVBoxLayout* c, QWidget** row) {
    auto* w = new QPushButton(tx("Restart Freepad"));
    w->setProperty("accent", true);
    connect(w, &QPushButton::clicked, this, [this] {
        accept();
        QTimer::singleShot(0, AppCore::get(), &AppCore::restart);
    });
    auto* box = new QWidget;
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 10);
    h->addStretch(1);
    h->addWidget(w);
    box->hide();
    c->addWidget(box);
    settings_.last().after = box;
    *row = box;
}

void SettingsDialog::accessibility() {
    auto* p = addPage("Accessibility", "accessibility", "Accessibility", "Everything here takes effect at once, except where it says otherwise.");
    auto& o = access::opt();
    auto changed = [this] {
        access::save(AppCore::get()->settings());
        access::apply();
        w_->applyLook();
    };
    auto choice = [&](const std::initializer_list<std::pair<const char*, const char*>>& list, const QString& now, auto set) {
        auto* seg = new Segmented;
        for (auto& [id, name] : list) seg->addOption(tx(name), QLatin1String(id));
        seg->setCurrent(now);
        connect(seg, &Segmented::picked, this, [set, changed](const QString& id) {
            set(id);
            changed();
        });
        return seg;
    };
    auto number = [&](int lo, int hi, int step, const QString& suffix, int now, auto set) {
        auto* box = new QWidget;
        auto* h = new QHBoxLayout(box);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(10);
        auto* s = new QSlider(Qt::Horizontal);
        s->setRange(lo, hi);
        s->setSingleStep(step);
        s->setPageStep(step * 2);
        s->setValue(now);
        s->setFixedWidth(150);
        auto* l = theme::label(QString::number(now) + suffix, theme::Type::Body, "dim");
        l->setMinimumWidth(52);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        h->addWidget(s);
        h->addWidget(l);
        box->setFocusProxy(s);
        connect(s, &QSlider::valueChanged, this, [=](int v) {
            v = (v + step / 2) / step * step;
            l->setText(QString::number(v) + suffix);
            set(v);
            changed();
        });
        return box;
    };

    // ---- seeing
    auto* see = card(p, "Seeing");
    auto* scale = new QComboBox;
    const int win = access::windowsTextScale();
    scale->addItem(tx("The same as Windows (%1 %)").arg(win), 0);
    for (int k : {90, 100, 110, 125, 140, 150, 175, 200, 225, 250}) scale->addItem(QString("%1 %").arg(k), k);
    scale->setCurrentIndex(qMax(0, scale->findData(o.scale)));
    row(see, "Size of everything", "Text, buttons and panels together. Takes effect after a restart.", scale);
    QWidget* again = nullptr;
    restartRow(see, &again);
    connect(scale, &QComboBox::activated, this, [scale, again, changed] {
        const int was = access::opt().scale;
        access::opt().scale = scale->currentData().toInt();
        again->setVisible(access::opt().scale != was || !again->isHidden());
        changed();
    });
    row(see, "High contrast", "Black and white with clear edges.", choice({{"auto", "With Windows"}, {"on", "On"}, {"off", "Off"}}, o.contrast, [](const QString& id) { access::opt().contrast = id; }));
    row(see, "Contrast colours", {}, choice({{"contrast", "White on black"}, {"contrast_light", "Black on white"}}, o.contrastTheme, [](const QString& id) { access::opt().contrastTheme = id; }));
    auto* cb = new QComboBox;
    cb->addItem(tx("Green, red and yellow"), "");
    cb->addItem(tx("For red-green colour blindness"), "redgreen");
    cb->addItem(tx("For blue-yellow colour blindness"), "blueyellow");
    cb->setCurrentIndex(qMax(0, cb->findData(o.colors)));
    connect(cb, &QComboBox::activated, this, [cb, changed] {
        access::opt().colors = cb->currentData().toString();
        changed();
    });
    row(see, "Colours for good and bad", "For errors, tests, and what was added or taken away. Signs and letters say the same everywhere.", cb);
    row(see, "Thickness of the text cursor", {}, number(1, 10, 1, " px", o.caret, [](int v) { access::opt().caret = v; }));
    toggle(see, "The text cursor blinks", {}, o.blink, [changed](bool on) {
        access::opt().blink = on;
        changed();
    });
    row(see, "The line with the cursor", {}, choice({{"none", "Unmarked"}, {"soft", "Softly, in code"}, {"strong", "Strongly"}}, o.mark, [](const QString& id) { access::opt().mark = id; }));

    // ---- reading
    auto* read = card(p, "Reading");
    auto* sample = new Editor;
    sample->setFixedHeight(118);
    sample->setWrap(true);
    sample->setPlainText(tx("This is how your notes look. The quick brown fox jumps over the lazy dog.\nA second paragraph shows the room between lines, letters and words."));
    sample->setReadOnly(true);
    sample->applyLook();
    sample->setAccessibleName(tx("Sample"));
    auto* sampleBox = new QWidget;
    auto* box = new QVBoxLayout(sampleBox);
    box->setContentsMargins(0, 12, 0, 12);
    box->addWidget(sample);
    read->addWidget(sampleBox);
    heads_.insert(read, sampleBox);
    auto look = [changed, sample] {
        changed();
        sample->applyLook();
    };
    auto* font = new QComboBox;
    font->addItem(tx("The notes' own font"), "");
    for (auto& f : access::readingFonts()) {
        font->addItem(f, f);
        font->setItemData(font->count() - 1, QFont(f), Qt::FontRole);
    }
    font->setCurrentIndex(qMax(0, font->findData(o.readingFont)));
    connect(font, &QComboBox::activated, this, [font, look] {
        access::opt().readingFont = font->currentData().toString();
        look();
    });
    row(read, "Easier letters", "Fonts that are known to read well, of those on this PC. Atkinson Hyperlegible, OpenDyslexic and Lexend appear here once they are installed.", font);
    toggle(read, "In the whole interface", {}, o.uiFont, [look](bool on) {
        access::opt().uiFont = on;
        look();
    });
    auto space = [&](const char* title, int lo, int hi, int step, const QString& suffix, int* value) {
        auto* n = number(lo, hi, step, suffix, *value, [value](int v) { *value = v; });
        connect(n->findChild<QSlider*>(), &QSlider::valueChanged, sample, [sample] { sample->applyLook(); });
        row(read, title, {}, n);
    };
    space("Room between lines", 100, 250, 10, " %", &o.lineSpacing);
    space("Room between letters", 100, 150, 2, " %", &o.letterSpacing);
    space("Room between words", 0, 20, 1, " px", &o.wordSpacing);
    toggle(read, "Only the current paragraph stands out", "The rest fades back.", o.dimOthers, [changed](bool on) {
        access::opt().dimOthers = on;
        changed();
    });

    // ---- listening
    auto* hear = card(p, "Listening");
    Speech* sp = AppCore::get()->speech();
    auto* voice = new QComboBox;
    voice->addItem(tx("Windows' own choice"), "");
    for (auto& v : sp->voices()) voice->addItem(QString(v.name).remove("Microsoft ").remove(" Desktop"), v.id);
    voice->setCurrentIndex(qMax(0, voice->findData(o.voice)));
    voice->setMaximumWidth(240);
    connect(voice, &QComboBox::activated, this, [voice, changed] {
        access::opt().voice = voice->currentData().toString();
        changed();
    });
    row(hear, "Voice", "Reads notes, code and whiteboards aloud (Ctrl+Alt+Shift+R). Nothing leaves this PC.", voice);
    row(hear, "Speed", {}, number(-10, 10, 1, "", o.rate, [](int v) { access::opt().rate = v; }));
    row(hear, "Loudness", {}, number(10, 100, 10, " %", o.volume, [](int v) { access::opt().volume = v; }));
    auto* test = new QPushButton(tx("Try it"));
    connect(test, &QPushButton::clicked, this, [sp, sample] {
        if (sp->speaking()) sp->stop();
        else sp->speak(sample->toPlainText());
    });
    connect(sp, &Speech::word, sample, [sample](int from, int n) { sample->setSpoken(from, n); });
    connect(this, &QDialog::finished, sp, &Speech::stop);
    row(hear, "Hear the sample", {}, test);
    toggle(hear, "Mark the word being read", {}, o.follow, [changed](bool on) {
        access::opt().follow = on;
        changed();
    });
    toggle(hear, "Tell screen readers what happens", "Messages, search results and changes are announced by Narrator, NVDA or JAWS.", o.announce, [changed](bool on) {
        access::opt().announce = on;
        changed();
    });
    toggle(hear, "A sound when something fails", {}, o.sounds, [changed](bool on) {
        access::opt().sounds = on;
        changed();
    });

    // ---- moving
    auto* move = card(p, "Keyboard, mouse and motion");
    toggle(move, "Tab reaches every button", "Alt+F6 goes from area to area.", o.tabButtons, [changed](bool on) {
        access::opt().tabButtons = on;
        changed();
    });
    toggle(move, "A thick frame around what has the keyboard", {}, o.strongFocus, [changed](bool on) {
        access::opt().strongFocus = on;
        changed();
    });
    toggle(move, "Larger scroll bars, handles and rows", {}, o.bigTargets, [changed](bool on) {
        access::opt().bigTargets = on;
        changed();
    });
    lessMotion_ = toggle(move, "Less motion", "Nothing slides or fades. Windows' own setting counts as well.", o.reduceMotion, [this, changed](bool on) {
        access::opt().reduceMotion = on;
        changed();
        if (animations_) animations_->setCurrent(on ? "off" : access::opt().pace < 80 ? "60" : access::opt().pace > 130 ? "160" : "100");
    });
    row(move, "Messages stay", {}, choice({{"1", "A moment"}, {"2", "Longer"}, {"3", "Until clicked"}}, QString::number(o.messages), [](const QString& id) { access::opt().messages = id.toInt(); }));
    auto* keys = new QPushButton(tx("Keyboard shortcuts"));
    connect(keys, &QPushButton::clicked, this, [this] { showPage("Keyboard"); });
    row(move, "Every command can have the keys that suit you", {}, keys);
    p->addStretch(1);
}

void SettingsDialog::assistant() {
    auto* p = addPage("Assistant", "spark", "Assistant", "Optional, and off until you turn it on. It uses a key of your own, or a model that runs on your PC. What you ask goes to the service you choose here, and nowhere else. Protected notes are never sent.");
    auto& o = ai::opt();
    auto changed = [this] {
        ai::save(AppCore::get()->settings());
        w_->aiChanged();
    };
    auto* c = card(p);
    toggle(c, "Use the assistant", "Adds a panel next to your notes and code, and an entry to the context menu.", o.on, [changed](bool on) {
        ai::opt().on = on;
        changed();
    });
    auto* serv = card(p, "Service");
    auto* seg = new Segmented;
    seg->addOption(tx("Claude"), "anthropic");
    seg->addOption(tx("Other, or on this PC"), "compatible");
    seg->setCurrent(o.provider);
    row(serv, "Service", "The second speaks OpenAI's language: Ollama, LM Studio, llama.cpp and many others.", seg);
    auto* url = new QLineEdit(o.url);
    url->setFixedWidth(260);
    row(serv, "Address", "Empty: the usual one.", url);
    auto* key = new QLineEdit;
    key->setEchoMode(QLineEdit::Password);
    key->setFixedWidth(260);
    auto* kb = new QWidget;
    auto* kh = new QHBoxLayout(kb);
    kh->setContentsMargins(0, 0, 0, 0);
    auto* forget = new QPushButton(tx("Forget it"));
    kh->addWidget(key);
    kh->addWidget(forget);
    kb->setFocusProxy(key);
    row(serv, "Key", "Kept in Windows' credential store, not in a file.", kb);
    auto* model = new QComboBox;
    model->setEditable(true);
    model->setFixedWidth(200);
    auto* ask = new QPushButton(tx("List them"));
    auto* mb = new QWidget;
    auto* mh = new QHBoxLayout(mb);
    mh->setContentsMargins(0, 0, 0, 0);
    mh->addWidget(model);
    mh->addWidget(ask);
    mb->setFocusProxy(model);
    row(serv, "Model", {}, mb);
    const int modelSetting = int(settings_.size()) - 1;
    auto* effort = new Segmented;
    effort->addOption(tx("Low"), "low");
    effort->addOption(tx("Medium"), "medium");
    effort->addOption(tx("High"), "high");
    effort->setCurrent(o.effort);
    row(serv, "How hard it thinks", "More takes longer and costs more. For Claude.", effort);
    auto* state = theme::label({}, theme::Type::Caption, "dim");
    state->setWordWrap(true);
    state->setContentsMargins(0, 0, 0, 10);
    serv->addWidget(state);
    settings_[modelSetting].after = state;
    auto show = [=] {
        auto& k = ai::opt();
        url->setPlaceholderText(ai::usualUrl(k.provider));
        model->setCurrentText(k.model);
        model->lineEdit()->setPlaceholderText(ai::usualModel(k.provider).isEmpty() ? tx("Name of the model") : ai::usualModel(k.provider));
        const bool have = !ai::key().isEmpty();
        key->clear();
        key->setPlaceholderText(have ? tx("Saved") : k.provider == "anthropic" ? tx("Paste your key") : tx("Not needed on this PC"));
        forget->setVisible(have);
    };
    show();
    connect(seg, &Segmented::picked, this, [=](const QString& id) {
        ai::opt().provider = id;
        ai::opt().url.clear();
        ai::opt().model.clear();
        url->clear();
        model->clear();
        state->clear();
        show();
        changed();
    });
    connect(url, &QLineEdit::editingFinished, this, [=] {
        ai::opt().url = url->text().trimmed();
        changed();
    });
    connect(key, &QLineEdit::editingFinished, this, [=] {
        if (key->text().trimmed().isEmpty()) return;
        ai::setKey(key->text().trimmed());
        show();
        changed();
    });
    connect(forget, &QPushButton::clicked, this, [=] {
        ai::setKey({});
        show();
        changed();
    });
    connect(model, &QComboBox::currentTextChanged, this, [=](const QString& s) {
        ai::opt().model = s.trimmed();
        changed();
    });
    connect(ask, &QPushButton::clicked, this, [=, this] {
        state->setText(tx("Asking…"));
        ai::models(this, [=](const QStringList& l, const QString& err) {
            if (!err.isEmpty()) return state->setText(err);
            state->setText(tx("%1 models").arg(l.size()));
            const QString now = model->currentText();
            const QSignalBlocker b(model);
            model->clear();
            model->addItems(l);
            model->setCurrentText(now);
            model->showPopup();
        });
    });
    connect(effort, &Segmented::picked, this, [=](const QString& id) {
        ai::opt().effort = id;
        changed();
    });
    auto* typing = card(p, "While typing code");
    toggle(typing, "Suggest what comes next", "Grey text after the cursor; Tab takes it. The lines around the cursor are sent whenever you pause, so this may cost something all the time.", o.complete, [changed](bool on) {
        ai::opt().complete = on;
        changed();
    });
    auto* cm = new QLineEdit(o.completeModel);
    cm->setFixedWidth(260);
    cm->setPlaceholderText(tx("The same model"));
    row(typing, "Another model for that", "A quick one is pleasanter.", cm);
    connect(cm, &QLineEdit::editingFinished, this, [=] {
        ai::opt().completeModel = cm->text().trimmed();
        changed();
    });
    p->addStretch(1);
}

void SettingsDialog::about() {
    auto* p = addPage("About", "info", "Freepad", tx("Version %1").arg(FREEPAD_VERSION));
    auto* c = card(p);
    auto* l = theme::label(QString("Notes, code and whiteboards in one small window.<br><br>"
                                   "Built with <a style='color:%1' href='https://www.qt.io'>Qt %2</a> (LGPL) and KDE's "
                                   "<a style='color:%1' href='https://invent.kde.org/frameworks/syntax-highlighting'>syntax highlighting</a> (MIT).").arg(t().accentText.name(), qVersion()));
    l->setWordWrap(true);
    l->setOpenExternalLinks(true);
    l->setContentsMargins(0, 12, 0, 12);
    c->addWidget(l);
    // its own licence, and what others made under which terms
    auto shows = [this](const QString& name) {
        auto* b = new QPushButton(tx("Show"));
        const QString f = QCoreApplication::applicationDirPath() + "/" + name;
        b->setEnabled(QFileInfo::exists(f));
        connect(b, &QPushButton::clicked, this, [this, f] {
            w_->openFiles({f});
            accept();
        });
        return b;
    };
    row(c, "Freepad's licence", "Freepad is free software: you may use, change and share it under the GNU General Public License v3.0. It comes without any warranty.", shows("LICENSE.txt"));
    row(c, "Licences of others", "Of Qt and everything else that comes with Freepad. Their full texts are in the folder “licenses” next to the program.", shows("THIRD-PARTY.txt"));
    auto* u = card(p, "Updates");
    Updates* up = AppCore::get()->updates();
    auto* addr = new QLineEdit(up->address());
    addr->setFixedWidth(300);
    addr->setPlaceholderText("https://…");
    row(u, "Where to look", "A page that says what is newest, for instance a GitHub repository's latest release. Empty: nowhere.", addr);
    connect(addr, &QLineEdit::editingFinished, this, [addr, up] { up->setAddress(addr->text()); });
    toggle(u, "Look once a day", "Only looks. Nothing is downloaded or installed without asking.", up->automatic(), [up](bool on) { up->setAutomatic(on); });
    // what there is, in words, and a button that does what comes next: look, update, or stop the download. Shown
    // here because the main window's notices can't be clicked while this dialog is open.
    auto* box = new QWidget;
    auto* bl = new QHBoxLayout(box);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(12);
    auto* state = theme::label({}, theme::Type::Caption, "dim");
    state->setWordWrap(true);
    state->setMaximumWidth(280);
    state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* now = new QPushButton;
    bl->addWidget(state);
    bl->addWidget(now);
    auto show = [up, state, now](const QString& words, bool can = true) {
        state->setText(words);
        state->setVisible(!words.isEmpty());
        now->setText(up->downloading() ? tx("Stop") : up->latest().valid() ? tx("Update") : tx("Look now"));
        now->setEnabled(can);
    };
    auto offer = [show](const Update& u) { show(tx("Freepad %1 is out. You have %2.").arg(u.version, FREEPAD_VERSION)); };
    if (up->downloading()) show(tx("Downloading… %1 %").arg(up->percent()));
    else if (up->latest().valid()) offer(up->latest());
    else show({});
    connect(up, &Updates::found, this, offer);
    connect(up, &Updates::said, this, [show](const QString& s) { show(s); });
    connect(up, &Updates::progress, this, [show](int p) { show(tx("Downloading… %1 %").arg(p)); });
    connect(up, &Updates::ready, this, [show] { show(tx("Installing…"), false); });
    connect(now, &QPushButton::clicked, this, [up, addr, show] {
        if (up->downloading()) return up->stop();
        if (const Update u = up->latest(); u.valid()) return AppCore::get()->update(u);
        up->setAddress(addr->text());
        show(tx("Looking…"), false);
        up->check(false);  // without an address it has said so already, and the button is back
    });
    row(u, "Newer version", "Updating downloads it from there, checks it and installs it. Freepad closes for a moment and opens again with what was open.", box);
    p->addStretch(1);
}
