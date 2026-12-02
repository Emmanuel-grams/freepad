#include "textpage.h"

#include "motion.h"

#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <QSplitter>
#include <QRegularExpression>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QPrintDialog>
#include <QPrinter>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

#include "dataviews.h"
#include "findbar.h"
#include "history.h"
#include "i18n.h"
#include "markdown.h"
#include "math/notemath.h"
#include "notextras.h"
#include "ide/debugger.h"
#include "ide/editor.h"
#include "ide/panels.h"
#include "ide/tools.h"
#include "theme.h"
#include "widgets.h"

using textio::Encoding;
using textio::Eol;

TextPage::TextPage(QWidget* parent) : Page(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    ed_ = new Editor;
    ed_->setWrap(true);
    math_ = new NoteMath(ed_);
    connect(this, &Page::titleChanged, this, [this] { ed_->fileName = path_; });
    ed_->pastePossible = [this](const QMimeData* md) { return !isCode() && notepics::wants(md); };
    ed_->pasteWanted = [this](const QMimeData* md) { return notepics::paste(this, md); };

    // above code: where you are, and running it
    bar_ = new QWidget;
    bar_->setObjectName("codeBar");
    bar_->setAttribute(Qt::WA_StyledBackground);
    bar_->setFixedHeight(36);
    auto* h = new QHBoxLayout(bar_);
    h->setContentsMargins(10, 0, 8, 0);
    h->setSpacing(4);
    crumbs_ = new QHBoxLayout;
    crumbs_->setSpacing(0);
    h->addLayout(crumbs_, 1);
    runBtn_ = new QToolButton;
    runBtn_->setObjectName("runButton");
    runBtn_->setIcon(theme::icon("play", theme::Tint::Accent));
    runBtn_->setIconSize(QSize(13, 13));
    runBtn_->setText(" Run");
    runBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    runBtn_->setFixedHeight(26);
    runBtn_->setFocusPolicy(Qt::NoFocus);
    stopBtn_ = theme::iconButton("stop", theme::tip("Stop", "Shift+F5"), 12);
    stopBtn_->setFixedSize(28, 26);
    stopBtn_->hide();
    panelBtn_ = theme::iconButton("panel_bottom", theme::tip("Terminal and problems", "Ctrl+`"), 15);
    panelBtn_->setFixedSize(30, 26);
    dataBtn_ = theme::iconButton("table", {}, 15, true);
    connect(dataBtn_, &QToolButton::clicked, this, [this](bool on) { setPreview(on); });
    h->addWidget(dataBtn_, 0, Qt::AlignRight);
    h->addWidget(runBtn_);
    debugBtn_ = theme::iconButton("bug", theme::tip("Debug this file", "F6"), 14);
    h->addWidget(debugBtn_);
    connect(debugBtn_, &QToolButton::clicked, this, &TextPage::debugRequested);
    h->addWidget(stopBtn_);
    h->addWidget(panelBtn_);
    v->addWidget(bar_);
    // above Markdown: formatting it
    mdBar_ = new QWidget;
    mdBar_->setObjectName("codeBar");
    mdBar_->setAttribute(Qt::WA_StyledBackground);
    mdBar_->setFixedHeight(36);
    auto* mh = new QHBoxLayout(mdBar_);
    mh->setContentsMargins(10, 0, 8, 0);
    mh->setSpacing(1);
    auto md = [&](const QString& icon, const QString& what, const QString& tipText, const QString& keys = {}) {
        auto* b = theme::iconButton(icon, theme::tip(tipText, keys), 15);
        b->setFixedSize(30, 28);
        connect(b, &QToolButton::clicked, this, [this, what] { format(what); });
        mh->addWidget(b);
        return b;
    };
    auto* head = theme::iconButton("heading", "Heading", 15);
    head->setFixedSize(30, 28);
    head->setPopupMode(QToolButton::InstantPopup);
    auto* hm = new QMenu(head);
    for (int i = 1; i <= 4; ++i) hm->addAction(tx("Heading %1").arg(i), this, [this, i] { format(QString("h%1").arg(i)); });
    hm->addSeparator();
    hm->addAction(tx("Plain text"), this, [this] { format("h0"); });
    head->setMenu(hm);
    mh->addWidget(head);
    md("bold", "bold", "Bold", "Ctrl+B");
    md("italic", "italic", "Italic", "Ctrl+I");
    md("strike", "strike", "Strikethrough");
    md("code", "code", "Code");
    mh->addWidget(theme::vline());
    md("bullets2", "list", "List");
    md("numbered", "numbers", "Numbered list");
    md("checklist", "check", "Checklist");
    md("quote", "quote", "Quotation");
    mh->addWidget(theme::vline());
    md("link", "link", "Link", "Ctrl+K");
    md("image", "image", "Picture");
    md("table", "table", "Table");
    md("rule", "rule", "Dividing line");
    mh->addStretch(1);
    previewBtn_ = theme::iconButton("eye", theme::tip("Preview", "Ctrl+Shift+V"), 15, true);
    previewBtn_->setFixedSize(34, 28);
    connect(previewBtn_, &QToolButton::clicked, this, [this](bool on) { setPreview(on); });
    mh->addWidget(previewBtn_);
    v->addWidget(mdBar_);
    mdBar_->hide();
    vsplit_ = new QSplitter(Qt::Horizontal);
    vsplit_->addWidget(ed_);
    vsplit_->setChildrenCollapsible(false);
    connect(vsplit_, &QSplitter::splitterMoved, this, [this] {
        const QList<int> s = vsplit_->sizes();
        int all = 0;
        for (int x : s) all += x;
        if (!compact_ && previewOn_ && s[0] > 0 && all > s[0]) share_ = double(s[0]) / all;
    });
    v->addWidget(vsplit_, 1);
    bar_->hide();
    wordTimer_.setSingleShot(true);
    wordTimer_.setInterval(180);
    connect(&wordTimer_, &QTimer::timeout, this, [this] {
        if (ed_->textCursor().hasSelection()) return;
        wordRev_ = ed_->document()->revision();
        wordCount_ = words();
        updateStatus();
    });
    viewTimer_.setSingleShot(true);
    viewTimer_.setInterval(220);
    connect(&viewTimer_, &QTimer::timeout, this, &TextPage::updatePreview);
    connect(ed_, &Editor::linkActivated, this, &TextPage::linkActivated);
    find_ = new FindBar(ed_, this);
    setFocusProxy(ed_);
    connect(runBtn_, &QToolButton::clicked, this, &TextPage::runRequested);
    connect(stopBtn_, &QToolButton::clicked, this, &TextPage::stopRequested);
    connect(panelBtn_, &QToolButton::clicked, this, &TextPage::panelToggleRequested);

    // they wait here for the window's status bar; without a parent, showing one would open a window
    auto* waiting = new QWidget(this);
    waiting->hide();
    pos_ = statusButton(theme::tip("Go to line", "Ctrl+G"));
    connect(pos_, &QToolButton::clicked, this, &TextPage::goToDialog);
    chars_ = statusButton("Characters");
    zoom_ = statusButton(theme::tip("Reset zoom", "Ctrl+0"));
    connect(zoom_, &QToolButton::clicked, this, &TextPage::zoomReset);
    indent_ = statusButton("Indentation");
    auto* im = new QMenu(indent_);
    for (int n : {2, 3, 4, 8}) im->addAction(QString("%1 spaces").arg(n), this, [this, n] { ed_->setIndent(n, true); updateStatus(); });
    im->addSeparator();
    for (int n : {2, 4, 8}) im->addAction(QString("Tabs, %1 wide").arg(n), this, [this, n] { ed_->setIndent(n, false); updateStatus(); });
    indent_->setMenu(im);
    eolBtn_ = statusButton("Line endings");
    auto* em = new QMenu(eolBtn_);
    for (Eol e : {Eol::CRLF, Eol::LF, Eol::CR}) em->addAction(textio::eolName(e), this, [this, e] { setEol(e); });
    eolBtn_->setMenu(em);
    encBtn_ = statusButton("Encoding used when saving");
    auto* cm = new QMenu(encBtn_);
    for (Encoding e : {Encoding::Utf8, Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE, Encoding::Ansi})
        cm->addAction(textio::encodingName(e), this, [this, e] { setEncoding(e); });
    encBtn_->setMenu(cm);
    langBtn_ = statusButton("Language");
    connect(langBtn_, &QToolButton::clicked, this, &TextPage::languagePickRequested);
    lspBtn_ = statusButton("Language server");

    symbolTimer_.setSingleShot(true);
    symbolTimer_.setInterval(500);
    connect(&symbolTimer_, &QTimer::timeout, this, &TextPage::refreshSymbols);
    connect(ed_->document(), &QTextDocument::contentsChanged, this, [this] {
        ++revision;
        updateStatus();
        if (previewOn_) viewTimer_.start();
        if (ed_->language().kind != syntax::Kind::Plain) symbolTimer_.start();
    });
    connect(ed_->document(), &QTextDocument::modificationChanged, this, &Page::titleChanged);
    connect(ed_, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        updateStatus();
        updateCrumbs();
    });
    for (auto* w : statusWidgets()) w->setParent(waiting);
    connect(ed_, &QPlainTextEdit::selectionChanged, this, &TextPage::updateStatus);
    connect(ed_, &Editor::cursorsChanged, this, &TextPage::updateStatus);
    connect(ed_, &Editor::zoomChanged, this, &TextPage::updateStatus);
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] {
        crumbText_.clear();  // they carry colours
        updateCrumbs();
    });
    updateStatus();
}

