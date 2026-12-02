// The editor, continued: bookmarks, columns, spelling and links, lists, sticky lines, hints between words.
#include <KSyntaxHighlighting/Theme>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>

#include "../access.h"
#include "../i18n.h"
#include "../spell.h"
#include "../theme.h"
#include "editor.h"
#include "stickylines.h"
#include "swatches.h"

using theme::t;

namespace {
const QRegularExpression& linkRe() {
    static const QRegularExpression re(R"((https?://[^\s<>"'\])}]+[^\s<>"'\])}.,;:!?])|(\bwww\.[^\s<>"'\])}]+[^\s<>"'\])}.,;:!?])|(\b[\w.+-]+@[\w-]+\.[\w.-]+\w)|(\[\[[^\[\]\n]{1,120}\]\])|(?<=\]\()([^)\s]{1,400})(?=\)))");
    return re;
}

QFont smaller(const QFont& f) {
    QFont s = f;
    s.setPointSizeF(qMax(5.0, f.pointSizeF() * .84));
    return s;
}
}  // namespace

// ---------------------------------------------------------------- bookmarks
int Editor::gutterLeft() const { return takesBreakpoints ? 18 : bookmarks_.isEmpty() && breaks_.isEmpty() && execLine_ < 0 ? 0 : 16; }

void Editor::toggleBookmark() {
    const int line = textCursor().blockNumber();
    for (int i = 0; i < bookmarks_.size(); ++i)
        if (bookmarks_[i].blockNumber() == line) {
            bookmarks_.removeAt(i);
            updateGutter();
            emit bookmarksChanged();
            return;
        }
    QTextCursor c(document());
    c.setPosition(textCursor().block().position());
    bookmarks_ << c;
    updateGutter();
    emit bookmarksChanged();
}

void Editor::goBookmark(int dir) {
    const QList<int> l = bookmarks();
    if (l.isEmpty()) return;
    const int now = textCursor().blockNumber();
    int to = dir > 0 ? l.first() : l.last();
    if (dir > 0) {
        for (int x : l)
            if (x > now) {
                to = x;
                break;
            }
    } else {
        for (auto it = l.rbegin(); it != l.rend(); ++it)
            if (*it < now) {
                to = *it;
                break;
            }
    }
    goTo(to);
}

void Editor::clearBookmarks() {
    bookmarks_.clear();
    updateGutter();
    emit bookmarksChanged();
}

QList<int> Editor::bookmarks() const {
    QList<int> l;
    for (auto& c : bookmarks_)
        if (!l.contains(c.blockNumber())) l << c.blockNumber();
    std::sort(l.begin(), l.end());
    return l;
}

void Editor::setBookmarks(const QList<int>& lines) {
    bookmarks_.clear();
    for (int n : lines) {
        const QTextBlock b = document()->findBlockByNumber(n);
        if (!b.isValid()) continue;
        QTextCursor c(document());
        c.setPosition(b.position());
        bookmarks_ << c;
    }
    updateGutter();
}

// ---------------------------------------------------------------- breakpoints
void Editor::setBreakpoints(const QMap<int, int>& lines) {
    breaks_ = lines;
    updateGutter();
}

void Editor::setExecutionLine(int line) {
    if (execLine_ == line) return;
    execLine_ = line;
    updateGutter();
    viewport()->update();
}

// lines were added or taken away at a position: what is known about later lines moves along
void Editor::shiftLines(int at, int by) {
    const int line = document()->findBlock(at).blockNumber();
    auto moved = [&](int n) { return n > line ? qMax(line, n + by) : n; };
    auto shift = [&](auto& map) {
        if (map.isEmpty()) return;
        std::decay_t<decltype(map)> out;
        for (auto it = map.begin(); it != map.end(); ++it) out.insert(moved(it.key()), it.value());
        map = out;
    };
    shift(sem_);
    shift(inlays_);
    shift(blame_);
    shift(breaks_);
    shift(math_);
    if (execLine_ > line) execLine_ = qMax(line, execLine_ + by);
    emit linesShifted(line, by);
}

