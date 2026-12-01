// Spelling, by Windows' own checker: the languages and the dictionary people already have.
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

namespace spell {
struct Miss {
    int start = 0, length = 0;
    QString replacement;  // what it surely should be, for correcting while typing
};

bool available();
QStringList installed();                     // language tags Windows can check, "en-US"
QStringList languages();                     // the ones in use
void setLanguages(const QStringList& tags);  // empty: the ones Windows is set to
bool enabled();
void setEnabled(bool on);

QVector<Miss> check(const QString& text);    // cached per text; words wrong in every language in use
QStringList suggest(const QString& word);
QString corrected(const QString& word);      // empty: leave it
void add(const QString& word);               // to the person's own dictionary
void ignore(const QString& word);            // until the app ends
int version();                               // grows when earlier answers no longer hold
}  // namespace spell
