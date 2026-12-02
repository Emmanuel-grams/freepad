#include "dataviews.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include "i18n.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace {
QWidget* bar(QWidget* parent, QHBoxLayout** h) {
    auto* w = new QWidget(parent);
    w->setFixedHeight(40);
    *h = new QHBoxLayout(w);
    (*h)->setContentsMargins(10, 4, 8, 4);
    (*h)->setSpacing(4);
    return w;
}
}  // namespace

// ---------------------------------------------------------------- CSV
namespace csv {
QChar separatorOf(const QString& text) {
    // the one that is there equally often in the first rows
    const QString head = text.left(20000);
    QChar best = ',';
    double score = -1e9;
    for (QChar c : {QChar(','), QChar(';'), QChar('\t'), QChar('|')}) {
        int least = 1 << 20, most = 0, n = 0, rows = 0;
        bool quoted = false, any = false;
        for (qsizetype i = 0; i <= head.size() && rows < 20; ++i) {
            const QChar x = i < head.size() ? head[i] : QChar('\n');
            if (x == '"') quoted = !quoted;
            if (x == '\n' && (!quoted || i == head.size())) {
                if (any && !(i == head.size() && text.size() > head.size())) {  // not a row that is cut off
                    least = qMin(least, n);
                    most = qMax(most, n);
                    ++rows;
                }
                n = 0;
                any = false;
                continue;
            }
            any = true;
            if (x == c && !quoted) ++n;
        }
        if (!rows || most == 0) continue;
        const double s = least * 10 - (most - least) + (c == '\t' ? 2 : 0);
        if (s > score) {
            score = s;
            best = c;
        }
    }
    return best;
}

bool number(const QString& raw, double* v) {
    QString s = raw.trimmed();
    if (s.isEmpty() || s.size() > 40) return false;
    static const QRegularExpression ok(R"(^[-+(]?\s*[$€£¥]?\s*[-+]?[\d.,'\s\x{00a0}\x{202f}]*\d[\d.,'\s\x{00a0}\x{202f}]*(?:[eE][-+]?\d+)?\s*[%$€£¥]?\)?$)");
    if (!ok.match(s).hasMatch()) return false;
    const bool minus = s.startsWith('(') && s.endsWith(')');
    static const QRegularExpression junk(R"([()$€£¥%'\s\x{00a0}\x{202f}])");
    s.remove(junk);
    const qsizetype dot = s.lastIndexOf('.'), comma = s.lastIndexOf(',');
    if (dot >= 0 && comma >= 0) s = dot > comma ? s.remove(',') : s.remove('.').replace(',', '.');
    else if (comma >= 0) {
        if (s.count(',') > 1 || (s.size() - comma == 4 && comma > 0 && comma < 4 + (s[0] == '-'))) s.remove(',');  // thousands
        else s.replace(',', '.');
    }
    bool fine = false;
    const double d = s.toDouble(&fine);
    if (fine) *v = minus ? -d : d;
    return fine;
}

Table read(const QString& text, int most) {
    Table t;
    t.separator = separatorOf(text);
    const qsizetype n = text.size();
    qsizetype i = 0;
    QVector<Cell> row;
    while (i <= n) {
        Cell c;
        c.from = int(i);
        if (i < n && text[i] == '"') {
            ++i;
            while (i < n) {
                if (text[i] == '"') {
                    if (i + 1 < n && text[i + 1] == '"') {
                        c.value += '"';
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                c.value += text[i++];
            }
            while (i < n && text[i] != t.separator && text[i] != '\n') c.value += text[i++];  // not as it should be
        } else {
            const qsizetype from = i;
            while (i < n && text[i] != t.separator && text[i] != '\n') ++i;
            c.value = text.mid(from, i - from);
        }
        c.length = int(i) - c.from;
        row << c;
        if (i < n && text[i] == t.separator) {
            ++i;
            continue;
        }
        const bool last = i >= n;
        if (!(last && row.size() == 1 && row[0].length == 0)) {
            t.columns = qMax(t.columns, int(row.size()));
            t.rows << row;
        }
        row.clear();
        ++i;
        if (last) break;
        if (t.rows.size() >= most) {
            t.cut = i < n;
            break;
        }
    }
    // a first row of words above something else is the names of the columns
    if (t.rows.size() > 1) {
        bool words = true, differs = false;
        QSet<QString> seen;
        double x;
        for (auto& c : std::as_const(t.rows[0])) {
            if (c.value.trimmed().isEmpty() || number(c.value, &x) || seen.contains(c.value)) words = false;
            seen << c.value;
        }
        for (int k = 0; k < t.rows[1].size(); ++k) differs = differs || number(t.rows[1][k].value, &x);
        t.header = words && (differs || t.rows.size() > 2);
    }
    return t;
}

QString written(const QString& v, QChar separator) {
    if (!v.contains(separator) && !v.contains('"') && !v.contains('\n') && v == v.trimmed()) return v;
    return "\"" + QString(v).replace("\"", "\"\"") + "\"";
}
}  // namespace csv

void CsvModel::set(const csv::Table& t) {
    const bool same = t.columns == t_.columns && t.header == t_.header && t.rows.size() == t_.rows.size();
    if (same && !t_.rows.isEmpty()) {  // a cell was changed: the place one is at stays
        t_ = t;
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
        emit headerDataChanged(Qt::Horizontal, 0, columnCount() - 1);
        return;
    }
    beginResetModel();
    t_ = t;
    endResetModel();
}

void CsvModel::setHeader(bool on) {
    if (on == t_.header || t_.rows.isEmpty()) return;
    beginResetModel();
    t_.header = on;
    endResetModel();
}

int CsvModel::rowCount(const QModelIndex& p) const { return p.isValid() ? 0 : qMax(0, int(t_.rows.size()) - (t_.header ? 1 : 0)); }
int CsvModel::columnCount(const QModelIndex& p) const { return p.isValid() ? 0 : t_.columns; }

QVariant CsvModel::data(const QModelIndex& i, int role) const {
    const auto& row = t_.rows[lineOf(i.row())];
    const QString v = i.column() < row.size() ? row[i.column()].value : QString();
    if (role == Qt::DisplayRole) return v.size() > 300 ? v.left(300) + "…" : v;
    if (role == Qt::EditRole) return v;
    if (role == Qt::TextAlignmentRole) {
        double x;
        return QVariant::fromValue(Qt::Alignment((csv::number(v, &x) ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter));
    }
    if (role == Qt::ToolTipRole && v.size() > 60) return v.left(2000);
    return {};
}

QVariant CsvModel::headerData(int s, Qt::Orientation o, int role) const {
    if (role == Qt::DisplayRole) {
        if (o == Qt::Vertical) return lineOf(s) + 1;
        if (t_.header && s < t_.rows[0].size()) return t_.rows[0][s].value;
        QString n;
        for (int k = s; k >= 0; k = k / 26 - 1) n.prepend(QChar('A' + k % 26));
        return n;
    }
    return {};
}

Qt::ItemFlags CsvModel::flags(const QModelIndex& i) const { return i.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable : Qt::NoItemFlags; }

bool CsvModel::setData(const QModelIndex& i, const QVariant& v, int role) {
    if (role != Qt::EditRole || v.toString() == i.data(Qt::EditRole).toString()) return false;
    const auto& row = t_.rows[lineOf(i.row())];
    const QString s = csv::written(v.toString(), t_.separator);
    if (i.column() < row.size()) emit replace(row[i.column()].from, row[i.column()].length, s);
    else emit replace(row.last().from + row.last().length, 0, QString(i.column() - row.size() + 1, t_.separator) + s);  // a short row gets longer
    return true;
}

class CsvSort : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;
    QString want;
    void filter(const QString& s) {
        beginFilterChange();
        want = s;
        endFilterChange();
    }

protected:
    bool filterAcceptsRow(int r, const QModelIndex&) const override {
        if (want.isEmpty()) return true;
        auto* m = static_cast<CsvModel*>(sourceModel());
        for (auto& c : m->table().rows[m->lineOf(r)])
            if (c.value.contains(want, Qt::CaseInsensitive)) return true;
        return false;
    }
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override {
        const QString x = a.data(Qt::EditRole).toString(), y = b.data(Qt::EditRole).toString();
        double p, q;
        const bool n = csv::number(x, &p), m = csv::number(y, &q);
        if (n && m) return p < q;
        if (n != m) return n;
        return QString::localeAwareCompare(x, y) < 0;
    }
};

CsvView::CsvView(QWidget* parent) : DataView(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    QHBoxLayout* h;
    v->addWidget(bar(this, &h));
    field_ = new SearchField("Only rows with…");
    field_->setMaximumWidth(260);
    h->addWidget(field_, 1);
    h->addStretch(1);
    auto button = [&](const QString& icon, const QString& tip, auto f) {
        auto* b = theme::iconButton(icon, tip, 14);
        connect(b, &QToolButton::clicked, this, f);
        h->addWidget(b);
        return b;
    };
    button("add", "Add a row", [this] { addRow(); });
    button("minus", "Delete the selected rows", [this] { removeRows(); });
    button("fit", "Fit the columns", [this] { table_->resizeColumnsToContents(); });
    button("tools", "The first row names the columns", [this] { model_->setHeader(!model_->table().header); });
    table_ = new QTableView;
    table_->setFrameShape(QFrame::NoFrame);
    table_->setAccessibleName(tx("Table"));
    table_->setAlternatingRowColors(true);
    table_->setWordWrap(false);
    table_->setSortingEnabled(true);
    table_->horizontalHeader()->setSortIndicatorClearable(true);
    table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    table_->horizontalHeader()->setHighlightSections(false);
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table_->verticalHeader()->setDefaultSectionSize(26);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    model_ = new CsvModel(this);
    sort_ = new CsvSort(this);
    sort_->setSourceModel(model_);
    table_->setModel(sort_);
    v->addWidget(table_, 1);
    info_ = theme::label({}, theme::Type::Caption, "dim");
    info_->setContentsMargins(12, 4, 12, 6);
    v->addWidget(info_);
    connect(model_, &CsvModel::replace, this, &DataView::replace);
    connect(field_, &QLineEdit::textChanged, this, [this](const QString& s) {
        sort_->filter(s.trimmed());
        updateSummary();
    });
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &CsvView::updateSummary);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& i) {
        const QModelIndex s = sort_->mapToSource(i);
        if (!s.isValid() || !table_->hasFocus()) return;
        const auto& row = model_->table().rows[model_->lineOf(s.row())];
        if (s.column() < row.size()) emit showPlace(row[s.column()].from, row[s.column()].length);
    });
    connect(table_, &QTableView::customContextMenuRequested, this, [this](const QPoint& p) {
        QMenu m(this);
        m.addAction(theme::icon("copy"), tx("Copy"), this, [this] {
            QMap<int, QMap<int, QString>> cells;
            for (auto& i : table_->selectionModel()->selectedIndexes()) cells[i.row()][i.column()] = i.data(Qt::EditRole).toString();
            QStringList lines;
            for (auto& r : std::as_const(cells)) lines << QStringList(r.values()).join('\t');
            QGuiApplication::clipboard()->setText(lines.join('\n'));
        });
        m.addAction(tx("Add a row"), this, &CsvView::addRow);
        m.addAction(tx("Delete the selected rows"), this, &CsvView::removeRows);
        m.exec(table_->viewport()->mapToGlobal(p));
    });
}

