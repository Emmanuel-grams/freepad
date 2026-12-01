// Searching the settings. What fits is shown with its own controls: the rows are borrowed from their pages while something
// is typed, and go back afterwards.
#include <QAbstractButton>
#include <QAbstractSlider>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <algorithm>

#include "access.h"
#include "i18n.h"
#include "motion.h"
#include "ide/syntax.h"
#include "settingsdialog.h"
#include "theme.h"
#include "version.h"
#include "widgets.h"

using settingssearch::plain;
using theme::t;

namespace {
constexpr int MOST = 40, MOST_COMMANDS = 8, MOST_LANGUAGES = 4;

// Shows where something is: the row lights up and fades again.
class Flash : public QWidget {
public:
    explicit Flash(QWidget* row) : QWidget(row->parentWidget()) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setObjectName("flash");
        setGeometry(row->geometry().adjusted(-10, 3, 10, -3));
        lower();
        show();
        if (theme::motion()) {
            auto* a = new QVariantAnimation(this);
            a->setStartValue(1.0);
            a->setKeyValueAt(.35, 1.0);
            a->setEndValue(0.0);
            a->setDuration(1600);
            connect(a, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                strength_ = v.toDouble();
                update();
            });
            connect(a, &QVariantAnimation::finished, this, &QObject::deleteLater);
            a->start();
        } else {
            QTimer::singleShot(1600, this, &QObject::deleteLater);
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(strength_);
        QColor c = t().accent;
        c.setAlphaF(t().dark ? .22f : .16f);
        p.setBrush(c);
        p.setPen(theme::highContrast() ? QPen(t().accent, 2) : QPen(Qt::NoPen));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
    }

private:
    double strength_ = 1;
};

QString together(const QString& shown, const QString& english) {
    const QString a = plain(shown), b = plain(english);
    return b.isEmpty() || a == b ? a : a + "\n" + b;
}

bool hides(QWidget* w) { return w->testAttribute(Qt::WA_WState_Hidden) && w->testAttribute(Qt::WA_WState_ExplicitShowHide); }

// the programming languages that are meant, best first
QStringList languagesFor(const QStringList& query) {
    const QString q = query.join(' ');
    QList<QPair<int, QString>> l;
    for (const QString& n : syntax::names()) {
        const QString title = syntax::title(n).toLower(), name = n.toLower();
        int s = title == q || name == q ? 150 : q.size() > 1 && (title.startsWith(q) || name.startsWith(q)) ? 90 : 0;
        if (s) l.append({s, n});
    }
    std::stable_sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second.size() < b.second.size(); });
    QStringList out;
    for (auto& [s, n] : l) out << n;
    return out;
}
}  // namespace

QStringList SettingsDialog::found() const {
    QStringList l;
    for (int i : shown_) l << settings_[i].titleShown;
    return l;
}

// ---------------------------------------------------------------- what there is
void SettingsDialog::index() {
    const bool first = !holder_->layout();
    for (int i = 0; i < pages_.size(); ++i)
        if (pages_[i].name != "Languages") build(i);  // that page is reached through a row of its own
    if (first) {
        auto* home = new QVBoxLayout(holder_);
        auto door = [&](const QString& page, const QString& title, const QString& text) {
            auto* b = new QPushButton(tx("Open"));
            connect(b, &QPushButton::clicked, this, [this, page] { showPage(page); });
            QLabel *tl = nullptr, *xl = nullptr;
            QWidget* w = makeRow(title, text, b, &tl, &xl);
            home->addWidget(w);
            b->setAccessibleName(tx("Open") + ": " + tx(title));
            const int was = building_;
            for (int i = 0; i < pages_.size(); ++i)
                if (pages_[i].name == page) building_ = i;
            add(w, home, title, text, tl, xl);
            building_ = was;
        };
        door("Languages", "Programming languages", "How they are run, and their language servers.");
        door("Keyboard", "Keyboard shortcuts", "Every command and its keys.");
        door("About", "About Freepad", tx("Version %1").arg(FREEPAD_VERSION));
    }
    for (auto& s : settings_) {
        s.titleShown = s.titleLabel ? s.titleLabel->text() : tx(s.title);
        s.textShown = s.textLabel ? s.textLabel->text() : QString();
        auto& w = s.words;
        w.title = together(s.titleShown, s.title);
        w.text = together(s.textShown, s.text);
        w.group = together(tx(s.group), s.group);
        w.page = together(tx(pages_[s.page].name), pages_[s.page].name);
        w.also = plain(s.also);
        if (s.command) continue;
        QStringList o;
        auto say = [&o](const QString& x) { o << plain(x) << (tx(x) == x ? QString() : plain(tx(x))); };
        for (auto* b : s.row->findChildren<QAbstractButton*>()) say(b->text().isEmpty() ? b->accessibleName() : b->text());
        for (auto* c : s.row->findChildren<QComboBox*>())
            if (!c->isEditable())
                for (int i = 0; i < qMin(60, c->count()); ++i) say(c->itemText(i));
        o.removeAll(QString());
        w.options = o.join('\n');
    }
}

