#include "notes.h"
#include "todos.h"

#include <QCborArray>
#include <QCborMap>
#include <QCborValue>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QThreadPool>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "appcore.h"
#include "crypto.h"
#include "i18n.h"
#include "ide/panels.h"
#include "textio.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace {
// everything written on a board
void texts(const QCborValue& v, QStringList* out, int depth = 0) {
    if (depth > 40) return;
    if (v.isTag()) return texts(v.taggedValue(), out, depth + 1);
    if (v.isArray()) {
        for (const auto& x : v.toArray()) texts(x, out, depth + 1);
    } else if (v.isMap()) {
        const QCborMap m = v.toMap();
        for (auto it = m.begin(); it != m.end(); ++it) {
            if (it.key().toString() == "html") {
                QString s = it.value().toString();
                static const QRegularExpression head("<head>.*?</head>|<style.*?</style>", QRegularExpression::DotMatchesEverythingOption), br("<br[^>]*>|</p>"), tag("<[^>]+>");
                s.remove(head).replace(br, "\n").remove(tag);
                s.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&amp;", "&").replace("&nbsp;", " ");
                if (!s.trimmed().isEmpty()) *out << s.trimmed();
            } else texts(it.value(), out, depth + 1);
        }
    }
}
}  // namespace

// ---------------------------------------------------------------- index
QString NoteIndex::defaultFolder() { return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Freepad"; }

NoteIndex::NoteIndex(QObject* parent) : QObject(parent) {
    timer_.setSingleShot(true);
    timer_.setInterval(700);
    connect(&timer_, &QTimer::timeout, this, &NoteIndex::refresh);
    connect(&watch_, &QFileSystemWatcher::directoryChanged, &timer_, qOverload<>(&QTimer::start));
    folder_ = AppCore::get()->settings()->value("notesFolder").toString();
    if (folder_.isEmpty()) folder_ = defaultFolder();
}

NoteIndex::~NoteIndex() {
    if (cancel_) *cancel_ = true;
}

void NoteIndex::setFolder(const QString& dir) {
    folder_ = dir;
    AppCore::get()->settings()->setValue("notesFolder", dir);
    notes_.clear();
    refresh();
}

QStringList NoteIndex::tagsIn(const QString& text) {
    static const QRegularExpression re(R"((?:^|[\s(,;])#(\p{L}[\p{L}\p{N}_/-]{0,40}))", QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::MultilineOption);
    QStringList out;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QString s = it.next().captured(1).toLower();
        if (!out.contains(s)) out << s;
    }
    return out;
}

QStringList NoteIndex::linksIn(const QString& text) {
    static const QRegularExpression re(R"(\[\[([^\[\]|\n]{1,120}))");
    QStringList out;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const QString s = it.next().captured(1).trimmed();
        if (!out.contains(s, Qt::CaseInsensitive)) out << s;
    }
    return out;
}

NoteInfo NoteIndex::read(const QString& path) {
    NoteInfo n;
    const QFileInfo fi(path);
    n.path = path;
    n.title = fi.completeBaseName();
    n.when = fi.lastModified();
    n.board = fi.suffix().compare("freepad", Qt::CaseInsensitive) == 0 || fi.suffix().compare("egboard", Qt::CaseInsensitive) == 0;
    if (fi.size() > 8 * 1024 * 1024) return n;
    QByteArray data;
    if (!textio::readFile(path, &data, nullptr)) return n;
    if (crypto::isSealed(data)) {  // only its name is known
        n.locked = true;
        n.board = crypto::kindOf(data) == "board";
        return n;
    }
    if (n.board) {
        QStringList all;
        texts(QCborValue::fromCbor(data), &all);
        n.text = all.join('\n');
    } else {
        const auto d = textio::decode(data);
        if (!d.binary) n.text = d.text;
    }
    n.tags = tagsIn(n.text);
    n.links = linksIn(n.text);
    return n;
}

