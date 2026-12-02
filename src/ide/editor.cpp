#include <QColorDialog>
#include "../access.h"
#include "editor.h"

#include "caret.h"
#include "spacedlayout.h"

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QWheelEvent>
#include <algorithm>

#include "../markdown.h"
#include "../i18n.h"
#include "../theme.h"
#include "stickylines.h"
#include "snippets.h"
#include "swatches.h"

using theme::t;

Editor::Look Editor::look;
std::function<void(QKeyEvent*)> Editor::tap;

namespace {
const QString OPEN = "([{", CLOSE = ")]}";
constexpr qsizetype HUGE_FILE = 3'000'000;
constexpr int MAP_W = 92;

QColor mixed(const QColor& a, const QColor& b, double k) {
    return QColor(int(a.red() + (b.red() - a.red()) * k), int(a.green() + (b.green() - a.green()) * k), int(a.blue() + (b.blue() - a.blue()) * k));
}

class Gutter : public QWidget {
public:
    explicit Gutter(Editor* e) : QWidget(e), ed_(e) {
        setCursor(Qt::ArrowCursor);
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent* e) override { ed_->paintGutter(e); }
    void contextMenuEvent(QContextMenuEvent* e) override {
        if (ed_->takesBreakpoints) emit ed_->breakpointMenu(ed_->cursorForPosition(QPoint(0, e->pos().y() - ed_->viewport()->y())).blockNumber(), e->globalPos());
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) press(e);
    }
    void press(QMouseEvent* e) { ed_->gutterPress(e->position().toPoint(), e->modifiers() & Qt::ShiftModifier); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton && !fold_) ed_->gutterPress(e->position().toPoint(), true);
        else ed_->gutterMove(e->position().toPoint());
    }
    void leaveEvent(QEvent*) override { ed_->gutterMove(QPoint(-1, -1)); }
    void wheelEvent(QWheelEvent* e) override { QCoreApplication::sendEvent(ed_->viewport(), e); }

private:
    Editor* ed_;
    bool fold_ = false;
};
}  // namespace

static QFont inlayFont(const QFont& f) {
    QFont s = f;
    s.setPointSizeF(qMax(5.0, f.pointSizeF() * .84));
    return s;
}

static double inlayWidth(const QFont& f, const QString& text) { return QFontMetricsF(inlayFont(f)).horizontalAdvance(text) + 12; }

// LSP's kinds of words, in the theme's colours; -1 leaves the engine's own
static int semanticStyle(const SemToken& k) {
    using T = KSyntaxHighlighting::Theme;
    switch (k.type) {
    case 0: return T::Preprocessor;                                   // namespace
    case 1: case 2: case 3: case 4: case 5: case 6: return T::DataType;  // types, classes, enums, interfaces, structs, type parameters
    case 7: return T::Variable;                                       // parameter
    case 8: return k.mods & 1 ? T::Constant : -1;                     // variable; constant when read-only
    case 9: return T::Attribute;                                      // property
    case 10: return T::Constant;                                      // enum member
    case 12: case 13: return T::Function;                             // function, method
    case 14: return T::Preprocessor;                                  // macro
    case 22: return T::Annotation;                                    // decorator
    default: return -1;
    }
}

class SyntaxHl : public KSyntaxHighlighting::SyntaxHighlighter {
public:
    using SyntaxHighlighter::SyntaxHighlighter;
    bool off = false;
    Editor* ed = nullptr;

protected:
    void highlightBlock(const QString& text) override {
        if (off || text.size() > 12000 || !definition().isValid()) return;
        SyntaxHighlighter::highlightBlock(text);
        if (!ed) return;
        const int line = currentBlock().blockNumber();
        if (Editor::look.semantic) {
            const auto it = ed->sem_.constFind(line);
            if (it != ed->sem_.constEnd())
                for (auto& k : *it) {
                    const int style = semanticStyle(k);
                    if (style < 0 || k.col + k.length > text.size()) continue;
                    QTextCharFormat f = format(k.col);
                    f.setForeground(ed->styleColor(style));
                    if (k.mods & 32) f.setFontStrikeOut(true);  // deprecated
                    setFormat(k.col, k.length, f);
                }
        }
        if (Editor::look.swatches && ed->codeMode() && text.size() < 4000)
            for (auto& s : swatches::in(text, ed->style_)) {  // room for the colour before it
                if (s.col < 1) continue;
                QTextCharFormat f = format(s.col - 1);
                f.setFontLetterSpacingType(QFont::AbsoluteSpacing);
                f.setFontLetterSpacing(ed->swatchRoom());
                setFormat(s.col - 1, 1, f);
            }
        if (Editor::look.inlays) {
            const auto it = ed->inlays_.constFind(line);
            if (it != ed->inlays_.constEnd())
                for (auto& h : *it) {
                    if (h.col < 1 || h.col > text.size()) continue;
                    QTextCharFormat f = format(h.col - 1);
                    f.setFontLetterSpacingType(QFont::AbsoluteSpacing);
                    f.setFontLetterSpacing(inlayWidth(ed->font(), h.text));
                    setFormat(h.col - 1, 1, f);
                }
        }
    }
};

// The document, very small, at the right edge.
class Minimap : public QWidget {
public:
    explicit Minimap(Editor* e) : QWidget(e), ed_(e) { setCursor(Qt::ArrowCursor); }

protected:
    static constexpr double LINE = 2.6;

    int firstLine() const {
        const int total = ed_->blockCount(), room = int(height() / LINE);
        if (total <= room) return 0;
        const auto* sb = ed_->verticalScrollBar();
        return sb->maximum() > 0 ? int(double(total - room) * sb->value() / sb->maximum()) : 0;
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), t().editor);
        const QTextBlock top = ed_->firstVisibleBlock();
        const int visible = qMax(1, ed_->viewport()->height() / qMax(1, ed_->fontMetrics().lineSpacing()));
        const int first = firstLine();
        QColor fallback = t().text;
        int n = 0;
        for (QTextBlock b = ed_->document()->findBlockByNumber(first); b.isValid(); b = b.next(), ++n) {
            const double y = n * LINE;
            if (y > height()) break;
            const QString s = b.text();
            if (s.trimmed().isEmpty()) continue;
            auto bar = [&](int from, int len, QColor c) {
                const double x = 6 + qMin(from, 110) * .72;
                const double w = qMin(double(width() - 6 - x), len * .72);
                if (w <= 0) return;
                c.setAlpha(150);
                p.fillRect(QRectF(x, y, w, LINE - 1), c);
            };
            // colour the runs of text, not the spaces between them
            const auto formats = b.layout()->formats();
            int i = 0;
            while (i < s.size() && i < 120) {
                if (s[i].isSpace()) {
                    ++i;
                    continue;
                }
                int e = i;
                while (e < s.size() && !s[e].isSpace()) ++e;
                QColor c = fallback;
                for (auto& f : formats)
                    if (i >= f.start && i < f.start + f.length && f.format.hasProperty(QTextFormat::ForegroundBrush)) c = f.format.foreground().color();
                bar(i, e - i, c);
                i = e;
            }
        }
        for (auto& d : std::as_const(ed_->diags_)) {
            const double y = (d.line - first) * LINE;
            if (y < 0 || y > height() || d.severity > 2) continue;
            p.fillRect(QRectF(width() - 5, y - 1, 5, 3), d.severity == 1 ? t().bad : t().warn);
        }
        QColor v = t().text;
        v.setAlpha(underMouse() ? 30 : 18);
        p.fillRect(QRectF(0, (top.blockNumber() - first) * LINE, width(), visible * LINE), v);
    }

    void go(double y) {
        const int line = firstLine() + int(y / LINE);
        const int visible = ed_->viewport()->height() / qMax(1, ed_->fontMetrics().lineSpacing());
        const QTextBlock b = ed_->document()->findBlockByNumber(qBound(0, line - visible / 2, ed_->blockCount() - 1));
        ed_->verticalScrollBar()->setValue(b.firstLineNumber());
    }
    void mousePressEvent(QMouseEvent* e) override { go(e->position().y()); }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton) go(e->position().y());
    }
    void wheelEvent(QWheelEvent* e) override { QCoreApplication::sendEvent(ed_->viewport(), e); }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    Editor* ed_;
};

