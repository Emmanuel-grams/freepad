#include "notextras.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLocale>
#include <QMimeData>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSettings>
#include <QTextBlock>
#include <QTextDocument>
#include <QUrl>

#include "appcore.h"
#include "i18n.h"
#include "ide/editor.h"
#include "markdown.h"
#include "notes.h"
#include "textio.h"
#include "textpage.h"
#include "theme.h"

// ---------------------------------------------------------------- pictures
namespace notepics {
namespace {
QString linkTo(const QString& file, const QString& notePath) {
    if (!notePath.isEmpty()) return QString::fromLatin1(QUrl::toPercentEncoding(QDir(QFileInfo(notePath).absolutePath()).relativeFilePath(file), "/"));
    return QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);  // until the note has a place
}

QString freeName(const QString& dir, const QString& base, const QString& suffix) {
    for (int n = 1;; ++n) {
        const QString f = dir + "/" + base + (n > 1 ? QString("-%1").arg(n) : QString()) + "." + suffix;
        if (!QFileInfo::exists(f)) return f;
    }
}
}  // namespace

QString folderFor(const QString& notePath) {
    return (notePath.isEmpty() ? AppCore::get()->notes()->folder() : QFileInfo(notePath).absolutePath()) + "/pictures";
}

bool wants(const QMimeData* md) {
    if (md->hasUrls() && md->urls().size() == 1 && md->urls()[0].isLocalFile())
        return QImageReader::supportedImageFormats().contains(QFileInfo(md->urls()[0].toLocalFile()).suffix().toLower().toLatin1());
    return md->hasImage() && !md->hasText() && !md->hasHtml();
}

QString keep(const QImage& img, const QString& notePath, QString* err) {
    if (img.isNull()) return *err = tx("There is no picture."), QString();
    const QString dir = folderFor(notePath);
    if (!QDir().mkpath(dir)) return *err = tx("The folder for pictures can't be made."), QString();
    QByteArray data;
    QBuffer b(&data);
    b.open(QIODevice::WriteOnly);
    img.save(&b, "PNG");
    const QString f = freeName(dir, QDateTime::currentDateTime().toString("yyyy-MM-dd-HHmmss"), "png");
    if (!textio::writeFile(f, data, err)) return {};
    return "![](" + linkTo(f, notePath) + ")";
}

QString keepFile(const QString& picture, const QString& notePath, QString* err) {
    const QFileInfo fi(picture);
    const QString dir = folderFor(notePath), alt = fi.completeBaseName();
    QString f = fi.absoluteFilePath();
    if (QDir(dir) != fi.absoluteDir()) {  // a copy, so it is there when the original moves
        if (!QDir().mkpath(dir)) return *err = tx("The folder for pictures can't be made."), QString();
        f = freeName(dir, alt, fi.suffix());
        if (!QFile::copy(fi.absoluteFilePath(), f)) return *err = tx("The picture can't be copied."), QString();
    }
    return "![" + QString(alt).remove('[').remove(']') + "](" + linkTo(f, notePath) + ")";
}

namespace {
bool put(TextPage* p, const QString& link, const QString& err) {
    if (link.isEmpty()) {
        emit p->message(err);
        return true;
    }
    if (p->editor()->language().name.isEmpty()) p->setLanguage("Markdown", true);
    Editor* e = p->editor();
    const bool start = e->textCursor().block().text().trimmed().isEmpty();
    e->insertAtCursor((start ? QString() : QStringLiteral("\n")) + link + "\n");
    if (!p->previewShown() && p->width() > 560) p->setPreview(true);
    return true;
}

bool may(TextPage* p) {
    if (p->isCode() || p->editor()->isReadOnly()) return false;
    if (p->isProtected()) {
        emit p->message("A picture would lie next to the note without its password, so it isn't kept.");
        return false;
    }
    return true;
}
}  // namespace

bool paste(TextPage* p, const QMimeData* md) {
    if (p->isCode() || !wants(md)) return false;
    if (!may(p)) return true;
    QString err, link;
    if (md->hasUrls()) link = keepFile(md->urls()[0].toLocalFile(), p->path(), &err);
    else link = keep(qvariant_cast<QImage>(md->imageData()), p->path(), &err);
    return put(p, link, err);
}

bool insert(TextPage* p, const QString& picture) {
    if (!may(p)) return false;
    QString err;
    const QString link = keepFile(picture, p->path(), &err);
    return put(p, link, err);
}
}  // namespace notepics

