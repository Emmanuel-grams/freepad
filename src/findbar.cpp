#include "findbar.h"

#include "motion.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QVBoxLayout>

#include "ide/editor.h"
#include "theme.h"

FindBar::FindBar(Editor* editor, QWidget* parent) : FloatingPanel(parent), ed_(editor) {
    auto* h = new QHBoxLayout(body());
    h->setContentsMargins(6, 6, 8, 6);
    h->setSpacing(4);
    expand_ = theme::iconButton("right", "Replace", 10, true);
    h->addWidget(expand_, 0, Qt::AlignTop);
    auto* v = new QVBoxLayout;
    v->setSpacing(6);
    h->addLayout(v, 1);
    auto* top = new QHBoxLayout;
    top->setSpacing(2);
    what_ = new QLineEdit;
    what_->setPlaceholderText("Find");
    what_->setMinimumWidth(90);
    what_->setFixedHeight(28);
    top->addWidget(what_, 1);
    case_ = theme::iconButton("case", "Match case", 13, true);
    word_ = theme::iconButton("word", "Whole words only", 13, true);
    regex_ = theme::iconButton("regex", "Regular expression", 13, true);
    for (auto* b : {case_, word_, regex_}) {
        b->setFixedSize(26, 26);
        top->addWidget(b);
    }
    info_ = theme::label({}, theme::Type::Caption, "dim");
    info_->setMinimumWidth(52);
    info_->setAlignment(Qt::AlignCenter);
    top->addWidget(info_);
    auto* prev = theme::iconButton("up", theme::tip("Previous", "Shift+F3"), 11);
    auto* next = theme::iconButton("down", theme::tip("Next", "F3"), 11);
    auto* close = theme::iconButton("close", theme::tip("Close", "Esc"), 10);
    for (auto* b : {prev, next, close}) {
        b->setFixedSize(26, 26);
        top->addWidget(b);
    }
    v->addLayout(top);
    replaceRow_ = new QWidget;
    auto* bottom = new QHBoxLayout(replaceRow_);
    bottom->setContentsMargins(0, 0, 0, 0);
    bottom->setSpacing(4);
    with_ = new QLineEdit;
    with_->setPlaceholderText("Replace with");
    with_->setMinimumWidth(90);
    with_->setFixedHeight(28);
    bottom->addWidget(with_, 1);
    auto* one = textButton("Replace");
    auto* all = textButton("All", "Replace all");
    bottom->addWidget(one);
    bottom->addWidget(all);
    v->addWidget(replaceRow_);
    replaceRow_->hide();

    timer_.setSingleShot(true);
    timer_.setInterval(80);
    connect(&timer_, &QTimer::timeout, this, &FindBar::highlightAll);
    connect(what_, &QLineEdit::textChanged, this, [this] {
        // jump to the first hit from where the selection starts, so typing on refines the same hit
        QTextCursor c = ed_->textCursor();
        c.setPosition(c.selectionStart());
        const QTextCursor hit = search(c, false);
        if (!hit.isNull()) {
            ed_->reveal(hit.position());
            ed_->setTextCursor(hit);
        }
        timer_.start();
    });
    for (auto* b : {case_, word_, regex_}) connect(b, &QToolButton::toggled, this, [this] { highlightAll(); });
    connect(expand_, &QToolButton::toggled, this, &FindBar::showReplace);
    connect(prev, &QToolButton::clicked, this, [this] { findNext(true); });
    connect(next, &QToolButton::clicked, this, [this] { findNext(false); });
    connect(close, &QToolButton::clicked, this, &FindBar::closeBar);
    connect(one, &QToolButton::clicked, this, &FindBar::replaceOne);
    connect(all, &QToolButton::clicked, this, &FindBar::replaceAll);
    connect(ed_->document(), &QTextDocument::contentsChanged, this, [this] {
        if (isVisible()) timer_.start();
    });
    what_->installEventFilter(this);
    with_->installEventFilter(this);
    parent->installEventFilter(this);
    body()->installEventFilter(this);
    hide();
}

bool FindBar::eventFilter(QObject* o, QEvent* e) {
    if (o == parent() && e->type() == QEvent::Resize) place();
    if (o == body() && e->type() == QEvent::LayoutRequest) QTimer::singleShot(0, this, &FindBar::place);  // a bigger font, for instance
    if (e->type() == QEvent::KeyPress && (o == what_ || o == with_)) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Escape) {
            closeBar();
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            if (o == with_) replaceOne();
            else findNext(k->modifiers() & Qt::ShiftModifier);
            return true;
        }
    }
    return FloatingPanel::eventFilter(o, e);
}

void FindBar::place() {
    if (!isVisible()) return;
    const int room = parentWidget()->width();
    const int w = qMin(460 + 2 * SHADOW, room - 4);
    resize(w, neededHeight());
    const int right = ed_->codeMode() && Editor::look.minimap && room > 700 ? 112 : 18;
    move(qMax(2, room - w - (room > 520 ? right - SHADOW : 2)), ed_->mapTo(parentWidget(), QPoint(0, 0)).y() - 2);
    raise();
}

void FindBar::showReplace(bool on) {
    const QSignalBlocker b(expand_);
    expand_->setChecked(on);
    theme::setButtonIcon(expand_, on ? "down" : "right");
    replaceRow_->setVisible(on);
    place();
}

