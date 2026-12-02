// A note as a small window of its own on the desktop. It saves itself, and is where it was the next time.
#pragma once
#include <QJsonObject>
#include <QTimer>
#include <QWidget>

class QLabel;
class QToolButton;
class TextPage;

class StickyNote : public QWidget {
    Q_OBJECT
public:
    explicit StickyNote(TextPage* page, const QJsonObject& how = {});
    ~StickyNote() override;
    TextPage* page() const { return page_; }
    TextPage* takePage();             // it goes back into a window
    QJsonObject state(const QString& dir) const;  // the note and where it is
    void bringUp();
    void setColor(const QString& id);
    QString color() const { return color_; }
    void setOnTop(bool on);
    bool onTop() const { return onTop_; }
    void setRolled(bool on);          // only its title
    bool rolled() const { return rolled_; }
    bool keep();                      // saved to its file, if it has one; false when that isn't possible
    void removeNote();                // away for good, after asking
    static const QVector<QPair<QString, QColor>>& colors();

signals:
    void changed();  // the session should be saved

protected:
    void paintEvent(QPaintEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void moveEvent(QMoveEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    bool event(QEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;

private:
    void look();
    void title();
    QColor tint() const;
    TextPage* page_;
    QWidget* head_;
    QLabel* name_;
    QToolButton *pin_, *color_btn_;
    QTimer timer_;
    QString color_ = "yellow";
    bool onTop_ = true, rolled_ = false, gone_ = false;
    int height_ = 0;
};
