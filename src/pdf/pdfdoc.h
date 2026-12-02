// A PDF that is being worked on: its pages, what is put onto them, its form, and how all of that is written.
// The file it came from stays as it is in memory; what is changed is a State beside it, and saving puts the two together.
#pragma once
#include <QHash>
#include <QSet>
#include <QSizeF>
#include "pdfmark.h"
#include "pdfobj.h"

class QIODevice;

namespace pdf {
struct Sheet {          // a page of a file
    int num = 0;        // of its object
    QRectF box;         // what is seen of it, in the file's own measure: y upwards
    int rotate = 0;
    QPointF in(double x, double y) const { return {x - box.left(), box.bottom() - y}; }  // to the page's measure
    QPointF out(QPointF p) const { return {p.x() + box.left(), box.bottom() - p.y()}; }
    QRectF in(const QRectF& r) const { return QRectF(in(r.left(), r.bottom()), in(r.right(), r.top())).normalized(); }
    QRectF out(const QRectF& r) const { return QRectF(out(r.topLeft()), out(r.bottomRight())).normalized(); }
};

struct Place {          // where a link or a heading goes
    int page = -1;      // of the file
    double y = -1;      // in the page's measure
    QString url;
    QByteArray named;   // NextPage, ...
    bool is() const { return page >= 0 || !url.isEmpty() || !named.isEmpty(); }
};
struct Heading {
    QString title;
    Place to;
    int depth = 0;
    quint64 target = 0;  // the page it goes to, as it is worked on
};
struct PageLink {
    QRectF box;
    Place to;
};
struct Word {
    QString text;
    QRectF box;
    int turn = 0;        // how the page was turned when it was read
};

struct Field {
    enum Kind { Text, Check, Radio, Combo, List, Button, Sign };
    struct Widget {
        int num = 0, page = 0;  // of the file
        QRectF box;
        QByteArray on;          // what it is called when it is chosen
        QColor back, border;
        char sign = '4';        // how it is ticked
        int rotate = 0;
        bool hidden = false;
    };
    int num = 0;
    Kind kind = Text;
    QString name, label, value;
    QStringList options, exports;
    bool readOnly = false, required = false, multi = false, password = false, comb = false, editable = false, several = false, noOff = false;
    int maxLen = 0, align = 0;
    double size = 0;
    QColor color = Qt::black;
    QVector<Widget> widgets;
};

struct Reply {
    QString author, text;
    QDateTime made;
};
struct Other {           // put there by another program, and not touched yet
    int key = 0;
    Mark mark;           // as far as it can be told
    bool editable = false;
    QByteArray type;
    QVector<Reply> replies;
};

struct PageState {
    quint64 id = 0;
    int src = 0;         // which file it is from; -1: none
    int sheet = 0;       // its page there
    int rotate = 0;      // as it is shown
    QRectF crop;         // what is seen of it; null: all
    QSizeF size;         // unturned
    QByteArray image;    // of an empty one: a picture all over it
    QVector<Mark> marks;
    QVector<Word> words; // read from its picture
    QRectF seen() const { return crop.isNull() ? QRectF({0, 0}, size) : crop; }
    QSizeF shown() const { return rotate % 180 ? seen().size().transposed() : seen().size(); }
    bool sameBase(const PageState& o) const { return src == o.src && sheet == o.sheet && size == o.size && image.size() == o.image.size(); }
};

struct State {
    QVector<PageState> pages;
    QHash<int, QString> fields;         // what was changed in the form
    QMap<QByteArray, QString> info;     // Title, Author, ...
    bool infoChanged = false, noInfo = false;
    QVector<Heading> outline;
    bool outlineChanged = false;
    enum Protect { Keep, Open, Locked } protect = Keep;
    QString userPassword, ownerPassword;
    int permissions = -4;
    int indexOf(quint64 id) const;
};

struct Options {
    bool whole = false;      // written anew, not only added to
    bool flatten = false;    // what is put on becomes part of the pages
    bool noMarks = false;    // without them
    int picturesTo = 0;      // dots an inch that pictures are made smaller to
    QSet<quint64> pages;     // only these; none: all
    QByteArray older;        // protected with that, in an older way
};

class Doc {
public:
    struct Source {
        std::shared_ptr<Bytes> bytes;
        File file;
        QString password;
        QVector<Sheet> sheets;
        QHash<int, int> pageOf;              // from its object to its number
        std::shared_ptr<Bytes> shown;        // without what is painted by us; none: as it is
        QSet<int> shownWithout;
        QString shownPassword;
        QSet<int> managed;                   // annotations that are ours by now
        QHash<int, quint64> kept;            // and those that only stay or go
    };
    // a copy of the file is made: the original stays free
    static std::shared_ptr<Doc> open(const QString& file, const QString& password, File::Error* err);
    static std::shared_ptr<Doc> openBytes(std::shared_ptr<Bytes> b, const QString& password, File::Error* err);
    static std::shared_ptr<Doc> empty(QSizeF size);
    int addSource(const QString& file, const QString& password, File::Error* err);  // pages of it can be put in; -1: can't
    int addSource(std::shared_ptr<Bytes> b, const QString& password, File::Error* err);

    QVector<std::shared_ptr<Source>> sources;
    State first;                                  // as it was opened
    QVector<Field> fields;
    bool xfa = false, isSigned = false, scripts = false;
    const File& file() const { return sources[0]->file; }
    bool may(int bit) const { return (file().permissions() >> (bit - 1)) & 1; }  // 3 print, 4 change, 5 copy, 6 comment, 9 fill in, 11 pages
    PageState pageFrom(int src, int sheet) const;

    QVector<PageLink> links(int src, int sheet) const;
    QVector<Other> others(int src, int sheet) const;        // annotations that aren't ours yet
    Mark adopt(int src, const Other& o);                    // now it is, as a mark
    bool isAdopted(quint64 mark) const { return origin_.contains(mark); }
    QString shownFile(int src, const State& s);             // what to show the pages from
    Field* field(int num);
    struct Attachment {
        QString name;
        Obj stream;
    };
    QVector<Attachment> attachments() const;                // files that are in it

    bool write(const State& s, QIODevice* out, const Options& o, QString* err) const;
    QByteArray update(const State& s) const;                // what would be added to the file
    bool needsWhole(const State& s) const;
    static QByteArray pngOrJpeg(const QImage& i);           // as small as it looks well
    static QString tempFile();
    static void cleanTemp();

private:
    friend class Writer;
    bool read(const QString& password, File::Error* err);
    void readPages(Source* s) const;
    void readForm();
    void readOutline();
    Place placeOf(const File& f, const QHash<int, int>& pageOf, const QVector<Sheet>& sheets, const Obj& dest, int depth = 0) const;
    QSet<int> hidden(int src, const State& s) const;        // what isn't to be seen on its pages
    Place targetOf(const File& f, const QHash<int, int>& pageOf, const QVector<Sheet>& sheets, const Obj& dict) const;
    bool readMark(const File& f, const Sheet& sh, const Obj& a, Mark* m, bool* own) const;
    QHash<quint64, QPair<int, int>> origin_;  // of marks that were in the file: source and object
};

QDateTime dateOf(const QString& s);
QByteArray dateNow();
QByteArray dateText(const QDateTime& d);
QString fieldShown(const Field& f, const QString& value);
QVector<Piece> fieldLook(const Field& f, const Field::Widget& w, const QString& value, bool cover);
}  // namespace pdf