// ---------------------------------------------------------------- columns
void Editor::selectColumns(int line0, int col0, int line1, int col1) {
    extra_.clear();
    const int step = line1 >= line0 ? 1 : -1;
    QList<QTextCursor> all;
    for (int n = line0;; n += step) {
        const QTextBlock b = document()->findBlockByNumber(n);
        if (b.isValid() && b.isVisible()) {
            // visual columns: a tab counts as wide as it looks
            auto index = [&](int col) {
                const QString s = b.text();
                int at = 0, i = 0;
                while (i < s.size() && at < col) {
                    at += s[i] == '\t' ? tab_ - at % tab_ : 1;
                    ++i;
                }
                return i;
            };
            QTextCursor c(document());
            c.setPosition(b.position() + index(col0));
            c.setPosition(b.position() + index(col1), QTextCursor::KeepAnchor);
            // lines that don't reach the columns are left out, unless nothing is selected anywhere
            int reach = 0;
            for (QChar ch : b.text()) reach += ch == '	' ? tab_ - reach % tab_ : 1;
            if (col0 == col1 ? reach >= col0 || n == line1 : reach > qMin(col0, col1)) all << c;
        }
        if (n == line1) break;
    }
    if (all.isEmpty()) return;
    QTextCursor main = all.takeLast();
    extra_ = all;
    const QSignalBlocker b(this);
    setTextCursor(main);
    blockSignals(false);
    mergeCursors();
    viewport()->update();
}

void Editor::extendColumns(int dLine, int dCol) {
    if (columnEnd_.x() < 0) {
        const QTextCursor c = textCursor();
        auto visual = [&](int pos) {
            const QTextBlock b = document()->findBlock(pos);
            const QString s = b.text().left(pos - b.position());
            int at = 0;
            for (QChar ch : s) at += ch == '\t' ? tab_ - at % tab_ : 1;
            return QPoint(at, b.blockNumber());
        };
        column_ = visual(c.anchor());
        columnEnd_ = visual(c.position());
    }
    const QPoint keep = column_;
    QPoint end = columnEnd_ + QPoint(dCol, dLine);
    end.setX(qMax(0, end.x()));
    end.setY(qBound(0, end.y(), blockCount() - 1));
    selectColumns(keep.y(), keep.x(), end.y(), end.x());
    column_ = keep;
    columnEnd_ = end;
}

// ---------------------------------------------------------------- spelling and links
QString Editor::linkAt(int position) const {
    const QTextBlock b = document()->findBlock(position);
    const int at = position - b.position();
    auto it = linkRe().globalMatch(b.text());
    while (it.hasNext()) {
        const auto m = it.next();
        if (at >= m.capturedStart() && at <= m.capturedEnd()) return m.captured();
    }
    return {};
}

void Editor::refreshMarks() {
    marks_.clear();
    const bool spelling = look.spelling && spell::enabled() && !isReadOnly() && (!codeMode() || look.spellCode) && !hl_off();
    const bool links = look.links && !codeMode();
    if (spelling || links) {
        const QColor comment = styleColor(KSyntaxHighlighting::Theme::Comment), string = styleColor(KSyntaxHighlighting::Theme::String);
        const int caret = hasFocus() && !textCursor().hasSelection() ? textCursor().position() : -1;
        QTextBlock b = firstVisibleBlock();
        const int bottom = viewport()->height();
        for (int n = 0; b.isValid() && n < 200; b = b.next()) {
            if (!b.isVisible()) continue;
            if (blockBoundingGeometry(b).translated(contentOffset()).top() > bottom) break;
            ++n;
            const QString text = b.text();
            if (text.trimmed().isEmpty()) continue;
            if (links) {
                auto it = linkRe().globalMatch(text);
                while (it.hasNext()) {
                    const auto m = it.next();
                    QTextEdit::ExtraSelection s;
                    s.cursor = QTextCursor(document());
                    s.cursor.setPosition(b.position() + int(m.capturedStart()));
                    s.cursor.setPosition(b.position() + int(m.capturedEnd()), QTextCursor::KeepAnchor);
                    s.format.setForeground(t().info);
                    s.format.setFontUnderline(true);
                    s.format.setUnderlineColor(t().info);
                    marks_ << s;
                }
            }
            if (!spelling) continue;
            const auto math = math_.constFind(b.blockNumber());
            for (auto& m : spell::check(text)) {
                // x·eˣ isn't a word
                if (math != math_.constEnd() && m.start < math->start + math->length && m.start + m.length > math->start) continue;
                const int a = b.position() + m.start, z = a + m.length;
                if (caret > a && caret <= z) continue;  // still being written
                if (codeMode()) {  // only words people read: comments
                    bool in = false;
                    for (auto& f : b.layout()->formats())
                        if (m.start >= f.start && m.start < f.start + f.length) in = in || f.format.foreground().color() == comment;
                    if (!in) continue;
                }
                QTextEdit::ExtraSelection s;
                s.cursor = QTextCursor(document());
                s.cursor.setPosition(a);
                s.cursor.setPosition(z, QTextCursor::KeepAnchor);
                s.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
                s.format.setUnderlineColor(t().bad);
                s.format.setProperty(QTextFormat::UserProperty, true);
                marks_ << s;
            }
        }
        Q_UNUSED(string);
    }
    updateExtra();
}