// ---------------------------------------------------------------- borrowing rows
void SettingsDialog::take(QWidget* row, QVBoxLayout* home, QVBoxLayout* to, bool show) {
    const bool hidden = hides(row);
    taken_ << Taken{row, home, home->indexOf(row), hidden, show};
    home->removeWidget(row);
    to->addWidget(row);
    row->setVisible(show || !hidden);
}

void SettingsDialog::giveBack() {
    while (!taken_.isEmpty()) {  // the last one first, so that each finds its place
        const Taken x = taken_.takeLast();
        // what has been shown or hidden meanwhile, like the button to restart, stays so
        const bool hidden = x.show ? x.hidden : hides(x.row);
        x.home->insertWidget(x.at, x.row);
        x.row->setVisible(!hidden);
    }
    for (int i : std::as_const(shown_)) {
        auto& s = settings_[i];
        auto back = [](QLabel* l, const QString& text) {
            if (!l) return;
            l->setTextFormat(Qt::AutoText);
            l->setText(text);
        };
        back(s.titleLabel, s.titleShown);
        back(s.textLabel, s.textShown);
    }
}

void SettingsDialog::mark() {
    const QString style = theme::highContrast() ? QString("color:%1;background-color:%2").arg(t().onAccent.name(), t().accent.name()) : QString("color:%1;background-color:rgba(%2,%3,%4,%5)").arg(t().accentText.name()).arg(t().accentSoft.red()).arg(t().accentSoft.green()).arg(t().accentSoft.blue()).arg(t().accentSoft.alpha());
    for (int i : std::as_const(shown_)) {
        auto& s = settings_[i];
        auto show = [&](QLabel* l, const QString& text) {
            if (!l) return;
            const QString html = settingssearch::marked(text, query_, style);
            l->setTextFormat(html.isEmpty() ? Qt::AutoText : Qt::RichText);
            l->setText(html.isEmpty() ? text : html);
        };
        show(s.titleLabel, s.titleShown);
        show(s.textLabel, s.textShown);
    }
}

// ---------------------------------------------------------------- searching
void SettingsDialog::find(const QString& text) {
    const QStringList q = settingssearch::words(text);
    if (q.isEmpty()) {
        if (searching_) endSearch(true);
        return;
    }
    if (!searching_) {
        before_ = qMax(0, nav_->currentRow());
        index();
        searching_ = true;
        nav_->setCurrentRow(-1);
    }
    const bool first = stack_->currentWidget() != results_;
    motion::Change change(stack_, first);
    results_->setUpdatesEnabled(false);
    fill(q);
    stack_->setCurrentWidget(results_);
    results_->verticalScrollBar()->setValue(0);
    results_->setUpdatesEnabled(true);
    if (change.wanted()) change.play(motion::Way::Fade, motion::FASTER);
}

