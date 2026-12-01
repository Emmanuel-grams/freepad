#include "aipanel.h"

#include "motionfx.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>

#include "access.h"
#include "i18n.h"
#include "ide/editor.h"
#include "ide/syntax.h"
#include "textpage.h"
#include "theme.h"
#include "widgets.h"

using theme::t;

namespace {
const char* SYSTEM =
    "You are the assistant inside Freepad, a small Windows app for notes, code and whiteboards. Answer in the language the person writes in. Be brief and concrete. "
    "When you give code or text that should go into their document, put exactly that into a fenced code block: a button next to it inserts it at their cursor. "
    "You only see what they send you; say so if you need more of the file.";

QString fenceFor(const QString& text) {  // longer than any inside
    QString f = "```";
    while (text.contains(f)) f += "`";
    return f;
}
}  // namespace

AiPanel::AiPanel(QWidget* parent) : QWidget(parent) {
    chat_ = new AiChat(this);
    chat_->system = QString::fromUtf8(SYSTEM);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto* fresh = theme::iconButton("add", "New conversation", 13);
    auto* set = theme::iconButton("settings", "Assistant settings", 13);
    v->addWidget(panelHeader("Assistant", {fresh, set}));
    stack_ = new QStackedWidget;
    empty_ = new EmptyState("spark", "The assistant is off", "It answers questions about your notes and code, with a key of your own or a model on your PC. Nothing is sent anywhere until you turn it on and ask.", "Settings");
    stack_->addWidget(empty_);
    auto* page = new QWidget;
    auto* pv = new QVBoxLayout(page);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(0);
    view_ = new QTextBrowser;
    view_->setFrameShape(QFrame::NoFrame);
    view_->setOpenLinks(false);
    view_->setAccessibleName(tx("Conversation"));
    view_->setProperty("ownWords", true);
    view_->setStyleSheet("QTextBrowser { background: transparent; }");
    pv->addWidget(view_, 1);
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(10, 8, 10, 10);
    bv->setSpacing(6);
    auto* chips = new QHBoxLayout;
    chips->setSpacing(4);
    withSel_ = new QToolButton;
    withFile_ = new QToolButton;
    for (auto* b : {withSel_, withFile_}) {
        b->setObjectName("chip");
        b->setCheckable(true);
        b->setFocusPolicy(Qt::TabFocus);
        chips->addWidget(b);
    }
    withSel_->setText(tx("Selection"));
    withSel_->setToolTip(tx("Send what is selected along with the question"));
    withFile_->setText(tx("This file"));
    withFile_->setToolTip(tx("Send the whole file along with the question"));
    chips->addStretch(1);
    bv->addLayout(chips);
    field_ = new QPlainTextEdit;
    field_->setPlaceholderText(tx("Ask something. Enter sends, Shift+Enter makes a new line."));
    field_->setAccessibleName(tx("Your question"));
    field_->setFixedHeight(76);
    field_->setTabChangesFocus(true);
    field_->installEventFilter(this);
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    row->addWidget(field_, 1);
    sendBtn_ = theme::iconButton("play", "Send", 15);
    row->addWidget(sendBtn_, 0, Qt::AlignBottom);
    bv->addLayout(row);
    pv->addWidget(box);
    stack_->addWidget(page);
    v->addWidget(stack_, 1);

    timer_.setSingleShot(true);
    timer_.setInterval(70);
    connect(&timer_, &QTimer::timeout, this, &AiPanel::render);
    connect(set, &QToolButton::clicked, this, &AiPanel::settingsWanted);
    connect(empty_, &EmptyState::clicked, this, &AiPanel::settingsWanted);
    connect(fresh, &QToolButton::clicked, this, [this] {
        chat_->clear();
        turns_.clear();
        render();
        field_->setFocus();
    });
    connect(sendBtn_, &QToolButton::clicked, this, [this] {
        if (chat_->busy()) chat_->stop();
        else send();
    });
    connect(chat_, &AiChat::text, this, [this](const QString& s) {
        if (turns_.isEmpty() || turns_.last().mine) turns_.append(Turn());
        turns_.last().text += s;
        if (!timer_.isActive()) timer_.start();
    });
    connect(chat_, &AiChat::finished, this, [this](const QString& whole, const QString& note) {
        if (turns_.isEmpty() || turns_.last().mine) turns_.append(Turn());
        turns_.last().text = whole;
        turns_.last().note = note;
        render();
        access::announce(tx("The assistant has answered."), this);
    });
    connect(chat_, &AiChat::failed, this, [this](const QString& why) {
        Turn x;
        x.text = why;
        x.bad = true;
        turns_.append(x);
        render();
        access::announce(why, this, true);
    });
    connect(view_, &QTextBrowser::anchorClicked, this, [this](const QUrl& u) {
        const QString s = u.toString();
        static const QRegularExpression re("^code:(\\d+)([ci])$");
        const auto m = re.match(s);
        if (!m.hasMatch()) return;  // links in answers aren't followed by themselves
        const QString code = code_.value(m.captured(1).toInt());
        if (m.captured(2) == "c") {
            QGuiApplication::clipboard()->setText(code);
            emit said(tx("Copied."));
        } else {
            emit insertWanted(code);
        }
    });
    connect(theme::notifier(), &theme::Notifier::changed, this, &AiPanel::render);
    refresh();
}

