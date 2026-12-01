// A terminal: Windows' pseudo console, and a widget that understands what it prints.
#pragma once
#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QMap>
#include <QSemaphore>
#include <QStringDecoder>
#include <QTimer>
#include <deque>
#include <memory>
#include <thread>

// A process behind a Windows pseudo console.
class Pty : public QObject {
    Q_OBJECT
public:
    explicit Pty(QObject* parent = nullptr);
    ~Pty() override;
    bool start(const QString& commandLine, const QString& dir, int cols, int rows, QString* err, const QMap<QString, QString>& more = {});
    void write(const QByteArray& d);
    void resize(int cols, int rows);
    void kill();
    bool running() const;
    quint32 pid() const;

signals:
    void data(const QByteArray& d);
    void finished(int exitCode);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

class Terminal : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit Terminal(QWidget* parent = nullptr);
    ~Terminal() override;

    void startShell(const QString& dir);
    void run(const QString& command, const QString& dir, const QString& title, const QMap<QString, QString>& env = {}, const QString& shown = {});  // a program, with its result at the end
    void sendText(const QString& s);
    void stop();
    bool running() const;
    QString title() const { return title_; }
    QString folder() const { return dir_; }
    bool isRun() const { return isRun_; }
    int exitCode() const { return exit_; }
    QString screenText() const;  // everything, scrollback included
    int textCursorPosition() const;
    void clearAll();
    void applyLook();

    static QString shell;  // empty: PowerShell

signals:
    void titleChanged();
    void focused();
    void finished(int exitCode);
    void linkClicked(const QString& file, int line, int col);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void focusInEvent(QFocusEvent*) override {
        viewport()->update();
        emit focused();
    }
    void focusOutEvent(QFocusEvent*) override { viewport()->update(); }
    bool event(QEvent* e) override;
    bool focusNextPrevChild(bool) override { return false; }
    void inputMethodEvent(QInputMethodEvent* e) override;

private:
    struct Cell {
        char32_t ch = ' ';
        quint32 fg = 0, bg = 0;  // 0: default; 1<<24 | palette index; 2<<24 | rgb
        quint8 flags = 0;        // 1 bold, 2 italic, 4 underline, 8 inverse, 16 dim, 32 strike, 64 wide, 128 second half
    };
    using Line = QVector<Cell>;

    void feed(const QByteArray& d);
    void put(char32_t c);
    void control(char32_t c);
    void csi(QChar final);
    void osc();
    void sgr();
    void newLine();
    void scrollUp(int top, int bottom, int n);
    void scrollDown(int top, int bottom, int n);
    void eraseCells(int row, int from, int to);
    int param(int i, int def) const;
    QColor color(quint32 c, bool fg) const;
    Cell blank() const;
    const Line& lineAt(int abs) const;
    int totalLines() const { return int(history_.size()) + rows_; }
    void updateScroll();
    void fitGrid();
    QPoint cellAt(QPoint p) const;  // x: column, y: absolute line
    QString selectedText() const;
    void copy();
    void paste();
    QString lineText(int abs) const;
    bool linkAt(QPoint cell, QString* file, int* line, int* col, int* from = nullptr, int* to = nullptr) const;
    void ended(int code);

    std::unique_ptr<Pty> pty_;
    std::deque<Line> history_;
    QVector<Line> screen_, saved_;
    int cols_ = 80, rows_ = 24, cx_ = 0, cy_ = 0, sx_ = 0, sy_ = 0, top_ = 0, bottom_ = 23;
    Cell pen_;
    bool wrapNext_ = false, autoWrap_ = true, cursorOn_ = true, appKeys_ = false, bracketed_ = false, alt_ = false, stick_ = true;
    enum State { Ground, Esc, Csi, Osc, OscEsc, Skip, Charset } state_ = Ground;
    QString params_;
    QStringDecoder dec_{QStringDecoder::Utf8};
    char16_t high_ = 0;
    qreal cw_ = 8;
    int ch_ = 16, asc_ = 12;
    QFont font_;
    QPoint selA_{-1, -1}, selB_{-1, -1}, hoverLink_{-1, -1};
    bool selecting_ = false, blink_ = true, isRun_ = false;
    QTimer blinkTimer_, paintTimer_;
    QString title_ = "Terminal", dir_;
    QElapsedTimer clock_;
    int exit_ = 0;
};
