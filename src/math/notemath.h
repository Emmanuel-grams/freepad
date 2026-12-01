// Finds the math in a note while it is written, and shows the answers behind it.
#pragma once
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <memory>

#include "engine.h"

class Editor;
class MathCard;

class NoteMath : public QObject {
    Q_OBJECT
public:
    explicit NoteMath(Editor* ed);
    ~NoteMath() override;
    static cas::Options options();    // as they are set
    void refresh();                   // after settings changed
    MathCard* openCard(int line);     // of an answer that is shown
    MathCard* solve();                // what is selected, or the current line; nothing if there is nothing
    bool working() const { return busy_ || timer_.isActive(); }
    const QHash<int, cas::LineAnswer>& answers() const { return answers_; }
    cas::Names names() const { return names_; }  // of the whole note
    static QStringList lines(const Editor* ed);  // without blocks of code

signals:
    void done();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void start();
    bool wanted() const;
    MathCard* card(const QString& problem, const cas::LineAnswer* known, int line, const QRect& anchor);
    QPointer<Editor> ed_;
    QTimer timer_;
    std::shared_ptr<std::atomic<int>> generation_;
    QHash<int, cas::LineAnswer> answers_;
    cas::Names names_;
    bool busy_ = false, pending_ = false;
};
