#include "panels.h"

#include "../motionfx.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QDirIterator>
#include <QFileIconProvider>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QVBoxLayout>

#include "../textio.h"
#include "../theme.h"
#include "../widgets.h"
#include "terminal.h"
#include "tools.h"

using theme::t;

namespace {
const QStringList SKIP_DIRS = {".git", "node_modules", "__pycache__", ".venv", "venv", "target", "bin", "obj", ".idea", ".vs", ".vscode", "dist", "build", ".next", ".cache", ".mypy_cache", ".gradle"};

QString native(const QString& p) { return QDir::toNativeSeparators(p); }

void setupTree(QTreeWidget* w) {
    w->setHeaderHidden(true);
    w->setRootIsDecorated(false);
    w->setIndentation(14);
    w->setFrameShape(QFrame::NoFrame);
    w->setUniformRowHeights(true);
    w->setFocusPolicy(Qt::StrongFocus);
    w->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    w->setTextElideMode(Qt::ElideRight);
    w->setContentsMargins(0, 0, 0, 0);
}

// Rows with a main text, a dim one behind it, a highlighted part and a badge at the right.
// UserRole+1: dim text, +2/+3: from/length of the highlight, +4: badge text, +5: badge colour name
class RichRow : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override { return QSize(QStyledItemDelegate::sizeHint(o, i).width(), 26); }
    bool editorEvent(QEvent* e, QAbstractItemModel* m, const QStyleOptionViewItem& o, const QModelIndex& i) override {
        if (!i.data(Qt::CheckStateRole).isValid()) return QStyledItemDelegate::editorEvent(e, m, o, i);
        if (e->type() != QEvent::MouseButtonRelease) return false;
        auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() != Qt::LeftButton || me->position().x() > o.rect.left() + 26) return false;
        return m->setData(i, i.data(Qt::CheckStateRole).toInt() == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
    }
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool sel = o.state & QStyle::State_Selected, hov = o.state & QStyle::State_MouseOver;
        const QRect full(4, o.rect.top(), o.widget ? static_cast<const QAbstractScrollArea*>(o.widget)->viewport()->width() - 8 : o.rect.width(), o.rect.height());
        if (sel || hov) {
            p->setPen(Qt::NoPen);
            p->setBrush(sel ? t().accentSoft : t().hover);
            p->drawRoundedRect(full.adjusted(0, 0, 0, -1), 5, 5);
        }
        int x = o.rect.left() + 6;
        const QVariant check = i.data(Qt::CheckStateRole);
        if (check.isValid()) {
            const QRectF b(x, o.rect.center().y() - 6.5, 14, 14);
            const bool on = check.toInt() == Qt::Checked;
            p->setPen(QPen(on ? t().accent : t().text3, 1.2));
            p->setBrush(on ? QBrush(t().accent) : QBrush(Qt::NoBrush));
            p->drawRoundedRect(b, 4, 4);
            if (on) theme::paintIcon(p, b.adjusted(2, 2, -2, -2), "check", t().onAccent);
            x += 22;
        }
        const QIcon ic = qvariant_cast<QIcon>(i.data(Qt::DecorationRole));
        if (!ic.isNull()) {
            ic.paint(p, QRect(x, o.rect.center().y() - 7, 16, 16));
            x += 22;
        }
        int right = full.right() - 8;
        const QString badge = i.data(Qt::UserRole + 24).toString();
        if (!badge.isEmpty()) {
            p->setFont(theme::font(theme::Type::Caption));
            const int w = qMax(18, p->fontMetrics().horizontalAdvance(badge) + 10);
            const QString cn = i.data(Qt::UserRole + 25).toString();
            const QColor c = cn == "bad" ? t().bad : cn == "warn" ? t().warn : cn == "good" ? t().good : cn == "info" ? t().info : t().text2;
            QColor bg = c;
            bg.setAlpha(30);
            const QRect b(right - w, o.rect.center().y() - 8, w, 17);
            p->setPen(Qt::NoPen);
            p->setBrush(bg);
            p->drawRoundedRect(b, 8, 8);
            p->setPen(c);
            p->drawText(b, Qt::AlignCenter, badge);
            right -= w + 6;
        }
        const bool mono = i.data(Qt::UserRole + 26).toBool();
        QFont f = mono ? QFont(theme::monoFamily()) : theme::font(theme::Type::Body);
        f.setPixelSize(mono ? 12 : 13);
        p->setFont(f);
        const QFontMetrics fm(f);
        const QString s = i.data(Qt::DisplayRole).toString();
        const int from = i.data(Qt::UserRole + 22).toInt(), len = i.data(Qt::UserRole + 23).toInt();
        const QString shown = fm.elidedText(s, Qt::ElideRight, right - x);
        if (len > 0 && from + len <= shown.size()) {
            const int a = x + fm.horizontalAdvance(shown.left(from)), w = fm.horizontalAdvance(shown.mid(from, len));
            p->setPen(Qt::NoPen);
            p->setBrush(t().accentSoft);
            p->drawRoundedRect(QRect(a - 1, o.rect.top() + 4, w + 2, o.rect.height() - 8), 3, 3);
        }
        const QVariant fg = i.data(Qt::ForegroundRole);
        p->setPen(fg.isValid() ? qvariant_cast<QBrush>(fg).color() : t().text);
        p->drawText(QRect(x, o.rect.top(), right - x, o.rect.height()), Qt::AlignVCenter, shown);
        const QString dim = i.data(Qt::UserRole + 21).toString();
        const int used = x + fm.horizontalAdvance(shown) + 8;
        if (!dim.isEmpty() && right - used > 24) {
            QFont df = theme::font(theme::Type::Caption);
            if (mono) {  // a value
                df = f;
                df.setPixelSize(12);
            }
            p->setFont(df);
            p->setPen(mono ? t().text2 : t().text3);
            p->drawText(QRect(used, o.rect.top(), right - used, o.rect.height()), Qt::AlignVCenter, p->fontMetrics().elidedText(dim, Qt::ElideMiddle, right - used));
        }
        p->restore();
    }
};

