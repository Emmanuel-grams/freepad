// The pages of a PDF one below the other, and everything that is done on them.
#pragma once
#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include "pdfdoc.h"
#include "pdfrender.h"
#include "pdftext.h"

class QFrame;
class QKeyEvent;
class QLineEdit;
class QPlainTextEdit;
class QTouchEvent;

namespace pdf {
enum class Tool { Select, Hand, Highlight, Underline, Strike, Squiggly, Pen, Marker, Eraser, Text, Note, Rect, Oval, Line, Arrow, Cover, Black, Link, Crop, Place };

// how the next one of a kind looks
struct Style {
    QColor color = QColor(220, 40, 40), fill;
    double width = 2, opacity = 1, size = 14;
    QString font = "Arial";
    bool bold = false, italic = false, frame = false;
    int align = 0;
};

class View : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit View(QWidget* parent = nullptr);
    ~View() override;

    // ---- the document
    void setDoc(std::shared_ptr<Doc> d, bool modified = false);
    const std::shared_ptr<Doc>& doc() const { return doc_; }
    const State& state() const { return state_; }
    bool isModified() const { return version_ != saved_; }
    void setSaved() { saved_ = version_; }
    int version() const { return version_; }
    bool canUndo() const { return !undo_.isEmpty(); }
    bool canRedo() const { return !redo_.isEmpty(); }
    void undo();
    void redo();
    void change(const std::function<void(State&)>& f);  // one step that can be undone
    bool readOnly = false;                               // it doesn't allow to be changed
    bool mayComment = true, mayCopy = true, mayFill = true, mayPages = true;

    // ---- how it is seen
    enum class Fit { Width, Page, None };
    double zoom() const { return zoom_; }
    Fit fit() const { return fit_; }
    void setZoom(double z, QPointF around = QPointF(-1, -1));
    void setFit(Fit f);
    void zoomStep(int by, QPointF around = QPointF(-1, -1));
    bool twoUp() const { return twoUp_; }
    void setTwoUp(bool on);
    bool darkPages() const { return dark_; }
    void setDarkPages(bool on);
    int currentPage() const { return current_; }
    int pageCount() const { return int(state_.pages.size()); }
    void goTo(int page, double y = -1, bool remember = true);
    void goBack();
    bool canGoBack() const { return !places_.isEmpty(); }
    QSizeF contentsAt100() const;
    QPointF viewPlace() const;                           // page and part of it, for coming back
    void setViewPlace(QPointF p);

    // ---- tools
    Tool tool() const { return tool_; }
    void setTool(Tool t);
    static Style& styleOf(Tool t);
    static QString author;                               // put to what is put onto pages; empty: nothing
    void place(const QVector<Mark>& marks);              // put where the next click is
    void addMark(int page, Mark m, bool select = true);
    QVector<quint64> selection() const { return sel_; }
    void select(const QVector<quint64>& ids);
    const Mark* mark(quint64 id, int* page = nullptr) const;
    void changeSelected(const std::function<void(Mark&)>& f, bool joined = false);  // joined: with the step before
    void deleteSelection();
    void duplicateSelection();
    void toFront(bool front);
    void editText(quint64 id);
    void editComment(quint64 id);
    void finishEditing();
    bool editing() const { return editor_ != nullptr || fieldEditor_ != nullptr; }
    int blackouts() const;                               // places that are to be blacked out for good
    void showMark(int page, quint64 id);
    QRectF cropArea() const { return crop_; }
    int cropPage() const { return cropPage_; }
    void applyCrop(bool allPages);
    void cancelCrop();

    // ---- text
    bool hasTextSelection() const { return anchor_.page >= 0 && !(anchor_ == head_); }
    QString selectedText() const;
    void clearTextSelection();
    void selectAllText();
    void markSelection(Mark::Kind kind);                 // highlights what is chosen
    void replaceSelectedText();                          // covers it and writes over it
    std::shared_ptr<PageText> text(int page, bool wait = false) const;
    bool pageHasText(int page) const;
    void setWords(int page, const QVector<Word>& words);