void CsvView::focusSearch() { field_->setFocus(); }

void CsvView::setText(const QString& text) {
    if (text == text_ && !first_) return;
    text_ = text;
    csv::Table t = csv::read(text);
    if (!first_ && model_->table().columns) t.header = t.rows.size() > 1 && model_->table().header;
    model_->set(t);
    if (first_) {
        first_ = false;
        table_->resizeColumnsToContents();
        for (int c = 0; c < model_->columnCount(); ++c)
            if (table_->columnWidth(c) > 320) table_->setColumnWidth(c, 320);
    }
    updateSummary();
}

QString CsvView::summary() const {
    const auto sel = table_->selectionModel()->selectedIndexes();
    if (sel.size() > 1) {
        double sum = 0, lo = 0, hi = 0, x;
        int n = 0;
        for (auto& i : sel)
            if (csv::number(i.data(Qt::EditRole).toString(), &x)) {
                lo = n ? qMin(lo, x) : x;
                hi = n ? qMax(hi, x) : x;
                sum += x;
                ++n;
            }
        const QLocale l;
        auto num = [&](double d) { return l.toString(d, 'g', 10); };
        if (n) return tx("%1 cells  ·  sum %2  ·  average %3  ·  from %4 to %5").arg(sel.size()).arg(num(sum), num(sum / n), num(lo), num(hi));
        return tx("%1 cells").arg(sel.size());
    }
    const int all = model_->rowCount(), shown = sort_->rowCount();
    QString s = shown == all ? tx("%L1 rows, %L2 columns").arg(all).arg(model_->columnCount()) : tx("%L1 of %L2 rows").arg(shown).arg(all);
    if (model_->table().cut) s += "  ·  " + tx("only the first ones are shown");
    return s;
}

