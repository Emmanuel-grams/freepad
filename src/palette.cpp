#include "palette.h"

#include <QAbstractListModel>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

#include "ide/completion.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

class PaletteModel : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    QVector<PaletteItem> items;
    QString filter;
    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(items.size()); }
    QVariant data(const QModelIndex& i, int role) const override { return role == Qt::DisplayRole && i.isValid() ? QVariant(items[i.row()].title) : QVariant(); }
    void set(const QVector<PaletteItem>& v, const QString& f) {
        beginResetModel();
        items = v;
        filter = f;
        endResetModel();
    }
};

namespace {
class Rows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {200, 36}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const auto* m = static_cast<const PaletteModel*>(i.model());
        const PaletteItem& it = m->items[i.row()];
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect.adjusted(6, 1, -6, -1);
        if ((o.state & QStyle::State_Selected) && !motion::on()) {
            p->setPen(Qt::NoPen);
            p->setBrush(t().accentSoft);
            p->drawRoundedRect(r, 7, 7);
        }
        int x = r.left() + 10;
        if (!it.icon.isNull()) {
            it.icon.paint(p, QRect(x, r.center().y() - 7, 16, 16));
            x += 28;
        }
        int right = r.right() - 10;
        if (!it.keys.isEmpty()) {
            KeyCaps::paint(p, QRect(r.left(), r.top(), right - r.left(), r.height()), it.keys);
            right -= KeyCaps::width(it.keys) + 14;
        }
        QVector<int> hit;
        const bool inTitle = fuzzyScore(m->filter, it.title, &hit) > 0;
        p->setFont(theme::font(theme::Type::Body));
        const QFontMetrics fm(p->font());
        const QString title = fm.elidedText(it.title, Qt::ElideRight, right - x);
        for (int c = 0; c < title.size(); ++c) {
            const bool on = inTitle && hit.contains(c) && !m->filter.isEmpty();
            p->setPen(on ? t().accentText : t().text);
            p->drawText(QRect(x, r.top(), 100, r.height()), Qt::AlignVCenter, QString(title[c]));
            x += fm.horizontalAdvance(title[c]);
        }
        if (!it.detail.isEmpty() && right - x > 40) {
            p->setFont(theme::font(theme::Type::Caption));
            p->setPen(t().text3);
            p->drawText(QRect(x + 10, r.top(), right - x - 10, r.height()), Qt::AlignVCenter, p->fontMetrics().elidedText(it.detail, Qt::ElideMiddle, right - x - 10));
        }
        p->restore();
    }
};
}  // namespace

Palette::Palette(QWidget* window) : QFrame(window, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), way_(this, [this] { list_->viewport()->update(); }, 1) {
    setObjectName("popup");
    setProperty("rounded", true);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 6);
    v->setSpacing(0);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(16, 8, 12, 8);
    top->setSpacing(8);
    auto* icon = new QLabel;
    icon->setPixmap(theme::pixmap("search", 15, t().text2, devicePixelRatioF()));
    top->addWidget(icon);
    field_ = new QLineEdit;
    field_->setObjectName("paletteField");
    field_->setFont(theme::font(theme::Type::Subtitle));
    QFont f = field_->font();
    f.setWeight(QFont::Normal);
    field_->setFont(f);
    top->addWidget(field_, 1);
    v->addLayout(top);
    v->addWidget(hline());
    v->addSpacing(6);
    model_ = new PaletteModel(this);
    list_ = new QListView;
    list_->setObjectName("palette");
    list_->setModel(model_);
    list_->setItemDelegate(new Rows(list_));
    list_->setUniformItemSizes(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setMouseTracking(true);
    v->addWidget(list_);
    none_ = theme::label("Nothing matches", theme::Type::Body, "dim");
    none_->setAlignment(Qt::AlignCenter);
    none_->setFixedHeight(70);
    v->addWidget(none_);
    hint_ = theme::label({}, theme::Type::Caption, "hint");
    hint_->setContentsMargins(16, 6, 16, 4);
    v->addWidget(hint_);
    field_->installEventFilter(this);
    list_->viewport()->installEventFilter(this);
    connect(field_, &QLineEdit::textChanged, this, &Palette::refresh);
    connect(list_, &QListView::clicked, this, [this](const QModelIndex& i) {
        list_->setCurrentIndex(i);
        accept();
    });
}

