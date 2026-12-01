// Ready-made starts for a whiteboard.
#pragma once
#include <QDialog>
#include <QPixmap>

#include "model.h"

namespace templates {
struct Info {
    QString id;
    const char *name, *note;
};
const QVector<Info>& all();
QVector<ItemPtr> make(const QString& id, const QColor& paper);
void place(QVector<ItemPtr>& items, QPointF middle);
QPixmap picture(const QString& id, const QColor& paper, const QSize& size, double dpr);
}  // namespace templates

class TemplatesDialog : public QDialog {
    Q_OBJECT
public:
    TemplatesDialog(const QColor& paper, QWidget* parent);
    QString picked() const { return picked_; }

private:
    QString picked_;
};