void Editor::contextMenuEvent(QContextMenuEvent* e) {
    popup_->hide();
    hoverBox_->hide();
    QTextCursor at = e->reason() == QContextMenuEvent::Keyboard ? textCursor() : cursorForPosition(e->pos());
    if (!textCursor().hasSelection() || at.position() < textCursor().selectionStart() || at.position() > textCursor().selectionEnd()) {
        clearExtraCursors();
        setTextCursor(at);
    }
    QMenu* m = createStandardContextMenu();
    QAction* first = m->actions().value(0);
    auto before = [&](const QString& text, const std::function<void()>& f) {
        auto* a = new QAction(text, m);
        connect(a, &QAction::triggered, this, f);
        m->insertAction(first, a);
        return a;
    };
    // a misspelt word comes first
    for (auto& s : std::as_const(marks_)) {
        if (!s.format.hasProperty(QTextFormat::UserProperty) || at.position() < s.cursor.selectionStart() || at.position() > s.cursor.selectionEnd()) continue;
        const QTextCursor word = s.cursor;
        const QString w = word.selectedText();
        const QStringList all = spell::suggest(w);
        for (const QString& x : all) {
            QAction* a = before(QString(x).replace('&', "&&"), [this, word, x] {
                QTextCursor c = word;
                c.insertText(x);
                setTextCursor(c);
            });
            QFont f = a->font();
            f.setBold(true);
            a->setFont(f);
        }
        if (all.isEmpty()) before(tx("No suggestions"), [] {})->setEnabled(false);
        before(tx("Add “%1” to the dictionary").arg(w), [this, w] {
            spell::add(w);
            refreshMarks();
        });
        before(tx("Ignore “%1”").arg(w), [this, w] {
            spell::ignore(w);
            refreshMarks();
        });
        m->insertSeparator(first);
        break;
    }
    const QString link = linkAt(at.position());
    if (!link.isEmpty()) {
        before(tx("Open link"), [this, link] { emit linkActivated(link); });
        m->insertSeparator(first);
    }
    emit menuWanted(m);
    m->exec(e->globalPos());
    delete m;
}

void Editor::inputMethodEvent(QInputMethodEvent* e) {
    QPlainTextEdit::inputMethodEvent(e);
    if (!e->commitString().isEmpty()) markTimer_.start();
}

// ---------------------------------------------------------------- writing
void Editor::writingKey(QKeyEvent* e) {
    if (!look.autocorrect || !look.spelling || !spell::enabled() || e->text().size() != 1) return;
    const QChar ch = e->text()[0];
    if (!(ch.isSpace() || QString(".,;:!?)").contains(ch))) return;
    // the word that was just finished
    QTextCursor c = textCursor();
    QTextBlock b = c.block();
    int end = c.positionInBlock() - 1;
    if (ch == '\r' || ch == '\n') {
        b = b.previous();
        end = int(b.text().size());
    }
    if (!b.isValid() || end <= 0) return;
    const QString s = b.text();
    int a = end;
    while (a > 0 && (s[a - 1].isLetter() || s[a - 1] == '\'' || s[a - 1] == u'’')) --a;
    if (end - a < 2 || (a > 0 && !s[a - 1].isSpace() && !QString("(\"“‘").contains(s[a - 1]))) return;
    const QString fix = spell::corrected(s.mid(a, end - a));
    if (fix.isEmpty()) return;
    QTextCursor w(document());
    w.setPosition(b.position() + a);
    w.setPosition(b.position() + end, QTextCursor::KeepAnchor);
    w.insertText(fix);  // a step of its own: undo brings back what was typed
}

bool Editor::continueList() {
    QTextCursor c = textCursor();
    if (c.hasSelection()) return false;
    static const QRegularExpression re(R"(^(\s*)(?:([-*+])|(\d{1,6})([.)]))(\s+)(\[[ xX]\]\s+)?)");
    const QString s = c.block().text();
    const auto m = re.match(s);
    if (!m.hasMatch() || c.positionInBlock() < m.capturedEnd()) return false;
    if (s.mid(m.capturedEnd()).trimmed().isEmpty()) {  // an empty point ends the list
        c.movePosition(QTextCursor::StartOfBlock);
        c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        return true;
    }
    QString next = m.captured(1);
    if (!m.captured(2).isEmpty()) next += m.captured(2);
    else next += QString::number(m.captured(3).toInt() + 1) + m.captured(4);
    next += m.captured(5);
    if (!m.captured(6).isEmpty()) next += "[ ] ";
    c.insertText("\n" + next);
    setTextCursor(c);
    ensureCursorVisible();
    return true;
}