void AiPanel::refresh() {
    QString why;
    const bool ok = ai::ready(&why);
    if (!ok && ai::opt().on) empty_->setText("Almost there", why);
    stack_->setCurrentIndex(ok ? 1 : 0);
    QString name, lang, text, sel;
    const bool have = document && document(&name, &lang, &text, &sel);
    withSel_->setVisible(have && !sel.isEmpty());
    withFile_->setVisible(have && !text.isEmpty());
    render();
}

bool AiPanel::eventFilter(QObject* o, QEvent* e) {
    if (o == field_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && !(k->modifiers() & Qt::ShiftModifier)) {
            if (!chat_->busy()) send();
            return true;
        }
    }
    if (o == field_ && e->type() == QEvent::FocusIn) {
        QString name, lang, text, sel;
        const bool have = document && document(&name, &lang, &text, &sel);
        withSel_->setVisible(have && !sel.isEmpty());
        withFile_->setVisible(have && !text.isEmpty());
        if (have) withFile_->setText(name.size() > 22 ? name.left(20) + "…" : name);
    }
    return QWidget::eventFilter(o, e);
}

void AiPanel::send() {
    const QString q = field_->toPlainText().trimmed();
    if (q.isEmpty() || chat_->busy()) return;
    QString name, lang, text, sel, context, about;
    if (document && document(&name, &lang, &text, &sel)) {
        auto block = [&](const QString& title, const QString& s) {
            const QString f = fenceFor(s);
            return title + "\n" + f + (lang.isEmpty() ? QString() : lang.toLower()) + "\n" + s + "\n" + f + "\n\n";
        };
        if (withFile_->isChecked() && withFile_->isVisible()) {
            context += block("The file “" + name + "”:", text);
            about = name;
        }
        if (withSel_->isChecked() && withSel_->isVisible()) {
            context += block("Selected in “" + name + "”:", sel);
            about = about.isEmpty() ? tx("the selection") : about + ", " + tx("the selection");
        }
    }
    field_->clear();
    ask(q, context, about);
}

void AiPanel::ask(const QString& text, const QString& context, const QString& about) {
    if (chat_->busy()) return;
    Turn x;
    x.mine = true;
    x.text = text;
    x.about = about;
    turns_.append(x);
    stack_->setCurrentIndex(1);
    chat_->ask(context + text);
    render();
}

QStringList AiPanel::codeIn(const QString& md) {
    QStringList out, now;
    QString fence;
    for (const QString& l : md.split('\n')) {
        const QString s = l.trimmed();
        if (fence.isEmpty()) {
            static const QRegularExpression open("^(`{3,}|~{3,})[^`]*$");
            if (const auto m = open.match(s); m.hasMatch()) {
                fence = m.captured(1);
                now.clear();
            }
        } else if (s.startsWith(fence) && s.trimmed().count(fence[0]) == s.size()) {
            out << now.join('\n');
            fence.clear();
        } else {
            now << l;
        }
    }
    if (!fence.isEmpty()) out << now.join('\n');  // still being written
    return out;
}

