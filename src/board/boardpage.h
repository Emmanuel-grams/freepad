// A whiteboard tab: the canvas, with its tools floating over it, and the layers panel.
#pragma once
#include <atomic>
#include <memory>
#include <QComboBox>
#include <QScrollArea>
#include <QToolButton>

#include "../motion.h"
#include "../page.h"
#include "canvas.h"

class BoardFind;
class BoardMath;
class FloatingPanel;
class LayersPanel;
class QLabel;
class QLineEdit;
class QScrollBar;
class QSettings;
class QSlider;
class QSpinBox;
class QSplitter;
class ToggleSwitch;

// Shows a colour; opens a palette.
class ColorButton : public QToolButton {
    Q_OBJECT
public:
    ColorButton(const QString& tip, bool allowNone, QWidget* parent = nullptr);
    QColor color() const { return color_; }
    void setColor(const QColor& c);
    static QList<QColor> recent;
    static void remember(const QColor& c);
signals:
    void picked(const QColor& c);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void open();
    QColor color_;
    bool none_;
};

// A font picker that lists the fonts when it is opened, not before: that takes a while.
class FontBox : public QComboBox {
    Q_OBJECT
public:
    explicit FontBox(QWidget* parent = nullptr);
    void showPopup() override;
signals:
    void picked(const QString& family);
};

// A bar that scrolls with the wheel when the window is too small for it.
class Strip : public QScrollArea {
    Q_OBJECT
public:
    explicit Strip(Qt::Orientation o, QWidget* parent = nullptr);
    QWidget* body() const { return body_; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void placeArrows();
    QScrollBar* bar() const;
    Qt::Orientation o_;
    QWidget* body_;
    QToolButton *less_, *more_;
};

class BoardPage : public Page {
    Q_OBJECT
public:
    explicit BoardPage(QWidget* parent = nullptr, class Board* shared = nullptr);
    explicit BoardPage(BoardPage* of);  // a second view of the same board

    Kind kind() const override { return Board; }
    QIcon icon() const override;
    bool isModified() const override;
    bool isBlank() const override;
    bool load(const QString& path, QString* err) override;
    bool save(const QString& path, QString* err) override;
    QString saveFilter() const override { return "Whiteboard (*.freepad)"; }
    QString defaultSuffix() const override { return "freepad"; }
    QJsonObject state(const QString& dir) const override;
    void restore(const QJsonObject& o, const QString& dir) override;
    QSize contentSize() const override;
    void undo() override;
    void redo() override;
    void cut() override;
    void copy() override;
    void paste() override;
    void remove() override;
    void selectAll() override;
    void zoomIn() override;
    void zoomOut() override;
    void zoomReset() override;
    void print() override;
    void setCompact(bool on) override;
    QList<QWidget*> statusWidgets() override;

    Canvas* canvas() const { return canvas_; }
    BoardMath* math() const { return math_; }
    class Board* board() const { return board_; }
    LayersPanel* layers() const { return layers_; }
    void toggleLayers();
    bool layersShown() const;
    void exportImage();
    QString exportTo(const QString& file, bool transparent);  // the error, or nothing
    QString exportPages(const QString& file);                 // a PDF with a page per frame
    void insertImage();
    void insertPdf(const QString& file, int from = -1, int to = -1);  // -1: asks, when there are several pages
    bool readingPdf() const { return pdfStop_ != nullptr; }
    void addPdf(const QVector<QPair<int, QImage>>& pages, const QString& name);
    void layerOrCopy();  // Ctrl+J
    void mergeDown();
    void fillBoardMenu(QMenu* m);
    void startWith(const QColor& background);  // for a new board
    void find(int step = 0);
    void templatesDialog();
    void present();
    void filter(int kind);
    class Presenter* presenting() const { return presenting_; }
    void toast(const QString& text) { emit message(text); }

    static void loadOptions(QSettings& qs);
    static void saveOptions(QSettings& qs);

protected:
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QToolButton* toolButton(const QString& icon, const QString& tip, Tool t);
    QWidget* group(std::initializer_list<QWidget*> widgets);
    void buildOptions();
    void refreshOptions();
    QByteArray contents() override;
    bool setContents(const QByteArray& b) override;
    void emptyOut() override;
    void setDirty(bool on) override;
    void refreshStatus();
    void placeOverlays();
    void setBackgroundColor(const QColor& c);
    void setShape(ShapeItem::Type t);
    void sizeChanged(int v);
    bool textActive() const;
    bool shapeActive() const;
    bool lineActive() const;
    void brushPopup();
    void strokePopup();
    void gradientPopup();
    void headMenu(QToolButton* b, bool end);

    class Board* board_;
    Canvas* canvas_;
    LayersPanel* layers_;
    QSplitter* split_;
    FloatingPanel *toolsPanel_, *optionsPanel_, *historyPanel_, *viewPanel_;
    Strip *tools_, *options_;
    QToolButton *undo_, *redo_, *layersBtn_, *shapeBtn_, *zoomBtn_;
    QList<QPair<Tool, QToolButton*>> toolButtons_;
    QTimer placeTimer_;
    bool compact_ = false, showLayers_ = true, overlayShown_ = false;
    int layersWidth_ = 248;
    std::shared_ptr<std::atomic_bool> pdfStop_;

    // options
    ColorButton *color_, *fill_, *sticky_, *textFill_;
    QWidget *gColor_, *gSize_, *gOpacity_, *gSmooth_, *gEraser_, *gShape_, *gFill_, *gDash_, *gText_, *gSticky_, *gSelect_, *gArrange_, *gTextFill_, *quick_, *pressureBox_;
    QList<QToolButton*> swatches_, shapeButtons_, alignButtons_;
    QSlider *size_, *opacity_;
    QSpinBox *sizeSpin_, *opacitySpin_, *fontSize_;
    QToolButton *stroke_, *whole_, *dash_, *bold_, *italic_, *under_, *strike_, *bullets_;
    ToggleSwitch* autoSelect_;
    FontBox* font_;
    QLabel* sizeLabel_;

    // status bar
    QWidget *gBrush_, *gLine_, *gAlign_, *gSnap_, *gFillTool_, *gFrame_, *gCrop_, *gMask_, *gPicture_;
    QToolButton *brush_, *moreShapes_, *gradient_, *headA_, *headB_, *attach_, *snap_, *snapGrid_, *alignBtn_, *groupBtn_;
    QList<QToolButton*> routes_;
    QSlider* tolerance_;
    QLineEdit* frameName_;
    ColorButton *frameFill_, *frameLine_;
    BoardFind* find_ = nullptr;
    BoardMath* math_ = nullptr;
    class Presenter* presenting_ = nullptr;

    QToolButton *stPos_, *stLayer_, *stCount_, *stZoom_;
    QRect optionsFrom_, optionsTo_;
    QSize placedAt_;
    motion::Value optionsWay_{this, [this] { optionsStep(); }, 1};
    void optionsStep();
    bool busy_ = false;
};