bool Editor::wrapSelection(const QString& typed) {
    QTextCursor c = textCursor();
    if (!c.hasSelection() || typed.size() != 1) return false;
    static const QHash<QChar, QPair<QString, QString>> pairs = {{'*', {"*", "*"}}, {'_', {"_", "_"}}, {'`', {"`", "`"}}, {'~', {"~", "~"}}, {'"', {"\"", "\""}}, {'(', {"(", ")"}}, {'[', {"[", "]"}}, {'{', {"{", "}"}}};
    const auto it = pairs.constFind(typed[0]);
    if (it == pairs.constEnd()) return false;
    const bool markup = QString("*_`~").contains(typed[0]);
    if (markup && lang_->name != "Markdown") return false;
    QString s = c.selectedText();
    if (s.contains(QChar::ParagraphSeparator)) return false;
    const int a = c.selectionStart();
    c.insertText(it->first + s + it->second);
    c.setPosition(a + 1);
    c.setPosition(a + 1 + int(s.size()), QTextCursor::KeepAnchor);
    setTextCursor(c);
    return true;
}

bool Editor::toggleCheck(int line) {
    const QTextBlock b = document()->findBlockByNumber(line);
    static const QRegularExpression re(R"(^\s*(?:[-*+]|\d+[.)])\s+\[([ xX])\])");
    const auto m = re.match(b.text());
    if (!m.hasMatch()) return false;
    QTextCursor c(document());
    c.setPosition(b.position() + int(m.capturedStart(1)));
    c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
    c.insertText(m.captured(1) == " " ? "x" : " ");
    return true;
}

// ---------------------------------------------------------------- what others know
void Editor::setSemantic(const QHash<int, QVector<SemToken>>& tokens) {
    QSet<int> lines;
    for (auto it = sem_.begin(); it != sem_.end(); ++it) lines << it.key();
    for (auto it = tokens.begin(); it != tokens.end(); ++it) lines << it.key();
    QList<int> changed;
    for (int n : std::as_const(lines)) {
        const auto a = sem_.value(n), b = tokens.value(n);
        bool same = a.size() == b.size();
        for (int i = 0; same && i < a.size(); ++i) same = a[i].col == b[i].col && a[i].length == b[i].length && a[i].type == b[i].type && a[i].mods == b[i].mods;
        if (!same) changed << n;
    }
    sem_ = tokens;
    rehighlightLines(changed);
}

void Editor::setInlays(const QHash<int, QVector<Inlay>>& hints) {
    QSet<int> lines;
    for (auto it = inlays_.begin(); it != inlays_.end(); ++it) lines << it.key();
    for (auto it = hints.begin(); it != hints.end(); ++it) lines << it.key();
    QList<int> changed;
    for (int n : std::as_const(lines)) {
        const auto a = inlays_.value(n), b = hints.value(n);
        bool same = a.size() == b.size();
        for (int i = 0; same && i < a.size(); ++i) same = a[i].col == b[i].col && a[i].text == b[i].text;
        if (!same) changed << n;
    }
    inlays_ = hints;
    rehighlightLines(changed);
    viewport()->update();
}

void Editor::setBlame(const QHash<int, QString>& lines) {
    blame_ = lines;
    viewport()->update();
}

