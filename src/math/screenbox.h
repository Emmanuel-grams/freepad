// Drag a box around math anywhere on the screen. The picture stays in memory and is gone when the card is closed.
#pragma once
#include <QPixmap>
#include <QPointer>
#include <QVector>
#include <QWidget>
#include <functional>

#include "../motion.h"
#include "../screenwords.h"
#include "mathcard.h"

class MainWindow;
class QScreen;

class ScreenBox : public QWidget {
    Q_OBJECT
public:
    enum What { Math, Words };
    // aside: the windows of Freepad get out of the way first
    static void start(MainWindow* w, bool aside, What what = Math);
    static void cancel();
    static bool running();
    static QVector<ScreenBox*> boxes();
    struct Shot {
        QRect where;
        QPixmap picture;
    };
    static std::function<QVector<Shot>()> shots;  // the screens; tests have their own
    MathCard* card() const { return card_; }
    class ScreenWords* words() const { return words_; }
    QRectF box() const { return box_; }
    QImage picture(const QRectF& r) const;  // of that part of the screen
    void choose(const QRectF& r);           // read what is in there

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void closeEvent(QCloseEvent* e) override;

private:
    ScreenBox(MainWindow* w, const Shot& shot, What what);
    static void show(MainWindow* w, What what);
    QString hint() const;
    QPointer<MainWindow> window_;
    QPointer<MathCard> card_;
    QPointer<ScreenWords> words_;
    QPixmap shot_;
    What what_;
    QRectF box_;
    QPointF from_, at_;
    bool dragging_ = false, chosen_ = false;
    motion::Value in_;
};