void Palette::open(const QString& placeholder, const QString& initial, const Source& source) {
    source_ = source;
    field_->setPlaceholderText(placeholder);
    {
        const QSignalBlocker b(field_);
        field_->setText(initial);
    }
    QWidget* w = parentWidget();
    const int width = qBound(260, w->width() - 60, 620);
    setFixedWidth(width);
    refresh();
    const QPoint at = w->mapToGlobal(QPoint((w->width() - width) / 2, qMin(56, w->height() / 6)));
    move(at);
    show();
    field_->setFocus();
}

void Palette::refresh() {
    QString filter;
    QVector<PaletteItem> all = source_(field_->text(), &filter);
    QVector<QPair<int, int>> order;
    for (int i = 0; i < all.size(); ++i) {
        int s = fuzzyScore(filter, all[i].title);
        if (!s && !filter.isEmpty()) s = fuzzyScore(filter, all[i].detail) / 3;
        if (s) order.append({s + all[i].boost, i});
    }
    if (!filter.isEmpty()) std::stable_sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
    QVector<PaletteItem> out;
    for (auto& o : order) {
        out << all[o.second];
        if (out.size() >= 300) break;
    }
    model_->set(out, filter);
    const int rows = qMin<int>(11, int(out.size()));
    list_->setVisible(rows > 0);
    list_->setFixedHeight(qMax(1, rows) * 36);
    none_->setVisible(rows == 0);
    hint_->setText("↑↓ to choose   Enter to open   Esc to close");
    to_ = -1;
    if (rows) list_->setCurrentIndex(model_->index(0));
    list_->scrollToTop();
    adjustSize();
}

int Palette::shownCount() const { return model_->rowCount(); }
QString Palette::titleAt(int r) const { return r < model_->items.size() ? model_->items[r].title : QString(); }

void Palette::accept() {
    const int r = list_->currentIndex().row();
    if (r < 0 || r >= model_->items.size()) return;
    const auto f = model_->items[r].act;
    hide();
    if (f) QTimer::singleShot(0, parentWidget(), f);
}

bool Palette::eventFilter(QObject* o, QEvent* e) {
    if (o == list_->viewport() && e->type() == QEvent::Paint && motion::on()) {  // under the rows
        const QRect r = list_->visualRect(list_->currentIndex());
        if (r.isValid()) {
            if (to_ != r.y()) {
                // a step glides; a new list or a page doesn't
                const double now = way_.running() ? from_ + (to_ - from_) * way_.now() : to_;
                const bool step = to_ >= 0 && qAbs(r.y() - to_) <= 2 * r.height();
                from_ = step ? now : r.y();
                to_ = r.y();
                way_.set(step ? 0 : 1);
                if (step) way_.to(1, motion::FASTER + 20, motion::Ease::Enter);
            }
            QPainter p(list_->viewport());
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(t().accentSoft);
            p.drawRoundedRect(QRectF(r.x() + 6, from_ + (to_ - from_) * way_.now() + 1, r.width() - 12, r.height() - 2), 7, 7);
        }
        return false;
    }
    if (o == field_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        const int n = model_->rowCount(), r = list_->currentIndex().row();
        auto go = [&](int to) {
            if (n) list_->setCurrentIndex(model_->index((to + n) % n));
            return true;
        };
        switch (k->key()) {
        case Qt::Key_Down: return go(r + 1);
        case Qt::Key_Up: return go(r - 1);
        case Qt::Key_PageDown: return go(qMin(n - 1, r + 10));
        case Qt::Key_PageUp: return go(qMax(0, r - 10));
        case Qt::Key_Return:
        case Qt::Key_Enter: accept(); return true;
        case Qt::Key_Escape: hide(); return true;
        default: break;
        }
    }
    return QFrame::eventFilter(o, e);
}
