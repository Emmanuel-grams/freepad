// The panels around the code: files, search, outline, source control; problems and terminals below.
#pragma once
#include <QFileSystemModel>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QTreeView>
#include <QTreeWidget>
#include <QWidget>
#include <atomic>
#include <memory>

#include "git.h"
#include "lsp.h"

class EmptyState;
class QTreeWidget;
void useRichRows(QTreeWidget* tree);  // icon, text, dim detail, highlighted part, badge
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QToolButton;
class SearchField;
class Terminal;
class TextPage;

class FileTree : public QTreeView {
    Q_OBJECT
public:
    using QTreeView::QTreeView;

protected:
    void drawBranches(QPainter* p, const QRect& r, const QModelIndex& i) const override;
};

class FileModel : public QFileSystemModel {
    Q_OBJECT
public:
    explicit FileModel(Git* git, QObject* parent = nullptr);
    QVariant data(const QModelIndex& i, int role) const override;
    QSet<QString> open;  // expanded folders

private:
    Git* git_;
};

class Explorer : public QWidget {
    Q_OBJECT
public:
    explicit Explorer(Git* git, QWidget* parent = nullptr);
    void setFolder(const QString& dir);
    QString folder() const { return folder_; }
    void reveal(const QString& path);
    QStringList allFiles(int max) const;

signals:
    void openFile(const QString& path, bool keepFocus);
    void openFolderRequested();
    void terminalRequested(const QString& dir);
    void renamed(const QString& from, const QString& to);
    void message(const QString& text);

private:
    void menu(const QPoint& at);
    void create(const QString& dir, bool folder);
    void renameAt(const QModelIndex& i);
    void remove(const QModelIndex& i);
    QString dirFor(const QModelIndex& i) const;

    Git* git_;
    QString folder_;
    QLabel* title_;
    QStackedWidget* stack_;
    void makeTree();
    FileTree* tree_ = nullptr;
    FileModel* model_ = nullptr;
};

struct SearchOptions {
    QString text;
    bool matchCase = false, word = false, regex = false;
    QRegularExpression pattern() const;
};

class SearchPanel : public QWidget {
    Q_OBJECT
public:
    explicit SearchPanel(QWidget* parent = nullptr);
    ~SearchPanel() override;
    void setFolder(const QString& dir) { folder_ = dir; }
    void setOpenFiles(const std::function<QHash<QString, QString>()>& f) { openFiles_ = f; }  // unsaved text
    void focusSearch(const QString& text = {});
    void showResults(const QString& title, const QList<Location>& l);
    int results() const { return count_; }
    bool busy() const { return busy_; }

signals:
    void openLocation(const Location& l);
    void openFolderRequested();
    void filesChanged(const QStringList& paths);
    void message(const QString& text);

private:
    void start();
    void addResults(const QList<Location>& l);
    void finish();
    void replaceAll();
    SearchOptions options() const;

    QString folder_;
    SearchField* what_;
    QLineEdit* with_;
    QWidget* replaceRow_;
    QToolButton *case_, *word_, *regex_, *toggle_;
    QLabel* info_;
    QTreeWidget* tree_;
    EmptyState* empty_;
    QStackedWidget* stack_;
    QHash<QString, QTreeWidgetItem*> groups_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::function<QHash<QString, QString>()> openFiles_;
    int count_ = 0;
    bool busy_ = false, plainList_ = false;
    QTimer timer_;
};

class OutlinePanel : public QWidget {
    Q_OBJECT
public:
    explicit OutlinePanel(QWidget* parent = nullptr);
    void setSymbols(const QVector<Symbol>& s, bool hasFile);
    const QVector<Symbol>& symbols() const { return symbols_; }
    void markLine(int line);
    static QIcon kindIcon(int kind);

signals:
    void picked(int line, int col);

private:
    void rebuild();
    QVector<Symbol> symbols_;
    SearchField* filter_;
    QTreeWidget* tree_;
    EmptyState* empty_;
    QStackedWidget* stack_;
    QHash<int, QTreeWidgetItem*> byIndex_;
};

// Below the code: problems, and one tab per terminal.
namespace motion {
class SlideMark;
}

class BottomPanel : public QWidget {
    Q_OBJECT
public:
    explicit BottomPanel(QWidget* parent = nullptr);
    Terminal* newTerminal(const QString& dir);
    Terminal* splitTerminal();               // another one beside the current one
    Terminal* runTab(const QString& command, const QString& dir, const QString& title, const QMap<QString, QString>& env = {}, const QString& shown = {});
    Terminal* taskTab(const QString& name, const QString& command, const QString& dir, const QMap<QString, QString>& env = {});
    void addPage(const QString& title, const QString& icon, QWidget* page);  // one that stays
    void showPage(QWidget* page) { activate(page); }
    bool isShown(QWidget* page) const;
    QWidget* currentPage() const;
    Terminal* currentTerminal() const;
    Terminal* runTerminal() const;
    void setProblems(const QString& path, const QVector<Diagnostic>& d);
    void clearProblems(const QString& path);
    int errors() const { return errors_; }
    int warnings() const { return warnings_; }
    void showProblems();
    void showTerminal(const QString& dir);
    QList<Terminal*> terminals() const { return terms_; }

signals:
    void closeRequested();
    void openLocation(const Location& l);
    void countsChanged();
    void runFinished(int exitCode);
    void terminalWanted();

private:
    QToolButton* addTab(const QString& text, const QString& icon, QWidget* page);
    void activate(QWidget* page);
    void closeTerminal(Terminal* x);
    QSplitter* groupOf(Terminal* x) const;
    Terminal* make(QSplitter* group, const QString& icon);
    void rebuildProblems();
    void refreshTabs();

    QHBoxLayout* row_;
    motion::SlideMark* mark_;
    QStackedWidget* stack_;
    QHash<QWidget*, QToolButton*> tabs_;
    QTreeWidget* problems_;
    QStackedWidget* problemPage_;
    QToolButton *problemTab_, *stop_, *kill_, *splitBtn_;
    QList<Terminal*> terms_;
    QPointer<Terminal> run_;
    QMap<QString, QVector<Diagnostic>> byFile_;
    int errors_ = 0, warnings_ = 0;
};
