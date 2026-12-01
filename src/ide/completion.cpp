#include "completion.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QVBoxLayout>
#include <algorithm>

#include "../theme.h"

using theme::t;

int fuzzyScore(const QString& pat, const QString& text, QVector<int>* at) {
    if (pat.isEmpty()) return 1;
    if (at) at->clear();
    int score = 0, run = 0, k = 0;
    for (int i = 0; i < text.size() && k < pat.size(); ++i) {
        const QChar a = text[i], b = pat[k];
        if (a.toLower() != b.toLower()) {
            run = 0;
            continue;
        }
        const bool start = i == 0 || !text[i - 1].isLetterOrNumber() || (a.isUpper() && text[i - 1].isLower());
        score += 8 + (start ? 12 : 0) + (a == b ? 2 : 0) + run * 6 - qMin(i, 8) / 2;
        if (at) at->append(i);
        ++run;
        ++k;
    }
    if (k < pat.size()) return 0;
    if (text.startsWith(pat, Qt::CaseInsensitive)) score += 40;
    if (text.size() == pat.size()) score += 25;
    return qMax(1, score - int(text.size() - pat.size()) / 3);
}

class Model : public QAbstractListModel {
public:
    explicit Model(CompletionPopup* p) : QAbstractListModel(p), p_(p) {}
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(p_->shown_.size()); }
    QVariant data(const QModelIndex& i, int role) const override {
        return role == Qt::DisplayRole && i.isValid() ? QVariant(p_->shown_[i.row()].label) : QVariant();
    }
    const CompletionItem& at(int r) const { return p_->shown_[r]; }
    QString prefix() const { return p_->prefix_; }
    void reset() {
        beginResetModel();
        endResetModel();
    }

private:
    CompletionPopup* p_;
};

namespace {
struct KindLook {
    const char* letter;
    QColor color;
};

KindLook kindLook(int k) {
    const bool dark = t().dark;
    auto c = [&](const char* d, const char* l) { return QColor(QLatin1String(dark ? d : l)); };
    switch (k) {
    case 2: case 3: case 4: return {"f", c("#f2c97d", "#8a5a00")};                 // method, function, constructor
    case 5: case 10: return {"p", c("#7fd1e0", "#0f7b8a")};                          // field, property
    case 6: return {"v", c("#9fb8ff", "#1d5fbf")};                                   // variable
    case 7: case 8: case 22: case 25: return {"C", c("#ffb083", "#c2410c")};         // class, interface, struct, type parameter
    case 9: case 19: case 17: return {"m", c("#c9a6ff", "#6d3fc4")};                 // module, folder, file
    case 13: case 20: return {"E", c("#8ccf9a", "#2f7d32")};                         // enum
    case 14: return {"k", c("#ff9666", "#c2410c")};                                  // keyword
    case 15: return {"S", c("#8ccf9a", "#2f7d32")};                                  // snippet
    case 21: return {"c", c("#ff8f85", "#b42318")};                                  // constant
    default: return {"a", c("#9a9aa6", "#6a6a74")};                                  // text
    }
}

class Rows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {200, 26}; }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const auto* m = static_cast<const Model*>(i.model());
        const CompletionItem& it = m->at(i.row());
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRect r = o.rect.adjusted(4, 1, -4, -1);
        if (o.state & QStyle::State_Selected) {
            p->setPen(Qt::NoPen);
            p->setBrush(t().accentSoft);
            p->drawRoundedRect(r, 5, 5);
        }
        const KindLook k = kindLook(it.kind);
        QColor bg = k.color;
        bg.setAlpha(34);
        p->setPen(Qt::NoPen);
        p->setBrush(bg);
        const QRect badge(r.left() + 6, r.center().y() - 8, 17, 17);
        p->drawRoundedRect(badge, 4, 4);
        QFont bf = theme::font(theme::Type::Caption);
        bf.setWeight(QFont::Bold);
        p->setFont(bf);
        p->setPen(k.color);
        p->drawText(badge, Qt::AlignCenter, QLatin1String(k.letter));
        // the letters that match are brighter
        QVector<int> hit;
        fuzzyScore(m->prefix(), it.label, &hit);
        QFont f(theme::monoFamily());
        f.setPixelSize(13);
        p->setFont(f);
        const QFontMetrics fm(f);
        int x = badge.right() + 9;
        const int right = r.right() - 8;
        for (int c = 0; c < it.label.size() && x < right - 10; ++c) {
            p->setPen(hit.contains(c) ? t().accentText : t().text);
            p->drawText(QRect(x, r.top(), 60, r.height()), Qt::AlignVCenter, QString(it.label[c]));
            x += fm.horizontalAdvance(it.label[c]);
        }
        if (!it.detail.isEmpty() && right - x > 40) {
            p->setFont(theme::font(theme::Type::Caption));
            p->setPen(t().text3);
            const QString d = p->fontMetrics().elidedText(it.detail.simplified(), Qt::ElideRight, right - x - 14);
            p->drawText(QRect(x + 10, r.top(), right - x - 10, r.height()), Qt::AlignVCenter | Qt::AlignRight, d);
        }
        p->restore();
    }
};
}  // namespace

