#include "markdown.h"

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#include <QAbstractTextDocumentLayout>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextList>
#include <QTextTable>

#include "ide/editor.h"
#include "ide/syntax.h"
#include "theme.h"

using theme::t;

namespace {
// colours for a fenced code block
class Painter : public KSyntaxHighlighting::AbstractHighlighter {
public:
    struct Run {
        int at, len;
        QColor c;
        bool italic;
    };
    QVector<Run> runs;
    KSyntaxHighlighting::State state;
    void line(const QString& s) {
        runs.clear();
        state = highlightLine(s, state);
    }

protected:
    void applyFormat(int offset, int length, const KSyntaxHighlighting::Format& f) override {
        if (length > 0 && f.hasTextColor(theme())) runs.append({offset, length, f.textColor(theme()), f.isItalic(theme())});
    }
};
}  // namespace

MarkdownView::MarkdownView(QWidget* parent) : QTextBrowser(parent) {
    setObjectName("markdownView");
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) { emit linkClicked(u.toString(QUrl::FullyDecoded)); });
    connect(theme::notifier(), &theme::Notifier::changed, this, &MarkdownView::render);
}

void MarkdownView::setSource(const QString& markdown, const QString& dir) {
    if (markdown == text_ && dir == dir_) return;
    text_ = markdown;
    dir_ = dir;
    render();
}

QVariant MarkdownView::loadResource(int type, const QUrl& name) {
    if (type == QTextDocument::ImageResource) {
        // only pictures on this PC: opening a note must not call anywhere
        QString f = name.isLocalFile() ? name.toLocalFile() : name.scheme().isEmpty() ? name.path() : QString();
        if (f.isEmpty()) return {};
        if (QFileInfo(f).isRelative() && !dir_.isEmpty()) f = dir_ + "/" + f;
        QImageReader r(f);
        r.setAutoTransform(true);
        const QSize s = r.size();
        const int room = qMax(120, viewport()->width() - 60);
        if (s.isValid() && s.width() > room) r.setScaledSize(s.scaled(room, 100000, Qt::KeepAspectRatio));
        return r.read();
    }
    return {};
}

void MarkdownView::render() {
    const int keep = verticalScrollBar()->value();
    document()->setMarkdown(markdown::prepare(text_), QTextDocument::MarkdownDialectGitHub);
    dress(document(), t().dark, 11);
    verticalScrollBar()->setValue(keep);
}

