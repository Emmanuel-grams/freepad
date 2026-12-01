// What it takes to run and understand each language: compilers, interpreters, language servers.
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

class QSettings;

namespace tools {
QString find(const QString& exe);  // full path, or empty; also looks where npm, cargo, go, pip put things
void forget();                     // look again
QString installHint(const QString& tool);  // a command that installs it, when there is a common one

struct Run {
    QString command;   // ready for cmd /c; empty when it can't run
    QString tool;      // what is missing (or used)
    bool openInBrowser = false;
    bool custom = false;
    bool known = false;  // there is a way to run this language at all
};
Run runFor(const QString& lang, const QString& file);
bool canRun(const QString& lang);
QString runTemplate(const QString& lang);      // what settings show

struct Server {
    QString name, program;
    QStringList args;
    QString missing;   // the server we would use, when none is found
};
Server serverFor(const QString& lang);
QString languageId(const QString& lang);       // LSP's name for it

void setSettings(QSettings* qs);               // "run/<language>", "lsp/<language>" override the tables
QString custom(const QString& kind, const QString& lang);
void setCustom(const QString& kind, const QString& lang, const QString& value);
}  // namespace tools
