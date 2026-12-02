#include "snippets.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "../appcore.h"
#include "../i18n.h"
#include "../textio.h"
#include "../theme.h"
#include "../winapi.h"

namespace snippets {
namespace {
QVector<Snippet> list_;
bool loaded_ = false;

QString plain(QString s) {  // "C++" and "cpp" are the same
    s = s.trimmed().toLower();
    static const QHash<QString, QString> same{{"c++", "cpp"}, {"c#", "csharp"}, {"f#", "fsharp"}, {"objective-c", "objectivec"}, {"shellscript", "bash"}, {"javascriptreact", "javascript react (jsx)"}, {"typescriptreact", "typescript react (tsx)"}, {"visual basic", "vb"}};
    return same.value(s, s).remove(' ');
}

// VS Code's files may have comments and commas too many
QByteArray withoutComments(const QByteArray& in) {
    QByteArray out;
    bool text = false;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (text) {
            out += c;
            if (c == '\\' && i + 1 < in.size()) out += in[++i];
            else if (c == '"') text = false;
        } else if (c == '"') {
            text = true;
            out += c;
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
            while (i < in.size() && in[i] != '\n') ++i;
            out += '\n';
        } else if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
            const qsizetype e = in.indexOf("*/", i + 2);
            i = e < 0 ? in.size() : e + 1;
        } else if (c == ',') {
            qsizetype k = i + 1;
            while (k < in.size() && (in[k] == ' ' || in[k] == '\n' || in[k] == '\r' || in[k] == '\t')) ++k;
            if (k >= in.size() || (in[k] != '}' && in[k] != ']')) out += c;
        } else {
            out += c;
        }
    }
    return out;
}
}  // namespace

QString file() { return AppCore::dataDir() + "/snippets.json"; }

QVector<Snippet> read(const QByteArray& json, QString* err) {
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(withoutComments(json), &e);
    if (!d.isObject()) {
        if (err) *err = e.errorString();
        return {};
    }
    QVector<Snippet> l;
    const QJsonObject o = d.object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonObject s = it.value().toObject();
        Snippet x;
        x.name = it.key();
        x.prefix = s["prefix"].isArray() ? s["prefix"].toArray().at(0).toString() : s["prefix"].toString();
        QStringList body;
        if (s["body"].isArray())
            for (const auto& b : s["body"].toArray()) body << b.toString();
        else body << s["body"].toString();
        x.body = body.join('\n');
        for (const QString& g : s["scope"].toString().split(',', Qt::SkipEmptyParts)) x.languages << g.trimmed();
        if (!x.prefix.isEmpty() && !x.body.isEmpty()) l << x;
    }
    return l;
}

QByteArray write(const QVector<Snippet>& l) {
    QJsonObject o;
    for (auto& s : l) {
        QString name = s.name.isEmpty() ? s.prefix : s.name;
        for (int n = 2; o.contains(name); ++n) name = QString("%1 %2").arg(s.name.isEmpty() ? s.prefix : s.name).arg(n);
        QJsonObject x{{"prefix", s.prefix}, {"body", QJsonArray::fromStringList(s.body.split('\n'))}};
        if (!s.languages.isEmpty()) x["scope"] = s.languages.join(',');
        o[name] = x;
    }
    return QJsonDocument(o).toJson();
}

const QVector<Snippet>& all() {
    if (!loaded_) {
        loaded_ = true;
        list_.clear();
        QByteArray data;
        if (textio::readFile(file(), &data, nullptr)) list_ = read(data);
        // and whatever was put into the folder next to it
        for (auto& f : QDir(AppCore::dataDir() + "/snippets").entryInfoList({"*.json", "*.code-snippets"}, QDir::Files)) {
            if (!textio::readFile(f.absoluteFilePath(), &data, nullptr)) continue;
            for (Snippet s : read(data)) {
                if (s.languages.isEmpty() && f.suffix() == "json") s.languages << f.completeBaseName();  // python.json is for Python
                list_ << s;
            }
        }
    }
    return list_;
}

void forget() { loaded_ = false; }

void set(const QVector<Snippet>& l) {
    QString err;
    textio::writeFile(file(), write(l), &err);
    forget();
}