TextPage::TextPage(TextPage* of) : TextPage(static_cast<QWidget*>(nullptr)) {
    twin_ = of;
    untitled_ = of->untitledName();
    path_ = of->path();
    Editor* other = of->editor();
    ed_->setLanguage(other->language().name);
    ed_->loadText(other->rawText());
    ed_->document()->setUndoRedoEnabled(false);  // undoing is the first view's business
    ed_->setWrap(other->wrap());
    ed_->setZoom(other->zoom());
    ed_->setIndent(other->tabWidth(), other->useSpaces());
    ed_->setReadOnly(other->isReadOnly());
    ed_->goTo(other->textCursor().blockNumber());
    mirror(other, ed_);
    mirror(ed_, other);
    connect(of, &Page::titleChanged, this, [this, of] {
        untitled_ = of->untitledName();
        path_ = of->path();
        if (ed_->language().name != of->editor()->language().name) setLanguage(of->editor()->language().name, false);
        emit titleChanged();
    });
    connect(of, &TextPage::symbolsChanged, this, [this, of] {
        symbols_ = of->symbols();
        updateCrumbs();
    });
    updateService();
    updateStatus();
}

// What is typed into one view appears in the other.
void TextPage::mirror(Editor* from, Editor* to) {
    connect(from->document(), &QTextDocument::contentsChange, this, [this, from, to](int at, int removed, int added) {
        if (mirroring_) return;
        mirroring_ = true;
        const int last = from->document()->characterCount() - 1;
        added = qMin(added, last - at);
        QTextCursor src(from->document());
        src.setPosition(at);
        src.setPosition(at + qMax(0, added), QTextCursor::KeepAnchor);
        QString text = src.selectedText();
        text.replace(QChar::ParagraphSeparator, '\n');
        const int toLast = to->document()->characterCount() - 1;
        // at the very end, Qt counts the invisible last paragraph mark too
        removed = qMin(removed, toLast - at);
        if (added - removed != last - toLast) removed = qBound(0, added - (last - toLast), toLast - at);
        QTextCursor c(to->document());
        c.setPosition(qMin(at, toLast));
        c.setPosition(qMin(at + removed, toLast), QTextCursor::KeepAnchor);
        if (c.selectedText().replace(QChar::ParagraphSeparator, '\n') != text) c.insertText(text);
        mirroring_ = false;
    });
}

