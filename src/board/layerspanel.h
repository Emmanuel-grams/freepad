// The layers panel: what Photoshop's has.
#pragma once
#include <QAbstractScrollArea>
#include <QHash>
#include <QPixmap>
#include <QTimer>

#include "model.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QSlider;
class QSpinBox;
class QToolButton;

class ParamSliders;

class LayerList : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit LayerList(Board* board, QWidget* parent = nullptr);
    void rename(int id);
    void setMaskEdit(int id);
    Board* board() const { return board_; }
    QVector<int> shownIds() const;
    QRect partOf(int id, const QString& part) const;  // "thumb", "mask", "eye", ...

signals:
    void maskClicked(int id);  // paint on it; 0: on the layer again
    void effectsWanted(int id);
    void menuRequested(int id, QPoint global);
    void selectContents(int id);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void leaveEvent(QEvent*) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusInEvent(QFocusEvent*) override { viewport()->update(); }
    void focusOutEvent(QFocusEvent*) override { viewport()->update(); }
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Row {
        int id, depth;
    };
    struct Drop {
        bool valid = false, into = false;
        int parent = 0, index = 0, y = 0, depth = 0;
    };
    struct Thumb {
        QVector<ItemPtr> items;
        QPixmap pm, maskPm;
        QVector<ItemPtr> mask;
        bool hides = false;
        QColor paper;
    };
    struct Columns {
        QRect eye, arrow, clip, thumb, mask, name, fx, lock;
    };
    void rebuild();
    void updateThumbs();
    int rowAt(int y) const;
    QRect rowRect(int row) const;
    Columns columns(int row) const;
    Drop dropAt(int y) const;
    void solo(int id);

    Board* board_;
    QVector<Row> rows_;
    QHash<int, Thumb> thumbs_;
    QTimer thumbTimer_;
    int hover_ = -1, pressRow_ = -1, dragId_ = 0, maskEdit_ = 0;
    QPoint press_;
    bool sweepEyes_ = false, sweepTo_ = false;
    Drop drop_;
    QLineEdit* edit_;
    int editId_ = 0;
};

class LayersPanel : public QWidget {
    Q_OBJECT
public:
    explicit LayersPanel(Board* board, QWidget* parent = nullptr);
    LayerList* list() const { return list_; }
    void fillMenu(QMenu* m, int id);  // for the panel, the context menu and the menu bar

    void addAdjustmentMenu(QMenu* m);
    void editEffects(int id);
    void setMaskEdit(int id);

signals:
    void maskEditWanted(int id);
    void closeRequested();
    void toast(const QString& text);
    void selectContents(int id);

private:
    void refresh();

    Board* board_;
    LayerList* list_;
    QComboBox* blend_;
    QSlider* opacity_;
    QSpinBox* percent_;
    QToolButton *lock_, *clip_, *del_, *merge_, *alpha_, *mask_, *fx_, *adjust_;
    QWidget* params_;
    QLabel* paramsTitle_;
    ParamSliders* sliders_;
    bool blendForGroup_ = false;
};