void CsvView::updateSummary() { info_->setText(summary()); }

void CsvView::addRow() {
    const auto& t = model_->table();
    const QString empty(qMax(0, t.columns - 1), t.separator);
    // below the one that is selected, or at the end
    const QModelIndex cur = sort_->mapToSource(table_->currentIndex());
    if (cur.isValid()) {
        const auto& row = t.rows[model_->lineOf(cur.row())];
        emit replace(row.last().from + row.last().length, 0, "\n" + empty);
    } else {
        const bool nl = text_.isEmpty() || text_.endsWith('\n');
        emit replace(int(text_.size()), 0, (nl ? QString() : QStringLiteral("\n")) + empty + (nl ? "\n" : ""));
    }
}

void CsvView::removeRows() {
    QList<int> lines;
    for (auto& i : table_->selectionModel()->selectedIndexes()) {
        const int l = model_->lineOf(sort_->mapToSource(i).row());
        if (!lines.contains(l)) lines << l;
    }
    std::sort(lines.begin(), lines.end(), std::greater<>());
    const csv::Table t = model_->table();
    for (int l : std::as_const(lines)) {  // the last one first: the others stay where they are
        const int from = t.rows[l].first().from, end = t.rows[l].last().from + t.rows[l].last().length;
        if (end < text_.size()) emit replace(from, end - from + 1, {});
        else emit replace(qMax(0, from - 1), end - qMax(0, from - 1), {});
    }
}