TextPage::~TextPage() { delete lsp_; }

bool TextPage::isCode() const { return ed_->codeMode(); }

QIcon TextPage::icon() const {
    if (isProtected()) return theme::icon("key", isLocked() ? theme::Tint::Accent : theme::Tint::Dim);
    if (diff_) return theme::icon("branch", theme::Tint::Dim);
    if (!path_.isEmpty()) return theme::fileIcon(path_);
    if (ed_->codeMode()) return theme::fileIcon("x." + ed_->language().suffix());
    return theme::icon("note", theme::Tint::Dim);
}

bool TextPage::isModified() const {
    if (twin_) return false;  // the first view answers for it
    if (isLocked()) return sealedModified_;
    if (binary_ || diff_) return false;
    if (path_.isEmpty() && ed_->document()->isEmpty()) return false;  // nothing to lose
    return ed_->document()->isModified() || metaChanged_;
}

bool TextPage::isBlank() const { return !twin_ && !isLocked() && path_.isEmpty() && ed_->document()->isEmpty() && !userLang_ && !diff_; }

bool TextPage::load(const QString& path, QString* err) {
    if (twin_) return twin_->load(path, err);
    QByteArray data;
    if (!textio::readFile(path, &data, err)) return false;
    if (crypto::isSealed(data)) {
        QByteArray plain;
        if (!key_.isValid() || !crypto::openWith(data, key_, &plain)) {
            ed_->setLanguage(syntax::forFile(path));
            setPath(path);
            setSealed(data, false);
            updateService();
            return true;
        }
        data = plain;
    } else key_.wipe();
    const auto d = textio::decode(data);
    enc_ = d.encoding;
    eol_ = d.eol;
    binary_ = d.binary;
    metaChanged_ = false;
    const bool again = path == path_;
    const int line = again ? ed_->textCursor().blockNumber() : 0;
    if (!userLang_ || !again) ed_->setLanguage(syntax::forFile(path, d.text.left(200).section('\n', 0, 0)));
    ed_->loadText(d.text);
    ed_->setWrap(!ed_->codeMode());
    ed_->setReadOnly(binary_);
    if (line > 0) ed_->goTo(line);
    setPath(path);
    savedRevision = -1;
    updateService();
    updateStatus();
    if (binary_) emit message("This looks like a binary file, so it's open read-only.");
    return true;
}

bool TextPage::save(const QString& path, QString* err) {
    if (twin_) return twin_->save(path, err);
    if (binary_) {
        *err = "This is a binary file. It was opened read-only so it can't be damaged.";
        return false;
    }
    if (isLocked()) {  // as it is, sealed
        if (!textio::writeFile(path, sealed_, err)) return false;
        sealedModified_ = false;
        setPath(path);
        return true;
    }
    bool lossy = false;
    QByteArray out = textio::encode(ed_->rawText(), enc_, eol_, &lossy);
    if (lossy) {  // ANSI can't hold every character
        enc_ = Encoding::Utf8;
        out = textio::encode(ed_->rawText(), enc_, eol_);
        emit message("Saved as UTF-8: some characters don't exist in ANSI.");
    }
    if (key_.isValid()) out = crypto::seal(out, key_, "text");
    if (!key_.isValid()) history::keepOld(path);
    if (!textio::writeFile(path, out, err)) return false;
    history::keep(path, out, property("quiet").toBool());
    const bool renamed = path != path_;
    metaChanged_ = false;
    diff_ = false;
    ed_->document()->setModified(false);
    setPath(path);
    if (renamed) {
        if (!userLang_) setLanguage(syntax::forFile(path, ed_->document()->firstBlock().text()), false);
        else updateService();
    } else if (lsp_) {
        lsp_->saved();
    }
    ++revision;
    updateStatus();
    return true;
}

