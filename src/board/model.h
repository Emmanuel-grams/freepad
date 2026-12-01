// What is on a whiteboard: items (strokes, shapes, text boxes, images) on layers, layers in groups, undo history.
//
// Items are never changed once they are on the board; an edit puts a changed copy in their place. That makes undo
// a plain copy of the layer tree, and lets the canvas find out what to repaint by comparing pointers.
#pragma once
#include <QCborMap>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPainterPath>
#include <QHash>
#include <QPolygonF>
#include <QTransform>
#include <functional>
#include <memory>

#include "adjust.h"
#include "blend.h"

class QPainter;
class QTextDocument;

struct EraseStroke {
    double width = 10;
    QPolygonF pts;  // in the item's own coordinates
};

class Item {
public:
    enum Kind { Stroke, Shape, Text, Image, Frame };

    int id = newId();
    QPointF c;               // centre, on the board
    double w = 0, h = 0;     // size before rotation
    double rot = 0;          // degrees
    double opacity = 1;
    QVector<EraseStroke> erase;
    int group = 0;           // objects that belong together
    bool atop = false;       // only over what its layer already shows
    int fileId = 0;          // its id in the file it was read from

    virtual ~Item() = default;
    virtual Kind kind() const = 0;
    virtual std::shared_ptr<Item> clone() const = 0;
    virtual void paint(QPainter& p) const = 0;  // in the item's own coordinates, centred on 0, 0
    virtual double pad() const { return 0; }    // how far it paints outside w x h
    virtual bool overlaps() const { return false; }  // paints over itself, so opacity needs a buffer
    virtual bool hitLocal(QPointF p, double tol) const;
    virtual void scaleBy(double sx, double sy);
    virtual void write(QCborMap& m) const;
    virtual void read(const QCborMap& m);
    virtual void flip(bool horizontal);
    virtual QPainterPath shapePath() const;  // its outline for attaching lines, in its own coordinates
    virtual void setColors(const QColor&) {}

    QTransform matrix() const;
    QRectF localRect() const { return QRectF(-w / 2, -h / 2, w, h); }
    QRectF paintRect() const { return localRect().adjusted(-pad(), -pad(), pad(), pad()); }
    QRectF bounds() const;       // everything it paints, on the board
    QPolygonF outline() const;   // its rotated box, on the board
    void render(QPainter& p) const;
    bool hit(QPointF world, double tol) const;
    void addErase(const QPolygonF& world, double width);
    bool erasedAway() const;     // nothing visible left

    static int newId();
    static std::shared_ptr<Item> fromCbor(const QCborMap& m);
    // copies and read items refer to each other by their old ids: give them the new ones
    static void relink(const QVector<std::shared_ptr<Item>>& items, const QHash<int, int>& newIds);
};

using ItemPtr = std::shared_ptr<const Item>;

class StrokeItem : public Item {
public:
    QPolygonF pts;
    QVector<float> pressure;  // empty: the same width all along
    QColor color;
    double width = 4;
    bool highlighter = false;
    enum Brush { Round, Pencil, Marker, Air, Chalk, Watercolor, Calligraphy, Spray };
    int brush = Round;
    static void stamp(QPainter& p, int brush, const QPolygonF& pts, const QVector<float>& pr, double width, const QColor& c, int from, double* along);

    static std::shared_ptr<StrokeItem> make(const QPolygonF& world, const QVector<float>& pr, const QColor& c, double w);
    Kind kind() const override { return Stroke; }
    std::shared_ptr<Item> clone() const override { return std::make_shared<StrokeItem>(*this); }
    void paint(QPainter& p) const override;
    double pad() const override { return (brush == Spray ? width : brush == Air ? width * .75 : width / 2) + 1; }
    bool overlaps() const override { return brush != Round; }
    bool hitLocal(QPointF p, double tol) const override;
    void scaleBy(double sx, double sy) override;
    void flip(bool horizontal) override;
    void setWidth(double w2) {
        width = w2;
        path_ = {};
    }
    void write(QCborMap& m) const override;
    void read(const QCborMap& m) override;

private:
    const QPainterPath& path() const;
    mutable QPainterPath path_;
};

class ShapeItem : public Item {
public:
    enum Type { Rect, RoundRect, Ellipse, Triangle, Diamond, Line, Arrow, Star, Hexagon, Parallelogram, Bubble, Cylinder };
    enum Head { NoHead, Filled, Open, Dot, Bar, DiamondHead };
    enum Route { Straight, Curve, Elbow };
    Type type = Rect;
    QColor stroke;
    QColor fill = Qt::transparent;
    double width = 3;
    bool dashed = false;
    QPointF a, b;  // Line and Arrow
    int headA = 0, headB = -1;  // -1: as the type has it
    int route = Straight;
    QPointF bend;               // of a curve: its middle, away from the straight line's
    bool bent = false;
    int fromId = 0, toId = 0;   // what its ends are attached to
    QPointF fromAt, toAt;       // where in that: -.5 to .5; 0, 0: wherever it is nearest
    int sideA = 0, sideB = 0;   // the sides it leaves and enters by: 1 left, 2 right, 3 top, 4 bottom
    int grad = 0;               // fill: 0 one colour, 1 linear, 2 radial
    QColor fill2 = Qt::transparent;
    double gradAngle = 90;
    bool flipX = false, flipY = false;

