// Drawing on the screen, over every other program. What is drawn stays until it is cleared, also while one works below it.
#pragma once
#include <QPointer>
#include <QWidget>

class Board;
class Canvas;
class MainWindow;
class QScreen;
class QToolButton;

class ScreenDraw : public QWidget {
    Q_OBJECT
public:
    static void start(MainWindow* w);  // and stops, if it is on
    static void stop();
    static ScreenDraw* current();

    Board* board() const { return board_; }
    Canvas* canvas() const { return canvas_; }
    QWidget* bar() const { return bar_; }
    void setMouse(bool below);  // the mouse reaches the programs below
    bool mouse() const { return mouse_; }
    void clear();
    class BoardPage* keep(bool withPicture);  // on a whiteboard

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void closeEvent(QCloseEvent* e) override;

private:
    ScreenDraw(MainWindow* w, QScreen* s);
    void buildBar();
    void pick(const QString& id);
    void refresh();
    QPointer<MainWindow> window_;
    Board* board_;
    Canvas* canvas_;
    QPointer<QWidget> bar_;
    QList<QToolButton*> tools_, colors_, sizes_;
    QToolButton *undo_, *redo_, *clear_;
    QString tool_ = "pen";
    bool mouse_ = false;
};