void NoteIndex::refresh() {
    if (cancel_) *cancel_ = true;
    cancel_ = std::make_shared<std::atomic_bool>(false);
    auto stop = cancel_;
    QPointer<NoteIndex> me(this);
    const QString dir = folder_;
    const QVector<NoteInfo> old = notes_;
    if (!QDir(dir).exists()) {
        notes_.clear();
        emit changed();
        return;
    }
    if (!watch_.directories().contains(dir)) {
        if (!watch_.directories().isEmpty()) watch_.removePaths(watch_.directories());
        watch_.addPath(dir);
    }
    QThreadPool::globalInstance()->start([=] {
        QHash<QString, int> known;
        for (int i = 0; i < old.size(); ++i) known.insert(old[i].path, i);
        QVector<NoteInfo> out;
        QDirIterator it(dir, {"*.md", "*.txt", "*.markdown", "*.freepad", "*.egboard", "*.org"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext() && out.size() < 20000) {
            if (*stop) return;
            const QString p = it.next();
            if (p.contains("/.git/") || p.contains("/node_modules/")) continue;
            const int k = known.value(p, -1);
            if (k >= 0 && old[k].when == QFileInfo(p).lastModified()) out << old[k];
            else out << read(p);
        }
        std::sort(out.begin(), out.end(), [](const NoteInfo& a, const NoteInfo& b) { return a.when > b.when; });
        QMetaObject::invokeMethod(qApp, [=] {
            if (!me || *stop) return;
            me->notes_ = out;
            emit me->changed();
        });
    });
}

QStringList NoteIndex::titles() const {
    QStringList l;
    for (auto& n : notes_) l << n.title;
    return l;
}

QHash<QString, int> NoteIndex::tags() const {
    QHash<QString, int> h;
    for (auto& n : notes_)
        for (auto& x : n.tags) ++h[x];
    return h;
}

// ---------------------------------------------------------------- panel
NotesPanel::NotesPanel(NoteIndex* index, QWidget* parent) : QWidget(parent), index_(index) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* add = theme::iconButton("add", "New note", 13);
    auto* fol = theme::iconButton("folder_open", "Choose the notes folder", 14);
    v->addWidget(panelHeader("Notes", {add, fol}));
    which_ = new Segmented;
    which_->addOption("Notes", "notes");
    which_->addOption("To-dos", "todos");
    which_->setCurrent("notes");
    auto* wrow = new QHBoxLayout;
    wrow->setContentsMargins(10, 0, 10, 8);
    wrow->addWidget(which_);
    wrow->addStretch(1);
    v->addLayout(wrow);
    both_ = new QStackedWidget;
    auto* notesPage = new QWidget;
    auto* nv = new QVBoxLayout(notesPage);
    nv->setContentsMargins(0, 0, 0, 0);
    nv->setSpacing(0);
    both_->addWidget(notesPage);
    todos_ = new TodoPanel(index);
    both_->addWidget(todos_);
    v->addWidget(both_, 1);
    connect(which_, &Segmented::picked, this, [this](const QString& id) { showTodos(id == "todos"); });
    connect(todos_, &TodoPanel::openNote, this, &NotesPanel::openNote);
    connect(todos_, &TodoPanel::said, this, &NotesPanel::said);
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(10, 0, 10, 6);
    bv->setSpacing(6);
    field_ = new SearchField("Search all notes");
    bv->addWidget(field_);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFixedHeight(28);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    auto* tags = new QWidget;
    tags->setObjectName("stripBody");
    tags->setAutoFillBackground(false);
    tagRow_ = new QHBoxLayout(tags);
    tagRow_->setContentsMargins(0, 0, 0, 0);
    tagRow_->setSpacing(4);
    scroll->setWidget(tags);
    tagBox_ = scroll;
    bv->addWidget(scroll);
    nv->addWidget(box);
    stack_ = new QStackedWidget;
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setFrameShape(QFrame::NoFrame);
    tree_->setIndentation(14);
    tree_->setRootIsDecorated(false);
    tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    useRichRows(tree_);
    stack_->addWidget(tree_);
    empty_ = new EmptyState("note", "No notes here yet", "Notes and whiteboards saved in the notes folder are listed here. #tags and [[links]] in them work too.", "Choose folder…");
    connect(empty_, &EmptyState::clicked, this, &NotesPanel::chooseFolder);
    stack_->addWidget(empty_);
    nv->addWidget(stack_, 1);
    timer_.setSingleShot(true);
    timer_.setInterval(120);
    connect(&timer_, &QTimer::timeout, this, &NotesPanel::refresh);
    connect(field_, &QLineEdit::textChanged, &timer_, qOverload<>(&QTimer::start));
    connect(index_, &NoteIndex::changed, &timer_, qOverload<>(&QTimer::start));
    connect(add, &QToolButton::clicked, this, &NotesPanel::newNote);
    connect(fol, &QToolButton::clicked, this, &NotesPanel::chooseFolder);
    auto go = [this](QTreeWidgetItem* it) {
        if (it->data(0, Qt::UserRole).isValid()) emit openNote(it->data(0, Qt::UserRole).toString(), it->data(0, Qt::UserRole + 1).toInt());
    };
    connect(tree_, &QTreeWidget::itemClicked, this, go);
    connect(tree_, &QTreeWidget::itemActivated, this, go);
}