// ---------------------------------------------------------------- JSON
namespace jsontree {
namespace {
class Reader {
public:
    Reader(const QString& s, QVector<Node>* n) : s_(s), n_(n) {}
    QString err;
    int i = 0;

    bool value(int parent, const QString& key, int keyFrom, int keyLength, int depth) {
        space();
        if (depth > 500) return fail(QObject::tr("too deep"));
        if (i >= s_.size()) return fail("…");
        if (n_->size() > 1500000) return fail("…");
        const int me = int(n_->size());
        Node n;
        n.key = key;
        n.keyFrom = keyFrom;
        n.keyLength = keyLength;
        n.parent = parent;
        n.from = i;
        if (parent >= 0) {
            n.row = int((*n_)[parent].children.size());
            (*n_)[parent].children << me;
        }
        const QChar c = s_[i];
        if (c == '{' || c == '[') {
            const bool obj = c == '{';
            n.type = obj ? Node::Object : Node::Array;
            n_->append(n);
            ++i;
            for (;;) {
                space();
                if (i >= s_.size()) return fail(QString(obj ? "}" : "]"));
                if (s_[i] == (obj ? '}' : ']')) break;
                QString k;
                int kf = -1, kl = 0;
                if (obj) {
                    kf = i;
                    if (s_[i] == '"' || s_[i] == '\'') {
                        if (!string(&k)) return false;
                    } else {  // JSON5
                        while (i < s_.size() && (s_[i].isLetterOrNumber() || s_[i] == '_' || s_[i] == '$')) k += s_[i++];
                        if (k.isEmpty()) return fail("\"");
                    }
                    kl = i - kf;
                    space();
                    if (i >= s_.size() || s_[i] != ':') return fail(":");
                    ++i;
                }
                if (!value(me, k, kf, kl, depth + 1)) return false;
                space();
                if (i < s_.size() && s_[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < s_.size() && s_[i] != (obj ? '}' : ']')) return fail(",");
            }
            ++i;
            (*n_)[me].length = i - n.from;
            return true;
        }
        if (c == '"' || c == '\'') {
            n.type = Node::String;
            if (!string(&n.value)) return false;
        } else {
            static const QString stop = ",]}\n\r\t /";
            while (i < s_.size() && !stop.contains(s_[i])) n.value += s_[i++];
            if (n.value.isEmpty()) return fail(QString(c));
            bool ok = false;
            n.value.toDouble(&ok);
            n.type = ok ? Node::Number : Node::Word;
            if (!ok && n.value != "true" && n.value != "false" && n.value != "null" && n.value != "NaN" && n.value != "Infinity" && n.value != "-Infinity" && !n.value.startsWith("0x")) {
                i = n.from;
                return fail(n.value.left(20));
            }
        }
        n.length = i - n.from;
        n_->append(n);
        return true;
    }
    void space() {
        while (i < s_.size()) {
            if (s_[i].isSpace() || s_[i] == QChar(0xFEFF)) ++i;
            else if (s_[i] == '/' && i + 1 < s_.size() && s_[i + 1] == '/') {
                while (i < s_.size() && s_[i] != '\n') ++i;
            } else if (s_[i] == '/' && i + 1 < s_.size() && s_[i + 1] == '*') {
                const qsizetype e = s_.indexOf("*/", i + 2);
                i = int(e < 0 ? s_.size() : e + 2);
            } else {
                return;
            }
        }
    }
    bool string(QString* out) {
        const QChar q = s_[i++];
        while (i < s_.size() && s_[i] != q) {
            if (s_[i] == '\n') return fail("\"");
            if (s_[i] == '\\' && i + 1 < s_.size()) {
                const QChar e = s_[++i];
                ++i;
                switch (e.unicode()) {
                case 'n': *out += '\n'; break;
                case 't': *out += '\t'; break;
                case 'r': *out += '\r'; break;
                case 'b': *out += '\b'; break;
                case 'f': *out += '\f'; break;
                case 'u':
                    *out += QChar(s_.mid(i, 4).toUShort(nullptr, 16));
                    i += 4;
                    break;
                default: *out += e;
                }
            } else {
                *out += s_[i++];
            }
        }
        if (i >= s_.size()) return fail("\"");
        ++i;
        return true;
    }
    bool fail(const QString& what) {
        if (err.isEmpty()) err = what;
        return false;
    }

private:
    const QString& s_;
    QVector<Node>* n_;
};
}  // namespace

QVector<Node> read(const QString& text, QString* err, int* at) {
    QVector<Node> n;
    Reader r(text, &n);
    bool ok = r.value(-1, {}, -1, 0, 0);
    if (ok) {
        r.space();
        if (r.i < text.size()) ok = r.fail(text.mid(r.i, 12));
    }
    if (!ok) {
        *err = r.err.isEmpty() ? QString("…") : r.err;
        *at = qMin(r.i, int(text.size()));
        return {};
    }
    return n;
}

QString pathOf(const QVector<Node>& n, int i) {
    QString s;
    static const QRegularExpression plain("^[A-Za-z_$][\\w$]*$");
    for (int k = i; k > 0; k = n[k].parent) {
        const Node& p = n[n[k].parent];
        if (p.type == Node::Array) s.prepend(QString("[%1]").arg(n[k].row));
        else if (plain.match(n[k].key).hasMatch()) s.prepend("." + n[k].key);
        else s.prepend("[\"" + n[k].key + "\"]");
    }
    return s.startsWith('.') ? s.mid(1) : s.isEmpty() ? QString("$") : s;
}

QString written(const QString& typed, Node::Type was) {
    const QString s = typed.trimmed();
    bool number = false;
    s.toDouble(&number);
    if (was != Node::String && (number || s == "true" || s == "false" || s == "null")) return s;
    QString o = "\"";
    for (QChar c : typed) {
        if (c == '"' || c == '\\') o += QString("\\") + c;
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else if (c == '\r') o += "\\r";
        else if (c.unicode() < 32) o += QString("\\u%1").arg(int(c.unicode()), 4, 16, QChar('0'));
        else o += c;
    }
    return o + "\"";
}
}  // namespace jsontree

using jsontree::Node;

void JsonModel::set(const QVector<Node>& n) {
    beginResetModel();
    n_ = n;
    endResetModel();
}

QModelIndex JsonModel::indexOf(int node, int column) const { return node < 0 ? QModelIndex() : createIndex(n_[node].row, column, quintptr(node)); }

QModelIndex JsonModel::index(int row, int column, const QModelIndex& p) const {
    if (n_.isEmpty() || column < 0 || column > 1) return {};
    if (!p.isValid()) return row == 0 ? createIndex(0, column, quintptr(0)) : QModelIndex();
    const auto& c = n_[at(p)].children;
    return row >= 0 && row < c.size() ? createIndex(row, column, quintptr(c[row])) : QModelIndex();
}

QModelIndex JsonModel::parent(const QModelIndex& i) const {
    const int k = at(i);
    return k <= 0 || k >= n_.size() ? QModelIndex() : indexOf(n_[k].parent);
}

int JsonModel::rowCount(const QModelIndex& p) const {
    if (n_.isEmpty()) return 0;
    if (!p.isValid()) return 1;
    return p.column() ? 0 : int(n_[at(p)].children.size());
}

QVariant JsonModel::data(const QModelIndex& i, int role) const {
    const Node& n = n_[at(i)];
    const bool box = n.type == Node::Object || n.type == Node::Array;
    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        if (i.column() == 0) return n.parent < 0 ? tx("Everything") : n_[n.parent].type == Node::Array ? QString("[%1]").arg(n.row) : n.key;
        if (box) return n.type == Node::Array ? tx(n.children.size() == 1 ? "%1 entry" : "%1 entries").arg(n.children.size()) : tx(n.children.size() == 1 ? "%1 key" : "%1 keys").arg(n.children.size());
        return role == Qt::DisplayRole && n.value.size() > 300 ? n.value.left(300) + "…" : n.value;
    }
    if (role == Qt::ForegroundRole) {
        if (i.column() == 0) return QVariant(n.parent >= 0 && n_[n.parent].type == Node::Array ? t().text3 : t().text);
        if (box) return QVariant(t().text3);
        return QVariant(n.type == Node::String ? t().good : n.type == Node::Number ? t().info : t().accentText);
    }
    if (role == Qt::ToolTipRole) return jsontree::pathOf(n_, at(i));
    return {};
}