// ---------------------------------------------------------------- export
namespace noteexport {
namespace {
// pictures come from the note's folder only
class Paper : public QTextDocument {
public:
    QString dir;
    int room = 620;
    static QString fileOf(const QUrl& u, const QString& dir) {
        QString f = u.isLocalFile() ? u.toLocalFile() : u.scheme().isEmpty() ? u.path() : QString();
        if (!f.isEmpty() && QFileInfo(f).isRelative() && !dir.isEmpty()) f = dir + "/" + f;
        return f;
    }

protected:
    QVariant loadResource(int type, const QUrl& u) override {
        if (type != ImageResource) return {};
        const QString f = fileOf(u, dir);
        if (f.isEmpty()) return {};
        QImageReader r(f);
        r.setAutoTransform(true);
        if (r.size().width() > room) r.setScaledSize(r.size().scaled(room, 100000, Qt::KeepAspectRatio));
        return r.read();
    }
};

void fill(Paper* d, TextPage* p) {
    d->dir = p->path().isEmpty() ? QString() : QFileInfo(p->path()).absolutePath();
    const QString text = p->editor()->rawText();
    if (p->isCode()) d->setMarkdown("~~~~~~~~~~~~ " + p->editor()->language().name.toLower() + "\n" + text + "\n~~~~~~~~~~~~\n", QTextDocument::MarkdownDialectGitHub);
    else if (p->isMarkdown()) d->setMarkdown(markdown::prepare(text), QTextDocument::MarkdownDialectGitHub);
    else d->setPlainText(text);
    MarkdownView::dress(d, false, 11);
}
}  // namespace

QString html(TextPage* p) {
    Paper d;
    fill(&d, p);
    QString body = d.toHtml();
    // pictures inside, so it is one file
    static const QRegularExpression img("<img src=\"([^\"]*)\"");
    int from = 0;
    for (auto m = img.match(body, from); m.hasMatch(); m = img.match(body, from)) {
        QUrl u(m.captured(1));
        QFile f(Paper::fileOf(u, d.dir));
        from = int(m.capturedEnd());
        if (f.size() > 40 * 1024 * 1024 || !f.open(QIODevice::ReadOnly)) continue;
        const QByteArray data = f.readAll(), kind = QImageReader(f.fileName()).format();
        if (kind.isEmpty()) continue;
        const QString in = "<img style=\"max-width:100%\" src=\"data:image/" + QString::fromLatin1(kind) + ";base64," + QString::fromLatin1(data.toBase64()) + "\"";
        body.replace(m.capturedStart(), m.capturedLength(), in);
        from = int(m.capturedStart() + in.size());
    }
    static const QRegularExpression head("<head>.*?</head>", QRegularExpression::DotMatchesEverythingOption);
    const QString title = p->title().toHtmlEscaped();
    body.replace(head, "<head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width, initial-scale=1\"><title>" + title +
                           "</title><style>body{max-width:46em;margin:2em auto;padding:0 1em;line-height:1.5;font-family:'EG Tessel','Segoe UI',system-ui,sans-serif;color:#1d1d22;background:#fff}pre{white-space:pre-wrap}li.unchecked::marker{content:'\\2610  '}li.checked::marker{content:'\\2611  '}</style></head>");
    return body;
}

QString write(TextPage* p, const QString& file) {
    QString err;
    if (p->isLocked()) return tx("That note is locked.");
    if (file.endsWith(".pdf", Qt::CaseInsensitive)) {
        QPdfWriter w(file);
        w.setTitle(p->title());
        w.setCreator("Freepad");
        const bool letter = QLocale().measurementSystem() == QLocale::ImperialUSSystem;
        w.setPageLayout(QPageLayout(QPageSize(letter ? QPageSize::Letter : QPageSize::A4), QPageLayout::Portrait, QMarginsF(18, 16, 18, 18), QPageLayout::Millimeter));
        w.setResolution(300);
        Paper d;
        fill(&d, p);
        d.setDocumentMargin(0);
        d.print(&w);
        return QFileInfo(file).size() > 0 ? QString() : tx("The file can't be written.");
    }
    if (!textio::writeFile(file, html(p).toUtf8(), &err)) return err;
    return {};
}

void ask(TextPage* p) {
    QSettings* qs = AppCore::get()->settings();
    const QString dir = p->path().isEmpty() ? qs->value("exportDir", QDir::homePath()).toString() : QFileInfo(p->path()).absolutePath();
    const QString pdf = tx("PDF") + " (*.pdf)", web = tx("Web page") + " (*.html)";
    QString kind = qs->value("exportKind").toString() == "html" ? web : pdf;
    const QString f = QFileDialog::getSaveFileName(p, tx("Export the note"), dir + "/" + QFileInfo(p->title()).completeBaseName(), pdf + ";;" + web, &kind);
    if (f.isEmpty()) return;
    qs->setValue("exportDir", QFileInfo(f).absolutePath());
    qs->setValue("exportKind", f.endsWith(".html", Qt::CaseInsensitive) ? "html" : "pdf");
    const QString err = write(p, f);
    emit p->message(err.isEmpty() ? tx("Exported to %1").arg(QFileInfo(f).fileName()) : err);
}
}  // namespace noteexport