void Editor::paintExtras(QPainter& p, QPaintEvent* e) {
    if (look.inlays && !inlays_.isEmpty()) {
        const QFont f = smaller(font());
        p.setFont(f);
        const QFontMetricsF fm(f);
        QTextBlock b = firstVisibleBlock();
        qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
        while (b.isValid() && top <= e->rect().bottom()) {
            const qreal h = blockBoundingRect(b).height();
            if (b.isVisible()) {
                const auto it = inlays_.constFind(b.blockNumber());
                if (it != inlays_.constEnd())
                    for (auto& k : *it) {
                        if (k.col < 1 || k.col > b.text().size()) continue;
                        const QTextLine line = b.layout()->lineForTextPosition(k.col - 1);
                        if (!line.isValid()) continue;
                        const double w = fm.horizontalAdvance(k.text) + 12;
                        const double right = line.cursorToX(k.col) + contentOffset().x();
                        const QRectF r(right - w + 2, top + line.y() + 1.5, w - 4, line.height() - 3);
                        QColor bg = t().text;
                        bg.setAlpha(t().dark ? 20 : 16);
                        p.setRenderHint(QPainter::Antialiasing);
                        p.setPen(Qt::NoPen);
                        p.setBrush(bg);
                        p.drawRoundedRect(r, 3, 3);
                        p.setPen(t().text3);
                        p.drawText(r, Qt::AlignCenter, k.text);
                    }
            }
            top += h;
            b = b.next();
        }
    }
    if (look.swatches && codeMode()) {
        QTextBlock b = firstVisibleBlock();
        qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
        p.setRenderHint(QPainter::Antialiasing);
        while (b.isValid() && top <= e->rect().bottom()) {
            if (b.isVisible() && b.text().size() < 4000)
                for (auto& s : swatches::in(b.text(), style_)) {
                    const QRectF r = swatchRect(b, s.col);
                    if (r.isEmpty()) continue;
                    if (s.color.alpha() < 255) {  // something to see through to
                        p.fillRect(r, Qt::white);
                        p.fillRect(QRectF(r.topLeft(), r.size() / 2), QColor("#b8b8c0"));
                        p.fillRect(QRectF(r.center(), r.size() / 2), QColor("#b8b8c0"));
                    }
                    p.setPen(QPen(t().dark ? QColor(255, 255, 255, 110) : QColor(0, 0, 0, 110), 1));
                    p.setBrush(s.color);
                    p.drawRoundedRect(r, 2, 2);
                }
            top += blockBoundingRect(b).height();
            b = b.next();
        }
    }
    if (!math_.isEmpty()) paintMath(p, e);
    if (!ghost_.isEmpty() && ghostAt_ == textCursor().position()) {
        const QRect at = cursorRect();
        QColor grey = t().text3;
        p.setFont(font());
        p.setPen(grey);
        const QStringList l = ghost_.split('\n');
        p.drawText(QPointF(at.left() + 1, at.top() + fontMetrics().ascent()), l.first());
        if (l.size() > 1) {  // the other lines in a little card below
            const QStringList more = l.mid(1, 12);
            int w = 0;
            for (auto& x : more) w = qMax(w, fontMetrics().horizontalAdvance(QString(x).replace('\t', QString(tab_, ' '))));
            const double lh = fontMetrics().lineSpacing();
            const QRectF card(contentOffset().x() + document()->documentMargin() - 6, at.bottom() + 3, qMin(double(viewport()->width()) - 20, w + 12.0), lh * (more.size() + (l.size() > 13)) + 8);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(t().border, 1));
            p.setBrush(t().raised);
            p.drawRoundedRect(card, 5, 5);
            p.setPen(t().text2);
            for (int i = 0; i < more.size(); ++i) p.drawText(QPointF(card.left() + 6, card.top() + 4 + i * lh + fontMetrics().ascent()), QString(more[i]).replace('\t', QString(tab_, ' ')));
            if (l.size() > 13) p.drawText(QPointF(card.left() + 6, card.top() + 4 + more.size() * lh + fontMetrics().ascent()), "…");
        }
    }
    if (look.blame && !blame_.isEmpty()) {
        const QTextBlock b = textCursor().block();
        const QString s = blame_.value(b.blockNumber());
        if (!s.isEmpty() && b.isVisible()) {
            const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
            const double x = b.layout()->lineCount() ? b.layout()->lineAt(b.layout()->lineCount() - 1).naturalTextRect().right() : 0;
            p.setFont(smaller(font()));
            p.setPen(t().text3);
            p.drawText(QRectF(contentOffset().x() + x + 36, r.top(), 900, r.height()), Qt::AlignVCenter, s);
        }
    }
}

// ---------------------------------------------------------------- answers
void Editor::setMath(const QHash<int, MathMark>& m) {
    if (m == math_) return;
    mathNew_.clear();
    for (auto it = m.begin(); it != m.end(); ++it)
        if (!math_.contains(it.key())) mathNew_.insert(it.key());
    math_ = m;
    if (!mathNew_.isEmpty()) {
        mathIn_.set(0);
        mathIn_.to(1, motion::FAST, motion::Ease::Fade);
    }
    if (!math_.contains(mathHover_)) mathHover_ = -1;
    viewport()->update();
    if (look.spelling && !codeMode()) markTimer_.start();
}

// right behind the text: as more text if it was asked for, else as a small label
QRectF Editor::mathPlace(const QTextBlock& b, const QRectF& block, const MathMark& m, QString* text) const {
    if (!b.layout()->lineCount()) return {};
    const QTextLine line = b.layout()->lineAt(b.layout()->lineCount() - 1);
    const double x = contentOffset().x() + line.cursorToX(line.textStart() + line.textLength());
    const QFontMetricsF fm(m.asks ? font() : smaller(font()));
    const double space = QFontMetricsF(font()).horizontalAdvance(' ');
    const double left = x + (m.asks ? (b.text().endsWith(' ') ? 0 : space) : space * 3), right = viewport()->width() - 8;
    const double pad = m.asks ? 0 : 8, whole = fm.horizontalAdvance(m.text) + 2 * pad + 1;
    const double w = std::min(whole, right - left);
    QRectF r(left, block.top() + line.y(), w, line.height());
    if (w < whole && w < 46) {  // no room: over the end of the line
        r.setLeft(right - 30);
        r.setWidth(30);
        *text = QStringLiteral("=…");
        return r.adjusted(0, 1.5, 0, -1.5);
    }
    *text = w < whole ? fm.elidedText(m.text, Qt::ElideRight, w - 2 * pad) : m.text;
    return m.asks ? r : r.adjusted(0, 1.5, 0, -1.5);
}

