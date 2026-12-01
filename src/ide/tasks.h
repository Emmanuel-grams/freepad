// What can be done with a project: its own tasks, and those its build files define.
#pragma once
#include <QDialog>
#include <QMap>
#include <QString>
#include <QVector>

class QLineEdit;
class QPlainTextEdit;

struct Task {
    QString name, command, dir, source;
    QMap<QString, QString> env;
    bool build = false;
};

namespace tasks {
QVector<Task> find(const QString& folder);
QString file(const QString& folder);                 // where a project's own ones are
bool makeFile(const QString& folder, QString* err);  // with an example in it
QByteArray plainJson(QByteArray withComments);       // comments and trailing commas taken out
}  // namespace tasks

// How a file is run: arguments, folder, environment.
struct RunSetup {
    QString args, dir;
    QMap<QString, QString> env;
    bool isEmpty() const { return args.isEmpty() && dir.isEmpty() && env.isEmpty(); }
    QString toText() const;
    static RunSetup fromText(const QString& s);
};

class RunDialog : public QDialog {
    Q_OBJECT
public:
    RunDialog(const QString& title, const RunSetup& s, QWidget* parent);
    RunSetup setup() const;

private:
    QLineEdit *args_, *dir_;
    QPlainTextEdit* env_;
};
