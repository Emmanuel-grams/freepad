// Shadow, glow, outline and colour around what is on a layer.
#pragma once
#include <QDialog>
#include <QTimer>

#include "model.h"

class EffectsDialog : public QDialog {
    Q_OBJECT
public:
    EffectsDialog(Board* board, int layer, QWidget* parent);
    void done(int r) override;
    LayerFx& effects() { return fx_; }
    void apply();

private:
    Board* board_;
    int layer_;
    LayerFx fx_, was_;
    QTimer timer_;
};
