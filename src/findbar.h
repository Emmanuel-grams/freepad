// Find and replace, floating over the top right corner of the text.
#pragma once
#include <QRegularExpression>
#include <QTextCursor>
#include <QTimer>

#include "widgets.h"

class Editor;
class QLabel;
class QLineEdit;
class QToolButton;

class FindBar : public FloatingPanel {
    Q_OBJECT
public:
    explicit FindBar(Editor* editor, QWidget* parent);
    void open(bool replace);
    void closeBar();
    void findNext(bool backward);
    void replaceAll();
    void place();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QRegularExpression pattern() const;
    QTextCursor search(const QTextCursor& from, bool backward) const;
    QString expand(const QRegularExpressionMatch& m) const;
    void highlightAll();
    void replaceOne();
    void showReplace(bool on);

    Editor* ed_;
    QLineEdit *what_, *with_;
    QToolButton *case_, *word_, *regex_, *expand_;
    QLabel* info_;
    QWidget* replaceRow_;
    QTimer timer_;
};