void NotesPanel::showTodos(bool on) {
    which_->setCurrent(on ? "todos" : "notes");
    both_->setCurrentIndex(on ? 1 : 0);
    todos_->openNotes = openNotes;
    if (on) todos_->refresh();
}

bool NotesPanel::todosShown() const { return both_->currentIndex() == 1; }

void NotesPanel::focusSearch(const QString& text) {
    if (!text.isEmpty()) field_->setText(text);
    field_->setFocus();
    field_->selectAll();
}

void NotesPanel::setCurrent(const QString& path, const QString& title) {
    if (path == currentPath_ && title == currentTitle_) return;
    currentPath_ = path;
    currentTitle_ = title;
    if (isVisible()) timer_.start();
}

int NotesPanel::shown() const {
    int n = 0;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) n += tree_->topLevelItem(i)->data(0, Qt::UserRole).isValid();
    return n;
}

void NotesPanel::refresh() {
    QVector<NoteInfo> all = index_->all();
    QHash<QString, int> tags = index_->tags();
    if (openNotes)
        for (auto& n : openNotes()) {
            bool have = false;
            for (auto& x : all)
                if (!n.path.isEmpty() && x.path.compare(n.path, Qt::CaseInsensitive) == 0) {
                    x = n;  // as it is in the tab, not as it was saved
                    have = true;
                }
            if (!have) all.prepend(n);
            for (auto& x : n.tags) tags[x] += have ? 0 : 1;
        }
    // tags
    while (QLayoutItem* it = tagRow_->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    QStringList names = tags.keys();
    std::sort(names.begin(), names.end(), [&](const QString& a, const QString& b) { return tags[a] != tags[b] ? tags[a] > tags[b] : a < b; });
    if (!tag_.isEmpty() && !names.contains(tag_)) tag_.clear();
    for (auto& n : names.mid(0, 30)) {
        auto* b = new QToolButton;
        b->setObjectName("chip");
        b->setText("#" + n);
        b->setCheckable(true);
        b->setChecked(n == tag_);
        b->setToolTip(tx("%1 notes").arg(tags[n]));
        connect(b, &QToolButton::clicked, this, [this, n] {
            tag_ = tag_ == n ? QString() : n;
            timer_.start();
        });
        tagRow_->addWidget(b);
    }
    tagRow_->addStretch(1);
    tagBox_->setVisible(!names.isEmpty());
    // notes
    QStringList want;
    for (const QString& w : field_->text().split(' ', Qt::SkipEmptyParts)) want << w;
    tree_->clear();
    auto add = [&](const NoteInfo& n, const QString& line, int at, int hit, int hitLen) {
        auto* it = new QTreeWidgetItem(tree_);
        it->setText(0, n.title);
        it->setIcon(0, theme::icon(n.locked ? "lock" : n.board ? "board" : "note", theme::Tint::Dim));
        it->setData(0, Qt::UserRole, n.path.isEmpty() ? "tab:" + n.title : n.path);
        it->setData(0, Qt::UserRole + 1, at);
        it->setData(0, Qt::UserRole + 21, n.path.isEmpty() ? tx("not saved yet") : QLocale().toString(n.when.date(), QLocale::ShortFormat));
        if (!line.isEmpty()) {
            auto* sub = new QTreeWidgetItem(it);
            sub->setText(0, line);
            sub->setForeground(0, t().text2);
            sub->setData(0, Qt::UserRole, it->data(0, Qt::UserRole));
            sub->setData(0, Qt::UserRole + 1, at);
            if (hitLen > 0) {
                sub->setData(0, Qt::UserRole + 22, hit);
                sub->setData(0, Qt::UserRole + 23, hitLen);
            }
            it->setExpanded(true);
        }
    };
    struct Hit {
        const NoteInfo* n;
        int score;
        QString line;
        int at = -1, from = 0, len = 0;
    };
    QVector<Hit> hits;
    for (auto& n : std::as_const(all)) {
        if (!tag_.isEmpty() && !n.tags.contains(tag_)) continue;
        Hit h{&n, 0, {}, -1, 0, 0};
        bool ok = true;
        for (const QString& w : std::as_const(want)) {
            if (w.startsWith('#') && w.size() > 1) {
                bool has = false;
                for (auto& x : n.tags) has = has || x.startsWith(w.mid(1).toLower());
                ok = ok && has;
                continue;
            }
            const int inTitle = int(n.title.indexOf(w, 0, Qt::CaseInsensitive)), inText = int(n.text.indexOf(w, 0, Qt::CaseInsensitive));
            if (inTitle < 0 && inText < 0) ok = false;
            if (inTitle >= 0) h.score += inTitle == 0 ? 20 : 10;
            if (inText >= 0) {
                h.score += 2;
                if (h.at < 0) {
                    const int a = int(n.text.lastIndexOf('\n', inText)) + 1;
                    int z = int(n.text.indexOf('\n', inText));
                    if (z < 0) z = int(n.text.size());
                    const int cut = qMax(a, inText - 30);
                    h.line = n.text.mid(cut, qMin(z - cut, 160));
                    const int lead = int(h.line.size() - QString(h.line).replace(QRegularExpression("^\\s+"), "").size());
                    h.line = h.line.mid(lead);
                    h.from = inText - cut - lead;
                    h.len = int(w.size());
                    h.at = int(n.text.left(inText).count('\n'));
                }
            }
        }
        if (!ok) continue;
        hits << h;
        if (hits.size() > 600) break;
    }
    if (!want.isEmpty()) std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
    // what links here comes first, when nothing is searched for
    if (want.isEmpty() && tag_.isEmpty() && !currentTitle_.isEmpty()) {
        const QString base = QFileInfo(currentTitle_).completeBaseName();
        bool head = false;
        for (auto& n : std::as_const(all)) {
            if (!n.links.contains(base, Qt::CaseInsensitive) && !n.links.contains(currentTitle_, Qt::CaseInsensitive)) continue;
            if (!head) {
                auto* h = new QTreeWidgetItem(tree_);
                h->setText(0, tx("Linked from"));
                h->setForeground(0, t().text3);
                h->setFlags(Qt::ItemIsEnabled);
                head = true;
            }
            add(n, {}, -1, 0, 0);
        }
        if (head) {
            auto* h = new QTreeWidgetItem(tree_);
            h->setText(0, tx("All notes"));
            h->setForeground(0, t().text3);
            h->setFlags(Qt::ItemIsEnabled);
        }
    }
    for (auto& h : std::as_const(hits)) {
        QString line = h.line;
        if (line.isEmpty() && want.isEmpty()) line = h.n->text.trimmed().section('\n', 0, 0).left(120);
        if (line.startsWith('#')) line = line.mid(line.indexOf(' ') + 1);
        if (want.isEmpty() && line.trimmed().compare(h.n->title, Qt::CaseInsensitive) == 0) line = h.n->text.trimmed().section('\n', 1).trimmed().section('\n', 0, 0).left(120);
        add(*h.n, line.trimmed(), h.at, h.from, h.len);
    }
    stack_->setCurrentWidget(tree_->topLevelItemCount() ? static_cast<QWidget*>(tree_) : empty_);
}