void SettingsDialog::endSearch(bool back) {
    searching_ = false;
    say_->stop();
    giveBack();
    shown_.clear();
    blocks_.clear();
    if (QWidget* old = results_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    for (int i = 0; i < nav_->count(); ++i) {
        nav_->item(i)->setData(Qt::UserRole + 1, {});
        nav_->item(i)->setData(Qt::AccessibleTextRole, {});
    }
    field_->clear();
    if (back) nav_->setCurrentRow(before_);
}

void SettingsDialog::fill(const QStringList& query) {
    giveBack();
    shown_.clear();
    blocks_.clear();
    query_ = query;
    if (QWidget* old = results_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }

    // what fits; if nothing does, what nearly does
    const QString keys = query.size() == 1 ? query.first() : QString();
    QVector<int> hits;
    languages_ = languagesFor(query);
    auto mode = settingssearch::All;
    for (auto m : {settingssearch::All, settingssearch::Typos, settingssearch::Any}) {
        if (m == settingssearch::Any && query.size() < 2) break;
        mode = m;
        for (int i = 0; i < settings_.size(); ++i) {
            auto& s = settings_[i];
            s.score = settingssearch::score(s.words, query, m);
            if (s.command) {
                s.score = (s.score + 1) / 2;  // the settings themselves come first
                const QString k = plain(s.keys ? s.keys->keys().toString(QKeySequence::NativeText) : s.fixedKeys).remove(' ');
                if (!keys.isEmpty() && !k.isEmpty() && (k == keys || (keys.contains('+') && keys.size() > 1 && k.startsWith(keys)))) s.score = 150;
            }
            if (s.score) hits << i;
        }
        if (!hits.isEmpty() || !languages_.isEmpty()) break;
    }

    // by where they are, the best place first
    struct Group {
        int page;
        QString title;
        int best = 0;
        bool command = false;
        QVector<int> items;
    };
    QVector<Group> groups;
    QVector<int> perPage(pages_.size(), 0);
    int languagePage = 0;
    for (int i = 0; i < pages_.size(); ++i)
        if (pages_[i].name == "Languages") languagePage = i;
    for (int i : std::as_const(hits)) {
        const auto& s = settings_[i];
        ++perPage[s.page];
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group& x) { return x.page == s.page && x.title == s.group && x.command == s.command; });
        if (g == groups.end()) {
            groups.append({s.page, s.group, 0, s.command, {}});
            g = groups.end() - 1;
        }
        g->best = qMax(g->best, s.score);
        g->items << i;
    }
    if (!languages_.isEmpty()) {
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group& x) { return x.page == languagePage; });
        if (g == groups.end()) {
            groups.append({languagePage, {}, 0, false, {}});
            g = groups.end() - 1;
        }
        const QString first = languages_.first(), q = query.join(' ');
        g->best = qMax(g->best, first.compare(q, Qt::CaseInsensitive) == 0 || syntax::title(first).compare(q, Qt::CaseInsensitive) == 0 ? 150 : 65);
        perPage[languagePage] += int(languages_.size());
    }
    std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.best > b.best; });
    for (auto& g : groups) std::stable_sort(g.items.begin(), g.items.end(), [this](int a, int b) { return settings_[a].score > settings_[b].score; });

    // the page of results
    const int total = int(hits.size() + languages_.size());
    auto* page = new QWidget;
    results_->setWidget(page);
    page->hide();  // laid out once, when it is complete
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(28, 20, 28, 28);
    v->setSpacing(8);
    const int letters = int(query.join(QString()).size());
    const int most = letters < 2 ? 15 : letters < 3 ? 25 : MOST;  // who types one letter isn't done yet
    if (!total) {
        v->addWidget(new EmptyState("search", "No setting found", "Try another word, or a shorter one."), 1);
        said_ = tx("No setting found");
    } else {
        said_ = total == 1 ? tx("1 setting found") : tx("%1 settings found").arg(total);
        v->addWidget(theme::label(said_, theme::Type::Title));
        if (mode != settingssearch::All) {
            const QString close = tx("Nothing fits exactly. These come close.");
            auto* l = theme::label(close, theme::Type::Body, "dim");
            l->setWordWrap(true);
            v->addWidget(l);
            said_ = close + " " + said_;
        }
        int commands = 0, others = 0;
        for (const auto& g : std::as_const(groups)) {
            const bool languages = g.page == languagePage && !languages_.isEmpty();
            if (g.command ? commands >= MOST_COMMANDS && g.best < 150 : others >= most && !languages) continue;
            const QString pageName = tx(pages_[g.page].name);
            auto* head = new QPushButton(g.title.isEmpty() ? pageName : pageName + "  ›  " + tx(g.title));
            head->setIcon(theme::icon(pages_[g.page].icon, theme::Tint::Dim));
            head->setIconSize(QSize(14, 14));
            head->setProperty("kind", "heading");
            head->setAutoDefault(false);
            head->setCursor(Qt::PointingHandCursor);
            head->setToolTip(tx("Show it on its page"));
            head->setFont(theme::font(theme::Type::Strong));
            QWidget* target = g.items.isEmpty() || settings_[g.items.first()].home->parentWidget() == holder_ ? nullptr : settings_[g.items.first()].row;
            connect(head, &QPushButton::clicked, this, [this, target, at = g.page] { target ? go(target, at) : showPage(pages_[at].name); });
            v->addSpacing(blocks_.isEmpty() ? 0 : 6);
            v->addWidget(head, 0, Qt::AlignLeft);
            blocks_ << head;
            auto* c = new Card;
            auto* cv = new QVBoxLayout(c);
            cv->setContentsMargins(16, 4, 16, 4);
            cv->setSpacing(0);
            v->addWidget(c);
            auto line = [&] {
                if (cv->count()) cv->addWidget(hline());
            };
            if (languages)
                for (const QString& n : languages_.mid(0, MOST_LANGUAGES)) {
                    line();
                    auto* b = new QPushButton(tx("Open"));
                    connect(b, &QPushButton::clicked, this, [this, n] { openLanguage(n); });
                    b->setAccessibleName(tx("Open") + ": " + syntax::title(n));
                    QLabel *tl = nullptr, *xl = nullptr;
                    QWidget* w = makeRow(syntax::title(n), "How it is run, and its language server.", b, &tl, &xl);
                    cv->addWidget(w);
                    blocks_ << w;
                }
            int left = 0;
            QVector<QWidget*> heads;
            for (int i : g.items) {
                auto& s = settings_[i];
                int& count = s.command ? commands : others;
                if (count >= (s.command ? MOST_COMMANDS : most)) {
                    ++left;
                    continue;
                }
                ++count;
                if (s.head && !heads.contains(s.head)) {
                    heads << s.head;
                    take(s.head, s.home, cv, false);
                    blocks_ << s.head;
                }
                if (!s.command) line();
                take(s.row, s.home, cv, true);
                blocks_ << s.row;
                if (s.after) {
                    take(s.after, s.home, cv, false);
                    blocks_ << s.after;
                }
                shown_ << i;
            }
            if (left) {
                auto* more = new QPushButton(tx("%1 more").arg(left) + "…");
                more->setProperty("kind", "link");
                more->setAutoDefault(false);
                more->setCursor(Qt::PointingHandCursor);
                connect(more, &QPushButton::clicked, this, [this, command = g.command, at = g.page, q = field_->text().trimmed()] {
                    showPage(pages_[at].name);
                    if (command && keyFilter_) {
                        keyFilter_->setText(q);
                        keyFilter_->setFocus();
                    }
                });
                auto* box = new QWidget;
                auto* h = new QHBoxLayout(box);
                h->setContentsMargins(0, 8, 0, 8);
                h->addWidget(more);
                h->addStretch(1);
                cv->addWidget(box);
                blocks_ << box;
            }
        }
        v->addStretch(1);
    }
    for (int i = 0; i < nav_->count(); ++i) {
        auto* it = nav_->item(i);
        it->setData(Qt::UserRole + 1, perPage[i]);
        it->setData(Qt::AccessibleTextRole, it->text() + ", " + QString::number(perPage[i]));
    }
    mark();
    page->show();
    say_->start();
}