void MarkdownView::dress(QTextDocument* doc, bool dark, double size) {
    const QColor text = dark ? t().text : QColor("#1d1d22"), dim = dark ? t().text2 : QColor("#5b5b66");
    doc->setUndoRedoEnabled(false);
    doc->setDocumentMargin(24);
    QFont base(theme::family());
    base.setPointSizeF(size);
    doc->setDefaultFont(base);
    QTextCursor all(doc);
    all.beginEditBlock();
    KSyntaxHighlighting::Repository& repo = syntax::repo();
    Painter hl;
    hl.setTheme(dark == t().dark ? syntax::theme() : repo.defaultTheme(dark ? KSyntaxHighlighting::Repository::DarkTheme : KSyntaxHighlighting::Repository::LightTheme));
    QString lang;
    bool inCode = false;
    for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
        QTextCursor c(b);
        QTextBlockFormat bf = b.blockFormat();
        const bool code = bf.hasProperty(QTextFormat::BlockCodeFence) || bf.hasProperty(QTextFormat::BlockCodeLanguage);
        const int level = bf.headingLevel();
        if (level) {
            static const double scale[] = {1, 1.9, 1.5, 1.25, 1.1, 1, 1};
            bf.setTopMargin(level <= 2 ? 18 : 12);
            bf.setBottomMargin(6);
            c.setBlockFormat(bf);
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            QTextCharFormat f;
            f.setFontPointSize(size * scale[qMin(level, 6)]);
            f.setFontWeight(QFont::DemiBold);
            f.setForeground(text);
            c.mergeCharFormat(f);
        } else if (code) {
            const QString now = bf.property(QTextFormat::BlockCodeLanguage).toString();
            if (!inCode || now != lang) {
                lang = now;
                hl.state = KSyntaxHighlighting::State();
                auto d = repo.definitionForName(lang);
                if (!d.isValid() && !lang.isEmpty()) d = repo.definitionForFileName("x." + lang);
                if (!d.isValid() && !lang.isEmpty())
                    for (auto& x : repo.definitions())
                        if (x.name().compare(lang, Qt::CaseInsensitive) == 0) d = x;
                hl.setDefinition(d);
            }
            bf.setBackground(dark ? t().panel : QColor("#f3f3f6"));
            bf.setLeftMargin(0);
            bf.setTextIndent(10);
            bf.setTopMargin(inCode ? 0 : 8);
            bf.setBottomMargin(b.next().isValid() && (b.next().blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.next().blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) ? 0 : 10);
            bf.setNonBreakableLines(false);
            c.setBlockFormat(bf);
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            QTextCharFormat f;
            f.setFontFamilies({theme::monoFamily()});
            f.setFontPointSize(size * .92);
            f.setForeground(text);
            c.mergeCharFormat(f);
            hl.line(b.text());
            for (auto& r : std::as_const(hl.runs)) {
                if (r.at + r.len > b.text().size()) continue;
                QTextCursor k(doc);
                k.setPosition(b.position() + r.at);
                k.setPosition(b.position() + r.at + r.len, QTextCursor::KeepAnchor);
                QTextCharFormat g;
                g.setForeground(r.c);
                g.setFontItalic(r.italic);
                k.mergeCharFormat(g);
            }
        } else {
            if (bf.hasProperty(QTextFormat::BlockQuoteLevel)) {
                bf.setLeftMargin(18 * bf.intProperty(QTextFormat::BlockQuoteLevel));
                bf.setProperty(QTextFormat::UserProperty, true);
            }
            if (!b.textList() && !QTextCursor(b).currentTable()) {
                bf.setTopMargin(4);
                bf.setBottomMargin(8);
            }
            bf.setLineHeight(130, QTextBlockFormat::ProportionalHeight);
            c.setBlockFormat(bf);
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment fr = it.fragment();
                if (!fr.isValid()) continue;
                const QTextCharFormat was = fr.charFormat();
                QTextCharFormat f;
                if (was.isAnchor()) {
                    f.setForeground(dark ? t().info : QColor("#1a66c0"));
                    f.setFontUnderline(true);
                } else {
                    f.setForeground(bf.hasProperty(QTextFormat::BlockQuoteLevel) ? dim : text);
                }
                if (was.fontFixedPitch()) {
                    f.setFontFamilies({theme::monoFamily()});
                    f.setFontPointSize(size * .92);
                    f.setBackground(dark ? t().raised : QColor("#ededf1"));
                }
                QTextCursor k(doc);
                k.setPosition(fr.position());
                k.setPosition(fr.position() + fr.length(), QTextCursor::KeepAnchor);
                k.mergeCharFormat(f);
            }
        }
        inCode = code;
    }
    // tables
    QList<QTextFrame*> frames = doc->rootFrame()->childFrames();
    while (!frames.isEmpty()) {
        QTextFrame* f = frames.takeFirst();
        frames << f->childFrames();
        if (auto* tb = qobject_cast<QTextTable*>(f)) {
            QTextTableFormat tf = tb->format();
            tf.setBorder(1);
            tf.setBorderCollapse(true);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            tf.setBorderBrush(dark ? t().border : QColor("#c9c9d2"));
            tf.setCellPadding(7);
            tf.setCellSpacing(0);
            tf.setTopMargin(6);
            tf.setBottomMargin(10);
            tb->setFormat(tf);
            for (int col = 0; col < tb->columns(); ++col) {
                QTextTableCell cell = tb->cellAt(0, col);
                QTextCharFormat cf = cell.format();
                cf.setBackground(dark ? t().panel : QColor("#f3f3f6"));
                cell.setFormat(cf);
            }
        }
    }
    all.endEditBlock();
}

