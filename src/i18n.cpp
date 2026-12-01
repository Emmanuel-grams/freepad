#include "i18n.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QLocale>
#include <QTextStream>

namespace i18n {
static QString file(const QString& id);
}

namespace {
QHash<QString, QString> words;
QString cur = "en";

// one line per phrase: English <tab> translation
void load(const QString& id) {
    words.clear();
    cur = id;
    if (id == "en") return;
    QFile f(i18n::file(id));
    if (!f.open(QIODevice::ReadOnly)) return;
    for (const QByteArray& line : f.readAll().split('\n')) {
        const int tab = int(line.indexOf('\t'));
        if (tab <= 0) continue;
        auto plain = [](const QByteArray& b) { return QString::fromUtf8(b).replace("\\n", "\n").remove('\r'); };
        words.insert(plain(line.left(tab)), plain(line.mid(tab + 1)));
    }
}

void collect(const QString& s) {  // for whoever translates: everything the app ever says
    static const QString file = qEnvironmentVariable("FREEPAD_COLLECT");
    if (file.isEmpty()) return;
    static QSet<QString> seen;
    if (seen.contains(s)) return;
    seen.insert(s);
    QFile f(file);
    if (f.open(QIODevice::Append)) f.write(QString(s).replace('\n', "\\n").toUtf8() + "\n");
}
}  // namespace

QString tx(const QString& s) {
    if (s.isEmpty()) return s;
    static const bool collecting = qEnvironmentVariableIsSet("FREEPAD_COLLECT");
    if (collecting) collect(s);
    if (words.isEmpty()) return s;
    const auto it = words.constFind(s);
    if (it != words.constEnd()) return *it;
    // menu texts carry a mark for Alt shortcuts, buttons a space before their text
    if (s.contains('&')) {
        const auto m = words.constFind(QString(s).remove('&'));
        if (m != words.constEnd()) return *m;
    }
    if (s.startsWith(' ')) return " " + tx(s.mid(1));
    return s;
}

namespace i18n {
QLocale locale() {
    const QLocale sys = QLocale::system();
    return sys.name().startsWith(cur) ? sys : QLocale(cur);
}

static QString folder;

void setFolder(const QString& dir) { folder = dir; }

static QString file(const QString& id) {
    const QString own = folder + "/" + id + ".tsv";  // a better one of the person's own comes first
    return !folder.isEmpty() && QFile::exists(own) ? own : ":/lang/" + id + ".tsv";
}

const QVector<Language>& languages() {
    static QVector<Language> v;
    if (!v.isEmpty()) return v;
    v = {{"en", "English"}, {"es", "Español"}, {"fr", "Français"}, {"de", "Deutsch"}};
    if (!folder.isEmpty())
        for (const QString& f : QDir(folder).entryList({"??.tsv"}, QDir::Files)) {
            const QString id = f.left(2);
            bool have = false;
            for (auto& l : v) have = have || l.id == id;
            QString name = QLocale(id).nativeLanguageName();
            if (!name.isEmpty()) name[0] = name[0].toUpper();
            if (!have) v.append({id, name.isEmpty() ? id : name});
        }
    return v;
}

void set(const QString& id) {
    QString want = id;
    if (want.isEmpty()) {
        want = "en";
        const QString sys = QLocale::system().name().left(2);
        for (auto& l : languages())
            if (l.id == sys) want = sys;
    }
    if (want != cur) load(want);
}

QString current() { return cur; }
}  // namespace i18n