// ---------------------------------------------------------------- going there
void SettingsDialog::go(QWidget* row, int page) {
    if (searching_) endSearch(false);
    if (keyFilter_ && pages_[page].name == "Keyboard") keyFilter_->clear();
    nav_->setCurrentRow(page);
    auto* area = qobject_cast<QScrollArea*>(stack_->widget(page));
    QTimer::singleShot(0, row, [this, row, area] {
        if (!area) return;
        if (area->widget() && area->widget()->layout()) area->widget()->layout()->activate();
        area->ensureWidgetVisible(row, 0, 90);
        new Flash(row);
        if (nav_->hasFocus()) return;
        for (auto* w : row->findChildren<QWidget*>())
            if ((w->focusPolicy() & Qt::TabFocus) && w->isVisible() && w->isEnabled()) return w->setFocus(Qt::OtherFocusReason);
    });
}

void SettingsDialog::openLanguage(const QString& name) {
    showPage("Languages");
    if (!langList_) return;
    for (int i = 0; i < langList_->count(); ++i)
        if (langList_->item(i)->data(Qt::UserRole).toString() == name) {
            langList_->setCurrentRow(i);
            langList_->scrollToItem(langList_->item(i), QAbstractItemView::PositionAtCenter);
        }
    langList_->setFocus();
}

