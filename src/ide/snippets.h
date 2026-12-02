// One's own snippets: a short word that becomes more text, with places to fill in. Kept as VS Code keeps them.
#pragma once
#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

struct Snippet {
    QString name, prefix, body;
    QStringList languages;  // none: everywhere, notes too
};

namespace snippets {
QString file();
const QVector<Snippet>& all();
void set(const QVector<Snippet>& l);            // and writes them
void forget();                                  // read again when they are asked for
QVector<Snippet> read(const QByteArray& json, QString* err = nullptr);  // VS Code's format, with comments
QByteArray write(const QVector<Snippet>& l);
bool fits(const Snippet& s, const QString& language);
QVector<Snippet> forLanguage(const QString& language);
QString prepared(const Snippet& s, const QString& selection, const QString& fileName);  // dates and the like filled in
}  // namespace snippets

class QListWidget;
class QLineEdit;
class QPlainTextEdit;

class SnippetsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SnippetsDialog(QWidget* parent, const Snippet& add = {});
    void done(int r) override;

private:
    void showRow(int row);
    void take();  // what is in the fields
    void fill(int row);
    QVector<Snippet> l_;
    int row_ = -1;
    QListWidget* list_;
    QLineEdit *name_, *prefix_, *langs_;
    QPlainTextEdit* body_;
    QWidget* right_;
};
