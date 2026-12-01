// Languages: KDE's syntax engine (what Kate uses) plus the definitions in src/syntax.
#pragma once
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace KSyntaxHighlighting {
class Definition;
class Repository;
class Theme;
}

namespace syntax {
enum class Kind { Plain, Prose, Code };

struct Lang {
    QString name;     // empty: plain text
    QString section;
    QStringList globs;
    Kind kind = Kind::Plain;
    QString lineComment, blockStart, blockEnd;
    QString quotes = "\"'`";
    bool indentFolds = false;

    QString title() const;
    QString suffix() const;  // without the dot, for saving
    bool isCode() const { return kind == Kind::Code; }
};

KSyntaxHighlighting::Repository& repo();
KSyntaxHighlighting::Definition definition(const QString& name);
KSyntaxHighlighting::Theme theme();      // for the current app theme
const Lang& lang(const QString& name);   // "" or unknown: plain text
const QStringList& names();              // what people can pick, sorted
QString forFile(const QString& path, const QString& firstLine = {});
QString fromOldId(const QString& id);    // language ids saved by version 1.0
const QSet<QString>& words(const QString& name);  // keywords and built-ins, for completion
QString title(const QString& name);       // what people call it: "F#" for "FSharp"
int count();
}  // namespace syntax