bool fits(const Snippet& s, const QString& language) {
    if (s.languages.isEmpty()) return true;
    const QString l = plain(language);
    for (auto& x : s.languages)
        if (plain(x) == l || (l.isEmpty() && (plain(x) == "notes" || plain(x) == "plaintext"))) return true;
    return false;
}

QVector<Snippet> forLanguage(const QString& language) {
    QVector<Snippet> l;
    for (auto& s : all())
        if (fits(s, language)) l << s;
    return l;
}

QString prepared(const Snippet& s, const QString& selection, const QString& fileName) {
    const QDateTime now = QDateTime::currentDateTime();
    const QHash<QString, QString> v{{"CURRENT_YEAR", now.toString("yyyy")}, {"CURRENT_MONTH", now.toString("MM")}, {"CURRENT_DATE", now.toString("dd")}, {"CURRENT_HOUR", now.toString("HH")}, {"CURRENT_MINUTE", now.toString("mm")}, {"CURRENT_SECOND", now.toString("ss")}, {"CURRENT_DAY_NAME", QLocale().dayName(now.date().dayOfWeek())}, {"CURRENT_MONTH_NAME", QLocale().monthName(now.date().month())}, {"CLIPBOARD", QGuiApplication::clipboard()->text()}, {"TM_SELECTED_TEXT", selection}, {"TM_FILENAME", QFileInfo(fileName).fileName()}, {"TM_FILENAME_BASE", QFileInfo(fileName).completeBaseName()}};
    static const QRegularExpression re(R"((?<!\\)\$(?:([A-Z][A-Z_]+)|\{([A-Z][A-Z_]+)(?::([^}]*))?\}))");
    QString out;
    qsizetype from = 0;
    for (auto it = re.globalMatch(s.body); it.hasNext();) {
        const auto m = it.next();
        const QString name = m.captured(1) + m.captured(2);
        QString x = v.value(name);
        if (x.isEmpty()) x = m.captured(3);
        x.replace('\\', "\\\\").replace('$', "\\$").replace('}', "\\}");
        out += s.body.mid(from, m.capturedStart() - from) + x;
        from = m.capturedEnd();
    }
    return out + s.body.mid(from);
}
}  // namespace snippets