// ---------------------------------------------------------------- templates
namespace notetemplates {
QString folder() { return AppCore::get()->notes()->folder() + "/Templates"; }

QVector<Template> all() {
    QVector<Template> l;
    for (auto& fi : QDir(folder()).entryInfoList({"*.md", "*.txt"}, QDir::Files, QDir::Name)) {
        QByteArray data;
        if (!textio::readFile(fi.absoluteFilePath(), &data, nullptr)) continue;
        const auto d = textio::decode(data);
        if (!d.binary) l.append({fi.completeBaseName(), d.text, true});
    }
    const QVector<Template> ours{
        {tx("Daily"), "# {{weekday}}, {{date}}\n\n## " + tx("To do") + "\n\n- [ ] {{cursor}}\n\n## " + tx("Notes") + "\n\n", false},
        {tx("Meeting"), "# " + tx("Meeting") + " – {{date}}, {{time}}\n\n**" + tx("With") + ":** {{cursor}}\n\n## " + tx("Topics") + "\n\n- \n\n## " + tx("Decisions") + "\n\n- \n\n## " + tx("To do") + "\n\n- [ ] \n", false},
        {tx("Project"), "# {{title}}\n\n**" + tx("Goal") + ":** {{cursor}}\n\n**" + tx("Until") + ":** \n\n## " + tx("Steps") + "\n\n- [ ] \n\n## " + tx("Open questions") + "\n\n- \n", false},
        {tx("Weekly review"), "# " + tx("Week of %1").arg("{{date}}") + "\n\n## " + tx("What went well") + "\n\n- {{cursor}}\n\n## " + tx("What didn't") + "\n\n- \n\n## " + tx("Next week") + "\n\n- [ ] \n", false},
        {tx("Checklist"), "# {{title}}\n\n- [ ] {{cursor}}\n- [ ] \n- [ ] \n", false},
    };
    for (auto& o : ours) {
        bool have = false;
        for (auto& x : l) have = have || x.name.compare(o.name, Qt::CaseInsensitive) == 0;
        if (!have) l << o;
    }
    return l;
}

QString fill(const QString& text, const QString& title, int* cursor) {
    const QDateTime now = QDateTime::currentDateTime();
    const QLocale l;
    QString s = text;
    s.replace("{{date}}", l.toString(now.date(), QLocale::LongFormat).remove(QRegularExpression("^" + QRegularExpression::escape(l.dayName(now.date().dayOfWeek())) + "[,.]?\\s*")));
    s.replace("{{iso}}", now.date().toString(Qt::ISODate));
    s.replace("{{time}}", l.toString(now.time(), QLocale::ShortFormat));
    s.replace("{{weekday}}", l.dayName(now.date().dayOfWeek()));
    s.replace("{{title}}", title);
    const int at = int(s.indexOf("{{cursor}}"));
    if (at >= 0) s.remove(at, 10);
    s.remove("{{cursor}}");
    if (cursor) *cursor = at < 0 ? int(s.size()) : at;
    return s;
}

bool keep(const QString& name, const QString& text, QString* err) {
    QString n = name.trimmed();
    static const QRegularExpression bad(R"([\\/:*?"<>|\x00-\x1f])");
    n.replace(bad, "-");
    if (n.isEmpty() || n.startsWith('.')) return *err = tx("That can't be a name."), false;
    if (!QDir().mkpath(folder())) return *err = tx("The folder for templates can't be made."), false;
    return textio::writeFile(folder() + "/" + n + ".md", text.toUtf8(), err);
}

QString today(QString* err) {
    const QString dir = AppCore::get()->notes()->folder() + "/" + "Daily", f = dir + "/" + QDate::currentDate().toString(Qt::ISODate) + ".md";
    if (QFileInfo::exists(f)) return f;
    if (!QDir().mkpath(dir)) return *err = tx("The folder for daily notes can't be made."), QString();
    QString text;
    for (auto& x : all())
        if (x.name == tx("Daily") || x.name == "Daily") {
            text = x.text;
            break;
        }
    return textio::writeFile(f, fill(text, QDate::currentDate().toString(Qt::ISODate)).toUtf8(), err) ? f : QString();
}
}  // namespace notetemplates
