// The whiteboard surface: draws the layers, and turns mouse, pen and keyboard into edits.
#pragma once
#include "../motion.h"
#include <QHash>
#include <QTextCursor>
#include <QTimer>
#include <QWidget>

#include "model.h"

class QMenu;
class QMimeData;
class QTouchEvent;

enum class Tool { Select, Pen, Highlighter, Eraser, Shape, Text, Sticky, Eyedropper, Hand, Lasso, Frame, Fill, Laser };

struct ToolOptions {
    QColor color{"#f4f4f6"};
    double penSize = 4, highlighterSize = 22, eraserSize = 28;
    int penOpacity = 100, highlighterOpacity = 40;
    int smoothing = 35;       // 0..100
    bool pressure = true;
    bool eraseWhole = false;  // whole objects instead of pixels
    ShapeItem::Type shape = ShapeItem::Rect;
    QColor fill = Qt::transparent;
    double shapeWidth = 3;
    bool dashed = false;
    QString font = "Segoe UI";
    double fontSize = 24;
    QColor textFill = Qt::transparent;
    QColor stickyColor{"#ffd27a"};
    bool autoSelect = true;       // clicking picks from any layer
    bool textOnNewLayer = false;
    int brush = 0;                // StrokeItem::Brush
    bool tidy = false;            // drawn shapes become neat ones
    bool snap = true, snapGrid = false, attach = true;
    int headA = 0, headB = -1, route = 0;
    int grad = 0;
    QColor fill2{"#5b9dff"};
    double gradAngle = 90;
    int fillTolerance = 40;
};

class Canvas : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(Board* board, QWidget* parent = nullptr);

    static ToolOptions opt;  // the same tools for every board
    Tool tool() const { return tool_; }
    Board* board() const { return board_; }
    void setTool(Tool t);
    void setOverScreen();  // seen through, and it doesn't move
    // the ruler (1) or the protractor (2) on the board; 0 neither
    void setRuler(int kind);
    int ruler() const { return ruler_.kind; }
    void setRulerAt(const QPointF& world, double degrees);
    QPointF rulerCenter() const { return ruler_.c; }
    double rulerAngle() const { return ruler_.angle; }

    // ---- view
    double zoom() const { return z_ / devicePixelRatioF(); }
    void setZoom(double zoom, QPointF anchor);  // anchor: widget coordinates
    void zoomStep(bool in, bool middle = false);
    void zoomReset();
    void fitContent() { fit(true); }
    QMargins insets;  // covered by floating panels
    QPointF toWorld(QPointF widget) const;
    QPointF toWidget(QPointF world) const;
    QPointF center() const { return toWorld(rect().center()); }
    void setView(double zoom, QPointF centerWorld, bool glide = false);
    void pulse(const QRectF& world);  // look here
    void fit(bool glide);

    // ---- selection and editing
    const QVector<int>& selection() const { return sel_; }
    QVector<ItemPtr> selectedItems() const;
    void select(const QVector<int>& ids);
    void selectAll();
    void deleteSelection();
    void duplicateSelection();
    void copySelection(bool cut);
    void paste();
    QMimeData* selectionMime() const;  // what copying puts on the clipboard; nullptr with nothing selected
    void pasteMime(const QMimeData* md);
    void reorder(int how);
    void nudge(QPointF d);
    void insertImage(const QImage& img, QPointF at);
    void insertImageFile(const QString& path, QPointF at);
    bool editingText() const { return edit_.id != 0; }
    void finishText();
    std::shared_ptr<const TextItem> currentText() const;  // being written, or the only thing selected
    int textLine() const;                                 // where its cursor is; -1 without one
    bool atLineEnd() const;
    void addToText(int id, int line, const QString& s);   // behind one of its lines
    void insertPicture(const QImage& img, QSizeF size, QPointF topLeft, const QString& label);
    std::function<void()> mathWanted;
    std::function<void(QMenu*)> mathMenu;                 // what can be done with the math that is selected
    std::function<bool()> tabWanted;                      // while writing
    void textUndo(bool redo);
    QTextCharFormat currentFormat() const;
    Qt::Alignment currentAlignment() const;
    void applyFormat(const QTextCharFormat& f);
    void applyAlignment(Qt::Alignment a);
    void toggleBullets();
    void applyColor(const QColor& c);      // to the selection, or the text being edited
    void applyFill(const QColor& c);
    void applyWidth(double w);
    void applyDash(bool on);
    void applyHeads(int a, int b);         // -2 leaves one as it is
    void applyRoute(int r);
    void applyGradient(int kind, const QColor& second, double angle);
    void groupSelection();
    void ungroupSelection();
    bool canUngroup() const;
    void flipSelection(bool horizontal);
    void alignSelection(int how);          // 0 left, 1 centre, 2 right, 3 top, 4 middle, 5 bottom
    void distributeSelection(bool horizontally);
    void filterSelection(int kind, const adjust::Values& v, bool finish);  // preview until finished
    void cancelFilter();
    bool canFilter() const;
    void startCrop(int id);
    void finishCrop(bool keep);
    bool cropping() const { return cropId_ != 0; }
    void showItem(int id);                 // select it and bring it into view
    void insertItems(QVector<ItemPtr> items, const QString& label);  // in the middle, selected
    void fillArrangeMenu(QMenu* m);        // align, distribute, group, flip
    void fillFilterMenu(QMenu* m);
    int maskEdit() const { return maskEdit_; }  // whose mask is being painted; 0: none
    void setMaskEdit(int layer);
    static std::shared_ptr<Item> recognise(const QPolygonF& pts, double tolerance = 1);
    QImage grabVisible() const { return comp_; }
    QString backgroundName() const;