QWidget* padded(QWidget* w, int l, int tp, int r, int b) {
    auto* x = new QWidget;
    auto* v = new QVBoxLayout(x);
    v->setContentsMargins(l, tp, r, b);
    v->addWidget(w);
    return x;
}
}  // namespace

void useRichRows(QTreeWidget* tree) { tree->setItemDelegate(new RichRow(tree)); }

// ---------------------------------------------------------------- explorer
void FileTree::drawBranches(QPainter* p, const QRect& r, const QModelIndex& i) const {
    if (!model()->hasChildren(i)) return;
    theme::paintIcon(p, QRectF(r.right() - 11, r.center().y() - 4, 9, 9), isExpanded(i) ? "down" : "right", t().text2);
}

FileModel::FileModel(Git* git, QObject* parent) : QFileSystemModel(parent), git_(git) {
    setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
}

QVariant FileModel::data(const QModelIndex& i, int role) const {
    if (role == Qt::DecorationRole && i.column() == 0) {
        const bool dir = hasChildren(i) || isDir(i);
        return theme::fileIcon(fileName(i), dir, dir && open.contains(filePath(i)));
    }
    if (role == Qt::ForegroundRole) {
        const char s = git_->statusOf(filePath(i));
        if (s == 'U' || s == 'A') return QBrush(t().good);
        if (s == 'M' || s == 'R') return QBrush(t().warn);
        if (s == 'D' || s == '!') return QBrush(t().bad);
        if (fileName(i).startsWith('.') || SKIP_DIRS.contains(fileName(i))) return QBrush(t().text3);
        return {};
    }
    if (role == Qt::UserRole + 24 && i.isValid()) {
        const char s = git_->statusOf(filePath(i));
        return s ? QString(QChar(s)) : QVariant();
    }
    if (role == Qt::UserRole + 25) {
        const char s = git_->statusOf(filePath(i));
        return s == 'U' || s == 'A' ? "good" : s == 'D' || s == '!' ? "bad" : "warn";
    }
    if (role == Qt::ToolTipRole) return native(filePath(i));
    return QFileSystemModel::data(i, role);
}

Explorer::Explorer(Git* git, QWidget* parent) : QWidget(parent), git_(git) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* nf = theme::iconButton("add", "New file", 13);
    auto* nd = theme::iconButton("folder_new", "New folder", 14);
    auto* rf = theme::iconButton("refresh", "Refresh", 13);
    auto* op = theme::iconButton("folder_open", "Open another folder", 14);
    v->addWidget(panelHeader("Files", {nf, nd, rf, op}, &title_));
    stack_ = new QStackedWidget;
    auto* empty = new EmptyState("folder", "No folder open", "Open a folder to see its files here, search through them and run your project.", "Open folder…");
    connect(empty, &EmptyState::clicked, this, &Explorer::openFolderRequested);
    stack_->addWidget(empty);
    v->addWidget(stack_, 1);
    connect(git_, &Git::changed, this, [this] {
        if (tree_) tree_->viewport()->update();
    });
    connect(nf, &QToolButton::clicked, this, [this] {
        if (folder_.isEmpty()) emit openFolderRequested();
        else create(dirFor(tree_->currentIndex()), false);
    });
    connect(nd, &QToolButton::clicked, this, [this] {
        if (folder_.isEmpty()) emit openFolderRequested();
        else create(dirFor(tree_->currentIndex()), true);
    });
    connect(rf, &QToolButton::clicked, this, [this] { git_->refresh(); });
    connect(op, &QToolButton::clicked, this, &Explorer::openFolderRequested);
}

// Only when there is a folder to show: Windows takes its time to start reporting about files.
void Explorer::makeTree() {
    if (tree_) return;
    model_ = new FileModel(git_, this);
    tree_ = new FileTree;
    tree_->setModel(model_);
    tree_->setItemDelegate(new RichRow(tree_));
    tree_->setHeaderHidden(true);
    for (int c = 1; c < 4; ++c) tree_->hideColumn(c);
    tree_->setIndentation(14);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setAnimated(false);
    tree_->setUniformRowHeights(true);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree_->setDragEnabled(true);
    tree_->setExpandsOnDoubleClick(false);
    stack_->addWidget(tree_);
    connect(tree_, &QTreeView::clicked, this, [this](const QModelIndex& i) {
        if (model_->isDir(i)) tree_->setExpanded(i, !tree_->isExpanded(i));
        else emit openFile(model_->filePath(i), true);
    });
    connect(tree_, &QTreeView::activated, this, [this](const QModelIndex& i) {
        if (!model_->isDir(i)) emit openFile(model_->filePath(i), false);
    });
    connect(tree_, &QTreeView::expanded, this, [this](const QModelIndex& i) { model_->open.insert(model_->filePath(i)); });
    connect(tree_, &QTreeView::collapsed, this, [this](const QModelIndex& i) { model_->open.remove(model_->filePath(i)); });
    connect(tree_, &QWidget::customContextMenuRequested, this, &Explorer::menu);
    auto key = [this](const QKeySequence& k, auto f) { connect(new QShortcut(k, tree_, nullptr, nullptr, Qt::WidgetShortcut), &QShortcut::activated, this, f); };
    key(Qt::Key_F2, [this] { renameAt(tree_->currentIndex()); });
    key(Qt::Key_Delete, [this] { remove(tree_->currentIndex()); });
}