Editor::Editor(QWidget* parent) : QPlainTextEdit(parent), mathIn_(this, [this] { viewport()->update(); }, 1), lang_(&syntax::lang({})), flash_(this, [this] { viewport()->update(flashRect()); }) {
    setObjectName("editor");
    setFrameShape(QFrame::NoFrame);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    auto* d = new QTextDocument(this);
    spaced_ = new SpacedLayout(d);
    d->setDocumentLayout(spaced_);
    setDocument(d);
    setCursorWidth(access::opt().caret);
    // changing the margin later would be an undo step and mark the text as edited
    document()->setDocumentMargin(8);
    document()->setUndoRedoEnabled(false);
    document()->setUndoRedoEnabled(true);
    document()->setModified(false);
    glide_ = new GlideCaret(this);
    gutter_ = new Gutter(this);
    sticky_ = new StickyLines(this);
    map_ = new Minimap(this);
    hl_ = new SyntaxHl(document());
    hl_->ed = this;
    popup_ = new CompletionPopup(this);
    hoverBox_ = new InfoPopup(this);
    sigBox_ = new InfoPopup(this);
    connect(popup_, &CompletionPopup::chosen, this, &Editor::acceptCompletion);

    conflictTimer_.setSingleShot(true);
    conflictTimer_.setInterval(120);
    connect(&conflictTimer_, &QTimer::timeout, this, [this] {
        const bool c = document()->characterCount() < 3'000'000 && !document()->find("<<<<<<< ", 0, QTextDocument::FindCaseSensitively).isNull();
        if (c == conflicts_) return;
        conflicts_ = c;
        viewport()->update();
    });
    connect(document(), &QTextDocument::contentsChanged, &conflictTimer_, qOverload<>(&QTimer::start));
    extraTimer_.setSingleShot(true);
    extraTimer_.setInterval(30);
    connect(&extraTimer_, &QTimer::timeout, this, &Editor::updateExtra);
    hoverTimer_.setSingleShot(true);
    hoverTimer_.setInterval(380);
    connect(&hoverTimer_, &QTimer::timeout, this, [this] {
        if (!viewport()->underMouse() || popup_->isVisible() || !codeMode()) return;
        const QTextCursor c = cursorForPosition(hoverAt_);
        const QRect r = cursorRect(c);
        if (hoverAt_.x() > r.right() + 14 || qAbs(hoverAt_.y() - r.center().y()) > r.height()) return;
        const auto [line, col] = lineCol(c.position());
        QString html;
        for (auto& d : std::as_const(diags_)) {
            const bool in = (line > d.line || (line == d.line && col >= d.col)) && (line < d.endLine || (line == d.endLine && col <= d.endCol));
            if (!in) continue;
            const QColor k = d.severity == 1 ? t().bad : d.severity == 2 ? t().warn : t().info;
            html += QString("<p style='margin:0 0 4px 0'><span style='color:%1'>●</span> %2%3</p>").arg(k.name(), d.message.toHtmlEscaped().replace('\n', "<br>"),
                d.source.isEmpty() ? QString() : QString(" <span style='color:%1'>%2</span>").arg(t().text3.name(), d.source.toHtmlEscaped()));
        }
        if (!html.isEmpty()) hoverBox_->showHtml(html, viewport()->mapToGlobal(hoverAt_), false);
        else if (look.hover && !wordAt(c.position()).isEmpty()) emit hoverWanted(line, col, ++request_);
    });
    blink_.setInterval(QApplication::cursorFlashTime() > 0 ? QApplication::cursorFlashTime() / 2 : 500);
    connect(&blink_, &QTimer::timeout, this, [this] {
        caretOn_ = !caretOn_;
        viewport()->update();
    });
    connect(this, &QPlainTextEdit::blockCountChanged, this, &Editor::updateGutter);
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& r, int dy) {
        if (dy) gutter_->scroll(0, dy);
        else gutter_->update(0, r.y(), gutter_->width(), r.height());
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        if (!ghost_.isEmpty() && textCursor().position() != ghostAt_) setGhost({});
        if (access::opt().lineSpacing > 100)  // Qt doesn't count the room above the line when it scrolls to it
            QTimer::singleShot(0, this, [this] {
                if (cursorRect().bottom() > viewport()->height() && cursorRect().top() > 0) verticalScrollBar()->setValue(verticalScrollBar()->value() + 1);
            });
        extraTimer_.start();
        if (look.spelling) markTimer_.start();
        gutter_->update();
        const QTextBlock b = textCursor().block();
        if (!b.isVisible()) reveal(textCursor().position());
        if (popup_->isVisible() && wordBeforeCursor().isEmpty() && popup_->property("word").toBool()) popup_->hide();
        if (sigBox_->isVisible() && textCursor().blockNumber() != sigBox_->property("line").toInt()) sigBox_->hide();
    });
    connect(document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (removed || added) {
            changes_.clear();
            map_->update();
        }
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this] {
        hl_->setTheme(syntax::theme());
        hl_->rehighlight();
        applyLook();
    });
    markTimer_.setSingleShot(true);
    markTimer_.setInterval(260);
    connect(&markTimer_, &QTimer::timeout, this, &Editor::refreshMarks);
    connect(document(), &QTextDocument::contentsChange, this, [this](int at, int removed, int added) {
        if (!removed && !added) return;
        const int now = blockCount();
        if (now != lines_) shiftLines(at, now - lines_);
        lines_ = now;
        markTimer_.start();
    });
    tab_ = look.tab;
    spaces_ = look.spaces;
    applyLook();
}

Editor::~Editor() { hideHelp(); }

void Editor::setLanguage(const QString& name) {
    lang_ = &syntax::lang(name);
    style_ = swatches::styleLanguage(lang_->name);
    hideHelp();
    clearExtraCursors();
    unfoldAll();
    const bool mod = document()->isModified();
    hl_->setTheme(syntax::theme());
    hl_->setDefinition(syntax::definition(lang_->name));
    document()->setModified(mod);
    diags_.clear();
    applyLook();
    emit languageChanged();
}

QString Editor::rawText() const {
    QString s = document()->toRawText();
    s.replace(QChar::ParagraphSeparator, '\n');
    s.replace(QChar(0xfdd0), '\n');
    s.replace(QChar(0xfdd1), '\n');
    return s;
}

void Editor::loadText(const QString& s) {
    clearExtraCursors();
    hl_->off = s.size() > HUGE_FILE;
    setPlainText(s);
    document()->setModified(false);
    detectIndent(s);
    applyLook();
}

void Editor::detectIndent(const QString& s) {
    tab_ = look.tab;
    spaces_ = look.spaces;
    int tabs = 0, two = 0, four = 0, eight = 0, seen = 0, prev = 0;
    qsizetype i = 0;
    while (i < s.size() && seen < 400) {
        qsizetype e = s.indexOf('\n', i);
        if (e < 0) e = s.size();
        int n = 0;
        if (i < e && s[i] == '\t') ++tabs;
        else {
            while (i + n < e && s[i + n] == ' ') ++n;
            if (i + n < e) {
                const int step = qAbs(n - prev);
                if (step == 2) ++two;
                else if (step == 4) ++four;
                else if (step == 8) ++eight;
                if (n || step) ++seen;
                prev = n;
            }
        }
        i = e + 1;
    }
    if (tabs > two + four + eight && tabs > 1) spaces_ = false;
    else if (two + four + eight > 2) {
        spaces_ = true;
        tab_ = two > four && two > eight ? 2 : eight > four ? 8 : 4;
    }
}

void Editor::setIndent(int width, bool spaces) {
    tab_ = qBound(1, width, 16);
    spaces_ = spaces;
    applyLook();
}

void Editor::applyLook() {
    const bool code = lang_->kind != syntax::Kind::Plain && lang_->kind != syntax::Kind::Prose;
    QFont f;
    const auto& ac = access::opt();
    f.setFamilies({code ? look.codeFont : ac.readingFont.isEmpty() ? look.noteFont : ac.readingFont});
    if (ac.letterSpacing != 100) f.setLetterSpacing(QFont::PercentageSpacing, ac.letterSpacing);
    if (ac.wordSpacing) f.setWordSpacing(ac.wordSpacing);
    f.setPointSizeF(qMax(4.0, (code ? look.codeSize : look.noteSize) * zoom_ / 100.0));
    if (code) f.setStyleHint(QFont::Monospace);
    setFont(f);
    setTabStopDistance(QFontMetricsF(f).horizontalAdvance(' ') * tab_);
    QTextOption opt = document()->defaultTextOption();
    QTextOption::Flags fl = opt.flags();
    fl.setFlag(QTextOption::ShowTabsAndSpaces, look.whitespace);
    opt.setFlags(fl);
    document()->setDefaultTextOption(opt);
    setCursorWidth(ac.caret);
    if (glide_) glide_->refresh();
    if (spacing_ != ac.lineSpacing) {
        spacing_ = ac.lineSpacing;
        spaced_->relayout();
    }
    updateGutter();
    extraTimer_.start();
    markTimer_.start();
    if (sticky_) sticky_->place();
    viewport()->update();
}

void Editor::setZoom(int percent) {
    percent = qBound(20, percent, 500);
    if (percent == zoom_) return;
    zoom_ = percent;
    applyLook();
    emit zoomChanged(zoom_);
}

void Editor::setWrap(bool on) { setLineWrapMode(on ? WidgetWidth : NoWrap); }

// ---------------------------------------------------------------- gutter
int Editor::foldColumn() const { return codeMode() && look.folding ? 16 : 0; }

int Editor::gutterWidth() const {
    const bool show = codeMode() ? look.lineNumbers : look.noteLineNumbers;
    if (!show && !lineLabel) return (codeMode() ? foldColumn() : 0) + gutterLeft();
    int digits = 2;
    for (int n = blockCount(); n >= 100; n /= 10) ++digits;
    return qMax(22, gutterLeft() + 6) + fontMetrics().horizontalAdvance('9') * digits + qMax(8, foldColumn());
}

void Editor::updateGutter() {
    if (!gutter_ || !map_) return;
    const int w = gutterWidth();
    const bool map = codeMode() && look.minimap && width() > 620;
    // notes get some air at the left instead of line numbers
    setViewportMargins(w ? w : codeMode() ? 0 : qMin(16, width() / 30), codeMode() ? 4 : 6, map ? MAP_W : 0, 0);
    const QRect cr = contentsRect();
    gutter_->setGeometry(cr.left(), cr.top(), w, cr.height());
    gutter_->setVisible(w > 0);
    map_->setVisible(map);
    map_->setGeometry(cr.right() - MAP_W - (verticalScrollBar()->isVisible() ? verticalScrollBar()->width() : 0) + 1, cr.top(), MAP_W, cr.height());
    gutter_->update();
    if (sticky_) sticky_->place();
}

void Editor::resizeEvent(QResizeEvent* e) {
    QPlainTextEdit::resizeEvent(e);
    updateGutter();
}

void Editor::paintGutter(QPaintEvent* e) {
    QPainter p(gutter_);
    p.fillRect(e->rect(), t().editor);
    p.setRenderHint(QPainter::Antialiasing);
    const int top0 = viewport()->y() - contentsRect().top();
    const int cur = textCursor().blockNumber(), fold = foldColumn(), w = gutter_->width();
    const bool numbers = w > fold + gutterLeft() + 4;
    QSet<int> marked;
    for (auto& c : std::as_const(bookmarks_)) marked << c.blockNumber();
    QTextBlock b = firstVisibleBlock();
    qreal top = blockBoundingGeometry(b).translated(contentOffset()).top() + top0;
    QMap<int, int> marks;  // the worst message per line
    for (auto& d : std::as_const(diags_)) marks[d.line] = marks.contains(d.line) ? qMin(marks[d.line], d.severity) : d.severity;
    const QFontMetrics fm = fontMetrics();
    const double room = access::lineExtra(fm.height()) / 2;
    while (b.isValid() && top <= e->rect().bottom()) {
        const qreal h = blockBoundingRect(b).height();
        top += room;
        if (b.isVisible() && top + h >= e->rect().top()) {
            const int n = b.blockNumber();
            if (numbers) {
                p.setFont(font());
                const int sev = marks.value(n, 9);
                p.setPen(sev == 1 ? t().bad : sev == 2 ? t().warn : n == cur ? t().text : t().text3);
                p.drawText(QRectF(0, top, w - fold - 8, fm.height()), Qt::AlignRight, lineLabel ? lineLabel(n) : QString::number(n + 1));
            }
            const double mid = top + fm.height() / 2.0;
            if (marked.contains(n)) {
                p.setPen(Qt::NoPen);
                p.setBrush(t().info);
                QPainterPath flag;
                flag.moveTo(3, mid - 5);
                flag.lineTo(11, mid - 5);
                flag.lineTo(11, mid + 5);
                flag.lineTo(7, mid + 1.5);
                flag.lineTo(3, mid + 5);
                flag.closeSubpath();
                p.drawPath(flag);
            }
            const auto bp = breaks_.constFind(n);
            if (bp != breaks_.constEnd() || n == hoverBreak_) {
                QColor red("#e5484d");
                if (bp == breaks_.constEnd()) red.setAlpha(90);
                p.setPen(bp != breaks_.constEnd() && (*bp == 1 || *bp == 3) ? QPen(red, 1.4) : QPen(Qt::NoPen));
                p.setBrush(bp != breaks_.constEnd() && (*bp == 1 || *bp == 3) ? QBrush(Qt::NoBrush) : QBrush(red));
                p.drawEllipse(QPointF(9, mid), 4.6, 4.6);
                if (bp != breaks_.constEnd() && *bp == 2) {
                    p.setPen(QPen(Qt::white, 1.4));
                    p.drawLine(QPointF(7, mid - 1.2), QPointF(11, mid - 1.2));
                    p.drawLine(QPointF(7, mid + 1.6), QPointF(11, mid + 1.6));
                }
            }
            if (n == execLine_) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor("#f5c542"));
                QPainterPath arrow;
                arrow.moveTo(4, mid - 4);
                arrow.lineTo(9, mid - 4);
                arrow.lineTo(14, mid);
                arrow.lineTo(9, mid + 4);
                arrow.lineTo(4, mid + 4);
                arrow.closeSubpath();
                p.drawPath(arrow);
            }
            const char ch = changes_.value(n, 0);
            if (ch) {
                p.setPen(Qt::NoPen);
                p.setBrush(ch == 'a' ? t().good : ch == 'm' ? t().info : t().bad);
                if (ch == 'd') p.drawRect(QRectF(w - 3, top - 1.5, 3, 4));
                else p.drawRect(QRectF(w - 3, top, 2.5, h));
            }
            if (fold && foldable(b)) {
                const bool closed = folded(b);
                if (closed || gutter_->underMouse())
                    theme::paintIcon(&p, QRectF(w - fold - 1, top + (fm.height() - 9) / 2.0, 9, 9), closed ? "right" : "down",
                                     n == foldHover_ || closed ? t().accentText : t().text3);
            }
        }
        top += h - room;
        b = b.next();
    }
}