CompletionPopup::CompletionPopup(QWidget* owner) : QFrame(owner, Qt::ToolTip | Qt::FramelessWindowHint) {
    setObjectName("popup");
    setProperty("rounded", true);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFocusPolicy(Qt::NoFocus);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 4, 0, 4);
    v->setSpacing(0);
    model_ = new Model(this);
    list_ = new QListView;
    list_->setModel(model_);
    list_->setItemDelegate(new Rows(list_));
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    v->addWidget(list_);
    detail_ = new QLabel;
    detail_->setWordWrap(true);
    detail_->setProperty("role", "dim");
    detail_->setFont(theme::font(theme::Type::Caption));
    detail_->setContentsMargins(12, 6, 12, 4);
    detail_->setTextFormat(Qt::PlainText);
    v->addWidget(detail_);
    connect(list_, &QListView::clicked, this, &CompletionPopup::chosen);
    connect(list_->selectionModel(), &QItemSelectionModel::currentChanged, this, &CompletionPopup::showDetail);
}

void CompletionPopup::setItems(const QVector<CompletionItem>& items, const QString& prefix) {
    all_ = items;
    refilter(prefix);
}

void CompletionPopup::refilter(const QString& prefix) {
    prefix_ = prefix;
    const QString keep = current().label;
    shown_.clear();
    for (auto it : std::as_const(all_)) {
        it.score = fuzzyScore(prefix, it.label);
        if (!it.score) continue;
        if (!it.local) it.score += 18;  // what the language server knows comes first
        shown_ << it;
    }
    std::stable_sort(shown_.begin(), shown_.end(), [](const CompletionItem& a, const CompletionItem& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.sort.isEmpty() || b.sort.isEmpty() ? a.label.compare(b.label, Qt::CaseInsensitive) < 0 : a.sort < b.sort;
    });
    if (shown_.size() > 200) shown_.resize(200);
    model_->reset();
    int row = 0;
    if (!keep.isEmpty() && isVisible())
        for (int i = 0; i < qMin<qsizetype>(shown_.size(), 12); ++i)
            if (shown_[i].label == keep && shown_[i].score == shown_[0].score) row = i;
    if (!shown_.isEmpty()) list_->setCurrentIndex(model_->index(row));
    if (shown_.isEmpty()) hide();
    showDetail();
}

void CompletionPopup::showDetail() {
    const CompletionItem c = current();
    QString s = c.doc.trimmed();
    if (s.size() > 220) s = s.left(220).trimmed() + "…";
    detail_->setText(s);
    detail_->setVisible(!s.isEmpty());
    if (isVisible()) fit();
}

void CompletionPopup::fit() {  // adjustSize() never makes a list lower than 100
    layout()->activate();
    setFixedHeight(layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : layout()->totalSizeHint().height());
}

void CompletionPopup::popAt(const QPoint& g, int lineHeight) {
    if (shown_.isEmpty()) return hide();
    int w = 260;
    const QFontMetrics fm{QFont(theme::monoFamily(), 10)};
    for (int i = 0; i < qMin<qsizetype>(40, shown_.size()); ++i)
        w = qMax(w, 80 + fm.horizontalAdvance(shown_[i].label) + qMin(160, int(shown_[i].detail.size()) * 6));
    w = qMin(w, 520);
    const int rows = qMin<int>(9, int(shown_.size()));
    list_->setFixedHeight(rows * 26);
    setFixedWidth(w);
    fit();
    const QRect area = QGuiApplication::screenAt(g) ? QGuiApplication::screenAt(g)->availableGeometry() : QRect(g, QSize(2000, 2000));
    QPoint at(qBound(area.left(), g.x(), area.right() - w), g.y() + lineHeight + 3);
    if (at.y() + height() > area.bottom()) at.setY(g.y() - height() - 3);
    move(at);
    if (!isVisible()) show();
}

void CompletionPopup::step(int by) {
    if (shown_.isEmpty()) return;
    const int n = int(shown_.size());
    int r = list_->currentIndex().row() + by;
    if (qAbs(by) == 1) r = (r + n) % n;
    list_->setCurrentIndex(model_->index(qBound(0, r, n - 1)));
}

CompletionItem CompletionPopup::current() const {
    const int r = list_->currentIndex().row();
    return r >= 0 && r < shown_.size() ? shown_[r] : CompletionItem();
}

// ---------------------------------------------------------------- information
InfoPopup::InfoPopup(QWidget* owner) : QFrame(owner, Qt::ToolTip | Qt::FramelessWindowHint) {
    setObjectName("popup");
    setProperty("rounded", true);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(12, 9, 12, 9);
    text_ = new QLabel;
    text_->setWordWrap(true);
    text_->setTextFormat(Qt::RichText);
    text_->setOpenExternalLinks(true);
    v->addWidget(text_);
}

void InfoPopup::showMarkdown(const QString& md, const QPoint& g, bool above) {
    QTextDocument d;
    d.setDefaultFont(theme::font(theme::Type::Body));
    d.setMarkdown(md.size() > 4000 ? md.left(4000) + "\n\n…" : md);
    QString html = d.toHtml();
    html.replace("font-family:'monospace'", QString("font-family:'%1'").arg(theme::monoFamily()));
    showHtml(html, g, above);
}

void InfoPopup::showHtml(const QString& html, const QPoint& g, bool above) {
    text_->setText(html);
    QTextDocument d;
    d.setDefaultFont(text_->font());
    d.setHtml(html);
    const int w = qBound(120, int(d.idealWidth()) + 10, 520);
    text_->setFixedWidth(w);
    adjustSize();
    const QRect area = QGuiApplication::screenAt(g) ? QGuiApplication::screenAt(g)->availableGeometry() : QRect(g, QSize(2000, 2000));
    QPoint at(qBound(area.left(), g.x(), qMax(area.left(), area.right() - width())), above ? g.y() - height() - 6 : g.y() + 20);
    if (at.y() < area.top()) at.setY(g.y() + 24);
    if (at.y() + height() > area.bottom()) at.setY(g.y() - height() - 8);
    move(at);
    show();
    raise();
}