QVariant JsonModel::headerData(int s, Qt::Orientation o, int role) const {
    if (o == Qt::Horizontal && role == Qt::DisplayRole) return s ? tx("Value") : tx("Key");
    return {};
}

Qt::ItemFlags JsonModel::flags(const QModelIndex& i) const {
    if (!i.isValid()) return Qt::NoItemFlags;
    const Node& n = n_[at(i)];
    const bool box = n.type == Node::Object || n.type == Node::Array;
    const bool edits = i.column() == 1 ? !box : n.keyFrom >= 0;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | (edits ? Qt::ItemIsEditable : Qt::NoItemFlags);
}

bool JsonModel::setData(const QModelIndex& i, const QVariant& v, int role) {
    if (role != Qt::EditRole || v.toString() == i.data(Qt::EditRole).toString()) return false;
    const Node& n = n_[at(i)];
    if (i.column() == 0) emit replace(n.keyFrom, n.keyLength, jsontree::written(v.toString(), Node::String));
    else emit replace(n.from, n.length, jsontree::written(v.toString(), n.type));
    return true;
}

namespace {
// its arrows and its colours
class JsonTree : public QTreeView {
public:
    using QTreeView::QTreeView;

protected:
    void drawBranches(QPainter* p, const QRect& r, const QModelIndex& i) const override {
        if (!model()->hasChildren(i)) return;
        theme::paintIcon(p, QRectF(r.right() - 12, r.center().y() - 3.5, 8, 8), isExpanded(i) ? "down" : "right", t().text3);
    }
};

class JsonRow : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override { return QSize(QStyledItemDelegate::sizeHint(o, i).width() + 8, 26); }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (o.state & (QStyle::State_Selected | QStyle::State_MouseOver)) {
            p->setPen(Qt::NoPen);
            p->setBrush(o.state & QStyle::State_Selected ? t().accentSoft : t().hover);
            p->drawRoundedRect(o.rect.adjusted(0, 1, -2, -1), 5, 5);
        }
        p->setFont(o.font);
        p->setPen(i.data(Qt::ForegroundRole).value<QColor>());
        QString s = i.data().toString();
        s.replace('\n', QChar(0x21B5));
        p->drawText(o.rect.adjusted(5, 0, -5, 0), Qt::AlignVCenter | Qt::AlignLeft, p->fontMetrics().elidedText(s, Qt::ElideRight, o.rect.width() - 10));
        p->restore();
    }
};
}  // namespace

