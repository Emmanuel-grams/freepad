// Answers for the math on a whiteboard: in text boxes and sticky notes, and written by hand.
#pragma once
#include <QAbstractButton>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <memory>

#include "../math/engine.h"
#include "../math/reader.h"
#include "../motion.h"

class Canvas;
class MathCard;
class QMenu;

// the small label beside it
class MathChip : public QAbstractButton {
    Q_OBJECT
public:
    explicit MathChip(QWidget* parent);
    void setAnswer(const QString& s);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent*) override { hover_.to(1, motion::FASTER, motion::Ease::Fade); }
    void leaveEvent(QEvent*) override { hover_.to(0, motion::FAST, motion::Ease::Fade); }

private:
    motion::Value hover_;
};

class BoardMath : public QObject {
    Q_OBJECT
public:
    explicit BoardMath(Canvas* canvas);
    ~BoardMath() override;
    void refresh();            // after settings changed
    MathCard* openCard();      // of what the label shows
    MathCard* solve();         // what is chosen: a text box, handwriting, a picture; nothing if there is none
    bool canRead() const;      // the same, for menus
    MathChip* chip() const { return chip_; }
    bool working() const { return busy_ || timer_.isActive() || ink_.timer.isActive(); }
    const cas::LineAnswer& answer() const { return shown_; }
    const reader::Reading& handwriting() const { return ink_.reading; }
    bool intoText();           // the handwriting that is chosen becomes a text box

signals:
    void done();

private:
    void look();    // what is selected may have changed
    void start();
    void place();
    void choose();  // which of the answers the label shows
    bool take();    // Tab
    MathCard* card(const QString& problem, const cas::LineAnswer* known, int line);
    // by hand
    QVector<int> chosenInk() const;
    QVector<int> writtenInk(int last) const;  // what belongs to that stroke
    QVector<QPolygonF> polygons(const QVector<int>& ids, QRectF* where) const;
    void inkDrawn(int id);
    void readInk(const QVector<int>& ids, bool asked);
    void dropInk();
    MathCard* inkCard();
    MathCard* pictureCard(int id);
    void addTextAt(const QString& s, QPointF at, double size, const QColor& c, const QVector<int>& instead = {});
    struct Ink {
        QVector<int> ids;
        QRectF where;
        double size = 24;   // of its digits, on the board
        QColor color;
        bool asked = false;  // selected, not found while writing
        reader::Reading reading;
        QByteArray key;
        QTimer timer;
        int last = 0;
    } ink_;
    Canvas* canvas_;
    MathChip* chip_;
    QTimer timer_;
    std::shared_ptr<std::atomic<int>> generation_;
    int id_ = 0;
    QString text_;
    QVector<cas::LineAnswer> answers_;
    cas::LineAnswer shown_;
    bool busy_ = false;
};