void Explorer::setFolder(const QString& dir) {
    folder_ = dir;
    if (model_) model_->open.clear();
    if (dir.isEmpty()) {
        stack_->setCurrentIndex(0);
        title_->setText("Files");
        return;
    }
    makeTree();
    model_->setRootPath(dir);
    tree_->setRootIndex(model_->index(dir));
    stack_->setCurrentIndex(1);
    title_->setText(QFileInfo(dir).fileName().isEmpty() ? native(dir) : QFileInfo(dir).fileName());
    title_->setToolTip(native(dir));
}

void Explorer::reveal(const QString& path) {
    if (folder_.isEmpty()) return;
    const QModelIndex i = model_->index(path);
    if (!i.isValid() || i == tree_->currentIndex()) return;
    tree_->setCurrentIndex(i);
    tree_->scrollTo(i);
}

QString Explorer::dirFor(const QModelIndex& i) const {
    if (!i.isValid()) return folder_;
    return model_->isDir(i) ? model_->filePath(i) : QFileInfo(model_->filePath(i)).absolutePath();
}

void Explorer::create(const QString& dir, bool folder) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, folder ? "New folder" : "New file", "Name:", QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    const QString p = dir + "/" + name;
    if (QFileInfo::exists(p)) return emit message("There is already something with that name.");
    if (folder ? !QDir().mkpath(p) : !(QDir().mkpath(QFileInfo(p).absolutePath()) && QFile(p).open(QIODevice::WriteOnly))) return emit message("That couldn't be created.");
    git_->refresh();
    if (!folder) emit openFile(p, false);
}

void Explorer::renameAt(const QModelIndex& i) {
    if (!i.isValid()) return;
    const QString old = model_->filePath(i);
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Rename", "New name:", QLineEdit::Normal, model_->fileName(i), &ok).trimmed();
    if (!ok || name.isEmpty() || name == model_->fileName(i)) return;
    const QString to = QFileInfo(old).absolutePath() + "/" + name;
    if (QFileInfo::exists(to) && to.compare(old, Qt::CaseInsensitive) != 0) return emit message("There is already something with that name.");
    if (!QDir().rename(old, to)) return emit message("That couldn't be renamed.");
    git_->refresh();
    emit renamed(old, to);
}

void Explorer::remove(const QModelIndex& i) {
    if (!i.isValid()) return;
    const QString p = model_->filePath(i);
    if (QMessageBox::question(this, "Freepad", QString("Move %1 to the recycle bin?").arg(model_->fileName(i))) != QMessageBox::Yes) return;
    if (!QFile::moveToTrash(p)) emit message("That couldn't be moved to the recycle bin.");
    git_->refresh();
}

void Explorer::menu(const QPoint& at) {
    const QModelIndex i = tree_->indexAt(at);
    const QString dir = dirFor(i);
    QMenu m(this);
    if (i.isValid() && !model_->isDir(i)) m.addAction("Open", this, [this, i] { emit openFile(model_->filePath(i), false); });
    m.addAction("New file…", this, [this, dir] { create(dir, false); });
    m.addAction("New folder…", this, [this, dir] { create(dir, true); });
    m.addSeparator();
    if (i.isValid()) {
        m.addAction("Rename…", this, [this, i] { renameAt(i); });
        m.addAction("Delete…", this, [this, i] { remove(i); });
        m.addSeparator();
        m.addAction("Copy path", this, [this, i] { QApplication::clipboard()->setText(native(model_->filePath(i))); });
    }
    m.addAction("Show in Explorer", this, [this, i, dir] {
        if (i.isValid()) QProcess::startDetached("explorer.exe", {"/select,", native(model_->filePath(i))});
        else QProcess::startDetached("explorer.exe", {native(dir)});
    });
    m.addAction("Open in terminal", this, [this, dir] { emit terminalRequested(dir); });
    m.exec(tree_->viewport()->mapToGlobal(at));
}

