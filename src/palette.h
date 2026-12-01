// The command palette: one field to reach commands, files, symbols, lines and languages.
#pragma once
#include <QFrame>
#include <QIcon>
#include <functional>

#include "motion.h"

class QLabel;
class QLineEdit;
class QListView;

struct PaletteItem {
    QIcon icon;
    QString title, detail, keys;
    std::function<void()> act;
    int boost = 0;
};

class Palette : public QFrame {
    Q_OBJECT
public:
    using Source = std::function<QVector<PaletteItem>(const QString& query, QString* filter)>;
    explicit Palette(QWidget* window);
    // source gives what to choose from for a query; *filter is the part to match with
    void open(const QString& placeholder, const QString& initial, const Source& source);
    int shownCount() const;
    QString titleAt(int row) const;
    void refresh();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void accept();
    QLineEdit* field_;
    QListView* list_;
    QLabel *none_, *hint_;
    class PaletteModel* model_;
    Source source_;
    motion::Value way_;
    double from_ = 0, to_ = -1;
    friend class PaletteModel;
};