    bool isLine() const { return type == Line || type == Arrow; }
    void setEnds(QPointF worldA, QPointF worldB);
    QPointF worldA() const { return matrix().map(a); }
    QPointF worldB() const { return matrix().map(b); }
    Kind kind() const override { return Shape; }
    std::shared_ptr<Item> clone() const override { return std::make_shared<ShapeItem>(*this); }
    void paint(QPainter& p) const override;
    double pad() const override;
    int headAt(bool end) const { return end ? (headB >= 0 ? headB : type == Arrow ? Filled : NoHead) : headA; }
    bool overlaps() const override { return isLine() || fill.alpha() > 0 || grad; }
    void flip(bool horizontal) override;
    QPainterPath shapePath() const override { return path(); }
    QPainterPath linePath(QPointF from, QPointF to) const;
    QPointF middle() const;  // of a line, in its own coordinates
    bool hitLocal(QPointF p, double tol) const override;
    void scaleBy(double sx, double sy) override;
    void write(QCborMap& m) const override;
    void read(const QCborMap& m) override;

private:
    QPainterPath path() const;
};

class TextItem : public Item {
public:
    double boxW = 0;        // wrap width in text units; 0: as wide as the text
    double minH = 0;        // sticky notes don't shrink below this
    double scale = 1;       // corner-dragging scales the text
    QString family = "Segoe UI";
    double size = 24;
    QColor color{"#f0f0f4"};
    QColor fill = Qt::transparent;
    bool sticky = false;

    TextItem();
    TextItem(const TextItem& o) = default;
    Kind kind() const override { return Text; }
    std::shared_ptr<Item> clone() const override { return std::make_shared<TextItem>(*this); }
    void paint(QPainter& p) const override;
    bool overlaps() const override { return true; }
    bool hitLocal(QPointF p, double tol) const override;
    void scaleBy(double sx, double sy) override;
    void write(QCborMap& m) const override;
    void read(const QCborMap& m) override;

    double margin() const { return sticky ? 14 : fill.alpha() ? 10 : 4; }
    QTextDocument* doc() const;                       // shared, do not edit
    std::shared_ptr<QTextDocument> copyDoc() const;   // for editing
    void setDoc(const std::shared_ptr<QTextDocument>& d);
    void setBoxWidth(double worldW);
    void layout();                                    // w and h from the text; the top-left corner stays put
    QPointF topLeft() const { return matrix().map(QPointF(-w / 2, -h / 2)); }
    void setTopLeft(QPointF world);
    QTransform docToWorld() const;
    bool isEmpty() const;
    static void applyWidth(QTextDocument* d, double boxW);

private:
    mutable std::shared_ptr<QTextDocument> doc_;
    mutable QString html_;  // read from a file, not laid out yet
};

class ImageItem : public Item {
public:
    QImage img;
    QRectF crop{0, 0, 1, 1};  // the part that is shown
    void flip(bool horizontal) override;
    Kind kind() const override { return Image; }
    std::shared_ptr<Item> clone() const override { return std::make_shared<ImageItem>(*this); }
    void paint(QPainter& p) const override;
    void write(QCborMap& m) const override;
    void read(const QCborMap& m) override;
};

// A named area: moves what is in it, and is a page when presenting.
class FrameItem : public Item {
public:
    QString title = "Frame";
    QColor fill = Qt::transparent, line{"#8a8a94"};
    Kind kind() const override { return Frame; }
    std::shared_ptr<Item> clone() const override { return std::make_shared<FrameItem>(*this); }
    void paint(QPainter& p) const override;
    double pad() const override { return 28; }
    bool hitLocal(QPointF p, double tol) const override;
    void write(QCborMap& m) const override;
    void read(const QCborMap& m) override;
};

struct LayerFx {  // around a layer's contents
    bool shadow = false, glow = false, stroke = false, overlay = false;
    QColor shadowColor{0, 0, 0, 150}, glowColor{255, 214, 102, 210}, strokeColor{255, 255, 255}, overlayColor{255, 122, 61};
    double shadowX = 5, shadowY = 7, shadowBlur = 10, glowSize = 14, strokeWidth = 4;
    bool any() const { return shadow || glow || stroke || overlay; }
    double extent() const;  // how far it reaches outside, in board units
    bool operator==(const LayerFx& o) const;
};

struct Node {  // a layer, or a group of layers
    int id = 0;
    bool group = false;
    QString name;
    bool visible = true, locked = false, clip = false, expanded = true;
    double opacity = 1;
    Blend blend = Blend::Normal;
    QVector<ItemPtr> items;   // bottom to top
    QVector<Node> children;   // bottom to top
    bool alphaLock = false;   // drawing only where there is something already
    bool hasMask = false, maskOn = true, maskHides = false;  // maskHides: hidden until revealed
    QVector<ItemPtr> mask;    // strokes: black hides, white shows
    int adjust = 0;           // an adjustment layer: no contents, changes what is below
    adjust::Values adj{};
    LayerFx fx;
};