    // ---- finding
    struct Hit {
        quint64 page = 0;
        int from = 0, to = 0;
        QString before, what, after;  // the words beside it
    };
    void find(const QString& what, bool cased, bool words);
    void findNext(int step);
    const QVector<Hit>& hits() const { return hits_; }
    int hit() const { return hit_; }
    bool searching() const { return searchLeft_ > 0; }

    // ---- clipboard
    void copy(bool cut = false);
    void paste();
    void pasteImage(const QImage& img, QPointF at = QPointF(-1, -1));
    void selectAll();

    // ---- pictures of pages
    QImage picture(int page, QSize size, bool marks = true);   // waits for it
    QImage pictureOfPage(const PageState& p, QSize size, bool marks);
    QTransform localOf(const PageState& p) const { return localTransform(p); }  // from the page to its upright picture in points
    QImage thumb(int page, int width);                         // what there is; better ones come
    QImage baseOf(int page) const;
    Renderer* renderer() { return &render_; }
    void nextField(int step);

    QPointF toPage(int page, QPointF view) const;
    QTransform pageTransform(int page) const;                  // from the page to what is seen
    QRectF pageRect(int page) const;                           // on the viewport
    int pageAt(QPointF view, bool nearest = false) const;
    bool hasForm() const { return doc_ && !doc_->fields.isEmpty(); }
    void showFields(bool on);
    bool fieldsShown() const { return fieldsShown_; }
    void setRoomAbove(int px);                                 // for what floats there; nothing moves

signals:
    void changed();
    void pagesChanged();
    void viewChanged();
    void selectionChanged();
    void toolChanged();
    void textSelected();
    void hitsChanged();
    void thumbReady(quint64 page);
    void textReady(quint64 page);
    void message(const QString& text);
    void linkWanted(const QUrl& url);
    void hovered(const QString& what);
    void menuWanted(const QPoint& global);
    void cropChanged();
    void linkDrawn(int page, const QRectF& box);
    void filesDropped(const QStringList& files, int before);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void scrollContentsBy(int dx, int dy) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    bool viewportEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;

private:
    struct Shot {
        QImage base;                // as it is shown: turned
        QSize want;
        quint64 job = 0;
        bool stale = false, failed = false;
        QImage detail;              // of what is seen of it, when it is big
        QRectF detailPart, detailWant;
        double detailZoom = 0;
        quint64 detailJob = 0;
    };
    struct TextPos {
        int page = -1, at = 0;
        bool operator==(const TextPos& o) const { return page == o.page && at == o.at; }
        bool operator<(const TextPos& o) const { return page != o.page ? page < o.page : at < o.at; }
    };
    struct Snap {
        State s;
        int version;
    };
    enum class Drag { None, Pan, Text, Move, Handle, Rotate, Stroke, Erase, Shape, Band, Crop, Press };

    // layout and pictures
    void layoutPages();
    void updateFit();
    void requestShots();
    void dropShots();
    void tellFiles();
    QRectF filePart(const PageState& p, const QRectF& shown) const;
    quint64 ask(const PageState& p, const QRectF& shown, QSize size, int urgent);
    QImage turned(const PageState& p, const QImage& img) const;
    QTransform localTransform(const PageState& p) const;   // from the page to its upright picture in points
    void updateCurrent();
    void after(const State& was);
    void push();
    // painting
    const QVector<Piece>& lookOf(const Mark& m);
    const QVector<Piece>& lookOf(const Field& f, const Field::Widget& w);
    void paintPage(QPainter* p, int i, const QRect& clip);
    void paintMark(QPainter* p, const Mark& m);
    void paintFields(QPainter* p, int i, bool tint);
    void paintHandles(QPainter* p);
    // marks
    Mark* markRef(quint64 id, int* page = nullptr);
    quint64 markAt(int page, QPointF at, bool onText = false);
    const QVector<Other>& othersOf(int page);
    const QVector<PageLink>& linksOf(int page);
    const PageLink* linkAt(int page, QPointF at);
    bool adoptAt(int page, QPointF at, quint64* id);
    struct Handle {
        QPointF at;
        int kind;  // 0-7 around, 8 turns, 10 and 11 the ends
    };
    QVector<Handle> handles() const;
    int handleAt(QPointF view) const;
    void dragHandle(QPointF view, Qt::KeyboardModifiers m);
    void startStroke(int page, QPointF at);
    void endStroke();
    void eraseAt(QPointF view);
    QRectF selectionBounds(int page) const;
    QColor paperColor(int page, const QRectF& r) const;
    // text
    TextPos textAt(QPointF view, bool* inside = nullptr) const;
    void selectWord(QPointF view);
    void selectLine(QPointF view);
    void gotText(int src, int sheet, std::shared_ptr<PageText> t);
    QVector<QPair<int, QPair<int, int>>> chosen() const;  // a page and what of it
    void searchStep(quint64 page, const PageText& t);
    // forms
    Field* fieldAt(int page, QPointF at, const Field::Widget** w = nullptr);
    QString fieldValue(const Field& f) const;
    void setField(const Field& f, const QString& v);
    void openField(Field* f, const Field::Widget* w);
    void closeField(bool keep);
    void placeEditors();
    // mouse
    void press(QPointF at, Qt::MouseButton b, Qt::KeyboardModifiers m, int clicks);
    void move(QPointF at, Qt::KeyboardModifiers m);
    void release(QPointF at, Qt::KeyboardModifiers m);
    void updateCursor(QPointF at);
    bool touch(QTouchEvent* e);
    void follow(const Place& p, int src);
    void autoScroll();