void Editor::gutterMove(QPoint p) {
    int line = -1;
    if (p.x() >= gutter_->width() - foldColumn() - 4) line = cursorForPosition(QPoint(0, p.y() - viewport()->y())).blockNumber();
    foldHover_ = line;
    hoverBreak_ = takesBreakpoints && p.x() >= 0 && p.x() < 20 ? cursorForPosition(QPoint(0, p.y() - viewport()->y())).blockNumber() : -1;
    gutter_->setCursor(hoverBreak_ >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    gutter_->update();
}

void Editor::gutterPress(QPoint p, bool extend) {
    const QTextCursor hit = cursorForPosition(QPoint(0, p.y() - viewport()->y()));
    if (!extend && takesBreakpoints && p.x() < 20) return emit breakpointToggled(hit.blockNumber());
    if (!extend && foldColumn() && p.x() >= gutter_->width() - foldColumn() - 4 && foldable(hit.block())) return toggleFold(hit.block());
    QTextCursor c = textCursor();
    if (!extend) {
        c.setPosition(hit.block().position());
        c.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor);
        if (c.position() == hit.block().position()) c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    } else {
        const bool down = hit.block().position() >= c.anchor();
        c.setPosition(down ? hit.block().position() + hit.block().length() - 1 : hit.block().position(), QTextCursor::KeepAnchor);
    }
    setTextCursor(c);
    setFocus();
}

// ---------------------------------------------------------------- folding
QTextBlock Editor::foldEnd(const QTextBlock& b, bool* keepLast) const {
    *keepLast = true;
    if (hl_->startsFoldingRegion(b)) {
        const QTextBlock e = hl_->findFoldingRegionEnd(b);
        if (e.isValid() && e.blockNumber() > b.blockNumber() + 1) return e;
        if (e.isValid() && !lang_->indentFolds) return {};
    }
    if (lang_->indentFolds) {
        *keepLast = false;
        const int base = indentOf(b.text());
        QTextBlock last;
        for (QTextBlock n = b.next(); n.isValid(); n = n.next()) {
            if (n.text().trimmed().isEmpty()) continue;
            if (indentOf(n.text()) <= base) break;
            last = n;
        }
        return last;
    }
    return {};
}

bool Editor::foldable(const QTextBlock& b) const {
    if (!codeMode() || !look.folding || hl_->off) return false;
    if (hl_->startsFoldingRegion(b)) {
        bool k;
        return foldEnd(b, &k).isValid();
    }
    if (!lang_->indentFolds || b.text().trimmed().isEmpty()) return false;
    QTextBlock n = b.next();
    for (int i = 0; n.isValid() && n.text().trimmed().isEmpty() && i < 20; ++i) n = n.next();
    return n.isValid() && indentOf(n.text()) > indentOf(b.text());
}

bool Editor::folded(const QTextBlock& b) const { return b.next().isValid() && !b.next().isVisible(); }

void Editor::refreshFolds(const QTextBlock& from) {
    document()->markContentsDirty(from.position(), document()->characterCount() - from.position());
    auto* l = static_cast<QPlainTextDocumentLayout*>(document()->documentLayout());
    l->requestUpdate();
    emit l->documentSizeChanged(l->documentSize());
    viewport()->update();
    gutter_->update();
}

void Editor::toggleFold(const QTextBlock& b) {
    const bool open = folded(b);
    if (open) {
        for (QTextBlock n = b.next(); n.isValid() && !n.isVisible(); n = n.next()) {
            n.setVisible(true);
            n.setLineCount(qMax(1, n.layout()->lineCount()));
        }
    } else {
        bool keep;
        const QTextBlock end = foldEnd(b, &keep);
        if (!end.isValid()) return;
        const int last = keep ? end.blockNumber() - 1 : end.blockNumber();
        for (QTextBlock n = b.next(); n.isValid() && n.blockNumber() <= last; n = n.next()) {
            n.setVisible(false);
            n.setLineCount(0);
        }
        QTextCursor c = textCursor();
        if (!c.block().isVisible()) {
            c.setPosition(b.position() + b.length() - 1);
            setTextCursor(c);
        }
    }
    refreshFolds(b);
}

void Editor::foldAll() {
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next())
        if (b.isVisible() && !folded(b) && foldable(b)) toggleFold(b);
}

void Editor::unfoldAll() {
    bool any = false;
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next())
        if (!b.isVisible()) {
            b.setVisible(true);
            b.setLineCount(qMax(1, b.layout()->lineCount()));
            any = true;
        }
    if (any) refreshFolds(document()->begin());
}

void Editor::reveal(int position) {
    QTextBlock b = document()->findBlock(position);
    if (b.isVisible()) return;
    QTextBlock head = b;
    while (head.isValid() && !head.isVisible()) head = head.previous();
    if (head.isValid()) toggleFold(head);
}

// ---------------------------------------------------------------- painting
void Editor::paintEvent(QPaintEvent* e) {
    if (codeMode() && look.guides) {
        QPainter p(viewport());
        p.setPen(mixed(t().editor, t().text, .09));
        const qreal step = tabStopDistance();
        const qreal x0 = contentOffset().x() + document()->documentMargin();
        QTextBlock b = firstVisibleBlock();
        qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
        int last = 0;
        while (b.isValid() && top <= e->rect().bottom()) {
            const qreal h = blockBoundingRect(b).height();
            if (b.isVisible()) {
                const QString s = b.text();
                const int cols = s.trimmed().isEmpty() ? last : indentOf(s);
                last = cols;
                for (int k = tab_; k < cols; k += tab_) {
                    const qreal x = std::floor(x0 + step * k / tab_) + .5;
                    p.drawLine(QPointF(x, top), QPointF(x, top + h));
                }
            }
            top += h;
            b = b.next();
        }
    }
    if (conflicts_) {
        QPainter p(viewport());
        paintConflicts(p, e);
    }
    if (execLine_ >= 0) {
        const QTextBlock b = document()->findBlockByNumber(execLine_);
        const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
        QPainter p(viewport());
        QColor y("#f5c542");
        y.setAlpha(t().dark ? 46 : 80);
        p.fillRect(QRectF(0, r.top(), viewport()->width(), r.height()), y);
    }
    if (flash_.now() > 0) {
        QPainter p(viewport());
        QColor c = t().accent;
        c.setAlphaF(float((t().dark ? .26 : .2) * flash_.now()));
        p.fillRect(flashRect(), c);
    }
    QPlainTextEdit::paintEvent(e);
    QPainter p(viewport());
    if (access::opt().dimOthers && !isReadOnly()) {  // everything but the paragraph with the cursor
        QColor veil = t().editor;
        veil.setAlpha(168);
        const QRectF r = blockBoundingGeometry(textCursor().block()).translated(contentOffset());
        p.fillRect(QRectF(0, 0, viewport()->width(), qMax(0.0, r.top())), veil);
        p.fillRect(QRectF(0, r.bottom(), viewport()->width(), qMax(0.0, viewport()->height() - r.bottom())), veil);
    }
    paintExtras(p, e);
    // "there is more here" after folded lines
    if (codeMode()) {
        QTextBlock b = firstVisibleBlock();
        qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
        while (b.isValid() && top <= e->rect().bottom()) {
            const qreal h = blockBoundingRect(b).height();
            if (b.isVisible() && folded(b)) {
                const QRectF tr = b.layout()->lineCount() ? b.layout()->lineAt(b.layout()->lineCount() - 1).naturalTextRect() : QRectF();
                const QRectF pill(contentOffset().x() + document()->documentMargin() + tr.right() + 8, top + h / 2 - 7, 24, 14);
                p.setRenderHint(QPainter::Antialiasing);
                p.setPen(Qt::NoPen);
                p.setBrush(t().accentSoft);
                p.drawRoundedRect(pill, 5, 5);
                p.setBrush(t().accentText);
                for (int i = -1; i <= 1; ++i) p.drawEllipse(QPointF(pill.center().x() + i * 5, pill.center().y()), 1.3, 1.3);
            }
            top += h;
            b = b.next();
        }
    }
    if (!extra_.isEmpty() && caretOn_ && hasFocus())
        for (auto& c : std::as_const(extra_)) {
            QRect r = cursorRect(c);
            r.setWidth(2);
            p.fillRect(r, t().accent);
        }
}

void Editor::changeEvent(QEvent* e) {
    QPlainTextEdit::changeEvent(e);
    if (e->type() == QEvent::FontChange && gutter_) updateGutter();
}