QString TextPage::saveFilter() const {
    QStringList f;
    const auto& l = ed_->language();
    QStringList globs;
    for (auto& g : l.globs)
        if (g.startsWith("*.")) globs << g;
    if (!l.name.isEmpty() && !globs.isEmpty()) f << QString("%1 (%2)").arg(QString(l.name).replace('(', '[').replace(')', ']'), globs.join(' '));
    f << "Text documents (*.txt)" << "All files (*.*)";
    return f.join(";;");
}

QString TextPage::defaultSuffix() const { return ed_->language().suffix(); }

QJsonObject TextPage::state(const QString& dir) const {
    if (diff_ || twin_) return {};
    QJsonObject o{{"kind", "text"},
                  {"path", path_},
                  {"language", ed_->language().name},
                  {"userLang", userLang_},
                  {"wrap", ed_->wrap()},
                  {"zoom", ed_->zoom()},
                  {"enc", int(enc_)},
                  {"eol", int(eol_)},
                  {"pos", ed_->textCursor().position()},
                  {"anchor", ed_->textCursor().anchor()},
                  {"scroll", ed_->verticalScrollBar()->value()},
                  {"preview", previewOn_}};
    QJsonArray marks;
    for (int n : ed_->bookmarks()) marks.append(n);
    if (!marks.isEmpty()) o["bookmarks"] = marks;
    if (isModified() || (path_.isEmpty() && (!ed_->document()->isEmpty() || isLocked()))) {
        const QString file = uid_ + (isProtected() ? ".locked" : ".txt");
        QString err;
        const QByteArray data = isLocked() ? sealed_ : key_.isValid() ? crypto::seal(const_cast<TextPage*>(this)->contents(), key_, "text") : ed_->rawText().toUtf8();
        if (textio::writeFile(dir + "/" + file, data, &err)) {
            o["buffer"] = file;
            o["modified"] = isModified();
            o["disk"] = diskTime_.toMSecsSinceEpoch();
        } else {
            o["failed"] = true;
        }
    }
    return o;
}

void TextPage::restore(const QJsonObject& o, const QString& dir) {
    const QString path = o["path"].toString(), buffer = o["buffer"].toString();
    userLang_ = o["userLang"].toBool();
    const QString language = o.contains("language") ? o["language"].toString() : syntax::fromOldId(o["lang"].toString());
    QByteArray data;
    if (!buffer.isEmpty() && textio::readFile(dir + "/" + buffer, &data, nullptr)) {
        ed_->setLanguage(language);
        if (crypto::isSealed(data)) {
            setPath(path);
            if (o.contains("disk") && !path.isEmpty()) diskTime_ = QDateTime::fromMSecsSinceEpoch(o["disk"].toInteger());
            setSealed(data, o["modified"].toBool(true));
            return;
        }
        ed_->loadText(QString::fromUtf8(data));
        enc_ = Encoding(qBound(0, o["enc"].toInt(), 4));
        eol_ = Eol(qBound(0, o["eol"].toInt(), 2));
        setPath(path);
        if (o.contains("disk") && !path.isEmpty()) diskTime_ = QDateTime::fromMSecsSinceEpoch(o["disk"].toInteger());
        ed_->document()->setModified(o["modified"].toBool(true));
    } else if (!path.isEmpty()) {
        QString err;
        if (!load(path, &err)) emit message(QString("%1: %2").arg(QFileInfo(path).fileName(), err));
        if (userLang_) ed_->setLanguage(language);
    }
    ed_->setWrap(o["wrap"].toBool(true));
    ed_->setZoom(o["zoom"].toInt(100));
    const int end = ed_->document()->characterCount() - 1;
    QTextCursor c = ed_->textCursor();
    c.setPosition(qBound(0, o["anchor"].toInt(), end));
    c.setPosition(qBound(0, o["pos"].toInt(), end), QTextCursor::KeepAnchor);
    ed_->setTextCursor(c);
    QList<int> marks;
    for (const auto& v : o["bookmarks"].toArray()) marks << v.toInt();
    if (!marks.isEmpty()) ed_->setBookmarks(marks);
    if (o["preview"].toBool()) QTimer::singleShot(0, this, [this] { setPreview(true); });
    const int scroll = o["scroll"].toInt();
    QTimer::singleShot(0, ed_, [this, scroll] { ed_->verticalScrollBar()->setValue(scroll); });
    updateService();
    updateStatus();
}

QSize TextPage::contentSize() const { return ed_->contentSize() + QSize(0, bar_->isVisible() ? bar_->height() : 0); }

QByteArray TextPage::contents() { return textio::encode(ed_->rawText(), enc_, eol_); }

bool TextPage::setContents(const QByteArray& b) {
    const auto d = textio::decode(b);
    enc_ = d.encoding;
    eol_ = d.eol;
    ed_->setEnabled(true);
    ed_->setReadOnly(false);
    ed_->loadText(d.text);
    ed_->setWrap(!ed_->codeMode());
    refreshBars();
    updateService();
    updateStatus();
    return true;
}

void TextPage::emptyOut() {
    if (previewOn_) setPreview(false);
    find_->closeBar();
    ed_->loadText({});
    ed_->setEnabled(false);
    updateService();
    updateStatus();
}

