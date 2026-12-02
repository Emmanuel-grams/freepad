// What stands beside the pages of a PDF: small pictures of them, its contents, the notes in it, what was found.
#pragma once
#include <QAbstractScrollArea>
#include <QSet>
#include <QWidget>
#include "pdfview.h"

class QLabel;
class QListWidget;
class QLineEdit;
class QStackedWidget;
class QToolButton;
class QTreeWidget;

namespace pdf {
// the pages, small; they can be dragged into another order
class Thumbs : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit Thumbs(View* view, QWidget* parent = nullptr);
    QVector<quint64> selected() const;                 // in their order; the page that is seen, when none is
    QVector<quint64> chosen() const { return sel_; }
    void choose(const QVector<quint64>& ids);
    void showCurrent();
signals:
    void menuWanted(const QPoint& global);
    void moved(const QVector<quint64>& pages, int before);
    void removeWanted();
    void filesDropped(const QStringList& files, int before);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void setRange();
    int columns() const;
    QRect cell(int i) const;
    int at(QPoint p) const;
    int gapAt(QPoint p) const;
    View* view_;
    QVector<quint64> sel_;
    quint64 anchor_ = 0;
    QPoint press_;
    int drop_ = -1;
    bool dragging_ = false, deselect_ = false;
    QTimer scroll_;
};

class Panel : public QWidget {
    Q_OBJECT
public:
    explicit Panel(View* view, QWidget* parent = nullptr);
    void showTab(const QString& tab);                     // "pages", "contents", "notes", "search"
    QString current() const;
    Thumbs* thumbs() const { return thumbs_; }
    void focusSearch();
    void next(int step);
signals:
    void headingMenu(const QPoint& global, int index);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void refreshContents();
    void refreshNotes();
    void refreshHits();
    void markContents();
    View* view_;
    QHash<QString, QToolButton*> tabs_;
    QLabel* name_;
    QString now_;
    QStackedWidget* stack_;
    Thumbs* thumbs_;
    QTreeWidget* contents_;
    QListWidget *notes_, *hits_;
    QLabel *notesNone_, *contentsNone_, *count_;
    QLineEdit* field_;
    QToolButton *cased_, *words_;
    QTimer notesTimer_, hitsTimer_, findTimer_;
    int shownHits_ = 0;
    QString shownFor_;
};
}  // namespace pdf