void Editor::scrollContentsBy(int dx, int dy) {
    QPlainTextEdit::scrollContentsBy(dx, dy);
    if (map_) map_->update();
    if (dy) markTimer_.start();
    if (sticky_) sticky_->update();
    if (hoverBox_ && hoverBox_->isVisible()) hoverBox_->hide();
    if (popup_ && popup_->isVisible() && dy) popup_->popAt(caretGlobal(), fontMetrics().height());
}

void Editor::setFindSelections(const QList<QTextEdit::ExtraSelection>& s) {
    find_ = s;
    updateExtra();
}

void Editor::setDiagnostics(const QVector<Diagnostic>& d) {
    diags_ = d;
    updateExtra();
    gutter_->update();
    map_->update();
}

void Editor::setLineChanges(const QMap<int, char>& c) {
    changes_ = c;
    gutter_->update();
}

int Editor::matchBracket(int pos) const {
    const QChar c = document()->characterAt(pos);
    if (c.isNull()) return -1;
    int kind = int(OPEN.indexOf(c));
    const bool fwd = kind >= 0;
    if (!fwd) kind = int(CLOSE.indexOf(c));
    if (kind < 0) return -1;
    const QChar o = OPEN[kind], k = CLOSE[kind];
    int depth = 0, steps = 0;
    const int end = document()->characterCount();
    for (int i = pos; i >= 0 && i < end && steps < 60000; i += fwd ? 1 : -1, ++steps) {
        const QChar x = document()->characterAt(i);
        if (x == o) depth += fwd ? 1 : -1;
        if (x == k) depth += fwd ? -1 : 1;
        if (depth == 0) return i;
    }
    return -1;
}

void Editor::updateExtra() {
    QList<QTextEdit::ExtraSelection> all;
    const QTextCursor cur = textCursor();
    const QString& mark = access::opt().mark;
    if (mark == "strong" || (codeMode() && mark == "soft")) {
        QTextEdit::ExtraSelection line;
        line.format.setBackground(mark == "strong" ? mixed(t().editor, t().accent, .22) : mixed(t().editor, t().text, .045));
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        line.cursor = cur;
        line.cursor.clearSelection();
        all << line;
    }
    if (!spoken_.isNull() && spoken_.hasSelection()) {
        QTextEdit::ExtraSelection s;
        s.cursor = spoken_;
        s.format.setBackground(t().accent);
        s.format.setForeground(t().onAccent);
        all << s;
    }
    if (codeMode()) {
        // other places where the selected word occurs
        const QString sel = cur.selectedText();
        static const QRegularExpression wordRe("^\\w{2,64}$");
        if (wordRe.match(sel).hasMatch() && document()->characterCount() < 400'000) {
            QTextCursor c(document());
            for (int n = 0; n < 500; ++n) {
                c = document()->find(sel, c, QTextDocument::FindCaseSensitively | QTextDocument::FindWholeWords);
                if (c.isNull()) break;
                if (c.selectionStart() == cur.selectionStart()) continue;
                QTextEdit::ExtraSelection s;
                s.cursor = c;
                s.format.setBackground(mixed(t().editor, t().text, .14));
                all << s;
            }
        }
        for (int p : {cur.position(), cur.position() - 1}) {
            if (p < 0) continue;
            const int m = matchBracket(p);
            if (m < 0) continue;
            for (int at : {p, m}) {
                QTextEdit::ExtraSelection s;
                s.cursor = QTextCursor(document());
                s.cursor.setPosition(at);
                s.cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
                s.format.setBackground(mixed(t().editor, t().accent, .28));
                all << s;
            }
            break;
        }
    }
    const int end = document()->characterCount() - 1;
    int shown = 0;
    for (auto& d : std::as_const(diags_)) {
        if (++shown > 600) break;
        QTextEdit::ExtraSelection s;
        s.cursor = QTextCursor(document());
        int a = positionOf(d.line, d.col), z = positionOf(d.endLine, d.endCol);
        if (z <= a) {
            z = a;
            while (z < end && (document()->characterAt(z).isLetterOrNumber() || document()->characterAt(z) == '_')) ++z;
            if (z == a) z = qMin(end, a + 1);
        }
        s.cursor.setPosition(qMin(a, end));
        s.cursor.setPosition(qMin(z, end), QTextCursor::KeepAnchor);
        s.format.setUnderlineStyle(d.severity <= 2 ? QTextCharFormat::WaveUnderline : QTextCharFormat::DotLine);
        s.format.setUnderlineColor(d.severity == 1 ? t().bad : d.severity == 2 ? t().warn : t().info);
        all << s;
    }
    if (linkMode_ && !link_.isNull()) {
        QTextEdit::ExtraSelection s;
        s.cursor = link_;
        s.format.setFontUnderline(true);
        s.format.setForeground(t().info);
        all << s;
    }
    for (auto& c : std::as_const(extra_))
        if (c.hasSelection()) {
            QTextEdit::ExtraSelection s;
            s.cursor = c;
            s.format.setBackground(palette().color(QPalette::Highlight));
            all << s;
        }
    all << marks_;
    all << find_;
    setExtraSelections(all);
}

// ---------------------------------------------------------------- positions
QPair<int, int> Editor::lineCol(int position) const {
    const QTextBlock b = document()->findBlock(position);
    return {b.blockNumber(), position - b.position()};
}

int Editor::positionOf(int line, int col) const {
    const QTextBlock b = document()->findBlockByNumber(qBound(0, line, blockCount() - 1));
    return b.position() + qBound(0, col, qMax(0, b.length() - 1));
}

QString Editor::wordAt(int position) const {
    QTextCursor c(document());
    c.setPosition(qBound(0, position, document()->characterCount() - 1));
    c.select(QTextCursor::WordUnderCursor);
    const QString w = c.selectedText();
    static const QRegularExpression re("^[\\w$]+$");
    return re.match(w).hasMatch() ? w : QString();
}

void Editor::goTo(int line, int col) {
    QTextCursor c(document());
    c.setPosition(positionOf(line, col));
    reveal(c.position());
    setTextCursor(c);
    centerCursor();
    setFocus();
    flashAt(line);
}

QRect Editor::flashRect() const {
    const QTextBlock b = document()->findBlockByNumber(flashLine_);
    if (!b.isValid() || !b.isVisible()) return {};
    const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
    return QRect(0, int(r.top()), viewport()->width(), int(r.height()) + 1);
}

void Editor::flashAt(int line) {
    if (!motion::on()) return;
    flashLine_ = line;
    flash_.set(1);
    flash_.to(0, 900, motion::Ease::Exit);
}

void Editor::selectRange(int line, int col, int endLine, int endCol) {
    QTextCursor c(document());
    c.setPosition(positionOf(line, col));
    c.setPosition(positionOf(endLine, endCol), QTextCursor::KeepAnchor);
    reveal(c.position());
    setTextCursor(c);
    centerCursor();
    setFocus();
}

QPoint Editor::caretGlobal() const { return viewport()->mapToGlobal(cursorRect().topLeft()); }

QColor Editor::styleColor(int style) const {
    return QColor::fromRgba(syntax::theme().textColor(KSyntaxHighlighting::Theme::TextStyle(style)));
}

// ---------------------------------------------------------------- keys
int Editor::indentOf(const QString& line) const {
    int n = 0;
    for (QChar c : line) {
        if (c == ' ') ++n;
        else if (c == '\t') n += tab_ - n % tab_;
        else break;
    }
    return n;
}

bool Editor::selectedLines(QTextCursor* c, int* first, int* last) const {
    *c = textCursor();
    const int a = c->selectionStart(), b = c->selectionEnd();
    const QTextBlock fb = document()->findBlock(a);
    QTextBlock lb = document()->findBlock(b);
    if (b > a && lb.position() == b && lb != fb) lb = lb.previous();
    *first = fb.blockNumber();
    *last = lb.blockNumber();
    return *last > *first;
}

void Editor::keyPressEvent(QKeyEvent* e) {
    if (tap) tap(e);
    if (e->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier)) {
        switch (e->key()) {
        case Qt::Key_Up: return extendColumns(-1, 0);
        case Qt::Key_Down: return extendColumns(1, 0);
        case Qt::Key_Left: return extendColumns(0, -1);
        case Qt::Key_Right: return extendColumns(0, 1);
        default: break;
        }
    }
    if (columnEnd_.x() >= 0 && e->key() != Qt::Key_Control && e->key() != Qt::Key_Shift && e->key() != Qt::Key_Alt && e->key() != Qt::Key_AltGr) column_ = columnEnd_ = QPoint(-1, -1);
    if (hoverBox_->isVisible()) hoverBox_->hide();
    if (!ghost_.isEmpty() && !popup_->isVisible()) {
        if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier) {
            const QString take = ghost_;
            setGhost({});
            QTextCursor c = textCursor();
            c.insertText(take);
            setTextCursor(c);
            ensureCursorVisible();
            return;
        }
        if (e->key() == Qt::Key_Escape) return setGhost({});
    }
    if (popup_->isVisible()) {
        switch (e->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Tab: acceptCompletion(); return;
        case Qt::Key_Escape: popup_->hide(); return;
        case Qt::Key_Up: popup_->step(-1); return;
        case Qt::Key_Down: popup_->step(1); return;
        case Qt::Key_PageUp: popup_->step(-8); return;
        case Qt::Key_PageDown: popup_->step(8); return;
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Home:
        case Qt::Key_End: popup_->hide(); break;
        default: break;
        }
    }
    if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier && !math_.isEmpty() && takeMath()) return;
    if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier && places_.isEmpty() && expandSnippet()) return;
    if (e->key() == Qt::Key_Escape) {
        if (sigBox_->isVisible()) return sigBox_->hide();
        if (!extra_.isEmpty()) return clearExtraCursors();
        if (!places_.isEmpty()) places_.clear();
    }
    if (!extra_.isEmpty() && multiKey(e)) return;
    const auto mod = e->modifiers() & ~Qt::KeypadModifier;
    if (!isReadOnly()) {
        if (prose() && ((e->key() == Qt::Key_Tab && mod == Qt::NoModifier) || e->key() == Qt::Key_Backtab) && markdown::tableKey(this, e->key() == Qt::Key_Backtab)) return;
        if (e->key() == Qt::Key_Tab && mod == Qt::NoModifier) {
            if (nextPlaceholder()) return;
            QTextCursor c;
            int a, b;
            if (selectedLines(&c, &a, &b)) return indent(true);
            if (codeMode() && spaces_) {
                c = textCursor();
                const int col = indentOf(QString(c.positionInBlock(), ' '));
                c.insertText(QString(tab_ - col % tab_, ' '));
                return;
            }
        }
        if (e->key() == Qt::Key_Backtab) return indent(false);
        if (prose()) {
            if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && mod == Qt::NoModifier && continueList()) return;
            if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && mod == Qt::ControlModifier && toggleCheck(textCursor().blockNumber())) return;
            if (!e->text().isEmpty() && wrapSelection(e->text())) return;
        }
        if (codeMode()) {
            if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && mod == Qt::NoModifier && handleReturn()) return;
            if (e->key() == Qt::Key_Backspace && mod == Qt::NoModifier && handleBackspace()) return;
            if (look.pairs && handlePair(e)) {
                if (e->text() == "(") emit signatureWanted(textCursor().blockNumber(), textCursor().positionInBlock());
                popup_->hide();
                return;
            }
        }
    }
    if (codeMode() && e->key() == Qt::Key_Home && !(mod & Qt::ControlModifier) && handleHome(mod & Qt::ShiftModifier)) return;
    QPlainTextEdit::keyPressEvent(e);
    const QString typed = e->text();
    if (prose()) writingKey(e);
    if (!codeMode() || isReadOnly() || typed.isEmpty()) return;
    const bool wordChar = typed[0].isLetterOrNumber() || typed[0] == '_' || typed[0] == '$';
    const bool plain = !(mod & (Qt::ControlModifier | Qt::AltModifier));
    if (plain && look.complete) {
        if (wordChar) triggerCompletion(false);
        else if (typed == "." || typed == ":" || typed == ">" || typed == "/" || typed == "<") {
            popup_->hide();
            const QString line = textCursor().block().text().left(textCursor().positionInBlock());
            if (typed == "." || line.endsWith("::") || line.endsWith("->") || typed == "<") {
                popup_->setProperty("word", false);
                emit completionWanted(textCursor().blockNumber(), textCursor().positionInBlock(), typed, ++request_);
            }
        } else if (e->key() == Qt::Key_Backspace) {
            if (popup_->isVisible()) triggerCompletion(false);
        } else {
            popup_->hide();
        }
    }
    if (plain && (typed == "(" || typed == ",")) emit signatureWanted(textCursor().blockNumber(), textCursor().positionInBlock());
    if (typed == ")") sigBox_->hide();
}

