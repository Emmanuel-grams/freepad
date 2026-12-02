// What is written on the pages of a PDF, and where: for choosing, copying and finding it.
#pragma once
#include <QColor>
#include <QPolygonF>
#include <QThread>
#include <QWaitCondition>
#include <QMutex>
#include <QObject>
#include <atomic>
#include "pdfdoc.h"

namespace pdf {
struct PageText {
    struct Line {
        int from = 0, to = 0;  // of its letters
        QRectF box;
        int turn = 0;          // 0: from left to right, 90: downwards, ...; as the page lies
        double size = 0;
        QString font;
        QColor color;
    };
    QString text;              // lines end with \n
    QVector<QRectF> boxes;     // of each letter
    QVector<Line> lines;
    QVector<QRectF> pictures;
    bool read = false;         // it was read from a picture

    int at(QPointF p, bool* inside = nullptr) const;  // the letter that is meant
    int lineOf(int i) const;
    void word(int i, int* from, int* to) const;
    QVector<QPolygonF> quads(int from, int to) const; // a piece of each line
    QVector<QPair<int, int>> find(const QString& what, bool cased, bool words) const;
    void setWords(const QVector<Word>& words);        // in their order
};

PageText textOfPage(const File& f, const Sheet& sh, const std::atomic<bool>* stop = nullptr);
QHash<int, QSizeF> pictureSizes(const File& f, const QVector<Sheet>& sheets);  // how big each picture is shown at most
QString glyphText(const QByteArray& name);

// reads them beside the window
class TextReader : public QObject {
    Q_OBJECT
public:
    explicit TextReader(QObject* parent = nullptr);
    ~TextReader() override;
    void setSources(const QVector<std::shared_ptr<Doc::Source>>& s);
    void want(int src, int sheet, bool first);
    void forget();  // what is still waited for
signals:
    void ready(int src, int sheet, std::shared_ptr<pdf::PageText> text);

private:
    void run();
    struct Src {
        std::shared_ptr<Bytes> bytes;
        QString password;
        QVector<Sheet> sheets;
    };
    class Worker;
    QThread* thread_ = nullptr;
    QMutex m_;
    QWaitCondition more_;
    QVector<QPair<int, int>> todo_;
    QVector<Src> sources_;
    std::atomic<bool> stop_{false};
};
}  // namespace pdf