QStringList Explorer::allFiles(int max) const {
    QStringList out;
    if (folder_.isEmpty()) return out;
    QStringList dirs{folder_};
    while (!dirs.isEmpty() && out.size() < max) {
        const QString d = dirs.takeFirst();
        for (const QFileInfo& f : QDir(d).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
            if (f.isDir()) {
                if (!SKIP_DIRS.contains(f.fileName()) && !f.isSymLink()) dirs << f.filePath();
            } else {
                out << f.filePath();
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- search
QRegularExpression SearchOptions::pattern() const {
    QString p = regex ? text : QRegularExpression::escape(text);
    if (word) p = "\\b(?:" + p + ")\\b";
    QRegularExpression::PatternOptions o = QRegularExpression::UseUnicodePropertiesOption;
    if (!matchCase) o |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(p, o);
}

SearchPanel::SearchPanel(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(panelHeader("Search", {}));
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(10, 0, 10, 8);
    bv->setSpacing(6);
    what_ = new SearchField("Search in all files");
    bv->addWidget(what_);
    auto* opts = new QHBoxLayout;
    opts->setSpacing(2);
    case_ = theme::iconButton("case", "Match case", 14, true);
    word_ = theme::iconButton("word", "Whole words only", 14, true);
    regex_ = theme::iconButton("regex", "Regular expression", 14, true);
    toggle_ = theme::iconButton("replace", "Replace", 14, true);
    info_ = theme::label({}, theme::Type::Caption, "hint");
    for (auto* b : {case_, word_, regex_, toggle_}) opts->addWidget(b);
    opts->addSpacing(6);
    opts->addWidget(info_, 1);
    bv->addLayout(opts);
    replaceRow_ = new QWidget;
    auto* rh = new QHBoxLayout(replaceRow_);
    rh->setContentsMargins(0, 0, 0, 0);
    with_ = new QLineEdit;
    with_->setPlaceholderText("Replace with");
    with_->setMinimumHeight(30);
    auto* all = new QPushButton("Replace all");
    rh->addWidget(with_, 1);
    rh->addWidget(all);
    replaceRow_->hide();
    bv->addWidget(replaceRow_);
    v->addWidget(box);
    stack_ = new QStackedWidget;
    empty_ = new EmptyState("search", "Search all files", "Type to look through every file in the open folder.");
    stack_->addWidget(empty_);
    tree_ = new QTreeWidget;
    setupTree(tree_);
    tree_->setItemDelegate(new RichRow(tree_));
    stack_->addWidget(tree_);
    v->addWidget(stack_, 1);
    timer_.setSingleShot(true);
    timer_.setInterval(280);
    connect(&timer_, &QTimer::timeout, this, &SearchPanel::start);
    connect(what_, &QLineEdit::textChanged, this, [this] { timer_.start(); });
    connect(what_, &QLineEdit::returnPressed, this, &SearchPanel::start);
    for (auto* b : {case_, word_, regex_}) connect(b, &QToolButton::toggled, this, &SearchPanel::start);
    connect(toggle_, &QToolButton::toggled, replaceRow_, &QWidget::setVisible);
    connect(all, &QPushButton::clicked, this, &SearchPanel::replaceAll);
    auto open = [this](QTreeWidgetItem* it) {
        if (!it->parent()) {
            it->setExpanded(!it->isExpanded());
            return;
        }
        Location l;
        l.path = it->parent()->data(0, Qt::UserRole).toString();
        const QList<QVariant> d = it->data(0, Qt::UserRole).toList();
        l.line = d.value(0).toInt();
        l.col = d.value(1).toInt();
        l.endLine = l.line;
        l.endCol = d.value(2).toInt();
        emit openLocation(l);
    };
    connect(tree_, &QTreeWidget::itemClicked, this, open);
    connect(tree_, &QTreeWidget::itemActivated, this, open);
}

SearchPanel::~SearchPanel() {
    if (cancel_) *cancel_ = true;
}

SearchOptions SearchPanel::options() const { return {what_->text(), case_->isChecked(), word_->isChecked(), regex_->isChecked()}; }

void SearchPanel::focusSearch(const QString& s) {
    if (!s.isEmpty()) what_->setText(s);
    what_->setFocus();
    what_->selectAll();
}

void SearchPanel::start() {
    timer_.stop();
    if (cancel_) *cancel_ = true;
    tree_->clear();
    groups_.clear();
    count_ = 0;
    plainList_ = false;
    info_->clear();
    const SearchOptions o = options();
    if (o.text.isEmpty()) {
        motion::setBusy(this, false);
        empty_->setText("Search all files", folder_.isEmpty() ? "Open a folder first; until then only open tabs are searched." : "Type to look through every file in the open folder.");
        stack_->setCurrentIndex(0);
        return;
    }
    const QRegularExpression re = o.pattern();
    if (!re.isValid()) {
        info_->setText("Not a valid expression");
        return;
    }
    stack_->setCurrentIndex(1);
    busy_ = true;
    motion::setBusy(this, true);
    info_->setText("Searching…");
    cancel_ = std::make_shared<std::atomic_bool>(false);
    const QHash<QString, QString> open = openFiles_ ? openFiles_() : QHash<QString, QString>();
    QPointer<SearchPanel> self(this);
    QThreadPool::globalInstance()->start([self, re, open, dir = folder_, cancel = cancel_] {
        int total = 0;
        QList<Location> batch;
        auto flush = [&] {
            if (batch.isEmpty()) return;
            QMetaObject::invokeMethod(qApp, [self, cancel, b = batch] {
                if (self && !*cancel) self->addResults(b);
            }, Qt::QueuedConnection);
            batch.clear();
        };
        auto scan = [&](const QString& path, const QString& text) {
            int line = 0;
            qsizetype i = 0;
            while (i <= text.size() && !*cancel && total < 5000) {
                qsizetype e = text.indexOf('\n', i);
                if (e < 0) e = text.size();
                const QString s = text.mid(i, qMin<qsizetype>(e - i, 2000));
                auto it = re.globalMatch(s);
                while (it.hasNext()) {
                    const auto m = it.next();
                    if (!m.capturedLength()) continue;
                    batch << Location{path, line, int(m.capturedStart()), line, int(m.capturedEnd()), s};
                    if (++total >= 5000) break;
                }
                ++line;
                i = e + 1;
            }
            if (batch.size() > 60) flush();
        };
        QSet<QString> done;
        for (auto it = open.begin(); it != open.end(); ++it) {
            scan(it.key(), it.value());
            done.insert(it.key().toLower());
        }
        QStringList dirs;
        if (!dir.isEmpty()) dirs << dir;
        while (!dirs.isEmpty() && !*cancel && total < 5000) {
            const QString d = dirs.takeFirst();
            for (const QFileInfo& f : QDir(d).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
                if (*cancel) return;
                if (f.isDir()) {
                    if (!SKIP_DIRS.contains(f.fileName()) && !f.isSymLink()) dirs << f.filePath();
                    continue;
                }
                if (f.size() > 2'000'000 || done.contains(f.filePath().toLower())) continue;
                QByteArray data;
                if (!textio::readFile(f.filePath(), &data, nullptr)) continue;
                if (data.left(4000).contains('\0')) continue;
                scan(f.filePath(), textio::decode(data).text);
            }
        }
        flush();
        QMetaObject::invokeMethod(qApp, [self, cancel] {
            if (self && !*cancel) self->finish();
        }, Qt::QueuedConnection);
    });
}

void SearchPanel::addResults(const QList<Location>& l) {
    tree_->setUpdatesEnabled(false);
    for (auto& x : l) {
        QTreeWidgetItem*& g = groups_[x.path];
        if (!g) {
            g = new QTreeWidgetItem(tree_);
            g->setText(0, QFileInfo(x.path).fileName());
            g->setIcon(0, theme::fileIcon(x.path));
            QString rel = folder_.isEmpty() ? QString() : QDir(folder_).relativeFilePath(QFileInfo(x.path).absolutePath());
            if (rel == "." || rel.startsWith("..")) rel = rel.startsWith("..") ? native(QFileInfo(x.path).absolutePath()) : QString();
            g->setData(0, Qt::UserRole + 21, native(rel));
            g->setData(0, Qt::UserRole, x.path);
            g->setExpanded(true);
        }
        auto* it = new QTreeWidgetItem(g);
        // some of the line before the match, so that it is in view
        int ws = 0;
        while (ws < x.text.size() && x.text[ws].isSpace()) ++ws;
        int cut = qMax(ws, x.col > 34 ? x.col - 26 : ws);
        QString shown = x.text.mid(cut, 200);
        int at = x.col - cut;
        if (cut > ws) {
            shown.prepend("…");
            ++at;
        }
        shown.replace('\t', ' ');
        it->setText(0, shown);
        it->setData(0, Qt::UserRole, QVariantList{x.line, x.col, x.endCol});
        if (at >= 0 && x.endLine == x.line) {
            it->setData(0, Qt::UserRole + 22, at);
            it->setData(0, Qt::UserRole + 23, x.endCol - x.col);
        }
        it->setData(0, Qt::UserRole + 26, true);
        it->setToolTip(0, QString("Line %1").arg(x.line + 1));
        ++count_;
        g->setData(0, Qt::UserRole + 24, QString::number(g->childCount()));
    }
    tree_->setUpdatesEnabled(true);
    info_->setText(QString("%1 in %2 %3").arg(count_).arg(groups_.size()).arg(groups_.size() == 1 ? "file" : "files"));
}

void SearchPanel::finish() {
    busy_ = false;
    motion::setBusy(this, false);
    if (count_ == 0) {
        info_->clear();
        empty_->setText("Nothing found", QString("No file contains “%1”.").arg(what_->text()));
        stack_->setCurrentIndex(0);
    } else if (count_ >= 5000) {
        info_->setText("The first 5000");
    }
}

void SearchPanel::showResults(const QString& title, const QList<Location>& l) {
    if (cancel_) *cancel_ = true;
    tree_->clear();
    groups_.clear();
    count_ = 0;
    plainList_ = true;
    QList<Location> shown = l;
    // the text here is trimmed, the column counts from the line's start
    for (auto& x : shown) {
        const int at = int(x.text.indexOf(QRegularExpression("\\w")));
        Q_UNUSED(at);
    }
    for (auto& x : shown) {
        QTreeWidgetItem*& g = groups_[x.path];
        if (!g) {
            g = new QTreeWidgetItem(tree_);
            g->setText(0, QFileInfo(x.path).fileName());
            g->setIcon(0, theme::fileIcon(x.path));
            g->setData(0, Qt::UserRole, x.path);
            g->setExpanded(true);
        }
        auto* it = new QTreeWidgetItem(g);
        it->setText(0, x.text.isEmpty() ? QString("Line %1").arg(x.line + 1) : x.text);
        it->setData(0, Qt::UserRole, QVariantList{x.line, x.col, x.endCol});
        it->setData(0, Qt::UserRole + 26, true);
        ++count_;
        g->setData(0, Qt::UserRole + 24, QString::number(g->childCount()));
    }
    stack_->setCurrentIndex(count_ ? 1 : 0);
    if (!count_) empty_->setText(title, "Nothing found.");
    info_->setText(QString("%1: %2").arg(title).arg(count_));
}

void SearchPanel::replaceAll() {
    if (plainList_ || busy_ || count_ == 0) return;
    const SearchOptions o = options();
    const QRegularExpression re = o.pattern();
    const QString with = with_->text();
    if (QMessageBox::question(this, "Freepad", QString("Replace %1 matches in %2 files with “%3”?\n\nFiles that aren't open in a tab are changed on disk.").arg(count_).arg(groups_.size()).arg(with)) != QMessageBox::Yes) return;
    QStringList changed;
    const QHash<QString, QString> open = openFiles_ ? openFiles_() : QHash<QString, QString>();
    int n = 0;
    for (const QString& path : groups_.keys()) {
        if (open.contains(path)) {  // its tab does it, so that it can be undone
            emit openLocation({path, -1, 0, 0, 0, {}});
            changed << path;
            continue;
        }
        QByteArray data;
        QString err;
        if (!textio::readFile(path, &data, &err)) continue;
        const auto d = textio::decode(data);
        if (d.binary) continue;
        QString text = d.text;
        if (o.regex) text.replace(re, QString(with).replace(QRegularExpression("\\$(\\d)"), "\\\\1"));
        else text.replace(re, QString(with).replace('\\', "\\\\"));
        if (text == d.text) continue;
        if (textio::writeFile(path, textio::encode(text, d.encoding, d.eol), &err)) ++n;
        else emit message(err);
        changed << path;
    }
    emit filesChanged(changed);
    emit message(QString("Replaced in %1 files.").arg(n));
    start();
}

// ---------------------------------------------------------------- outline
QIcon OutlinePanel::kindIcon(int kind) {
    // LSP's SymbolKind
    QString l = "a";
    QColor c = t().text2;
    const bool d = t().dark;
    switch (kind) {
    case 5: case 23: case 10: case 11: l = kind == 10 ? "E" : "C"; c = QColor(d ? "#ffb083" : "#c2410c"); break;
    case 6: case 9: case 12: l = "f"; c = QColor(d ? "#f2c97d" : "#8a5a00"); break;
    case 7: case 8: l = "p"; c = QColor(d ? "#7fd1e0" : "#0f7b8a"); break;
    case 13: l = "v"; c = QColor(d ? "#9fb8ff" : "#1d5fbf"); break;
    case 14: l = "c"; c = QColor(d ? "#ff8f85" : "#b42318"); break;
    case 2: case 3: case 4: l = "m"; c = QColor(d ? "#c9a6ff" : "#6d3fc4"); break;
    case 15: l = "#"; c = t().accentText; break;
    default: break;
    }
    QPixmap pm(32, 32);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QColor bg = c;
    bg.setAlpha(36);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(0, 0, 32, 32), 8, 8);
    QFont f(theme::family());
    f.setPixelSize(21);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c);
    p.drawText(QRectF(0, -1, 32, 32), Qt::AlignCenter, l);
    return QIcon(pm);
}

OutlinePanel::OutlinePanel(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(panelHeader("Outline", {}));
    filter_ = new SearchField("Filter");
    v->addWidget(padded(filter_, 10, 0, 10, 8));
    stack_ = new QStackedWidget;
    empty_ = new EmptyState("symbols", "No outline", "Functions, classes and headings of the open file appear here.");
    stack_->addWidget(empty_);
    tree_ = new QTreeWidget;
    setupTree(tree_);
    tree_->setItemDelegate(new RichRow(tree_));
    stack_->addWidget(tree_);
    v->addWidget(stack_, 1);
    auto go = [this](QTreeWidgetItem* it) {
        const int k = it->data(0, Qt::UserRole).toInt();
        if (k >= 0 && k < symbols_.size()) emit picked(symbols_[k].line, symbols_[k].col);
    };
    connect(tree_, &QTreeWidget::itemClicked, this, go);
    connect(tree_, &QTreeWidget::itemActivated, this, go);
    connect(filter_, &QLineEdit::textChanged, this, &OutlinePanel::rebuild);
}

void OutlinePanel::setSymbols(const QVector<Symbol>& s, bool hasFile) {
    symbols_ = s;
    empty_->setText(hasFile ? "Nothing to list" : "No outline", hasFile ? "This file has no functions, classes or headings yet." : "Functions, classes and headings of the open file appear here.");
    rebuild();
}

void OutlinePanel::rebuild() {
    const int scroll = tree_->verticalScrollBar()->value();
    tree_->setUpdatesEnabled(false);
    tree_->clear();
    byIndex_.clear();
    const QString f = filter_->text();
    QVector<QTreeWidgetItem*> stack;
    for (int k = 0; k < symbols_.size(); ++k) {
        const Symbol& s = symbols_[k];
        if (!f.isEmpty() && !fuzzyScore(f, s.name)) continue;
        const int depth = f.isEmpty() ? s.depth : 0;
        while (stack.size() > depth) stack.removeLast();
        auto* it = stack.isEmpty() ? new QTreeWidgetItem(tree_) : new QTreeWidgetItem(stack.last());
        it->setText(0, s.name);
        it->setIcon(0, kindIcon(s.kind));
        it->setData(0, Qt::UserRole, k);
        it->setData(0, Qt::UserRole + 21, s.detail);
        it->setToolTip(0, QString("Line %1").arg(s.line + 1));
        byIndex_[k] = it;
        stack << it;
    }
    tree_->expandAll();
    tree_->setUpdatesEnabled(true);
    tree_->verticalScrollBar()->setValue(scroll);
    stack_->setCurrentIndex(symbols_.isEmpty() ? 0 : 1);
}

void OutlinePanel::markLine(int line) {
    int best = -1;
    for (int k = 0; k < symbols_.size(); ++k)
        if (symbols_[k].line <= line && (best < 0 || symbols_[k].line >= symbols_[best].line)) best = k;
    if (auto* it = byIndex_.value(best)) {
        if (tree_->currentItem() == it) return;
        const QSignalBlocker b(tree_);
        tree_->setCurrentItem(it);
    }
}

// ---------------------------------------------------------------- bottom
BottomPanel::BottomPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("bottomPanel");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumHeight(90);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* head = new QWidget;
    head->setFixedHeight(36);
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(8, 0, 8, 0);
    h->setSpacing(2);
    row_ = new QHBoxLayout;
    row_->setSpacing(2);
    h->addLayout(row_);
    auto* add = theme::iconButton("add", "New terminal", 12);
    h->addWidget(add);
    h->addStretch(1);
    splitBtn_ = theme::iconButton("split", "Another terminal beside this one", 13);
    stop_ = theme::iconButton("stop", "Stop", 12);
    kill_ = theme::iconButton("delete", "Close this terminal", 13);
    auto* close = theme::iconButton("close", "Hide panel", 11);
    h->addWidget(splitBtn_);
    h->addWidget(stop_);
    h->addWidget(kill_);
    h->addWidget(close);
    v->addWidget(head);
    mark_ = new motion::SlideMark(head, Qt::Horizontal);
    stack_ = new QStackedWidget;
    v->addWidget(stack_, 1);

    problemPage_ = new QStackedWidget;
    problemPage_->addWidget(new EmptyState("accept", "No problems", "Errors and warnings in your code are listed here."));
    problems_ = new QTreeWidget;
    setupTree(problems_);
    problems_->setItemDelegate(new RichRow(problems_));
    problemPage_->addWidget(problems_);
    stack_->addWidget(problemPage_);
    problemTab_ = addTab("Problems", {}, problemPage_);
    auto go = [this](QTreeWidgetItem* it) {
        if (!it->parent()) return;
        Location l;
        l.path = it->parent()->data(0, Qt::UserRole).toString();
        const auto d = it->data(0, Qt::UserRole).toList();
        l.line = l.endLine = d.value(0).toInt();
        l.col = l.endCol = d.value(1).toInt();
        emit openLocation(l);
    };
    connect(problems_, &QTreeWidget::itemClicked, this, go);
    connect(problems_, &QTreeWidget::itemActivated, this, go);
    connect(add, &QToolButton::clicked, this, &BottomPanel::terminalWanted);
    connect(close, &QToolButton::clicked, this, &BottomPanel::closeRequested);
    connect(stop_, &QToolButton::clicked, this, [this] {
        if (auto* x = currentTerminal()) x->stop();
    });
    connect(kill_, &QToolButton::clicked, this, [this] { closeTerminal(currentTerminal()); });
    connect(splitBtn_, &QToolButton::clicked, this, &BottomPanel::splitTerminal);
    activate(problemPage_);
}

QToolButton* BottomPanel::addTab(const QString& text, const QString& icon, QWidget* page) {
    auto* b = new QToolButton;
    b->setObjectName("panelTab");
    b->setText(icon.isEmpty() ? text : " " + text);
    if (!icon.isEmpty()) {
        b->setIcon(theme::icon(icon));
        b->setIconSize(QSize(13, 13));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    }
    b->setCheckable(true);
    b->setFixedHeight(26);
    b->setFocusPolicy(Qt::NoFocus);
    connect(b, &QToolButton::clicked, this, [this, page] { activate(page); });
    row_->addWidget(b);
    tabs_[page] = b;
    return b;
}

void BottomPanel::activate(QWidget* page) {
    motion::switchTo(stack_, page, motion::Way::Up);
    refreshTabs();
    if (auto* x = currentTerminal()) x->setFocus();
    else if (page != problemPage_) page->setFocus();
}

void BottomPanel::refreshTabs() {
    for (auto it = tabs_.begin(); it != tabs_.end(); ++it) it.value()->setChecked(it.key() == stack_->currentWidget());
    QTimer::singleShot(0, mark_, [this] {  // where its tab is by then
        QToolButton* b = tabs_.value(stack_->currentWidget());
        mark_->moveTo(b && b->isVisible() ? QRect(b->x() + 8, mark_->parentWidget()->height() - 3, b->width() - 16, 2) : QRect());
    });
    Terminal* x = currentTerminal();
    stop_->setVisible(x && x->isRun());
    stop_->setEnabled(x && x->running());
    kill_->setVisible(x);
    splitBtn_->setVisible(x && !x->isRun());
}

Terminal* BottomPanel::currentTerminal() const {
    auto* g = qobject_cast<QSplitter*>(stack_->currentWidget());
    if (!g) return nullptr;
    for (int i = 0; i < g->count(); ++i)
        if (g->widget(i) == g->property("current").value<QWidget*>()) return qobject_cast<Terminal*>(g->widget(i));
    return qobject_cast<Terminal*>(g->widget(0));
}

QSplitter* BottomPanel::groupOf(Terminal* x) const { return x ? qobject_cast<QSplitter*>(x->parentWidget()) : nullptr; }

Terminal* BottomPanel::make(QSplitter* g, const QString& icon) {
    auto* x = new Terminal;
    const bool fresh = !g;
    if (fresh) {
        g = new QSplitter(Qt::Horizontal);
        g->setChildrenCollapsible(false);
        g->setHandleWidth(1);
        stack_->addWidget(g);
        addTab("Terminal", icon, g);
    }
    g->addWidget(x);
    g->setProperty("current", QVariant::fromValue<QWidget*>(x));
    terms_ << x;
    auto title = [this, x] {
        QSplitter* o = groupOf(x);
        if (QToolButton* b = tabs_.value(o); b && o->property("current").value<QWidget*>() == x) b->setText(" " + x->title() + (o->count() > 1 ? QString("  (%1)").arg(o->count()) : QString()));
        refreshTabs();
    };
    connect(x, &Terminal::titleChanged, this, title);
    connect(x, &Terminal::focused, this, [this, x, title] {
        if (QSplitter* o = groupOf(x)) o->setProperty("current", QVariant::fromValue<QWidget*>(x));
        title();
    });
    connect(x, &Terminal::linkClicked, this, [this](const QString& f, int l, int c) { emit openLocation({f, l - 1, c - 1, l - 1, c - 1, {}}); });
    activate(g);
    return x;
}

Terminal* BottomPanel::newTerminal(const QString& dir) {
    Terminal* x = make(nullptr, "terminal");
    x->startShell(dir);
    return x;
}

Terminal* BottomPanel::splitTerminal() {
    Terminal* now = currentTerminal();
    if (!now || now->isRun()) return newTerminal(now ? now->folder() : QDir::homePath());
    QSplitter* g = groupOf(now);
    Terminal* x = make(g, "terminal");
    g->setSizes(QList<int>(g->count(), 1000));
    x->startShell(now->folder());
    x->setFocus();
    return x;
}

Terminal* BottomPanel::runTab(const QString& command, const QString& dir, const QString& title, const QMap<QString, QString>& env, const QString& shown) {
    if (!run_) {
        run_ = make(nullptr, "play");
        connect(run_, &Terminal::finished, this, &BottomPanel::runFinished);
    }
    activate(groupOf(run_));
    run_->run(command, dir, title, env, shown);
    return run_;
}

Terminal* BottomPanel::taskTab(const QString& name, const QString& command, const QString& dir, const QMap<QString, QString>& env) {
    Terminal* x = nullptr;
    for (auto* y : std::as_const(terms_))
        if (y->property("task").toString() == name) x = y;
    if (!x) {
        x = make(nullptr, "tools2");
        x->setProperty("task", name);
    }
    activate(groupOf(x));
    x->run(command, dir, name, env);
    return x;
}

void BottomPanel::closeTerminal(Terminal* x) {
    QSplitter* g = groupOf(x);
    if (!g) return;
    terms_.removeAll(x);
    if (g->count() > 1) {
        x->hide();
        x->setParent(nullptr);
        x->deleteLater();
        g->setProperty("current", QVariant::fromValue<QWidget*>(g->widget(0)));
        activate(g);
        emit qobject_cast<Terminal*>(g->widget(0))->titleChanged();
        return;
    }
    if (auto* b = tabs_.take(g)) b->deleteLater();
    stack_->removeWidget(g);
    g->deleteLater();
    activate(terms_.isEmpty() ? static_cast<QWidget*>(problemPage_) : groupOf(terms_.last()));
    if (terms_.isEmpty() && errors_ + warnings_ == 0) emit closeRequested();
}

void BottomPanel::addPage(const QString& title, const QString& icon, QWidget* page) {
    stack_->addWidget(page);
    addTab(title, icon, page);
    activate(problemPage_);
}

bool BottomPanel::isShown(QWidget* page) const { return stack_->currentWidget() == page; }
QWidget* BottomPanel::currentPage() const { return stack_->currentWidget(); }

void BottomPanel::showProblems() { activate(problemPage_); }

void BottomPanel::showTerminal(const QString& dir) {
    for (auto* x : std::as_const(terms_))
        if (!x->isRun()) return activate(groupOf(x));
    newTerminal(dir);
}

void BottomPanel::setProblems(const QString& path, const QVector<Diagnostic>& d) {
    if (d.isEmpty() && !byFile_.contains(path)) return;
    if (d.isEmpty()) byFile_.remove(path);
    else byFile_[path] = d;
    rebuildProblems();
}

void BottomPanel::clearProblems(const QString& path) {
    if (byFile_.remove(path)) rebuildProblems();
}

void BottomPanel::rebuildProblems() {
    problems_->clear();
    errors_ = warnings_ = 0;
    for (auto it = byFile_.begin(); it != byFile_.end(); ++it) {
        auto* g = new QTreeWidgetItem(problems_);
        g->setText(0, QFileInfo(it.key()).fileName());
        g->setIcon(0, theme::fileIcon(it.key()));
        g->setData(0, Qt::UserRole, it.key());
        g->setData(0, Qt::UserRole + 21, native(QFileInfo(it.key()).absolutePath()));
        g->setData(0, Qt::UserRole + 24, QString::number(it.value().size()));
        g->setExpanded(true);
        QVector<Diagnostic> l = it.value();
        std::stable_sort(l.begin(), l.end(), [](const Diagnostic& a, const Diagnostic& b) { return a.severity != b.severity ? a.severity < b.severity : a.line < b.line; });
        for (auto& d : l) {
            if (d.severity == 1) ++errors_;
            if (d.severity == 2) ++warnings_;
            auto* x = new QTreeWidgetItem(g);
            x->setText(0, d.message.section('\n', 0, 0));
            x->setIcon(0, theme::icon(d.severity == 1 ? "error" : d.severity == 2 ? "warning" : "info", d.severity == 1 ? theme::Tint::Bad : d.severity == 2 ? theme::Tint::Warn : theme::Tint::Info));
            x->setData(0, Qt::UserRole, QVariantList{d.line, d.col});
            x->setData(0, Qt::UserRole + 21, QString("%1  %2:%3").arg(d.source).arg(d.line + 1).arg(d.col + 1).trimmed());
            x->setToolTip(0, d.message);
        }
    }
    problemPage_->setCurrentIndex(byFile_.isEmpty() ? 0 : 1);
    problemTab_->setText(errors_ + warnings_ ? QString("Problems  %1").arg(errors_ + warnings_) : QString("Problems"));
    emit countsChanged();
}

Terminal* BottomPanel::runTerminal() const { return run_; }