bool Editor::handleReturn() {
    QTextCursor c = textCursor();
    const QTextBlock first = document()->findBlock(c.selectionStart());
    const QString base = first.text();
    const int col = c.selectionStart() - first.position();
    int ws = 0;
    while (ws < base.size() && ws < col && base[ws].isSpace()) ++ws;
    const QString pad = base.left(ws);
    const QString before = base.left(col).trimmed();
    const QTextBlock lastBlock = document()->findBlock(c.selectionEnd());
    const QString after = lastBlock.text().mid(c.selectionEnd() - lastBlock.position());
    const QString unit = spaces_ ? QString(tab_, ' ') : QString("\t");
    const QChar prev = before.isEmpty() ? QChar() : before.back();
    const QChar next = after.isEmpty() ? QChar() : after.front();
    const bool opens = !prev.isNull() && OPEN.contains(prev);
    const bool colon = lang_->indentFolds && prev == ':';
    // words that open a block in languages without brackets
    static const QRegularExpression blockWord("\\b(then|do|begin|else|repeat|of|where|try|catch|finally|loop)$|^(function|sub|if|elseif|else|for|while|select|with|class|module|def|local function|unless|until|case|begin)\\b.*[^;{]$",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QSet<QString> wordy = {"Lua", "Luau", "Ruby", "Bash", "Zsh", "Fish", "Pascal", "Elixir", "Julia", "Crystal", "Visual Basic .NET", "VBScript",
                                        "Visual Basic for Applications", "Ada", "Matlab", "Octave", "Fortran (Free Format)", "Haskell", "Teal", "MoonScript", "Nim", "CMake"};
    const bool word = !opens && !colon && wordy.contains(lang_->name) && blockWord.match(before).hasMatch() && !before.contains(QRegularExpression("\\bend\\b"));
    c.beginEditBlock();
    if (opens && !next.isNull() && OPEN.indexOf(prev) == CLOSE.indexOf(next)) {
        c.insertText("\n" + pad + unit + "\n" + pad);
        c.movePosition(QTextCursor::PreviousBlock);
        c.movePosition(QTextCursor::EndOfBlock);
    } else {
        static const QRegularExpression leave("^(return|pass|break|continue|raise)\\b");
        QString p = pad + (opens || colon || word ? unit : QString());
        if (lang_->indentFolds && leave.match(before).hasMatch() && p.endsWith(unit)) p.chop(unit.size());
        // keep writing the same kind of comment
        if (before.startsWith("///") || before.startsWith("//!")) p += before.left(3) + " ";
        c.insertText("\n" + p);
    }
    c.endEditBlock();
    setTextCursor(c);
    ensureCursorVisible();
    return true;
}

bool Editor::handleBackspace() {
    QTextCursor c = textCursor();
    if (c.hasSelection()) return false;
    const QString line = c.block().text();
    const int col = c.positionInBlock();
    if (col == 0) return false;
    const QChar prev = line[col - 1], next = col < line.size() ? line[col] : QChar();
    static const QString quotes = "\"'`";
    const bool pair = !next.isNull() && ((OPEN.contains(prev) && OPEN.indexOf(prev) == CLOSE.indexOf(next)) || (quotes.contains(prev) && prev == next));
    if (pair && look.pairs) {
        c.beginEditBlock();
        c.deleteChar();
        c.deletePreviousChar();
        c.endEditBlock();
        popup_->hide();
        return true;
    }
    if (spaces_ && line.left(col).trimmed().isEmpty() && prev == ' ') {  // back to the previous tab stop
        const int want = (col - 1) % tab_ + 1;
        int n = 0;
        while (n < want && line[col - 1 - n] == ' ') ++n;
        c.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor, n);
        c.removeSelectedText();
        return true;
    }
    return false;
}

bool Editor::handlePair(QKeyEvent* e) {
    if (e->text().size() != 1) return false;
    const auto mod = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier);
    if (mod == Qt::ControlModifier || mod == Qt::AltModifier) return false;  // both together is AltGr
    const QChar ch = e->text()[0];
    QTextCursor c = textCursor();
    const int col = c.positionInBlock();
    const QString line = c.block().text();
    const QChar next = col < line.size() ? line[col] : QChar(), prev = col > 0 ? line[col - 1] : QChar();
    const int open = int(OPEN.indexOf(ch));
    const bool quote = lang_->quotes.contains(ch);
    if (c.hasSelection() && (open >= 0 || quote)) {  // wrap the selection
        QString s = c.selectedText();
        s.replace(QChar::ParagraphSeparator, '\n');
        const int a = c.selectionStart();
        c.insertText(QString(ch) + s + (quote ? ch : CLOSE[open]));
        c.setPosition(a + 1);
        c.setPosition(a + 1 + int(s.size()), QTextCursor::KeepAnchor);
        setTextCursor(c);
        return true;
    }
    if (c.hasSelection()) return false;
    if (!next.isNull() && ch == next && (CLOSE.contains(ch) || quote)) {  // type over
        c.movePosition(QTextCursor::NextCharacter);
        setTextCursor(c);
        if (ch == ')') sigBox_->hide();
        return true;
    }
    // a closing bracket on an empty line goes back one level
    if (CLOSE.contains(ch) && spaces_ && col >= tab_ && line.left(col).trimmed().isEmpty() && line.mid(col - tab_, tab_).trimmed().isEmpty()) {
        c.beginEditBlock();
        c.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor, tab_);
        c.insertText(QString(ch));
        c.endEditBlock();
        setTextCursor(c);
        return true;
    }
    const bool roomRight = next.isNull() || next.isSpace() || CLOSE.contains(next) || next == ',' || next == ';';
    if ((open >= 0 && roomRight) || (quote && roomRight && !prev.isLetterOrNumber() && prev != ch)) {
        c.insertText(QString(ch) + (open >= 0 ? CLOSE[open] : ch));
        c.movePosition(QTextCursor::PreviousCharacter);
        setTextCursor(c);
        return true;
    }
    return false;
}