    std::shared_ptr<Doc> doc_;
    State state_;
    QVector<Snap> undo_, redo_;
    int version_ = 0, saved_ = 0, lastVersion_ = 0;

    double zoom_ = 1;
    Fit fit_ = Fit::Width;
    bool twoUp_ = false, dark_ = false, fieldsShown_ = true;
    QVector<QRectF> rects_;        // of the pages, in the contents
    QSizeF size_;                  // of the contents
    int above_ = 0;
    int current_ = 0;
    QVector<QPointF> places_;      // to go back to
    QHash<quint64, Shot> shots_;
    QHash<quint64, QPair<quint64, int>> jobs_;  // what for: 0 the page, 1 its detail, 2 a small one
    QHash<quint64, QImage> thumbs_;
    QHash<quint64, int> thumbWant_;
    Renderer render_;
    mutable TextReader reader_;
    mutable QHash<QPair<int, int>, std::shared_ptr<PageText>> texts_;
    mutable QHash<quint64, std::shared_ptr<PageText>> wordTexts_;
    mutable QList<QPair<int, int>> textOrder_;
    QHash<QPair<int, int>, QVector<Other>> others_;
    QHash<QPair<int, int>, QVector<PageLink>> links_;
    QHash<quint64, QPair<Mark, QVector<Piece>>> looks_;
    QHash<int, QPair<QString, QVector<Piece>>> fieldLooks_;
    QTimer shotTimer_, scrollTimer_, editTimer_;

    Tool tool_ = Tool::Select, toolBefore_ = Tool::Select;
    QVector<quint64> sel_;
    QVector<Mark> placing_;
    Drag drag_ = Drag::None;
    bool moved_ = false, pushed_ = false, space_ = false;
    QPointF press_, last_, hover_;
    QPoint panFrom_;
    int pressPage_ = -1, handle_ = -1;
    Mark before_;                  // the one whose handle is dragged
    QRectF beforeBounds_;
    QPolygonF stroke_;
    int strokePage_ = -1;
    quint64 lastInk_ = 0;
    QElapsedTimer inkTime_, clickTime_;
    int clicks_ = 0;
    QRectF crop_, band_;
    int cropPage_ = -1;
    Qt::KeyboardModifiers mods_;

    TextPos anchor_, head_;
    QString findWhat_;
    bool findCased_ = false, findWords_ = false;
    QVector<Hit> hits_;
    int hit_ = -1, searchLeft_ = 0;
    QSet<QPair<int, int>> searchWaits_;
    bool jumpToFirst_ = false;

    QPointer<QPlainTextEdit> editor_;
    quint64 editing_ = 0;
    bool editNew_ = false;
    QPointer<QFrame> comment_;
    quint64 commenting_ = 0;
    QPointer<QWidget> fieldEditor_;
    int fieldNum_ = 0, fieldWidget_ = 0;
    bool touching_ = false, pinching_ = false;
    double pinchDist_ = 0;
    QPointF pinchMid_;
};
}  // namespace pdf