void FindBar::open(bool replace) {
    motion::Change change(parentWidget(), !isVisible());
    show();
    showReplace(replace || replaceRow_->isVisible());
    const QString sel = ed_->textCursor().selectedText();
    if (!sel.isEmpty() && !sel.contains(QChar::ParagraphSeparator)) {
        const QSignalBlocker b(what_);
        what_->setText(regex_->isChecked() ? QRegularExpression::escape(sel) : sel);
    }
    place();
    what_->setFocus();
    what_->selectAll();
    highlightAll();
    if (change.wanted()) change.panel(Qt::TopEdge, [this] { return geometry(); }, true);
}

void FindBar::closeBar() {
    motion::Change change(parentWidget(), isVisible());
    const QRect was = geometry();
    hide();
    if (change.wanted()) change.panel(Qt::TopEdge, [was] { return was; }, false);
    ed_->setFindSelections({});
    ed_->setFocus();
}

QRegularExpression FindBar::pattern() const {
    QString p = what_->text();
    if (!regex_->isChecked()) p = QRegularExpression::escape(p);
    if (word_->isChecked()) p = "\\b(?:" + p + ")\\b";
    QRegularExpression::PatternOptions o = QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption;
    if (!case_->isChecked()) o |= QRegularExpression::CaseInsensitiveOption;
    return QRegularExpression(p, o);
}

QTextCursor FindBar::search(const QTextCursor& from, bool backward) const {
    if (what_->text().isEmpty()) return {};
    const QRegularExpression re = pattern();
    if (!re.isValid()) return {};
    const QString text = ed_->rawText();
    QRegularExpressionMatch hit;
    if (!backward) {
        hit = re.match(text, from.selectionEnd());
        if (!hit.hasMatch()) hit = re.match(text, 0);  // around the end
    } else {
        auto it = re.globalMatch(text);
        QRegularExpressionMatch last;
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedEnd() <= from.selectionStart()) hit = m;
            last = m;
        }
        if (!hit.hasMatch()) hit = last;
    }
    if (!hit.hasMatch() || hit.capturedLength() == 0) return {};
    QTextCursor c(ed_->document());
    c.setPosition(int(hit.capturedStart()));
    c.setPosition(int(hit.capturedEnd()), QTextCursor::KeepAnchor);
    return c;
}

void FindBar::findNext(bool backward) {
    if (what_->text().isEmpty()) return open(replaceRow_->isVisible());
    const QTextCursor c = search(ed_->textCursor(), backward);
    if (!c.isNull()) {
        ed_->reveal(c.position());
        ed_->setTextCursor(c);
        ed_->ensureCursorVisible();
    }
    if (isVisible()) highlightAll();
}

void FindBar::highlightAll() {
    QList<QTextEdit::ExtraSelection> out;
    const QRegularExpression re = pattern();
    if (what_->text().isEmpty()) {
        info_->clear();
    } else if (!re.isValid()) {
        info_->setText("Invalid");
        info_->setToolTip(re.errorString());
    } else {
        info_->setToolTip({});
        const QString text = ed_->rawText();
        auto it = re.globalMatch(text);
        int n = 0, cur = 0;
        const int at = ed_->textCursor().selectionStart();
        QColor mark = theme::t().accent;
        mark.setAlpha(90);
        while (it.hasNext()) {
            const auto m = it.next();
            if (m.capturedLength() == 0) continue;
            ++n;
            if (m.capturedStart() == at) cur = n;
            if (n > 2000) continue;  // counted, but not painted
            QTextEdit::ExtraSelection s;
            s.cursor = QTextCursor(ed_->document());
            s.cursor.setPosition(int(m.capturedStart()));
            s.cursor.setPosition(int(m.capturedEnd()), QTextCursor::KeepAnchor);
            s.format.setBackground(mark);
            out << s;
        }
        info_->setText(n == 0 ? "None" : cur ? QString("%1 of %2").arg(cur).arg(n) : QString::number(n));
    }
    ed_->setFindSelections(out);
}

QString FindBar::expand(const QRegularExpressionMatch& m) const {
    const QString w = with_->text();
    if (!regex_->isChecked()) return w;
    QString out;
    for (qsizetype i = 0; i < w.size(); ++i) {
        const QChar c = w[i], n = i + 1 < w.size() ? w[i + 1] : QChar();
        if (c == '\\' && n == 'n') {
            out += '\n';
            ++i;
        } else if (c == '\\' && n == 't') {
            out += '\t';
            ++i;
        } else if ((c == '$' || c == '\\') && n.isDigit()) {
            out += m.captured(n.digitValue());
            ++i;
        } else {
            out += c;
        }
    }
    return out;
}

void FindBar::replaceOne() {
    if (what_->text().isEmpty() || ed_->isReadOnly()) return;
    const QTextCursor c = ed_->textCursor();
    const auto m = pattern().match(ed_->rawText(), c.selectionStart());
    if (c.hasSelection() && m.hasMatch() && m.capturedStart() == c.selectionStart() && m.capturedEnd() == c.selectionEnd())
        QTextCursor(c).insertText(expand(m));
    findNext(false);
}

void FindBar::replaceAll() {
    const QRegularExpression re = pattern();
    if (what_->text().isEmpty() || !re.isValid() || ed_->isReadOnly()) return;
    const QString text = ed_->rawText();
    QList<QRegularExpressionMatch> hits;
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.capturedLength()) hits << m;
    }
    QTextCursor w(ed_->document());
    w.beginEditBlock();
    for (auto m = hits.crbegin(); m != hits.crend(); ++m) {  // from the end, so positions stay right
        w.setPosition(int(m->capturedStart()));
        w.setPosition(int(m->capturedEnd()), QTextCursor::KeepAnchor);
        w.insertText(expand(*m));
    }
    w.endEditBlock();
    highlightAll();
    info_->setText(QString("%1 done").arg(hits.size()));
}
