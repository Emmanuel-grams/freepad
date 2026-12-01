// The pop-ups that help while typing: suggestions, hover text, parameter hints.
#pragma once
#include <QAbstractListModel>
#include <QFrame>
#include <QJsonObject>
#include <QVector>

class QLabel;
class QListView;

struct CompletionItem {
    QString label, insert, detail, doc, sort;
    int kind = 1;          // LSP's CompletionItemKind
    bool snippet = false;
    bool local = false;    // a word from the document or a keyword, not from a language server
    int score = 0;
    QJsonObject raw;       // as the server sent it
};

// How well a typed prefix fits; 0: not at all.
int fuzzyScore(const QString& pattern, const QString& text, QVector<int>* at = nullptr);

class CompletionPopup : public QFrame {
    Q_OBJECT
public:
    explicit CompletionPopup(QWidget* owner);
    void setItems(const QVector<CompletionItem>& items, const QString& prefix);
    void refilter(const QString& prefix);
    bool isEmpty() const { return shown_.isEmpty(); }
    void popAt(const QPoint& global, int lineHeight);
    void step(int by);
    CompletionItem current() const;
    const QVector<CompletionItem>& items() const { return all_; }

signals:
    void chosen();

private:
    void fit();
    void showDetail();
    QVector<CompletionItem> all_, shown_;
    QListView* list_;
    QLabel* detail_;
    class Model* model_;
    QString prefix_;
    friend class Model;
};

// Text that floats next to the code: hover information, parameter hints.
class InfoPopup : public QFrame {
    Q_OBJECT
public:
    explicit InfoPopup(QWidget* owner);
    void showMarkdown(const QString& md, const QPoint& global, bool above);
    void showHtml(const QString& html, const QPoint& global, bool above);

private:
    QLabel* text_;
};