bool Editor::handleHome(bool select) {
    QTextCursor c = textCursor();
    const QString line = c.block().text();
    int ws = 0;
    while (ws < line.size() && line[ws].isSpace()) ++ws;
    const int target = c.positionInBlock() == ws ? 0 : ws;
    c.setPosition(c.block().position() + target, select ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    setTextCursor(c);
    return true;
}

// ---------------------------------------------------------------- several cursors
void Editor::clearExtraCursors() {
    if (extra_.isEmpty()) return;
    extra_.clear();
    blink_.stop();
    updateExtra();
    viewport()->update();
    emit cursorsChanged();
}

void Editor::mergeCursors() {
    QList<QTextCursor> keep;
    const QTextCursor main = textCursor();
    for (auto& c : std::as_const(extra_)) {
        bool dup = c.position() == main.position() && c.anchor() == main.anchor();
        for (auto& k : std::as_const(keep)) dup = dup || (k.position() == c.position() && k.anchor() == c.anchor());
        if (!dup) keep << c;
    }
    extra_ = keep;
    if (extra_.isEmpty()) blink_.stop();
    else if (!blink_.isActive()) blink_.start();
    caretOn_ = true;
    updateExtra();
    viewport()->update();
    emit cursorsChanged();
}

void Editor::addCursorBelow(int dir) {
    // from the last (or first) cursor in that direction
    QTextCursor from = textCursor();
    for (auto& c : std::as_const(extra_))
        if (dir > 0 ? c.position() > from.position() : c.position() < from.position()) from = c;
    const int col = from.positionInBlock();
    QTextBlock b = dir > 0 ? from.block().next() : from.block().previous();
    while (b.isValid() && !b.isVisible()) b = dir > 0 ? b.next() : b.previous();
    if (!b.isValid()) return;
    QTextCursor c(document());
    c.setPosition(b.position() + qMin(col, b.length() - 1));
    extra_ << c;
    mergeCursors();
}

void Editor::addNextOccurrence() {
    QTextCursor main = textCursor();
    if (!main.hasSelection()) {
        main.select(QTextCursor::WordUnderCursor);
        if (main.hasSelection()) setTextCursor(main);
        return;
    }
    const QString w = main.selectedText();
    int last = main.selectionEnd();
    for (auto& c : std::as_const(extra_)) last = qMax(last, c.selectionEnd());
    QTextCursor from(document());
    from.setPosition(last);
    QTextCursor hit = document()->find(w, from, QTextDocument::FindCaseSensitively);
    if (hit.isNull()) hit = document()->find(w, 0, QTextDocument::FindCaseSensitively);  // around the end
    if (hit.isNull() || (hit.selectionStart() == main.selectionStart())) return;
    for (auto& c : std::as_const(extra_))
        if (c.selectionStart() == hit.selectionStart()) return;
    extra_ << hit;
    mergeCursors();
}

void Editor::selectAllOccurrences() {
    QTextCursor main = textCursor();
    if (!main.hasSelection()) {
        main.select(QTextCursor::WordUnderCursor);
        if (!main.hasSelection()) return;
        setTextCursor(main);
    }
    extra_.clear();
    const QString w = main.selectedText();
    QTextCursor c(document());
    while (extra_.size() < 2000) {
        c = document()->find(w, c, QTextDocument::FindCaseSensitively);
        if (c.isNull()) break;
        if (c.selectionStart() != main.selectionStart()) extra_ << c;
    }
    mergeCursors();
}

bool Editor::multiKey(QKeyEvent* e) {
    using M = QTextCursor::MoveOperation;
    const auto mod = e->modifiers() & ~Qt::KeypadModifier;
    QList<QTextCursor> all = extra_;
    all.prepend(textCursor());
    auto finish = [&] {
        setTextCursor(all.first());
        extra_ = all.mid(1);
        mergeCursors();
        return true;
    };
    auto move = [&](M op, bool select) {
        for (auto& c : all) {
            if (!select && c.hasSelection() && (op == M::Left || op == M::Right)) c.setPosition(op == M::Left ? c.selectionStart() : c.selectionEnd());
            else c.movePosition(op, select ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
        }
        return finish();
    };
    auto edit = [&](const std::function<void(QTextCursor&)>& f) {
        QTextCursor group = textCursor();
        group.beginEditBlock();
        for (auto& c : all) f(c);
        group.endEditBlock();
        return finish();
    };
    const bool shift = mod & Qt::ShiftModifier, ctrl = mod & Qt::ControlModifier;
    switch (e->key()) {
    case Qt::Key_Left: return move(ctrl ? M::PreviousWord : M::Left, shift);
    case Qt::Key_Right: return move(ctrl ? M::NextWord : M::Right, shift);
    case Qt::Key_Up: if (mod & (Qt::AltModifier | Qt::ControlModifier)) return false; return move(M::Up, shift);
    case Qt::Key_Down: if (mod & (Qt::AltModifier | Qt::ControlModifier)) return false; return move(M::Down, shift);
    case Qt::Key_Home: return move(M::StartOfLine, shift);
    case Qt::Key_End: return move(M::EndOfLine, shift);
    default: break;
    }
    if (e->matches(QKeySequence::Copy) || e->matches(QKeySequence::Cut)) {
        QList<QTextCursor> sorted = all;
        std::sort(sorted.begin(), sorted.end(), [](const QTextCursor& a, const QTextCursor& b) { return a.selectionStart() < b.selectionStart(); });
        QStringList parts;
        for (auto& c : sorted) parts << c.selectedText().replace(QChar::ParagraphSeparator, '\n');
        QApplication::clipboard()->setText(parts.join('\n'));
        return e->matches(QKeySequence::Cut) && !isReadOnly() ? edit([](QTextCursor& c) { c.removeSelectedText(); }) : true;
    }
    if (isReadOnly()) return false;
    if (e->matches(QKeySequence::Paste)) {
        const QString clip = QApplication::clipboard()->text();
        const QStringList lines = clip.split('\n');
        if (lines.size() == all.size()) {  // one line each, top to bottom
            QVector<int> order(all.size());
            for (int i = 0; i < order.size(); ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](int a, int b) { return all[a].position() < all[b].position(); });
            QTextCursor group = textCursor();
            group.beginEditBlock();
            for (int i = 0; i < order.size(); ++i) all[order[i]].insertText(lines[i]);
            group.endEditBlock();
            return finish();
        }
        return edit([&](QTextCursor& c) { c.insertText(clip); });
    }
    switch (e->key()) {
    case Qt::Key_Backspace:
        return edit([&](QTextCursor& c) {
            if (ctrl && !c.hasSelection()) c.movePosition(M::PreviousWord, QTextCursor::KeepAnchor);
            if (c.hasSelection()) c.removeSelectedText();
            else c.deletePreviousChar();
        });
    case Qt::Key_Delete:
        return edit([&](QTextCursor& c) {
            if (ctrl && !c.hasSelection()) c.movePosition(M::NextWord, QTextCursor::KeepAnchor);
            c.deleteChar();
        });
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return edit([&](QTextCursor& c) {
            const QString line = c.block().text();
            int ws = 0;
            while (ws < line.size() && ws < c.positionInBlock() && line[ws].isSpace()) ++ws;
            c.insertText("\n" + line.left(ws));
        });
    case Qt::Key_Tab: return edit([&](QTextCursor& c) { c.insertText(spaces_ ? QString(tab_ - c.positionInBlock() % tab_, ' ') : QString("\t")); });
    default: break;
    }
    const QString s = e->text();
    const bool altGr = (mod & Qt::ControlModifier) && (mod & Qt::AltModifier);
    if (!s.isEmpty() && s[0].isPrint() && (!(mod & (Qt::ControlModifier | Qt::AltModifier)) || altGr))
        return edit([&](QTextCursor& c) { c.insertText(s); });
    return false;
}

// ---------------------------------------------------------------- mouse
void Editor::mousePressEvent(QMouseEvent* e) {
    popup_->hide();
    hoverBox_->hide();
    pressAt_ = e->position().toPoint();
    int line = 0;
    if (conflicts_ && e->button() == Qt::LeftButton)
        if (const int w = conflictAt(pressAt_, &line); w >= 0) {
            resolveConflict(line, w);
            viewport()->setCursor(Qt::IBeamCursor);
            return;
        }
    if (e->button() == Qt::LeftButton && !e->modifiers() && codeMode() && !isReadOnly())
        if (const int n = swatchAt(pressAt_, &line); n >= 0) {
            const auto l = swatches::in(document()->findBlockByNumber(line).text(), style_);
            const QColor c = QColorDialog::getColor(l[n].color, this, tx("Colour"), QColorDialog::ShowAlphaChannel);
            if (c.isValid()) pickSwatch(line, n, c);
            return;
        }
    if (e->button() == Qt::LeftButton && !math_.isEmpty())
        if (const int n = mathAt(pressAt_); n >= 0) return emit mathClicked(n);
    if (e->button() == Qt::LeftButton && e->modifiers() == Qt::AltModifier) {
        // dragging selects columns; only clicking adds a cursor
        const QTextCursor c = cursorForPosition(pressAt_);
        column_ = QPoint(qMax(0, qRound((pressAt_.x() - contentOffset().x() - document()->documentMargin()) / QFontMetricsF(font()).horizontalAdvance('0'))), c.blockNumber());
        columnDrag_ = true;
        return;
    }
    if (e->button() == Qt::LeftButton && !codeMode()) {
        const QTextCursor c = cursorForPosition(pressAt_);
        if (e->modifiers() == Qt::ControlModifier) {
            const QString link = linkAt(c.position());
            if (!link.isEmpty()) return emit linkActivated(link);
        }
        if (e->modifiers() == Qt::NoModifier && prose()) {
            static const QRegularExpression box(R"(^\s*(?:[-*+]|\d+[.)])\s+(\[[ xX]\]))");
            const auto m = box.match(c.block().text());
            const int at = c.positionInBlock();
            if (m.hasMatch() && at > m.capturedStart(1) && at < m.capturedEnd(1) && toggleCheck(c.blockNumber())) return;
        }
    }
    if (e->button() == Qt::LeftButton && codeMode()) {
        if (e->modifiers() == Qt::ControlModifier) {
            const QString link = linkAt(cursorForPosition(pressAt_).position());
            if (link.contains("://")) return emit linkActivated(link);
        }
        if (e->modifiers() == Qt::ControlModifier) {
            const auto [line, col] = lineCol(cursorForPosition(e->position().toPoint()).position());
            emit definitionWanted(line, col);
            return;
        }
        // a click on the pill opens folded lines
        const QTextCursor c = cursorForPosition(e->position().toPoint());
        if (folded(c.block()) && e->position().x() > cursorRect(c).right() + 4) {
            toggleFold(c.block());
            return;
        }
    }
    clearExtraCursors();
    places_.clear();
    QPlainTextEdit::mousePressEvent(e);
}

void Editor::mouseMoveEvent(QMouseEvent* e) {
    if (columnDrag_) {
        const QPoint at = e->position().toPoint();
        if ((at - pressAt_).manhattanLength() < 4 && columnEnd_.x() < 0) return;
        const QTextCursor c = cursorForPosition(at);
        const int col = qMax(0, qRound((at.x() - contentOffset().x() - document()->documentMargin()) / QFontMetricsF(font()).horizontalAdvance('0')));
        columnEnd_ = QPoint(col, c.blockNumber());
        selectColumns(column_.y(), column_.x(), columnEnd_.y(), columnEnd_.x());
        return;
    }
    QPlainTextEdit::mouseMoveEvent(e);
    if (conflicts_ && e->buttons() == Qt::NoButton) {
        int line = 0;
        const bool on = conflictAt(e->position().toPoint(), &line) >= 0;
        if (on || viewport()->cursor().shape() == Qt::PointingHandCursor) viewport()->setCursor(on ? Qt::PointingHandCursor : Qt::IBeamCursor);
        viewport()->update();
        if (on) return;
    }
    if (e->buttons() == Qt::NoButton && !codeMode()) {
        const int answer = math_.isEmpty() ? -1 : mathAt(e->position().toPoint());
        if (answer != mathHover_) {
            mathHover_ = answer;
            viewport()->setToolTip(answer < 0 ? QString() : math_.value(answer).asks ? tx("Click to see how it is worked out. Tab writes the answer.") : tx("Click to see how it is worked out"));
            viewport()->update();
        }
        const bool on = answer >= 0 || (e->modifiers() == Qt::ControlModifier && !linkAt(cursorForPosition(e->position().toPoint()).position()).isEmpty());
        viewport()->setCursor(on ? Qt::PointingHandCursor : Qt::IBeamCursor);
    }
    if (e->buttons() != Qt::NoButton || !codeMode()) return;
    const QPoint p = e->position().toPoint();
    if ((p - hoverAt_).manhattanLength() > 3) {
        hoverAt_ = p;
        if (hoverBox_->isVisible()) hoverBox_->hide();
        hoverTimer_.start();
    }
    const bool link = e->modifiers() == Qt::ControlModifier;
    QTextCursor w;
    if (link) {
        w = cursorForPosition(p);
        w.select(QTextCursor::WordUnderCursor);
        if (wordAt(w.position()).isEmpty()) w = QTextCursor();
    }
    if (link != linkMode_ || (link && !(w == link_))) {
        linkMode_ = link;
        link_ = w;
        viewport()->setCursor(link && !w.isNull() ? Qt::PointingHandCursor : Qt::IBeamCursor);
        updateExtra();
    }
}

void Editor::mouseReleaseEvent(QMouseEvent* e) {
    if (columnDrag_) {
        columnDrag_ = false;
        if (columnEnd_.x() < 0) {  // only a click
            extra_ << cursorForPosition(pressAt_);
            mergeCursors();
        }
        return;
    }
    QPlainTextEdit::mouseReleaseEvent(e);
}

void Editor::leaveEvent(QEvent* e) {
    QPlainTextEdit::leaveEvent(e);
    hoverTimer_.stop();
    if (mathHover_ >= 0) {
        mathHover_ = -1;
        viewport()->update();
    }
    if (!hoverBox_->underMouse()) hoverBox_->hide();
}

void Editor::focusOutEvent(QFocusEvent* e) {
    QPlainTextEdit::focusOutEvent(e);
    if (e->reason() != Qt::PopupFocusReason) hideHelp();
    viewport()->update();
}

void Editor::hideHelp() {
    popup_->hide();
    hoverBox_->hide();
    sigBox_->hide();
}

void Editor::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        if (e->angleDelta().y()) setZoom(zoom_ + (e->angleDelta().y() > 0 ? 10 : -10));
        e->accept();
        return;
    }
    popup_->hide();
    QPlainTextEdit::wheelEvent(e);
}

