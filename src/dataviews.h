// CSV as a table and JSON as a tree, next to their text. What is changed there is changed in the text, at its place.
#pragma once
#include <QAbstractTableModel>
#include <QWidget>

class QLabel;
class QLineEdit;
class QTableView;
class QTreeView;

class DataView : public QWidget {
    Q_OBJECT
public:
    using QWidget::QWidget;
    virtual void setText(const QString& text) = 0;
    virtual void focusSearch() {}

signals:
    void replace(int from, int length, const QString& with);
    void showPlace(int from, int length);  // in the text
};

// ---------------------------------------------------------------- CSV
namespace csv {
struct Cell {
    int from = 0, length = 0;  // as it is written, quotes too
    QString value;
};
struct Table {
    QVector<QVector<Cell>> rows;
    QChar separator = ',';
    int columns = 0;
    bool header = false, cut = false;  // cut: there are more rows than are shown
};
QChar separatorOf(const QString& text);
Table read(const QString& text, int most = 200000);
QString written(const QString& value, QChar separator);
bool number(const QString& s, double* v);  // with separators for thousands, currency and percent signs
}  // namespace csv

class CsvModel : public QAbstractTableModel {
    Q_OBJECT
public:
    using QAbstractTableModel::QAbstractTableModel;
    void set(const csv::Table& t);
    const csv::Table& table() const { return t_; }
    int rowCount(const QModelIndex& p = {}) const override;
    int columnCount(const QModelIndex& p = {}) const override;
    QVariant data(const QModelIndex& i, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& i) const override;
    bool setData(const QModelIndex& i, const QVariant& v, int role) override;
    void setHeader(bool on);
    int lineOf(int row) const { return row + (t_.header ? 1 : 0); }

signals:
    void replace(int from, int length, const QString& with);

private:
    csv::Table t_;
};

class CsvView : public DataView {
    Q_OBJECT
public:
    explicit CsvView(QWidget* parent = nullptr);
    void setText(const QString& text) override;
    void focusSearch() override;
    CsvModel* model() const { return model_; }
    QTableView* table() const { return table_; }
    QLineEdit* field() const { return field_; }
    QString summary() const;
    void addRow();
    void removeRows();

private:
    void updateSummary();
    CsvModel* model_;
    class CsvSort* sort_;
    QTableView* table_;
    QLineEdit* field_;
    QLabel* info_;
    QString text_;
    bool first_ = true;
};

// ---------------------------------------------------------------- JSON
namespace jsontree {
struct Node {
    enum Type { Object, Array, String, Number, Word } type = Object;
    QString key, value;         // value: of what isn't an object or array
    int from = 0, length = 0;   // in the text
    int keyFrom = -1, keyLength = 0;
    int parent = -1, row = 0;
    QVector<int> children;
};
QVector<Node> read(const QString& text, QString* err, int* at);  // the first one is the root; comments are fine
QString pathOf(const QVector<Node>& n, int i);
QString written(const QString& typed, Node::Type was);
}  // namespace jsontree

class JsonModel : public QAbstractItemModel {
    Q_OBJECT
public:
    using QAbstractItemModel::QAbstractItemModel;
    void set(const QVector<jsontree::Node>& n);
    const QVector<jsontree::Node>& nodes() const { return n_; }
    int at(const QModelIndex& i) const { return i.isValid() ? int(i.internalId()) : -1; }
    QModelIndex indexOf(int node, int column = 0) const;
    QModelIndex index(int row, int column, const QModelIndex& p) const override;
    QModelIndex parent(const QModelIndex& i) const override;
    int rowCount(const QModelIndex& p) const override;
    int columnCount(const QModelIndex&) const override { return 2; }
    QVariant data(const QModelIndex& i, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& i) const override;
    bool setData(const QModelIndex& i, const QVariant& v, int role) override;

signals:
    void replace(int from, int length, const QString& with);

private:
    QVector<jsontree::Node> n_;
};

class JsonView : public DataView {
    Q_OBJECT
public:
    explicit JsonView(QWidget* parent = nullptr);
    void setText(const QString& text) override;
    void focusSearch() override;
    JsonModel* model() const { return model_; }
    QTreeView* tree() const { return tree_; }
    QLineEdit* field() const { return field_; }
    bool find(bool back);

private:
    JsonModel* model_;
    QTreeView* tree_;
    QLineEdit* field_;
    QLabel* info_;
    QString text_;
    bool first_ = true;
};