signals:
    void toolChanged(Tool t);
    void selectionChanged();
    void formatChanged();
    void viewChanged();
    void colorPicked(const QColor& c);
    void hovered(QPointF world);
    void toast(const QString& text);
    void brushSizeChanged();
    void maskEditChanged();
    void cropChanged();
    void filterWanted(int kind);
    void strokeStarted();
    void strokeDrawn(int id);
    void rulerChanged();
    void pdfDropped(const QString& file);

protected:
    bool event(QEvent* e) override;
    bool focusNextPrevChild(bool next) override;
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void tabletEvent(QTabletEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void inputMethodEvent(QInputMethodEvent* e) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery q) const override;
    void focusOutEvent(QFocusEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    // ---- rendering
    struct Cache {
        QImage img;
        QVector<ItemPtr> items;
    };
    QTransform view() const;
    QRect physRect(const QRectF& world) const;
    QSize physSize() const;
    QRect all() const { return QRect(QPoint(0, 0), physSize()); }
    void sync();
    QRect syncLayer(const Node& n);
    void renderItems(Cache& c, const QRect& r, bool clear);
    void drawBackground(const QRect& r);
    void compose(const QRect& r);
    void fullRender();
    void moveView(double z, QPointF off);
    void glideView(double z, QPointF off);
    void glideStep();
    QPair<double, QPointF> viewGoal() const;
    motion::Value glide_, pulse_;
    QPair<double, QPointF> glideFrom_, glideTo_;
    QRectF pulseAt_;
    bool gliding_ = false;
    bool layerPiece(const Node& n, const QRect& r, QImage* img, QPoint* origin);
    QImage maskPiece(const Node& n, const QRect& r);
    void signature(const QVector<Node>& v, QByteArray* out) const;
    void updatePhys(const QRect& r);

    // ---- pointer
    enum Drag { NoDrag, Pan, Draw, Erase, EraseObjects, MakeShape, Marquee, Move, Resize, Rotate, LineEnd, TextSelect,
                MakeText, Pick, LassoDrag, MakeFrame, Bend, CropDrag, LaserDrag, TouchPinch, RulerMove, RulerTurn };
    struct Ruler {
        int kind = 0;
        QPointF c;
        double angle = 0;
    } ruler_, rulerFrom_;
    QPointF rulerGrab_;
    int edge_ = 0;  // of the ruler, which the pen follows
    QTransform rulerMatrix() const;
    int rulerHit(QPointF world) const;
    int rulerEdge(QPointF world) const;
    QPointF onEdge(QPointF world, int edge) const;
    bool rulerDown(QPointF world);
    void rulerMove(QPointF world, Qt::KeyboardModifiers m);
    bool rulerWheel(QPointF world, int delta, Qt::KeyboardModifiers m);
    void rulerMenu(const QPoint& global);
    void paintRuler(QPainter& p);
    void down(QPointF pos, double pressure, Qt::MouseButton b, Qt::KeyboardModifiers m, bool eraserTip);
    void move(QPointF pos, double pressure, Qt::KeyboardModifiers m);
    void up(QPointF pos);
    void cancelDrag();
    void updateCursor();
    void strokeBegin(QPointF world, double pressure, bool erase);
    void strokeAdd(QPointF world, double pressure);
    void strokeEnd();
    void paintSegment(QPainter& p, int i);
    void eraseObjectsAt(QPointF a, QPointF b);
    void setPreview(const std::shared_ptr<Item>& it);
    std::shared_ptr<ShapeItem> shapeFor(QPointF a, QPointF b, Qt::KeyboardModifiers m) const;

    // ---- selection
    struct Frame {  // the box with the handles
        QPointF c;
        double w = 0, h = 0, rot = 0;
        bool valid = false, line = false, uniform = false;
        QTransform matrix() const;
    };
    Frame frame() const;
    int handleAt(QPointF widget) const;  // 0..7 resize, 8 rotate, 10/11 line ends, -1 none
    QPointF handlePos(const Frame& f, int h) const;
    void beginMove(QPointF world);
    void dragMove(QPointF world, Qt::KeyboardModifiers m);
    void dragResize(QPointF world, Qt::KeyboardModifiers m);
    void dragRotate(QPointF world, Qt::KeyboardModifiers m);
    void paintSelection(QPainter& p);
    QVector<ItemPtr> edited(const std::function<void(Item&)>& f);
    QVector<int> withGroups(const QVector<int>& ids) const;
    QPointF snapPoint(QPointF w, Qt::KeyboardModifiers m);
    QPointF snapMove(QRectF box, Qt::KeyboardModifiers m);  // how much further
    QVector<QRectF> snapBoxes(const QVector<int>& without) const;
    int attachAt(QPointF w, int except, QPointF* at) const;
    void fillAt(QPointF w);
    void paintOverlays(QPainter& p);
    void dragBend(QPointF w);
    void dragCrop(QPointF w, Qt::KeyboardModifiers m);
    QRectF cropFull() const;
    int cropHandleAt(QPointF widget) const;
    bool touchEvent(QTouchEvent* e);
    void recogniseNow();

    // ---- text
    struct TextEdit {
        int id = 0;
        bool isNew = false, changed = false;
        std::shared_ptr<QTextDocument> doc;
        QTextCursor cur;
        QVector<ItemPtr> before;
    };
    std::shared_ptr<const TextItem> editItem() const;
    void beginText(int id, bool isNew, QPointF at);
    void newText(QPointF a, QPointF b, bool sticky);
    void textChanged();
    bool textKey(QKeyEvent* e);
    int docPosAt(QPointF world) const;
    QRectF caretRect() const;  // in document coordinates
    void paintTextEdit(QPainter& p);
    void blink();

    Board* board_;
    Tool tool_ = Tool::Select, beforeSpace_ = Tool::Select;
    bool spaceHeld_ = false;

    double z_ = 1;        // physical pixels per board unit
    QPointF off_;         // physical position of the board's origin
    QHash<int, Cache> cache_;
    QImage comp_, bg_;
    QByteArray sig_;
    QColor bgColor_;
    int bgGrid_ = -1;
    bool overScreen_ = false;
    bool stale_ = false;  // comp_ shows the view it was drawn with; a redraw is due
    double staleZ_ = 1;
    QPointF staleOff_;
    qint64 lastFullMs_ = 0;
    QTimer redrawTimer_;

    Drag drag_ = NoDrag;
    QPointF press_, last_, pressWorld_;
    Qt::KeyboardModifiers mods_;
    bool moved_ = false;

    QPolygonF pts_;       // the stroke being drawn
    QVector<float> prs_;
    QImage live_;
    int liveLayer_ = 0;
    bool liveErase_ = false, pressureSeen_ = false;
    double liveWidth_ = 1, liveOpacity_ = 1;
    QColor liveColor_;
    QPointF smoothPos_;
    double smoothPr_ = 1;
    QRect tailDirty_;
    std::shared_ptr<Item> preview_;
    bool erasedAny_ = false;

    QVector<int> sel_;
    QVector<ItemPtr> orig_;
    Frame origFrame_;
    int handle_ = -1;
    bool duplicated_ = false;
    QRectF marquee_;
    QPointF hover_;
    bool hoverIn_ = false, tabletDown_ = false;
    int pasteShift_ = 0;

    QVector<QLineF> guides_;      // what the dragged thing lines up with
    int attachTo_ = 0;            // highlighted: a line's end would be attached to it
    QPolygonF lasso_;
    int maskEdit_ = 0, cropId_ = 0;
    ItemPtr cropStart_;
    double along_ = 0;
    struct MaskCache {
        QImage img;
        QVector<ItemPtr> items;
        bool hides = false;
        double z = 0;
        QPointF off;
    };
    QHash<int, MaskCache> masks_;
    QVector<ItemPtr> filterOrig_;
    struct LaserPoint {
        QPointF at;
        qint64 ms;
        bool start;
    };
    QVector<LaserPoint> laser_;
    QElapsedTimer laserClock_;
    QTimer laserTimer_, holdTimer_;
    double pinchDist_ = 0;
    QPointF pinchMid_;
    bool penSeen_ = false, touchDraw_ = false;

    TextEdit edit_;
    QTimer blinkTimer_;
    bool caretOn_ = true;
};