JsonView::JsonView(QWidget* parent) : DataView(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    QHBoxLayout* h;
    v->addWidget(bar(this, &h));
    field_ = new SearchField("Find a key or a value");
    field_->setMaximumWidth(260);
    h->addWidget(field_, 1);
    h->addStretch(1);
    auto button = [&](const QString& icon, const QString& tip, auto f) {
        auto* b = theme::iconButton(icon, tip, 13);
        connect(b, &QToolButton::clicked, this, f);
        h->addWidget(b);
    };
    button("up", "Previous", [this] { find(true); });
    button("down", "Next", [this] { find(false); });
    button("add", "Open everything", [this] {
        if (model_->nodes().size() < 20000) tree_->expandAll();
        else tree_->expandToDepth(2);
    });
    button("minus", "Close everything", [this] {
        tree_->collapseAll();
        tree_->expand(model_->index(0, 0, {}));
    });
    tree_ = new JsonTree;
    tree_->setItemDelegate(new JsonRow(tree_));
    tree_->setMouseTracking(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setAccessibleName(tx("Tree"));
    tree_->setUniformRowHeights(true);
    tree_->setIndentation(16);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    model_ = new JsonModel(this);
    tree_->setModel(model_);
    tree_->header()->setDefaultSectionSize(200);
    tree_->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    v->addWidget(tree_, 1);
    info_ = theme::label({}, theme::Type::Caption, "dim");
    info_->setContentsMargins(12, 4, 12, 6);
    info_->setWordWrap(true);
    v->addWidget(info_);
    connect(model_, &JsonModel::replace, this, &DataView::replace);
    connect(field_, &QLineEdit::returnPressed, this, [this] { find(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier); });
    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& i) {
        if (!i.isValid()) return;
        const Node& n = model_->nodes()[model_->at(i)];
        info_->setText(jsontree::pathOf(model_->nodes(), model_->at(i)));
        if (tree_->hasFocus()) emit showPlace(n.keyFrom >= 0 ? n.keyFrom : n.from, n.keyFrom >= 0 ? n.keyLength : qMin(n.length, 1));
    });
    connect(tree_, &QTreeView::customContextMenuRequested, this, [this](const QPoint& p) {
        const int k = model_->at(tree_->indexAt(p));
        if (k < 0) return;
        const Node n = model_->nodes()[k];
        const QString path = jsontree::pathOf(model_->nodes(), k), raw = text_.mid(n.from, n.length);
        QMenu m(this);
        const bool box = n.type == Node::Object || n.type == Node::Array;
        m.addAction(theme::icon("copy"), tx("Copy the value"), this, [=] { QGuiApplication::clipboard()->setText(box ? raw : n.value); });
        m.addAction(tx("Copy the path"), this, [=] { QGuiApplication::clipboard()->setText(path); });
        m.exec(tree_->viewport()->mapToGlobal(p));
    });
}