void MarkdownView::paintEvent(QPaintEvent* e) {
    QTextBrowser::paintEvent(e);
    // a bar beside quotations
    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF off(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) {
        if (!b.blockFormat().hasProperty(QTextFormat::BlockQuoteLevel)) continue;
        const QRectF r = document()->documentLayout()->blockBoundingRect(b).translated(off);
        if (r.bottom() < 0 || r.top() > viewport()->height()) continue;
        p.setPen(Qt::NoPen);
        p.setBrush(t().accent);
        p.drawRoundedRect(QRectF(document()->documentMargin() + off.x(), r.top() + 2, 3, r.height() - 4), 1.5, 1.5);
    }
}

void MarkdownView::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        const QTextBlock hit = cursorForPosition(e->position().toPoint()).block();
        const QRectF r = document()->documentLayout()->blockBoundingRect(hit);
        const double x = e->position().x() + horizontalScrollBar()->value();
        if (hit.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker && x < r.left() + 14) {
            int n = 0;
            for (QTextBlock b = document()->begin(); b.isValid() && b != hit; b = b.next())
                if (b.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker) ++n;
            emit checkToggled(n);
            return;
        }
    }
    QTextBrowser::mousePressEvent(e);
}

// ---------------------------------------------------------------- helping to write
namespace markdown {
QString prepare(const QString& text) {
    QString out;
    out.reserve(text.size());
    static const QRegularExpression wiki(R"(\[\[([^\[\]|\n]{1,120})(?:\|([^\[\]\n]{1,120}))?\]\])");
    bool fence = false;
    for (const QString& line : text.split('\n')) {
        if (line.trimmed().startsWith("```") || line.trimmed().startsWith("~~~")) fence = !fence;
        if (fence || !line.contains("[[")) {
            out += line + '\n';
            continue;
        }
        QString s = line;
        qsizetype from = 0;
        for (auto m = wiki.match(s, from); m.hasMatch(); m = wiki.match(s, from)) {
            const QString shown = m.captured(2).isEmpty() ? m.captured(1) : m.captured(2);
            const QString r = "[" + shown + "](<note:" + m.captured(1) + ">)";
            s.replace(m.capturedStart(), m.capturedLength(), r);
            from = m.capturedStart() + r.size();
        }
        out += s + '\n';
    }
    return out;
}

void wrap(Editor* ed, const QString& mark) {
    QTextCursor c = ed->textCursor();
    if (!c.hasSelection()) c.select(QTextCursor::WordUnderCursor);
    const int n = int(mark.size()), a = c.selectionStart(), b = c.selectionEnd();
    const QString s = c.selectedText();
    QTextCursor w(ed->document());
    w.beginEditBlock();
    auto around = [&](int at, int len) {
        QTextCursor k(ed->document());
        if (at < 0 || at + len >= ed->document()->characterCount()) return QString();
        k.setPosition(at);
        k.setPosition(at + len, QTextCursor::KeepAnchor);
        return k.selectedText();
    };
    if (s.size() >= 2 * n && s.startsWith(mark) && s.endsWith(mark)) {
        c.insertText(s.mid(n, s.size() - 2 * n));
        c.setPosition(a);
        c.setPosition(b - 2 * n, QTextCursor::KeepAnchor);
    } else if (around(a - n, n) == mark && around(b, n) == mark && !(n == 1 && around(a - 2, 1) == mark && around(a - 3, 1) != mark)) {
        w.setPosition(b);
        w.setPosition(b + n, QTextCursor::KeepAnchor);
        w.removeSelectedText();
        w.setPosition(a - n);
        w.setPosition(a, QTextCursor::KeepAnchor);
        w.removeSelectedText();
        c.setPosition(a - n);
        c.setPosition(b - n, QTextCursor::KeepAnchor);
    } else {
        c.insertText(mark + s + mark);
        c.setPosition(a + n);
        c.setPosition(b + n, QTextCursor::KeepAnchor);
    }
    w.endEditBlock();
    ed->setTextCursor(c);
    ed->setFocus();
}

static void eachLine(Editor* ed, const std::function<QString(const QString&, int)>& f) {
    QTextCursor c = ed->textCursor();
    QTextBlock first = ed->document()->findBlock(c.selectionStart()), last = ed->document()->findBlock(c.selectionEnd());
    if (last != first && last.position() == c.selectionEnd()) last = last.previous();
    QTextCursor w(ed->document());
    w.beginEditBlock();
    int n = 0;
    for (int i = first.blockNumber(); i <= last.blockNumber(); ++i) {
        const QTextBlock b = ed->document()->findBlockByNumber(i);
        const QString s = b.text(), r = f(s, n);
        if (!s.trimmed().isEmpty()) ++n;
        if (r == s) continue;
        w.setPosition(b.position());
        w.setPosition(b.position() + int(s.size()), QTextCursor::KeepAnchor);
        w.insertText(r);
    }
    w.endEditBlock();
    ed->setFocus();
}

void heading(Editor* ed, int level) {
    static const QRegularExpression re(R"(^\s*#{1,6}\s+)");
    eachLine(ed, [level](const QString& s, int) {
        QString x = s;
        x.remove(re);
        return level ? QString(level, '#') + " " + x : x;
    });
}

void list(Editor* ed, const QString& kind) {
    static const QRegularExpression any(R"(^(\s*)(?:[-*+]\s+\[[ xX]\]\s+|[-*+]\s+|\d+[.)]\s+|>\s?))");
    // again takes it away
    const QString now = ed->textCursor().block().text();
    const auto m0 = any.match(now);
    QString has;
    if (m0.hasMatch()) {
        const QString k = m0.captured().trimmed();
        has = k.contains('[') ? "- [ ]" : k.startsWith('>') ? ">" : k[0].isDigit() ? "1." : "-";
    }
    const bool off = has == kind;
    eachLine(ed, [=](const QString& s, int n) {
        const auto m = any.match(s);
        QString body = m.hasMatch() ? s.mid(m.capturedEnd()) : s.trimmed();
        int ws = 0;
        while (ws < s.size() && s[ws].isSpace()) ++ws;
        const QString lead = m.hasMatch() ? m.captured(1) : s.left(ws);
        if (off || (body.isEmpty() && n > 0)) return lead + body;
        return lead + (kind == "1." ? QString::number(n + 1) + "." : kind) + " " + body;
    });
}

void link(Editor* ed, const QString& target, bool image) {
    QTextCursor c = ed->textCursor();
    const QString s = c.selectedText(), to = target.isEmpty() ? QString("https://") : target;
    const QString name = s.isEmpty() ? (image ? QString() : QString("link")) : s;
    const int a = c.selectionStart();
    c.insertText(QString("%1[%2](%3)").arg(image ? "!" : "", name, to.contains(' ') ? "<" + to + ">" : to));
    if (target.isEmpty()) {
        const int at = a + (image ? 1 : 0) + 3 + int(name.size());
        c.setPosition(at);
        c.setPosition(at + int(to.size()), QTextCursor::KeepAnchor);
        ed->setTextCursor(c);
    }
    ed->setFocus();
}

void table(Editor* ed, int columns, int rows) {
    QStringList head, line, row;
    for (int i = 0; i < columns; ++i) {
        head << QString("Column %1").arg(i + 1);
        line << QString(int(head.last().size()), '-');
        row << QString(int(head.last().size()), ' ');
    }
    QStringList out{"| " + head.join(" | ") + " |", "| " + line.join(" | ") + " |"};
    for (int i = 0; i < rows; ++i) out << "| " + row.join(" | ") + " |";
    QTextCursor c = ed->textCursor();
    c.beginEditBlock();
    if (!c.block().text().trimmed().isEmpty()) {
        c.movePosition(QTextCursor::EndOfBlock);
        c.insertText("\n\n");
    }
    const int at = c.position();
    c.insertText(out.join('\n') + "\n");
    c.endEditBlock();
    c.setPosition(at + 2);
    c.setPosition(at + 2 + int(head[0].size()), QTextCursor::KeepAnchor);
    ed->setTextCursor(c);
    ed->setFocus();
}

static QStringList cells(const QString& line) {
    QString s = line.trimmed();
    if (s.startsWith('|')) s.remove(0, 1);
    if (s.endsWith('|') && !s.endsWith("\\|")) s.chop(1);
    QStringList out;
    QString cur;
    for (int i = 0; i < s.size(); ++i) {
        if (s[i] == '|' && (i == 0 || s[i - 1] != '\\')) {
            out << cur.trimmed();
            cur.clear();
        } else cur += s[i];
    }
    out << cur.trimmed();
    return out;
}

bool tableKey(Editor* ed, bool back) {
    QTextCursor c = ed->textCursor();
    auto isRow = [](const QTextBlock& b) { return b.isValid() && b.text().trimmed().startsWith('|'); };
    if (!isRow(c.block())) return false;
    QTextBlock first = c.block(), last = c.block();
    while (isRow(first.previous())) first = first.previous();
    while (isRow(last.next())) last = last.next();
    if (last.blockNumber() < first.blockNumber() + 1) return false;
    // where in it
    int row = c.blockNumber() - first.blockNumber();
    const QString before = c.block().text().left(c.positionInBlock());
    int col = -1;
    for (int i = 0; i < before.size(); ++i)
        if (before[i] == '|' && (i == 0 || before[i - 1] != '\\')) ++col;
    col = qMax(0, col);
    QVector<QStringList> rows;
    for (QTextBlock b = first;; b = b.next()) {
        rows << cells(b.text());
        if (b == last) break;
    }
    int columns = 0;
    for (auto& r : rows) columns = qMax(columns, int(r.size()));
    // on to the next cell; a new row after the last one
    static const QRegularExpression rule("^:?-+:?$");
    auto isRule = [&](int r) { return !rows[r].isEmpty() && rule.match(rows[r][0]).hasMatch(); };
    if (back) {
        if (--col < 0) {
            col = columns - 1;
            if (--row >= 0 && isRule(row)) --row;
            if (row < 0) row = col = 0;
        }
    } else if (++col >= columns) {
        col = 0;
        ++row;
        if (row < rows.size() && isRule(row)) ++row;
        if (row >= rows.size()) rows << QStringList(columns, QString());
    }
    QVector<int> width(columns, 3);
    for (auto& r : rows)
        for (int i = 0; i < r.size(); ++i)
            if (!rule.match(r[i]).hasMatch()) width[i] = qMax(width[i], int(r[i].size()));
    QStringList out;
    for (auto& r : rows) {
        QStringList line;
        for (int i = 0; i < columns; ++i) {
            const QString x = r.value(i);
            if (rule.match(x).hasMatch()) line << (x.startsWith(':') ? ":" : "-") + QString(width[i] - 2, '-') + (x.endsWith(':') && x.size() > 1 ? ":" : "-");
            else line << x.leftJustified(width[i]);
        }
        out << "| " + line.join(" | ") + " |";
    }
    c.beginEditBlock();
    c.setPosition(first.position());
    c.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
    const int at = c.selectionStart();
    if (c.selectedText().replace(QChar::ParagraphSeparator, '\n') != out.join('\n')) c.insertText(out.join('\n'));
    c.endEditBlock();
    int p = at;
    for (int i = 0; i < row; ++i) p += int(out[i].size()) + 1;
    p += 2;
    for (int i = 0; i < col; ++i) p += width[i] + 3;
    const int len = int(rows[row].value(col).size());
    c.setPosition(p);
    c.setPosition(p + len, QTextCursor::KeepAnchor);
    ed->setTextCursor(c);
    return true;
}

void codeBlock(Editor* ed) {
    QTextCursor c = ed->textCursor();
    QString s = c.selectedText();
    s.replace(QChar::ParagraphSeparator, '\n');
    const int a = c.selectionStart();
    c.insertText("```\n" + s + "\n```\n");
    c.setPosition(a + 3);
    ed->setTextCursor(c);
    ed->setFocus();
}

void rule(Editor* ed) {
    QTextCursor c = ed->textCursor();
    c.movePosition(QTextCursor::EndOfBlock);
    c.insertText(c.block().text().trimmed().isEmpty() ? "---\n" : "\n\n---\n");
    ed->setTextCursor(c);
    ed->setFocus();
}
}  // namespace markdown