// ---------------------------------------------------------------- keys
// The rows were made page by page, so their own order isn't the one they are seen in.
QList<QWidget*> SettingsDialog::reachable() const {
    QList<QWidget*> out;
    for (const auto& b : blocks_) {
        if (!b) continue;
        QList<QWidget*> in = b->findChildren<QWidget*>();
        in.prepend(b);
        QList<QWidget*> here;
        for (auto* w : std::as_const(in))
            if ((w->focusPolicy() & Qt::TabFocus) == Qt::TabFocus && w->isEnabled() && w->isVisibleTo(results_) && !w->focusProxy()) here << w;
        std::stable_sort(here.begin(), here.end(), [&](QWidget* x, QWidget* y) { return x->mapTo(b.data(), QPoint()).x() < y->mapTo(b.data(), QPoint()).x(); });
        out << here;
    }
    return out;
}

bool SettingsDialog::focusNextPrevChild(bool next) {
    if (!searching_) return QDialog::focusNextPrevChild(next);
    QList<QWidget*> l = reachable();
    l.prepend(nav_);
    l.prepend(field_);
    int at = -1;
    for (QWidget* w = focusWidget(); w && at < 0; w = w->parentWidget()) at = int(l.indexOf(w));
    if (at < 0) return QDialog::focusNextPrevChild(next);
    QWidget* to = l[(at + (next ? 1 : -1) + l.size()) % l.size()];
    to->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    if (results_->isAncestorOf(to)) results_->ensureWidgetVisible(to, 0, 60);
    return true;
}

bool SettingsDialog::eventFilter(QObject* o, QEvent* e) {
    if (o == field_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Down || k == Qt::Key_Return || k == Qt::Key_Enter) {
            if (!searching_) {
                if (k == Qt::Key_Down) nav_->setFocus(Qt::TabFocusReason);
                return true;
            }
            for (auto* w : reachable())
                if (w->property("kind").toString() != "heading") {  // the first one that can be changed
                    w->setFocus(Qt::TabFocusReason);
                    results_->ensureWidgetVisible(w, 0, 60);
                    break;
                }
            return true;
        }
    }
    return QDialog::eventFilter(o, e);
}

void SettingsDialog::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape && (searching_ || !field_->text().isEmpty())) {
        if (searching_) endSearch(true);
        else field_->clear();
        field_->setFocus(Qt::OtherFocusReason);
        return;
    }
    // Enter presses the button that has the keyboard, and no other
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) return;
    QDialog::keyPressEvent(e);
}