void JsonView::focusSearch() { field_->setFocus(); }

void JsonView::setText(const QString& text) {
    if (text == text_ && !first_) return;
    text_ = text;
    // what is open stays open
    QSet<QString> open;
    QString current;
    if (!model_->nodes().isEmpty() && model_->nodes().size() < 60000) {
        for (int k = 0; k < model_->nodes().size(); ++k)
            if (!model_->nodes()[k].children.isEmpty() && tree_->isExpanded(model_->indexOf(k))) open << jsontree::pathOf(model_->nodes(), k);
        if (tree_->currentIndex().isValid()) current = jsontree::pathOf(model_->nodes(), model_->at(tree_->currentIndex()));
    }
    QString err;
    int at = 0;
    const auto n = jsontree::read(text, &err, &at);
    if (!err.isEmpty()) {
        const int line = int(text.left(at).count('\n')) + 1;
        info_->setText(text.trimmed().isEmpty() ? QString() : tx("Line %1 isn't valid JSON (at “%2”).").arg(line).arg(err));
        if (!first_) return;  // while it is being written, the last tree stays
    }
    const int scroll = tree_->verticalScrollBar()->value();
    model_->set(n);
    if (n.isEmpty()) return;
    if (first_ || open.isEmpty()) {
        tree_->expandToDepth(n.size() < 200 ? 3 : 0);
    } else {
        for (int k = 0; k < n.size(); ++k)
            if (!n[k].children.isEmpty() && open.contains(jsontree::pathOf(n, k))) tree_->expand(model_->indexOf(k));
        for (int k = 0; k < n.size() && !current.isEmpty(); ++k)
            if (jsontree::pathOf(n, k) == current) {
                tree_->selectionModel()->setCurrentIndex(model_->indexOf(k), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                break;
            }
        tree_->verticalScrollBar()->setValue(scroll);
    }
    if (first_) info_->setText(tx("Double-click a value to change it."));
    else if (current.isEmpty()) info_->clear();
    first_ = false;
}

bool JsonView::find(bool back) {
    const QString q = field_->text().trimmed();
    const auto& n = model_->nodes();
    if (q.isEmpty() || n.isEmpty()) return false;
    const int count = int(n.size()), from = qMax(0, model_->at(tree_->currentIndex()));
    for (int s = 1; s <= count; ++s) {
        const int k = ((from + (back ? -s : s)) % count + count) % count;
        if (!n[k].key.contains(q, Qt::CaseInsensitive) && !n[k].value.contains(q, Qt::CaseInsensitive)) continue;
        const QModelIndex i = model_->indexOf(k);
        tree_->selectionModel()->setCurrentIndex(i, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        tree_->scrollTo(i);
        const Node& x = n[k];
        emit showPlace(x.keyFrom >= 0 ? x.keyFrom : x.from, x.keyFrom >= 0 ? x.keyLength : x.length);
        return true;
    }
    info_->setText(tx("Nothing found"));
    return false;
}