// files dropped on the editor open in tabs (the window handles that); text is dropped as usual
void Editor::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) return e->ignore();
    QPlainTextEdit::dragEnterEvent(e);
}

void Editor::dragMoveEvent(QDragMoveEvent* e) {
    if (e->mimeData()->hasUrls()) return e->ignore();
    QPlainTextEdit::dragMoveEvent(e);
}

void Editor::dropEvent(QDropEvent* e) {
    if (e->mimeData()->hasUrls()) return e->ignore();
    QPlainTextEdit::dropEvent(e);
}

bool Editor::canInsertFromMimeData(const QMimeData* md) const { return (!isReadOnly() && pastePossible && pastePossible(md)) || QPlainTextEdit::canInsertFromMimeData(md); }

void Editor::insertFromMimeData(const QMimeData* md) {
    if (pasteWanted && pasteWanted(md)) return;
    if (md->hasText()) textCursor().insertText(md->text());
    ensureCursorVisible();
}

// ---------------------------------------------------------------- commands
void Editor::indent(bool in) {
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    QTextCursor w(document());
    w.beginEditBlock();
    for (int n = a; n <= b; ++n) {
        const QTextBlock bl = document()->findBlockByNumber(n);
        w.setPosition(bl.position());
        if (in) {
            if (bl.length() > 1 || a == b) w.insertText(spaces_ && codeMode() ? QString(tab_, ' ') : QString("\t"));
        } else {
            const QString s = bl.text();
            int k = 0;
            if (s.startsWith('\t')) k = 1;
            else while (k < tab_ && k < s.size() && s[k] == ' ') ++k;
            w.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, k);
            w.removeSelectedText();
        }
    }
    w.endEditBlock();
}

void Editor::toggleComment() {
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    if (lang_->lineComment.isEmpty()) {  // block comments only (HTML, CSS)
        if (lang_->blockStart.isEmpty()) return;
        if (!c.hasSelection()) {
            c.movePosition(QTextCursor::StartOfBlock);
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        }
        QString s = c.selectedText();
        s.replace(QChar::ParagraphSeparator, '\n');
        const QString x = s.trimmed();
        if (x.isEmpty()) return;
        if (x.startsWith(lang_->blockStart) && x.endsWith(lang_->blockEnd))
            c.insertText(x.mid(lang_->blockStart.size(), x.size() - lang_->blockStart.size() - lang_->blockEnd.size()).trimmed());
        else
            c.insertText(lang_->blockStart + " " + s + " " + lang_->blockEnd);
        return;
    }
    const QString mark = lang_->lineComment.trimmed();
    bool all = true;
    int col = 1 << 20;
    for (int n = a; n <= b; ++n) {
        const QString s = document()->findBlockByNumber(n).text();
        if (s.trimmed().isEmpty()) continue;
        int ws = 0;
        while (ws < s.size() && s[ws].isSpace()) ++ws;
        col = qMin(col, ws);
        if (!QStringView(s).sliced(ws).startsWith(mark, Qt::CaseInsensitive)) all = false;
    }
    if (col == 1 << 20) return;
    QTextCursor w(document());
    w.beginEditBlock();
    for (int n = a; n <= b; ++n) {
        const QTextBlock bl = document()->findBlockByNumber(n);
        const QString s = bl.text();
        if (s.trimmed().isEmpty()) continue;
        if (all) {
            const int k = int(s.indexOf(mark, 0, Qt::CaseInsensitive));
            int len = int(mark.size());
            if (k + len < s.size() && s[k + len] == ' ') ++len;
            w.setPosition(bl.position() + k);
            w.setPosition(bl.position() + k + len, QTextCursor::KeepAnchor);
            w.removeSelectedText();
        } else {
            w.setPosition(bl.position() + col);
            w.insertText(mark + " ");
        }
    }
    w.endEditBlock();
}

void Editor::moveLines(int dir) {
    unfoldAll();
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    if ((dir < 0 && a == 0) || (dir > 0 && b == blockCount() - 1)) return;
    const int anchor = c.anchor(), pos = c.position();
    QTextCursor w(document());
    w.beginEditBlock();
    // lift the neighbouring line over the selected ones
    const QTextBlock nb = document()->findBlockByNumber(dir < 0 ? a - 1 : b + 1);
    const QString text = nb.text();
    const int len = nb.length();
    if (dir < 0) {
        w.setPosition(nb.position());
        w.setPosition(nb.position() + len, QTextCursor::KeepAnchor);
        w.removeSelectedText();
        const QTextBlock last = document()->findBlockByNumber(b - 1);
        w.setPosition(last.position() + last.length() - 1);
        w.insertText("\n" + text);
    } else {
        w.setPosition(nb.position() - 1);
        w.setPosition(nb.position() + len - 1, QTextCursor::KeepAnchor);
        w.removeSelectedText();
        w.setPosition(document()->findBlockByNumber(a).position());
        w.insertText(text + "\n");
    }
    w.endEditBlock();
    const int shift = dir < 0 ? -len : len;
    c.setPosition(anchor + shift);
    c.setPosition(pos + shift, QTextCursor::KeepAnchor);
    setTextCursor(c);
    ensureCursorVisible();
}

void Editor::duplicateLines() {
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    const QTextBlock fb = document()->findBlockByNumber(a), lb = document()->findBlockByNumber(b);
    QTextCursor w(document());
    w.setPosition(fb.position());
    w.setPosition(lb.position() + lb.length() - 1, QTextCursor::KeepAnchor);
    QString s = w.selectedText();
    s.replace(QChar::ParagraphSeparator, '\n');
    const int end = w.selectionEnd(), shift = int(s.size()) + 1;
    const int anchor = c.anchor(), pos = c.position();
    w.setPosition(end);
    w.insertText("\n" + s);
    c.setPosition(anchor + shift);
    c.setPosition(pos + shift, QTextCursor::KeepAnchor);
    setTextCursor(c);
}

void Editor::deleteLines() {
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    const QTextBlock fb = document()->findBlockByNumber(a), lb = document()->findBlockByNumber(b);
    const bool last = !lb.next().isValid();
    c.setPosition(last && a > 0 ? fb.position() - 1 : fb.position());
    c.setPosition(last ? lb.position() + lb.length() - 1 : lb.position() + lb.length(), QTextCursor::KeepAnchor);
    c.removeSelectedText();
    setTextCursor(c);
}

void Editor::joinLines() {
    QTextCursor c;
    int a, b;
    selectedLines(&c, &a, &b);
    if (a == b) b = a + 1;
    if (b >= blockCount()) return;
    QTextCursor w(document());
    w.beginEditBlock();
    for (int n = b; n > a; --n) {
        const QTextBlock bl = document()->findBlockByNumber(n);
        int ws = 0;
        const QString s = bl.text();
        while (ws < s.size() && s[ws].isSpace()) ++ws;
        w.setPosition(bl.position() - 1);
        w.setPosition(bl.position() + ws, QTextCursor::KeepAnchor);
        w.insertText(ws < s.size() ? " " : "");
    }
    w.endEditBlock();
}

void Editor::sortLines() {
    QTextCursor c;
    int a, b;
    if (!selectedLines(&c, &a, &b)) {
        a = 0;
        b = blockCount() - 1;
    }
    QStringList l;
    for (int n = a; n <= b; ++n) l << document()->findBlockByNumber(n).text();
    std::stable_sort(l.begin(), l.end(), [](const QString& x, const QString& y) { return x.compare(y, Qt::CaseInsensitive) < 0; });
    const QTextBlock fb = document()->findBlockByNumber(a), lb = document()->findBlockByNumber(b);
    c.setPosition(fb.position());
    c.setPosition(lb.position() + lb.length() - 1, QTextCursor::KeepAnchor);
    c.insertText(l.join('\n'));
}

void Editor::changeCase(bool upper) {
    QTextCursor c = textCursor();
    if (!c.hasSelection()) c.select(QTextCursor::WordUnderCursor);
    QString s = c.selectedText();
    s.replace(QChar::ParagraphSeparator, '\n');
    const int a = c.selectionStart();
    const QString out = upper ? s.toUpper() : s.toLower();
    c.insertText(out);
    c.setPosition(a);
    c.setPosition(a + int(out.size()), QTextCursor::KeepAnchor);
    setTextCursor(c);
}

void Editor::trimTrailing() {
    QTextCursor w(document());
    w.beginEditBlock();
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) {
        const QString s = b.text();
        qsizetype n = s.size();
        while (n > 0 && s[n - 1].isSpace()) --n;
        if (n == s.size()) continue;
        w.setPosition(b.position() + int(n));
        w.setPosition(b.position() + int(s.size()), QTextCursor::KeepAnchor);
        w.removeSelectedText();
    }
    w.endEditBlock();
}

void Editor::insertAtCursor(const QString& s) {
    textCursor().insertText(s);
    ensureCursorVisible();
}

// ---------------------------------------------------------------- completion
QString Editor::wordBeforeCursor() const {
    const QTextCursor c = textCursor();
    const QString line = c.block().text().left(c.positionInBlock());
    int k = int(line.size());
    while (k > 0 && (line[k - 1].isLetterOrNumber() || line[k - 1] == '_' || line[k - 1] == '$')) --k;
    return line.mid(k);
}