void Editor::paintMath(QPainter& p, QPaintEvent* e) {
    QTextBlock b = firstVisibleBlock();
    qreal top = blockBoundingGeometry(b).translated(contentOffset()).top();
    p.setRenderHint(QPainter::Antialiasing);
    while (b.isValid() && top <= e->rect().bottom()) {
        const QRectF block(0, top, viewport()->width(), blockBoundingRect(b).height());
        const auto it = b.isVisible() ? math_.constFind(b.blockNumber()) : math_.constEnd();
        if (it != math_.constEnd()) {
            QString s;
            const QRectF r = mathPlace(b, block, *it, &s);
            double see = mathNew_.contains(it.key()) ? mathIn_.now() : 1;
            if (it->line != b.text()) see *= .4;  // it is being worked out again
            const bool hover = it.key() == mathHover_, over = s == QStringLiteral("=…");
            p.setOpacity(see);
            p.setFont(it->asks && !over ? font() : smaller(font()));
            if (!it->asks || over) {
                QColor bg = over ? t().raised : t().accentSoft;
                if (hover) bg = theme::highContrast() ? t().hover : QColor(t().accent.red(), t().accent.green(), t().accent.blue(), t().dark ? 74 : 60);
                p.setPen(theme::highContrast() || over ? QPen(t().border, 1) : QPen(Qt::NoPen));
                p.setBrush(bg);
                p.drawRoundedRect(r, 5, 5);
            }
            p.setPen(theme::highContrast() && !it->asks ? t().text : t().dark || it->asks ? t().accentText : t().accentText.darker(112));
            p.drawText(r, (it->asks && !over ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter | Qt::TextDontClip | Qt::TextSingleLine, s);
            if (hover && it->asks && !over) p.drawLine(QPointF(r.left(), r.bottom() - 1.5), QPointF(r.right(), r.bottom() - 1.5));
            p.setOpacity(1);
        }
        top += block.height();
        b = b.next();
    }
}

QRectF Editor::mathRect(int line) const {
    const QTextBlock b = document()->findBlockByNumber(line);
    const auto it = math_.constFind(line);
    if (!b.isValid() || !b.isVisible() || it == math_.constEnd()) return {};
    QString s;
    const QRectF block = blockBoundingGeometry(b).translated(contentOffset());
    return mathPlace(b, block, *it, &s);
}

int Editor::mathAt(QPoint at) const {
    if (codeMode()) return -1;
    const int line = cursorForPosition(at).blockNumber();
    return math_.contains(line) && mathRect(line).adjusted(-2, 0, 2, 0).contains(at) ? line : -1;
}

bool Editor::takeMath() {
    const QTextCursor c = textCursor();
    if (c.hasSelection() || !extra_.isEmpty() || isReadOnly()) return false;
    const auto it = math_.constFind(c.blockNumber());
    if (it == math_.constEnd() || !it->asks || it->fill.isEmpty() || it->line != c.block().text()) return false;
    const QString s = c.block().text();
    if (!s.mid(c.positionInBlock()).trimmed().isEmpty()) return false;
    QTextCursor w(c);
    w.movePosition(QTextCursor::EndOfBlock);
    w.beginEditBlock();  // a step of its own to undo
    w.insertText((s.endsWith(' ') ? QString() : QStringLiteral(" ")) + it->fill);
    w.endEditBlock();
    setTextCursor(w);
    ensureCursorVisible();
    return true;
}

void Editor::setGhost(const QString& text) {
    if (text == ghost_) return;
    ghost_ = text;
    ghostAt_ = text.isEmpty() ? -1 : textCursor().position();
    if (!ghost_.isEmpty()) {
        popup_->hide();
        access::announce(tx("Suggestion: %1").arg(ghost_.left(200)), this);
    }
    viewport()->update();
}

void Editor::setSpoken(int from, int length) {
    spoken_ = QTextCursor();
    if (from >= 0 && from + length < document()->characterCount()) {
        spoken_ = QTextCursor(document());
        spoken_.setPosition(from);
        spoken_.setPosition(from + length, QTextCursor::KeepAnchor);
        // keeps it in view, without moving the cursor
        const QRect r = cursorRect(spoken_);
        if (r.bottom() > viewport()->height() - 20 || r.top() < 0) verticalScrollBar()->setValue(verticalScrollBar()->value() + (r.top() < 0 ? -3 : qMax(1, (r.bottom() - viewport()->height() / 2) / qMax(1, lineHeightOf()))));
    }
    updateExtra();
}

// ---------------------------------------------------------------- merge conflicts
static const char* CONFLICT_WORDS[] = {"Keep mine", "Take theirs", "Keep both"};

static QRectF conflictWord(const Editor* ed, const QRectF& line, int which, const QFont& f) {
    const QFontMetricsF fm(f);
    double x = line.left();
    for (int i = 0; i < which; ++i) x += fm.horizontalAdvance(tx(CONFLICT_WORDS[i])) + 24;
    Q_UNUSED(ed);
    return QRectF(x, line.top() + 1, fm.horizontalAdvance(tx(CONFLICT_WORDS[which])) + 16, line.height() - 2);
}

static QRectF conflictLine(const QRectF& block, double textWidth, double left) { return QRectF(left + textWidth + 24, block.top(), 600, block.height()); }

void Editor::paintConflicts(QPainter& p, QPaintEvent* e) {
    QTextBlock b = firstVisibleBlock();
    // one may have begun above
    int part = 0;
    QTextBlock up = b.previous();
    for (int n = 0; up.isValid() && n < 400; up = up.previous(), ++n) {
        const QString s = up.text();
        if (s.startsWith("<<<<<<< ")) part = 1;
        else if (s == "=======") part = 2;
        else if (s.startsWith(">>>>>>> ")) part = 0;
        else continue;
        break;
    }
    const QFont f = smaller(font());
    while (b.isValid()) {
        const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
        if (r.top() > e->rect().bottom()) break;
        const QString s = b.text();
        if (b.isVisible()) {
            const bool starts = s.startsWith("<<<<<<< "), ends = part && s.startsWith(">>>>>>> ");
            if (starts) part = 1;
            QColor c;
            if (part == 1) c = t().good;
            else if (part == 2) c = t().info;
            if (c.isValid()) {
                c.setAlpha(starts || ends || s == "=======" ? 46 : 20);
                p.fillRect(QRectF(0, r.top(), viewport()->width(), r.height()), c);
            }
            if (starts) {
                p.setFont(f);
                p.setRenderHint(QPainter::Antialiasing);
                const QRectF line = conflictLine(r, QFontMetricsF(font()).horizontalAdvance(s), contentOffset().x());
                for (int i = 0; i < 3; ++i) {
                    const QRectF w = conflictWord(this, line, i, f);
                    const bool hover = w.contains(viewport()->mapFromGlobal(QCursor::pos())) && viewport()->underMouse();
                    p.setPen(QPen(hover ? t().accent : t().border, 1));
                    p.setBrush(hover ? t().accentSoft : t().raised);
                    p.drawRoundedRect(w, 4, 4);
                    p.setPen(hover ? t().accentText : t().text);
                    p.drawText(w, Qt::AlignCenter, tx(CONFLICT_WORDS[i]));
                }
            }
            if (part == 1 && s == "=======") part = 2;
            if (ends) part = 0;
        }
        b = b.next();
    }
}

int Editor::conflictAt(QPoint at, int* line) const {
    const QTextBlock b = cursorForPosition(at).block();
    if (!b.text().startsWith("<<<<<<< ")) return -1;
    const QRectF r = blockBoundingGeometry(b).translated(contentOffset());
    const QFont f = smaller(font());
    const QRectF l = conflictLine(r, QFontMetricsF(font()).horizontalAdvance(b.text()), contentOffset().x());
    for (int i = 0; i < 3; ++i)
        if (conflictWord(this, l, i, f).contains(at)) {
            *line = b.blockNumber();
            return i;
        }
    return -1;
}

bool Editor::resolveConflict(int line, int which) {
    QTextBlock first = document()->findBlockByNumber(line);
    if (!first.isValid() || !first.text().startsWith("<<<<<<< ")) return false;
    QStringList ours, theirs;
    QTextBlock b = first.next();
    int part = 1;
    for (; b.isValid(); b = b.next()) {
        const QString s = b.text();
        if (s.startsWith("<<<<<<< ")) return false;
        if (s.startsWith("||||||| ") && part == 1) part = 3;  // what it was before; not wanted
        else if (s == "=======" && part != 2) part = 2;
        else if (s.startsWith(">>>>>>> ") && part == 2) break;
        else if (part == 1) ours << s;
        else if (part == 2) theirs << s;
    }
    if (!b.isValid()) return false;
    const QStringList keep = which == 0 ? ours : which == 1 ? theirs : ours + theirs;
    QTextCursor c(document());
    c.setPosition(first.position());
    const bool last = !b.next().isValid();
    c.setPosition(last ? b.position() + b.length() - 1 : b.next().position(), QTextCursor::KeepAnchor);
    c.insertText(keep.isEmpty() ? QString() : keep.join('\n') + (last ? "" : "\n"));
    return true;
}

// ---------------------------------------------------------------- sticky lines
int Editor::lineHeightOf() const { return int(blockBoundingRect(document()->firstBlock()).height()); }

QVector<int> Editor::stickyChain() const {
    QVector<int> chain;
    if (!codeMode() || !look.sticky || verticalScrollBar()->value() == 0) return chain;
    QTextBlock b = firstVisibleBlock();
    // the first line that is really visible below the ones kept, found by trying
    for (int kept = 0; kept < 5; ++kept) {
        chain.clear();
        QTextBlock line = b;
        for (int i = 0; i < kept && line.isValid(); ++i) line = line.next();
        while (line.isValid() && line.text().trimmed().isEmpty()) line = line.next();
        if (!line.isValid()) break;
        int indent = indentOf(line.text());
        static const QRegularExpression closing(R"(^\s*[})\]]|^\s*end\b)");
        if (closing.match(line.text()).hasMatch()) ++indent;
        QTextBlock up = line.previous();
        for (int n = 0; up.isValid() && indent > 0 && n < 4000; up = up.previous(), ++n) {
            const QString s = up.text();
            if (s.trimmed().isEmpty()) continue;
            const int in = indentOf(s);
            if (in >= indent) continue;
            // a brace alone belongs to the line above it
            if (s.trimmed() == "{" && up.previous().isValid() && !up.previous().text().trimmed().isEmpty()) up = up.previous();
            static const QRegularExpression label(R"(^\s*(public|private|protected|signals|case\b.*|default)\s*:|^\s*[})\]#])");
            if (label.match(up.text()).hasMatch()) {
                if (in == 0) break;
                continue;
            }
            chain.prepend(up.blockNumber());
            indent = in;
        }
        while (!chain.isEmpty() && chain.last() >= b.blockNumber() + kept) chain.removeLast();
        if (chain.size() > 4) chain = chain.mid(0, 4);
        if (chain.size() <= kept) break;
    }
    return chain;
}

StickyLines::StickyLines(Editor* e) : QWidget(e), ed_(e) {
    setCursor(Qt::PointingHandCursor);
    hide();
    QObject::connect(e, &QPlainTextEdit::updateRequest, this, [this] { place(); });
}

void StickyLines::place() {
    const QVector<int> now = ed_->stickyChain();
    const int h = ed_->lineHeightOf();
    if (now.isEmpty()) {
        lines_.clear();
        return hide();
    }
    const QRect g(ed_->contentsRect().left(), ed_->viewport()->y(), ed_->viewport()->geometry().right() - ed_->contentsRect().left() + 1, int(now.size()) * h + 1);
    if (g != geometry()) setGeometry(g);
    if (lines_ != now || isHidden()) {
        lines_ = now;
        show();
        raise();
    }
    update();
}

void StickyLines::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), t().editor);
    const int h = ed_->lineHeightOf(), gutter = ed_->gutterWidth();
    for (int i = 0; i < lines_.size(); ++i) {
        const QTextBlock b = ed_->document()->findBlockByNumber(lines_[i]);
        if (!b.isValid()) continue;
        const QPointF at(gutter + ed_->contentOffset().x(), i * h);
        p.setFont(ed_->font());
        p.setPen(t().text3);
        if (gutter > 24) p.drawText(QRectF(0, at.y(), gutter - ed_->foldColumn() - 8, h), Qt::AlignRight, QString::number(lines_[i] + 1));
        p.save();
        p.setClipRect(gutter, 0, width() - gutter, height());
        p.setPen(t().text);
        b.layout()->draw(&p, at);
        p.restore();
    }
    p.setPen(t().line);
    p.drawLine(0, height() - 1, width(), height() - 1);
}

void StickyLines::mousePressEvent(QMouseEvent* e) {
    const int i = int(e->position().y()) / qMax(1, ed_->lineHeightOf());
    if (i >= 0 && i < lines_.size()) ed_->goTo(lines_[i], ed_->indentOf(ed_->document()->findBlockByNumber(lines_[i]).text()));
}

void StickyLines::wheelEvent(QWheelEvent* e) { QApplication::sendEvent(ed_->viewport(), e); }