// ---------------------------------------------------------------- the dialog
SnippetsDialog::SnippetsDialog(QWidget* parent, const Snippet& add) : QDialog(parent) {
    setWindowTitle(tx("Your snippets"));
    resize(760, 500);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 14, 16, 14);
    v->setSpacing(10);
    auto* what = theme::label("Type the short word and choose it from the list, or press Tab behind it. In the text, $1, $2 and ${1:name} are places Tab goes to, and $0 is the last one.", theme::Type::Body, "dim");
    what->setWordWrap(true);
    v->addWidget(what);
    auto* h = new QHBoxLayout;
    h->setSpacing(14);
    auto* left = new QVBoxLayout;
    list_ = new QListWidget;
    list_->setFixedWidth(230);
    list_->setAccessibleName(tx("Your snippets"));
    left->addWidget(list_, 1);
    auto* lb = new QHBoxLayout;
    auto* plus = new QPushButton(tx("Add"));
    auto* minus = new QPushButton(tx("Delete"));
    auto* get = new QPushButton(tx("Import…"));
    for (auto* b : {plus, minus, get}) lb->addWidget(b);
    left->addLayout(lb);
    h->addLayout(left);
    right_ = new QWidget;
    auto* r = new QVBoxLayout(right_);
    r->setContentsMargins(0, 0, 0, 0);
    r->setSpacing(4);
    auto field = [&](const char* label, const QString& hint) {
        r->addWidget(theme::label(label, theme::Type::Caption, "dim"));
        auto* e = new QLineEdit;
        e->setPlaceholderText(hint);
        e->setAccessibleName(tx(label));
        r->addWidget(e);
        r->addSpacing(4);
        return e;
    };
    prefix_ = field("Short word", "for");
    name_ = field("Name", tx("A loop over numbers"));
    langs_ = field("Languages, with commas between them", tx("everywhere"));
    r->addWidget(theme::label("Text", theme::Type::Caption, "dim"));
    body_ = new QPlainTextEdit;
    body_->setAccessibleName(tx("Text"));
    QFont mono(theme::monoFamily());
    mono.setPointSizeF(10);
    body_->setFont(mono);
    body_->setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(' ') * 4);
    r->addWidget(body_, 1);
    h->addWidget(right_, 1);
    v->addLayout(h, 1);
    auto* b = new QHBoxLayout;
    b->addStretch(1);
    auto* no = new QPushButton(tx("Cancel"));
    auto* ok = new QPushButton(tx("Done"));
    ok->setProperty("accent", true);
    ok->setDefault(true);
    b->addWidget(no);
    b->addWidget(ok);
    v->addLayout(b);
    QByteArray data;
    if (textio::readFile(snippets::file(), &data, nullptr)) l_ = snippets::read(data);
    if (!add.body.isEmpty()) l_.append(add);
    for (int i = 0; i < l_.size(); ++i) {
        list_->addItem(QString());
        fill(i);
    }
    connect(list_, &QListWidget::currentRowChanged, this, &SnippetsDialog::showRow);
    for (auto* e : {prefix_, name_})
        connect(e, &QLineEdit::textEdited, this, [this] {
            take();
            if (row_ >= 0) fill(row_);
        });
    connect(plus, &QPushButton::clicked, this, [this] {
        take();
        l_.append(Snippet{{}, {}, {}, {}});
        list_->addItem(QString());
        fill(int(l_.size()) - 1);
        list_->setCurrentRow(int(l_.size()) - 1);
        prefix_->setFocus();
    });
    connect(minus, &QPushButton::clicked, this, [this] {
        const int at = list_->currentRow();
        if (at < 0) return;
        row_ = -1;
        l_.removeAt(at);
        delete list_->takeItem(at);
        showRow(list_->currentRow());
    });
    connect(get, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tx("Import…"), {}, tx("Snippets") + " (*.code-snippets *.json)");
        QByteArray d;
        QString err;
        if (f.isEmpty() || !textio::readFile(f, &d, &err)) return;
        auto got = snippets::read(d, &err);
        if (got.isEmpty()) {
            QMessageBox::warning(this, "Freepad", tx("There are no snippets in that file. %1").arg(err));
            return;
        }
        take();
        for (auto& s : got) {
            if (s.languages.isEmpty() && f.endsWith(".json")) s.languages << QFileInfo(f).completeBaseName();
            l_.append(s);
            list_->addItem(QString());
            fill(int(l_.size()) - 1);
        }
        list_->setCurrentRow(int(l_.size()) - 1);
    });
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(no, &QPushButton::clicked, this, &QDialog::reject);
    list_->setCurrentRow(add.body.isEmpty() ? 0 : int(l_.size()) - 1);
    if (l_.isEmpty()) showRow(-1);
    winapi::setCaptionColor(winId(), theme::t().panel);
}

void SnippetsDialog::fill(int row) {
    const Snippet& s = l_[row];
    list_->item(row)->setText(s.prefix.isEmpty() ? tx("New") : s.prefix + (s.name.isEmpty() ? QString() : "   " + s.name));
}

void SnippetsDialog::take() {
    if (row_ < 0 || row_ >= l_.size()) return;
    Snippet& s = l_[row_];
    s.prefix = prefix_->text().simplified().remove(' ');
    s.name = name_->text().trimmed();
    s.body = body_->toPlainText();
    s.languages.clear();
    for (auto& x : langs_->text().split(',', Qt::SkipEmptyParts))
        if (!x.trimmed().isEmpty()) s.languages << x.trimmed();
}

void SnippetsDialog::showRow(int row) {
    take();
    row_ = -1;
    right_->setEnabled(row >= 0 && row < l_.size());
    const Snippet s = row >= 0 && row < l_.size() ? l_[row] : Snippet();
    prefix_->setText(s.prefix);
    name_->setText(s.name);
    langs_->setText(s.languages.join(", "));
    body_->setPlainText(s.body);
    row_ = row;
}

void SnippetsDialog::done(int r) {
    if (r == Accepted) {
        take();
        QVector<Snippet> keep;
        for (auto& s : l_)
            if (!s.prefix.isEmpty() && !s.body.isEmpty()) keep << s;
        snippets::set(keep);
    }
    QDialog::done(r);
}