void TextPage::setDirty(bool on) { ed_->document()->setModified(on); }

void TextPage::undo() {
    ed_->clearExtraCursors();
    if (twin_) twin_->undo();
    else ed_->undo();
}

void TextPage::redo() {
    ed_->clearExtraCursors();
    if (twin_) twin_->redo();
    else ed_->redo();
}
void TextPage::cut() { ed_->cut(); }
void TextPage::copy() { ed_->copy(); }
void TextPage::paste() { ed_->paste(); }
void TextPage::remove() { ed_->textCursor().removeSelectedText(); }
void TextPage::selectAll() { ed_->selectAll(); }
void TextPage::zoomIn() { ed_->setZoom(ed_->zoom() + 10); }
void TextPage::zoomOut() { ed_->setZoom(ed_->zoom() - 10); }
void TextPage::zoomReset() { ed_->setZoom(100); }

void TextPage::print() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title());
    QPrintDialog dlg(&printer, this);
    if (dlg.exec() != QDialog::Accepted) return;
    // black on white, whatever the screen colours are
    QTextDocument doc;
    QFont f = ed_->font();
    f.setPointSizeF(10);
    doc.setDefaultFont(f);
    doc.setPlainText(ed_->rawText());
    doc.print(&printer);
}

void TextPage::setCompact(bool on) {
    const bool was = compact_;
    compact_ = on;
    refreshBars();
    if (previewOn_ && was != on) {
        setPreview(true);
        QTimer::singleShot(0, this, &TextPage::placePreview);  // when the width is the new one
    }
    runBtn_->setToolButtonStyle(on ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    debugBtn_->setVisible(!on && Debugger::canDebug(ed_->language().name));
    crumbText_.clear();
    updateCrumbs();
}

QList<QWidget*> TextPage::statusWidgets() { return {pos_, chars_, zoom_, indent_, eolBtn_, encBtn_, langBtn_, lspBtn_}; }

void TextPage::setLanguage(const QString& name, bool byUser) {
    const bool was = ed_->codeMode();
    ed_->setLanguage(name);
    if (byUser) userLang_ = true;
    if (was != ed_->codeMode()) ed_->setWrap(!ed_->codeMode());
    updateService();
    updateStatus();
    emit titleChanged();  // the tab's icon
    emit statusChanged();
}

QString TextPage::servicePath() const {
    if (!path_.isEmpty()) return QDir::fromNativeSeparators(path_);
    const QString tmp = QDir::tempPath() + "/Freepad";
    QDir().mkpath(tmp);
    return tmp + "/" + uid_ + "." + defaultSuffix();
}

void TextPage::updateService() {
    delete lsp_;
    lsp_ = nullptr;
    ed_->setDiagnostics({});
    refreshBars();
    runBtn_->setVisible(tools::canRun(ed_->language().name));
    runBtn_->setToolTip(theme::tip("Run this file", "F5"));
    debugBtn_->setVisible(Debugger::canDebug(ed_->language().name) && !compact_);
    crumbText_.clear();
    updateCrumbs();
    symbolTimer_.start();
    if (!ed_->codeMode() || binary_ || diff_) {
        symbols_.clear();
        emit diagnosticsChanged();
        return;
    }
    if (isProtected()) return;  // nobody else gets to see it
    lsp_ = new LspDoc(ed_, servicePath(), ed_->language().name, this);
    connect(lsp_, &LspDoc::statusChanged, this, [this] {
        updateStatus();
        symbolTimer_.start();
    });
    connect(lsp_, &LspDoc::openLocation, this, &TextPage::openLocation);
    connect(lsp_, &LspDoc::foundReferences, this, &TextPage::foundReferences);
    connect(lsp_, &LspDoc::applyEdit, this, &TextPage::applyEdit);
    connect(lsp_, &LspDoc::message, this, &Page::message);
    connect(lsp_, &LspDoc::diagnosticsChanged, this, &TextPage::diagnosticsChanged);
}

void TextPage::quickFix(const QPoint& global) {
    if (!lsp_ || !lsp_->canFix()) return (void)emit message(lsp_ && lsp_->server() ? tx("This language server has no quick fixes.") : tx("Quick fixes need a language server for this language."));
    const QTextCursor c = ed_->textCursor();
    const auto [l0, c0] = ed_->lineCol(c.selectionStart());
    const auto [l1, c1] = ed_->lineCol(c.selectionEnd());
    const QPoint at = global.isNull() ? ed_->viewport()->mapToGlobal(ed_->cursorRect().bottomLeft()) : global;
    lsp_->codeActions(l0, c0, l1, c1, [this, at](const QVector<CodeAction>& list) {
        if (list.isEmpty()) return (void)emit message(tx("No quick fixes here."));
        if (list.size() && property("testing").toBool()) {  // the tests pick the first
            lsp_->applyAction(list.first());
            return;
        }
        QMenu m(this);
        QString group;
        for (auto& a : list) {
            const QString g = a.kind.section('.', 0, 0);
            if (!group.isEmpty() && g != group) m.addSeparator();
            group = g;
            QAction* x = m.addAction(g == "quickfix" || a.preferred ? theme::icon("bulb", theme::Tint::Accent) : QIcon(), QString(a.title).replace('&', "&&"));
            connect(x, &QAction::triggered, this, [this, a] {
                if (lsp_) lsp_->applyAction(a);
            });
        }
        m.exec(at);
    });
}

void TextPage::refreshSymbols() {
    auto done = [this](const QVector<Symbol>& s) {
        symbols_ = s;
        crumbText_.clear();
        updateCrumbs();
        emit symbolsChanged();
    };
    if (lsp_) lsp_->requestSymbols(done);
    else if (ed_->language().kind != syntax::Kind::Plain) done(lsp::guessSymbols(ed_->rawText(), ed_->language().name));
    else done({});
}

void TextPage::updateCrumbs() {
    if (!bar_->isVisible() && !ed_->codeMode()) return;
    QStringList parts;
    if (!path_.isEmpty()) {
        const QStringList l = QDir::fromNativeSeparators(path_).split('/');
        for (qsizetype i = qMax<qsizetype>(0, l.size() - (compact_ ? 1 : 3)); i < l.size(); ++i) parts << l[i];
    } else {
        parts << untitled_;
    }
    // the innermost thing around the cursor
    const int line = ed_->textCursor().blockNumber();
    QVector<int> chain;
    for (int i = 0; i < symbols_.size() && symbols_[i].line <= line; ++i) {
        while (!chain.isEmpty() && symbols_[chain.last()].depth >= symbols_[i].depth) chain.removeLast();
        chain << i;
    }
    if (!chain.isEmpty() && symbols_[chain.last()].endLine > 0 && symbols_[chain.last()].endLine > symbols_[chain.last()].line)
        while (!chain.isEmpty() && symbols_[chain.last()].endLine < line && symbols_[chain.last()].endLine > symbols_[chain.last()].line) chain.removeLast();
    QStringList names;
    for (int i : chain) names << symbols_[i].name;
    const QString key = parts.join('/') + "|" + names.join('/');
    if (key == crumbText_) return;
    crumbText_ = key;
    while (QLayoutItem* it = crumbs_->takeAt(0)) {
        if (it->widget()) it->widget()->deleteLater();
        delete it;
    }
    auto add = [&](const QString& text, const QIcon& icon, bool last, bool symbol) {
        if (crumbs_->count()) {
            auto* sep = new QLabel;
            sep->setPixmap(theme::pixmap("right", 8, theme::t().text3, devicePixelRatioF()));
            sep->setContentsMargins(3, 1, 3, 0);
            crumbs_->addWidget(sep);
        }
        auto* b = new QToolButton;
        b->setObjectName("crumb");
        b->setText(icon.isNull() ? text : " " + text);
        b->setFocusPolicy(Qt::NoFocus);
        if (!icon.isNull()) {
            b->setIcon(icon);
            b->setIconSize(QSize(14, 14));
            b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        if (last) b->setStyleSheet(QString("color: %1;").arg(theme::t().text.name()));
        connect(b, &QToolButton::clicked, this, &TextPage::symbolPickRequested);
        Q_UNUSED(symbol);
        crumbs_->addWidget(b);
    };
    for (int i = 0; i < parts.size(); ++i) add(parts[i], i == parts.size() - 1 ? icon() : QIcon(), i == parts.size() - 1 && chain.isEmpty(), false);
    if (!compact_)
        for (int i = 0; i < qMin<qsizetype>(3, chain.size()); ++i) add(names[i], OutlinePanel::kindIcon(symbols_[chain[i]].kind), i == chain.size() - 1, true);
    crumbs_->addStretch(1);
}

QString TextPage::fileForRun(QString* err) {
    if (isProtected()) {  // it would have to be written down in the clear
        *err = tx("Protected files can't be run.");
        return {};
    }
    if (!path_.isEmpty()) {
        // running means running what you see
        if (isModified() && !save(path_, err)) return {};
        return path_;
    }
    const QString file = servicePath();
    const QString l = ed_->language().name;
    const Eol eol = l == "MS-DOS Batch" ? Eol::CRLF : eol_;
    const Encoding enc = l == "PowerShell" ? Encoding::Utf8Bom : Encoding::Utf8;
    if (!textio::writeFile(file, textio::encode(ed_->rawText(), enc, eol), err)) return {};
    return file;
}

void TextPage::setRunning(bool on) {
    stopBtn_->setVisible(on);
    runBtn_->setEnabled(!on);
}

bool TextPage::isMarkdown() const { return ed_->language().name == "Markdown" || ed_->language().name == "R Markdown" || ed_->language().name == "Quarto"; }

QString TextPage::dataKind() const {
    const QString l = ed_->language().name, s = QFileInfo(path_).suffix().toLower();
    if (l.startsWith("CSV") || l == "TSV" || s == "csv" || s == "tsv" || s == "tab") return "csv";
    if (l.startsWith("JSON") && !l.startsWith("JSONNET", Qt::CaseInsensitive)) return "json";
    return {};
}

void TextPage::replaceRange(int from, int length, const QString& with) {
    if (ed_->isReadOnly()) return;
    const int end = ed_->document()->characterCount() - 1;
    QTextCursor c(ed_->document());
    c.setPosition(qBound(0, from, end));
    c.setPosition(qBound(0, from + length, end), QTextCursor::KeepAnchor);
    c.insertText(with);
    updatePreview();
}

void TextPage::refreshBars() {
    bar_->setVisible((ed_->codeMode() || dataKind() == "csv") && !diff_);
    panelBtn_->setVisible(ed_->codeMode());
    mdBar_->setVisible(isMarkdown() && !diff_ && !compact_);
    const QString kind = dataKind();
    dataBtn_->setVisible(!kind.isEmpty() && !diff_);
    theme::setButtonIcon(dataBtn_, kind == "json" ? "bullets2" : "table");
    dataBtn_->setToolTip(theme::tip(kind == "json" ? "As a tree" : "As a table", "Ctrl+Shift+V"));
    if (previewOn_ && (isMarkdown() ? QString() : kind.isEmpty() ? QString("-") : kind) != dataWas_) setPreview(false);
}

void TextPage::placePreview() {
    if (!previewOn_ || (dataWas_.isEmpty() ? !view_ : !data_)) return;
    const int w = vsplit_->width(), left = qRound(w * share_);
    // in a small window the page takes all of it
    QList<int> sizes(vsplit_->count(), 0);
    sizes[0] = compact_ ? 0 : left;
    const int at = vsplit_->indexOf(dataWas_.isEmpty() ? static_cast<QWidget*>(view_) : data_);
    if (at > 0) sizes[at] = w - sizes[0];
    vsplit_->setSizes(sizes);
    ed_->setVisible(!compact_);
}

void TextPage::setPreview(bool on) {
    const QString kind = isMarkdown() ? QString() : dataKind();
    if (on && !isMarkdown() && kind.isEmpty()) return;
    motion::Change change(vsplit_, on != previewOn_ && !compact_);
    QWidget* shown = dataWas_.isEmpty() ? static_cast<QWidget*>(view_) : data_;
    const QRect was = shown ? shown->geometry() : QRect();
    previewOn_ = on;
    previewBtn_->setChecked(on);
    dataBtn_->setChecked(on);
    if (on && !kind.isEmpty()) {
        if (view_) view_->hide();
        if (data_ && dataWas_ != kind) {
            delete data_;
            data_ = nullptr;
        }
        if (!data_) {
            data_ = kind == "csv" ? static_cast<DataView*>(new CsvView) : new JsonView;
            data_->setMinimumWidth(160);
            vsplit_->addWidget(data_);
            connect(data_, &DataView::replace, this, &TextPage::replaceRange);
            connect(data_, &DataView::showPlace, this, [this](int from, int length) {
                QTextCursor c(ed_->document());
                const int end = ed_->document()->characterCount() - 1;
                c.setPosition(qBound(0, from, end));
                c.setPosition(qBound(0, from + length, end), QTextCursor::KeepAnchor);
                ed_->reveal(from);
                ed_->setTextCursor(c);
            });
        }
        dataWas_ = kind;
        data_->show();
        placePreview();
        updatePreview();
        if (change.wanted()) change.panel(Qt::RightEdge, [this] { return data_->geometry(); }, true);
        emit statusChanged();
        return;
    }
    if (data_) data_->hide();
    if (!dataWas_.isEmpty() && !on) {
        ed_->show();
        if (change.wanted()) change.panel(Qt::RightEdge, [was] { return was; }, false);
        dataWas_.clear();
        emit statusChanged();
        return;
    }
    dataWas_.clear();
    if (on && !view_) {
        view_ = new MarkdownView;
        vsplit_->addWidget(view_);
        connect(view_, &MarkdownView::linkClicked, this, &TextPage::linkActivated);
        connect(view_, &MarkdownView::checkToggled, this, [this](int index) {
            static const QRegularExpression re(R"(^\s*(?:[-*+]|\d+[.)])\s+\[[ xX]\])");
            int n = 0;
            bool fence = false;
            for (QTextBlock b = ed_->document()->begin(); b.isValid(); b = b.next()) {
                if (b.text().trimmed().startsWith("```")) fence = !fence;
                if (!fence && re.match(b.text()).hasMatch() && n++ == index) {
                    ed_->toggleCheck(b.blockNumber());
                    return;
                }
            }
        });
        connect(ed_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int x) {
            if (!previewOn_) return;
            auto* a = ed_->verticalScrollBar();
            auto* b = view_->verticalScrollBar();
            if (a->maximum() > 0) b->setValue(int(double(x) / a->maximum() * b->maximum()));
        });
    }
    if (view_) view_->setVisible(on);
    if (on) {
        placePreview();
        updatePreview();
    } else {
        ed_->show();
    }
    if (change.wanted()) change.panel(Qt::RightEdge, on ? std::function<QRect()>([this] { return view_->geometry(); }) : [was] { return was; }, on);
    emit statusChanged();
}

void TextPage::updatePreview() {
    if (previewOn_ && !dataWas_.isEmpty() && data_) return data_->setText(ed_->rawText());
    if (previewOn_ && view_) view_->setSource(ed_->rawText(), path_.isEmpty() ? QString() : QFileInfo(path_).absolutePath());
}

void TextPage::format(const QString& what) {
    // asking for formatting makes a plain note a Markdown note
    if (ed_->language().name.isEmpty() && !ed_->isReadOnly()) {
        setLanguage("Markdown", true);
        refreshBars();
    }
    if (what == "bold") markdown::wrap(ed_, "**");
    else if (what == "italic") markdown::wrap(ed_, "*");
    else if (what == "strike") markdown::wrap(ed_, "~~");
    else if (what == "code") {
        if (ed_->textCursor().selectedText().contains(QChar::ParagraphSeparator)) markdown::codeBlock(ed_);
        else markdown::wrap(ed_, "`");
    } else if (what.size() == 2 && what[0] == 'h') markdown::heading(ed_, what.mid(1).toInt());
    else if (what == "list") markdown::list(ed_, "-");
    else if (what == "numbers") markdown::list(ed_, "1.");
    else if (what == "check") markdown::list(ed_, "- [ ]");
    else if (what == "quote") markdown::list(ed_, ">");
    else if (what == "link") markdown::link(ed_, {}, false);
    else if (what == "table") markdown::table(ed_, 3, 2);
    else if (what == "rule") markdown::rule(ed_);
    else if (what == "image") {
        const QString f = QFileDialog::getOpenFileName(this, tx("Picture"), path_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : QFileInfo(path_).absolutePath(), tx("Pictures") + " (*.png *.jpg *.jpeg *.gif *.bmp)");
        if (!f.isEmpty()) notepics::insert(this, f);
    }
}

int TextPage::words() const {
    static const QRegularExpression re(R"([\w'’-]*\w)");
    const QTextCursor c = ed_->textCursor();
    const QString s = c.hasSelection() ? c.selectedText() : ed_->toPlainText();
    int n = 0;
    auto it = re.globalMatchView(s);
    while (it.hasNext()) {
        it.next();
        ++n;
    }
    return n;
}

void TextPage::goToDialog() {
    bool ok = false;
    const int n = QInputDialog::getInt(this, "Go to line", "Line number:", ed_->textCursor().blockNumber() + 1, 1, ed_->blockCount(), 1, &ok);
    if (ok) ed_->goTo(n - 1);
}

void TextPage::renameSymbol() {
    const auto [line, col] = ed_->lineCol(ed_->textCursor().position());
    const QString w = ed_->wordAt(ed_->textCursor().position());
    if (w.isEmpty() || !lsp_) return;
    bool ok = false;
    const QString n = QInputDialog::getText(this, "Rename", QString("New name for “%1”:").arg(w), QLineEdit::Normal, w, &ok).trimmed();
    if (ok && !n.isEmpty() && n != w) lsp_->rename(line, col, n);
}

void TextPage::showDiff(const QString& title, const QString& text) {
    diff_ = true;
    untitled_ = title;
    ed_->setLanguage("Diff");
    ed_->loadText(text.isEmpty() ? QString("No differences.") : text);
    ed_->setReadOnly(true);
    updateService();
    emit titleChanged();
}

void TextPage::setEol(Eol e) {
    if (e == eol_) return;
    eol_ = e;
    metaChanged_ = true;
    ++revision;
    updateStatus();
    emit titleChanged();
}

void TextPage::setEncoding(Encoding e) {
    if (e == enc_) return;
    enc_ = e;
    metaChanged_ = true;
    ++revision;
    updateStatus();
    emit titleChanged();
}

void TextPage::updateStatus() {
    const QTextCursor c = ed_->textCursor();
    pos_->setText(ed_->cursorCount() > 1 ? tx("%1 cursors").arg(ed_->cursorCount()) : tx("Ln %L1, Col %L2").arg(c.blockNumber() + 1).arg(c.positionInBlock() + 1));
    const int total = ed_->document()->characterCount() - 1;
    if (c.hasSelection()) {
        const int n = c.selectionEnd() - c.selectionStart();
        chars_->setText(n < 200000 && !ed_->codeMode() ? tx("%L1 words, %L2 selected").arg(words()).arg(n) : tx("%L1 selected").arg(n));
    } else {
        if (wordRev_ != ed_->document()->revision() && !ed_->codeMode()) wordTimer_.start();
        chars_->setText(tx(wordCount_ == 1 ? "%L1 word, %L2 characters" : "%L1 words, %L2 characters").arg(wordCount_).arg(total));
        const int minutes = qRound(wordCount_ / 220.0);
        chars_->setToolTip(minutes < 1 ? tx("Less than a minute to read") : minutes == 1 ? tx("About a minute to read") : tx("About %1 minutes to read").arg(minutes));
    }
    chars_->setVisible(!ed_->codeMode() || c.hasSelection());
    zoom_->setText(QString("%1%").arg(ed_->zoom()));
    zoom_->setVisible(!ed_->codeMode() || ed_->zoom() != 100);
    indent_->setText(ed_->useSpaces() ? tx("Spaces: %1").arg(ed_->tabWidth()) : tx("Tabs: %1").arg(ed_->tabWidth()));
    indent_->setVisible(ed_->codeMode());
    eolBtn_->setText(eol_ == Eol::CRLF ? "CRLF" : eol_ == Eol::LF ? "LF" : "CR");
    encBtn_->setText(textio::encodingName(enc_));
    langBtn_->setText(ed_->language().title());
    const QString s = lsp_ ? lsp_->status() : QString();
    lspBtn_->setText(s);
    lspBtn_->setVisible(!s.isEmpty());
}