void AiPanel::render() {
    const bool busy = chat_->busy();
    motion::setBusy(this, busy);
    theme::setButtonIcon(sendBtn_, busy ? "stop" : "play");
    sendBtn_->setToolTip(busy ? tx("Stop") : tx("Send"));
    const bool end = view_->verticalScrollBar()->value() >= view_->verticalScrollBar()->maximum() - 8;
    const int at = view_->verticalScrollBar()->value();
    code_.clear();
    QString html;
    QFont f = theme::font(theme::Type::Body);
    for (auto& x : std::as_const(turns_)) {
        if (!html.isEmpty()) html += "<p style='font-size:5px; margin:0'>&nbsp;</p>";
        if (x.mine) {
            html += QString("<table width='100%' cellpadding='9' cellspacing='0'><tr><td bgcolor='%1'>%2%3</td></tr></table>")
                        .arg(t().accentSoft.alpha() < 255 ? QColor::fromRgbF(float(t().panel.redF() * (1 - t().accentSoft.alphaF()) + t().accent.redF() * t().accentSoft.alphaF()), float(t().panel.greenF() * (1 - t().accentSoft.alphaF()) + t().accent.greenF() * t().accentSoft.alphaF()), float(t().panel.blueF() * (1 - t().accentSoft.alphaF()) + t().accent.blueF() * t().accentSoft.alphaF())).name() : t().accentSoft.name(),
                             x.text.toHtmlEscaped().replace('\n', "<br>"), x.about.isEmpty() ? QString() : QString("<br><span style='color:%1; font-size:11px'>%2</span>").arg(t().text2.name(), tx("with %1").arg(x.about).toHtmlEscaped()));
            continue;
        }
        if (x.bad) {
            html += QString("<p style='color:%1'>%2</p>").arg(t().bad.name(), x.text.toHtmlEscaped());
            continue;
        }
        // its code blocks get links below them
        QString md;
        const int first = int(code_.size());
        code_ += codeIn(x.text);
        int n = first;
        QString fence;
        for (const QString& l : x.text.split('\n')) {
            md += l + "\n";
            const QString s = l.trimmed();
            static const QRegularExpression open("^(`{3,}|~{3,})[^`]*$");
            if (fence.isEmpty()) {
                if (const auto m = open.match(s); m.hasMatch()) fence = m.captured(1);
            } else if (s.startsWith(fence) && s.count(fence[0]) == s.size()) {
                fence.clear();
                md += QString("\n[%1](code:%3c)   [%2](code:%3i)\n\n").arg(tx("Copy"), tx("Insert")).arg(n++);
            }
        }
        QTextDocument d;
        d.setDefaultFont(f);
        d.setMarkdown(md, QTextDocument::MarkdownDialectGitHub);
        // code in the editor's letters, on its own background
        for (QTextBlock b = d.begin(); b.isValid(); b = b.next())
            if (b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) {
                QTextCursor c(b);
                QTextBlockFormat bf = b.blockFormat();
                bf.setBackground(t().editor);
                bf.setLeftMargin(6);
                c.setBlockFormat(bf);
                c.select(QTextCursor::BlockUnderCursor);
                QTextCharFormat cf;
                cf.setFontFamilies({theme::monoFamily()});
                cf.setProperty(QTextFormat::FontPixelSize, 12);
                cf.setBackground(t().editor);
                c.mergeCharFormat(cf);
            }
        QString body = d.toHtml();
        body = body.section("<body", 1).section('>', 1).section("</body>", 0, 0);
        html += body;
        if (!x.note.isEmpty()) html += QString("<p style='color:%1'>%2</p>").arg(t().warn.name(), x.note.toHtmlEscaped());
    }
    if (busy && (turns_.isEmpty() || turns_.last().mine)) html += QString("<p style='color:%1'>%2</p>").arg(t().text3.name(), tx("Thinking…"));
    view_->document()->setDefaultFont(f);
    view_->document()->setDocumentMargin(12);
    view_->document()->setDefaultStyleSheet(QString("a { color: %1; text-decoration: none; }").arg(t().accentText.name()));
    view_->setHtml(html);
    view_->verticalScrollBar()->setValue(end ? view_->verticalScrollBar()->maximum() : at);
}

// ---------------------------------------------------------------- while typing
GhostWriter::GhostWriter(TextPage* page) : QObject(page), page_(page), ed_(page->editor()) {
    timer_.setSingleShot(true);
    timer_.setInterval(650);
    connect(&timer_, &QTimer::timeout, this, &GhostWriter::ask);
    connect(ed_->document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (reply_) {
            reply_->disconnect(this);
            reply_->abort();
            reply_->deleteLater();
            reply_ = nullptr;
        }
        if (ai::opt().on && ai::opt().complete && added > 0 && added < 200 && removed < 200 && ed_ && ed_->hasFocus()) timer_.start();
        else timer_.stop();
    });
}

void GhostWriter::ask() {
    QString why;
    if (!ed_ || !ai::opt().complete || !ed_->codeMode() || page_->isProtected() || ed_->isReadOnly() || !ed_->hasFocus() || !ai::ready(&why)) return;
    const QTextCursor c = ed_->textCursor();
    if (c.hasSelection() || ed_->cursorCount() > 1) return;
    // only where a line is being finished
    static const QRegularExpression rest("^[\\s)\\]}\"';,:]*$");
    if (!rest.match(c.block().text().mid(c.positionInBlock())).hasMatch()) return;
    const QString all = ed_->rawText();
    const int at = c.position();
    const QString before = all.mid(qMax(0, at - 6000), qMin(at, 6000)), after = all.mid(at, 2000);
    if (before.trimmed().size() < 8) return;
    reply_ = ai::complete(before, after, ed_->language().title(), this, [this, at](const QString& s) {
        reply_ = nullptr;
        if (ed_ && !s.trimmed().isEmpty() && ed_->textCursor().position() == at && !ed_->textCursor().hasSelection()) ed_->setGhost(s);
    });
}