void Editor::gatherLocal(const QString& prefix) {
    QVector<CompletionItem> items;
    QSet<QString> seen;
    for (auto& s : snippets::forLanguage(lang_->name)) {
        if (!fuzzyScore(prefix, s.prefix)) continue;
        seen.insert(s.prefix);
        CompletionItem i;
        i.label = s.prefix;
        i.detail = s.name.isEmpty() ? tx("your snippet") : s.name;
        i.doc = s.body.left(400);
        i.insert = snippets::prepared(s, {}, fileName);
        i.kind = 15;
        i.snippet = true;
        i.local = true;
        i.sort = " ";
        items << i;
    }
    for (auto& w : syntax::words(lang_->name)) {
        if (w.size() < prefix.size() || !fuzzyScore(prefix, w)) continue;
        seen.insert(w);
        CompletionItem i;
        i.label = i.insert = w;
        i.kind = 14;
        i.local = true;
        items << i;
        if (items.size() > 600) break;
    }
    if (document()->characterCount() < 400'000) {
        static const QRegularExpression re("[A-Za-z_$][\\w$]{2,}");
        const int skip = textCursor().position() - int(prefix.size());
        for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) {
            auto it = re.globalMatch(b.text());
            while (it.hasNext()) {
                const auto m = it.next();
                const QString w = m.captured();
                if (seen.contains(w) || b.position() + m.capturedStart() == skip || !fuzzyScore(prefix, w)) continue;
                seen.insert(w);
                CompletionItem i;
                i.label = i.insert = w;
                i.kind = 1;
                i.local = true;
                items << i;
            }
        }
    }
    popup_->setItems(items, prefix);
}

void Editor::triggerCompletion(bool manual) {
    const QString prefix = wordBeforeCursor();
    if (!manual && (prefix.isEmpty() || prefix[0].isDigit())) return popup_->hide();
    // keep what a server sent while the same word goes on
    if (popup_->isVisible() && popup_->property("start").toInt() == textCursor().position() - prefix.size() && popup_->property("word").toBool()) {
        popup_->refilter(prefix);
        if (popup_->isVisible()) popup_->popAt(caretGlobal() - QPoint(fontMetrics().horizontalAdvance(prefix) + 32, 0), fontMetrics().height());
        if (prefix.size() > 1) return;
    }
    popup_->setProperty("start", textCursor().position() - int(prefix.size()));
    popup_->setProperty("word", true);
    emit completionWanted(textCursor().blockNumber(), textCursor().positionInBlock(), {}, ++request_);
    if (!manual && prefix.size() < 2) return;
    gatherLocal(prefix);
    if (!popup_->isEmpty()) popup_->popAt(caretGlobal() - QPoint(fontMetrics().horizontalAdvance(prefix) + 32, 0), fontMetrics().height());
}

void Editor::addCompletions(const QVector<CompletionItem>& items, int requestId) {
    if (requestId != request_ || items.isEmpty() || !hasFocus()) return;
    const QString prefix = wordBeforeCursor();
    if (popup_->property("word").toBool() && prefix.isEmpty()) return;
    QVector<CompletionItem> all = items;
    QSet<QString> have;
    for (auto& i : items) have << i.label << i.label.section('(', 0, 0);
    if (popup_->isVisible())
        for (auto& i : popup_->items())
            if (i.local && !have.contains(i.label)) all << i;
    popup_->setProperty("start", textCursor().position() - int(prefix.size()));
    popup_->setProperty("word", true);
    popup_->setItems(all, prefix);
    if (!popup_->isEmpty()) popup_->popAt(caretGlobal() - QPoint(fontMetrics().horizontalAdvance(prefix) + 32, 0), fontMetrics().height());
}

void Editor::acceptCompletion() {
    const CompletionItem i = popup_->current();
    popup_->hide();
    if (i.label.isEmpty()) return;
    const int prefix = int(wordBeforeCursor().size());
    if (i.snippet) {
        insertSnippet(i.insert, prefix);
        if (!i.raw.isEmpty()) emit completionAccepted(i.raw);
        return;
    }
    QTextCursor c = textCursor();
    c.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor, prefix);
    c.insertText(i.insert);
    setTextCursor(c);
    if (!i.raw.isEmpty()) emit completionAccepted(i.raw);
}

bool Editor::expandSnippet() {
    if (textCursor().hasSelection() || isReadOnly() || !extra_.isEmpty()) return false;
    const QString w = wordBeforeCursor();
    if (w.isEmpty()) return false;
    for (auto& s : snippets::forLanguage(lang_->name))
        if (s.prefix == w) {
            popup_->hide();
            insertSnippet(snippets::prepared(s, {}, fileName), int(w.size()));
            return true;
        }
    return false;
}

double Editor::swatchRoom() const { return QFontMetricsF(font()).height() * .62 + 6; }

int Editor::swatchAt(const QPoint& p, int* line) const {
    if (!look.swatches || !codeMode()) return -1;
    const QTextBlock b = cursorForPosition(p).block();
    if (!b.isValid() || b.text().size() >= 4000) return -1;
    const auto l = swatches::in(b.text(), style_);
    for (int i = 0; i < l.size(); ++i)
        if (swatchRect(b, l[i].col).contains(p)) {
            *line = b.blockNumber();
            return i;
        }
    return -1;
}

QRectF Editor::swatchRect(const QTextBlock& b, int col) const {
    if (col < 1) return {};
    const QTextLine line = b.layout()->lineForTextPosition(col - 1);
    if (!line.isValid()) return {};
    const double s = swatchRoom() - 6, right = line.cursorToX(col) + contentOffset().x();
    const double top = blockBoundingGeometry(b).translated(contentOffset()).top() + line.y();
    return QRectF(right - s - 3, top + (line.height() - s) / 2, s, s);
}

void Editor::pickSwatch(int line, int n, const QColor& c) {
    const QTextBlock b = document()->findBlockByNumber(line);
    const auto l = swatches::in(b.text(), style_);
    if (n < 0 || n >= l.size() || !c.isValid() || isReadOnly()) return;
    QTextCursor k(b);
    k.setPosition(b.position() + l[n].col);
    k.setPosition(b.position() + l[n].col + l[n].length, QTextCursor::KeepAnchor);
    k.insertText(swatches::written(c, b.text().mid(l[n].col, l[n].length)));
}

void Editor::insertSnippet(const QString& text, int removeBefore) {
    // ${1:name}, $1, $0: places to fill in, Tab goes from one to the next
    struct P {
        int n, from, len;
    };
    QVector<P> found;
    QString out;
    std::function<void(QStringView)> parse = [&](QStringView s) {
        for (qsizetype i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                out += s[++i];
            } else if (s[i] == '$' && i + 1 < s.size() && s[i + 1].isDigit()) {
                int n = 0;
                while (i + 1 < s.size() && s[i + 1].isDigit()) n = n * 10 + s[++i].digitValue();
                found.append({n, int(out.size()), 0});
            } else if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{') {
                qsizetype e = i + 2, depth = 1;
                while (e < s.size() && depth) {
                    if (s[e] == '{') ++depth;
                    if (s[e] == '}') --depth;
                    ++e;
                }
                QStringView inner = s.sliced(i + 2, e - i - 3);
                int n = 0;
                qsizetype k = 0;
                while (k < inner.size() && inner[k].isDigit()) n = n * 10 + inner[k++].digitValue();
                const int from = int(out.size());
                if (k < inner.size() && inner[k] == ':') parse(inner.sliced(k + 1));
                else if (k < inner.size() && inner[k] == '|') out += inner.sliced(k + 1).toString().section(',', 0, 0).section('|', 0, 0);
                found.append({n, from, int(out.size()) - from});
                i = e - 1;
            } else {
                out += s[i];
            }
        }
    };
    parse(text);
    const QString line = textCursor().block().text();
    int ws = 0;
    while (ws < line.size() && line[ws].isSpace()) ++ws;
    // later lines keep the indentation of the one they start on
    QString body;
    QVector<int> shift(out.size() + 1);
    for (int i = 0; i < out.size(); ++i) {
        shift[i] = int(body.size()) - i;
        if (out[i] == '\t' && spaces_) body += QString(tab_, ' ');
        else body += out[i];
        if (out[i] == '\n') body += line.left(ws);
    }
    shift[out.size()] = int(body.size() - out.size());
    QTextCursor c = textCursor();
    c.beginEditBlock();
    c.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor, removeBefore);
    const int base = c.selectionStart();
    c.insertText(body);
    c.endEditBlock();
    setTextCursor(c);
    std::stable_sort(found.begin(), found.end(), [](const P& a, const P& b) { return (a.n == 0 ? 1000 : a.n) < (b.n == 0 ? 1000 : b.n); });
    places_.clear();
    for (auto& f : std::as_const(found)) {
        QTextCursor p(document());
        p.setPosition(base + f.from + shift[f.from]);
        p.setPosition(base + f.from + f.len + shift[f.from + f.len], QTextCursor::KeepAnchor);
        places_ << p;
    }
    if (!places_.isEmpty()) nextPlaceholder();
}

bool Editor::nextPlaceholder() {
    if (places_.isEmpty()) return false;
    setTextCursor(places_.takeFirst());
    ensureCursorVisible();
    return true;
}

void Editor::showHover(const QString& md, int requestId) {
    if (requestId != request_ || md.trimmed().isEmpty() || !viewport()->underMouse()) return;
    hoverBox_->showMarkdown(md, viewport()->mapToGlobal(hoverAt_), false);
}

void Editor::showSignature(const QString& html) {
    if (html.isEmpty()) return sigBox_->hide();
    sigBox_->setProperty("line", textCursor().blockNumber());
    sigBox_->showHtml(html, caretGlobal(), true);
}

QSize Editor::contentSize() const {
    const QFontMetricsF fm(font());
    qreal w = 0;
    int n = 0;
    for (QTextBlock b = document()->begin(); b.isValid() && n < 400; b = b.next(), ++n)
        w = qMax(w, fm.horizontalAdvance(b.text().left(400).replace('\t', QString(tab_, ' '))));
    const qreal h = fm.lineSpacing() * qMax(1, blockCount());
    const qreal m = document()->documentMargin() * 2;
    return QSize(int(w + m) + gutterWidth() + 40, int(h + m) + 24);
}

bool Editor::hl_off() const { return hl_->off; }

void Editor::rehighlightLines(const QList<int>& lines) {
    const bool mod = document()->isModified();
    for (int n : lines) {
        const QTextBlock b = document()->findBlockByNumber(n);
        if (b.isValid()) hl_->rehighlightBlock(b);
    }
    document()->setModified(mod);
}