struct BoardState {
    QVector<Node> root;  // bottom to top
    int active = 0;
    QColor background{"#17171a"};
    int grid = 1;        // 0 none, 1 dots, 2 squares, 3 ruled lines
};

// Draws nodes onto dst, whose top-left corner is at `origin`, inside r. content() supplies a layer's own pixels:
// an image and where its top-left corner is; false when there is nothing inside r.
using LayerContent = std::function<bool(const Node&, const QRect& r, QImage* img, QPoint* origin)>;
using MaskContent = std::function<QImage(const Node&, const QRect& r)>;  // opaque where the layer is to be seen
struct Compose {
    LayerContent content;
    MaskContent mask;
    double scale = 1;  // pixels per board unit
    QPoint at;         // where the picture's corner is on the whole board, in pixels
};
void composeNodes(QImage& dst, QPoint origin, const QVector<Node>& nodes, const QRect& r, const Compose& how);
bool looksAround(const QVector<Node>& nodes);  // effects or filters that reach over their edges

class Board : public QObject {
    Q_OBJECT
public:
    explicit Board(QObject* parent = nullptr);

    const BoardState& state() const { return s_; }
    const QVector<Node>& root() const { return s_.root; }

    // ---- nodes
    int active() const { return s_.active; }
    void setActive(int id);
    const Node* node(int id) const;
    Node* edit(int id);  // call changed() / commit() afterwards
    int parentOf(int id) const;  // 0: top level
    bool isShown(int id) const;
    bool isLocked(int id) const;
    int layerCount() const;
    int addLayer(const QString& name = {}, int above = -1);
    int addGroup();          // puts the active node inside
    int addAdjustment(int kind);
    void addMask(int id, bool hide);
    void removeMask(int id, bool applyIt);
    void invertMask(int id);
    void ungroup(int id);
    void removeNode(int id);
    int duplicateNode(int id);
    // index counts from the bottom, in the list as it is before the move
    void moveNode(int id, int parent, int index);
    void shiftNode(int id, int dir);
    bool mergeDown(int id, QString* why);
    void mergeVisible(const QString& name = "Merged", const QString& label = "Merge visible");
    void flatten();
    int drawTarget(QString* why);  // the layer to draw on; 0 with a reason
    QRectF nodeBounds(int id) const;
    QRectF contentBounds(bool visibleOnly = true) const;

    // ---- items
    struct Ref {
        int layer = 0, index = -1;
        ItemPtr item;
        explicit operator bool() const { return item != nullptr; }
    };
    Ref find(int itemId) const;
    Ref topItemAt(QPointF world, double tol, int onlyLayer = 0) const;
    QVector<int> itemsIn(const QRectF& r, int onlyLayer = 0) const;
    void addItem(int layer, const ItemPtr& it);
    void replace(const ItemPtr& it);  // the one with the same id
    void removeItems(const QVector<int>& ids);
    void reorder(const QVector<int>& ids, int how);  // -2 back, -1 backward, 1 forward, 2 front
    void moveToLayer(const QVector<int>& ids, int layer);
    int itemCount() const;
    QVector<int> groupOf(int itemId) const;       // everything grouped with it, itself included
    QVector<int> inFrame(int frameId) const;      // what lies in a frame
    QVector<ItemPtr> frames() const;              // in reading order
    Ref connectable(QPointF world, double tol, int except) const;  // something a line can be attached to
    QPointF attachPoint(const Item& target, QPointF at, QPointF towards, int route, int* side) const;
    void updateConnectors();
    QVector<Ref> search(const QString& text) const;  // items with that text

    // ---- history
    void touch() {  // something changed but the edit isn't finished (dragging)
        updateConnectors();
        emit changed();
    }
    void commit(const QString& label, const QString& mergeKey = {});
    void undo();
    void redo();
    bool canUndo() const { return !undo_.isEmpty(); }
    bool canRedo() const { return !redo_.isEmpty(); }
    bool isModified() const { return serial_ != savedSerial_; }
    void setSaved();
    void setUnsaved();
    void setBackground(const QColor& c, int grid);
    void setStartBackground(const QColor& c);  // of a new board: nothing to undo

    // ---- files and pictures
    QByteArray toBytes() const;
    bool fromBytes(const QByteArray& data, QString* err);
    QImage render(const QVector<Node>& nodes, const QRectF& world, double scale, const QColor& bg) const;
    void clear();
    void walk(const QVector<Node>& nodes, const std::function<void(const Node&)>& f) const;
    QString toSvg(const QRectF& area, const QColor& background) const;

signals:
    void changed();
    void historyChanged();

private:
    struct Entry {
        BoardState s;
        QString label, key;
        quint64 serial;
    };
    QString freshName(bool group) const;
    QVector<Node>* listOf(int parent);
    ItemPtr rasterize(const QVector<Node>& nodes) const;
    void fixActive();

    BoardState s_, last_;
    QVector<Entry> undo_, redo_;
    QElapsedTimer mergeClock_;
    quint64 serial_ = 1, savedSerial_ = 1, nextSerial_ = 2;
    int nextNode_ = 1;
};
