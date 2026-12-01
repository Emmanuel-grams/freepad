// Markdown: shown as a page, and helped along while writing.
#pragma once
#include <QTextBrowser>
#include <QTimer>

class Editor;

class MarkdownView : public QTextBrowser {
    Q_OBJECT
public:
    explicit MarkdownView(QWidget* parent = nullptr);
    void setSource(const QString& markdown, const QString& dir);
    static void dress(QTextDocument* doc, bool dark, double size);  // looks of a page, for printing too

signals:
    void checkToggled(int index);  // the nth box in the text
    void linkClicked(const QString& link);

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    QVariant loadResource(int type, const QUrl& name) override;

private:
    void render();
    QString text_, dir_;
};

namespace markdown {
QString prepare(const QString& text);  // [[links]] as Markdown links
// what the formatting bar does
void wrap(Editor* ed, const QString& mark);            // ** and the like, on and off
void heading(Editor* ed, int level);                   // 0 takes it away
void list(Editor* ed, const QString& kind);            // "-", "1.", "- [ ]", ">"
void link(Editor* ed, const QString& target, bool image);
void table(Editor* ed, int columns, int rows);
bool tableKey(Editor* ed, bool back);                  // Tab inside a table: to the next cell, columns lined up
void codeBlock(Editor* ed);
void rule(Editor* ed);
}  // namespace markdown
