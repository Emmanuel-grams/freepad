// The small panels behind the opacity and corner buttons.
#pragma once
#include <QFrame>

class CornerDock;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class Segmented;
class ToggleSwitch;

class Popup : public QFrame {
    Q_OBJECT
public:
    explicit Popup(QWidget* parent);
    void openBelow(QWidget* anchor);
};

class OpacityPopup : public Popup {
    Q_OBJECT
public:
    explicit OpacityPopup(QWidget* parent);
    void setState(int percent, bool fadeOnlyInactive);
    void setThrough(bool on, const QString& key);
signals:
    void throughChanged(bool on);
    void opacityChanged(int percent);
    void fadeChanged(bool on);

private:
    QSlider* slider_;
    QSpinBox* spin_;
    ToggleSwitch *fade_, *through_;
    QLabel* key_;
};

// A little screen with the window drawn in one of its corners; click a corner to send the window there.
class ScreenMap : public QWidget {
    Q_OBJECT
public:
    ScreenMap(CornerDock* dock, QWidget* window, QWidget* parent = nullptr);
    QSize sizeHint() const override { return {268, 152}; }
signals:
    void picked(int corner);

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    int cornerAt(QPointF p) const;
    QRectF winRect(int corner) const;
    CornerDock* dock_;
    QWidget* window_;
    int hover_ = 0;
};

class CornerPopup : public Popup {
    Q_OBJECT
public:
    CornerPopup(CornerDock* dock, QWidget* parent);
    void refresh();

private:
    CornerDock* dock_;
    ScreenMap* map_;
    QComboBox* size_;
    QSpinBox *w_, *h_;
    QWidget* customRow_;
    ToggleSwitch *gap_, *magnet_;
    QPushButton *undock_, *next_;
};
