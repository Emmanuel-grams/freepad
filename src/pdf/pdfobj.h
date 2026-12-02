// The parts a PDF file is made of: reading them, however the file is put together, and writing them.
#pragma once
#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QString>
#include <QVector>
#include <memory>

namespace pdf {
class Obj;
using Array = QVector<Obj>;
using Dict = QMap<QByteArray, Obj>;

class Obj {
public:
    enum Type : quint8 { Null, Bool, Int, Real, String, Name, Arr, Dic, Stream, Ref };
    Type t = Null;
    qint64 i = 0;       // Bool, Int; the number of a Ref
    double d = 0;
    QByteArray s;       // String, Name; a stream's raw bytes
    std::shared_ptr<Array> a;
    std::shared_ptr<Dict> m;

    static Obj null() { return {}; }
    static Obj boolean(bool b);
    static Obj integer(qint64 v);
    static Obj real(double v);
    static Obj string(const QByteArray& v);
    static Obj text(const QString& v);   // as UTF-16 where it has to be
    static Obj name(const QByteArray& v);
    static Obj array(const Array& v = {});
    static Obj dict(const Dict& v = {});
    static Obj stream(const Dict& d, const QByteArray& raw);
    static Obj ref(int num);
    static Obj numbers(const QVector<double>& v);

    bool isNull() const { return t == Null; }
    bool isNum() const { return t == Int || t == Real; }
    bool isName(const char* n) const { return t == Name && s == n; }
    double num(double other = 0) const { return t == Int ? double(i) : t == Real ? d : other; }
    qint64 toInt(qint64 other = 0) const { return t == Int ? i : t == Real ? qint64(d) : other; }
    const Array& arr() const;
    const Dict& dic() const;             // of a stream too
    Obj get(const char* key) const;      // as it is there, perhaps a Ref
    bool hasDict() const { return (t == Dic || t == Stream) && m; }
    void set(const QByteArray& key, const Obj& v);
    void remove(const QByteArray& key);
    void append(const Obj& v);
    QString str() const;                 // a text string
};

// what stands in a piece of text; used for files and for what is on pages
class Lexer {
public:
    Lexer(const QByteArray& b, qint64 from = 0, qint64 to = -1) : b_(b), p_(from), end_(to < 0 || to > b.size() ? b.size() : to) {}
    // one thing; *word is set for what is none, like "obj" or an operator
    bool next(Obj* o, QByteArray* word, bool refs, int depth = 0);
    qint64 pos() const { return p_; }
    void seek(qint64 p) { p_ = p; }
    bool atEnd();
    void space();
    void skipInline();                   // behind ID, up to EI

private:
    const QByteArray& b_;
    qint64 p_, end_;
};

// a file's bytes: from the disk where they are, without reading them all
struct Bytes {
    ~Bytes();
    static std::shared_ptr<Bytes> of(const QByteArray& b);
    static std::shared_ptr<Bytes> file(const QString& path, bool removeAfter);
    QByteArray data;
    QString path;
private:
    QFile f_;
    uchar* map_ = nullptr;
    bool remove_ = false;
};

class File {
public:
    bool open(std::shared_ptr<Bytes> bytes, const QString& password = {});  // false: error()
    bool open(const QByteArray& data, const QString& password = {}) { return open(Bytes::of(data), password); }
    enum Error { Fine, NotPdf, Broken, NeedsPassword, Unknown, Unreadable };
    Error error() const { return error_; }
    const QByteArray& data() const { return data_; }
    const std::shared_ptr<Bytes>& bytes() const { return bytes_; }
    qint64 offset() const { return head_; }                 // what stands before it begins
    const Dict& trailer() const { return trailer_; }
    Obj load(int num) const;
    Obj resolve(const Obj& o) const;                        // what a Ref is about
    Obj get(const Obj& dict, const char* key) const { return resolve(dict.get(key)); }
    QByteArray decoded(const Obj& stream, bool* picture = nullptr) const;  // nothing left of its filters, except those of pictures
    int size() const { return size_; }                      // the next free number
    bool repaired() const { return repaired_; }
    bool encrypted() const { return encrypted_; }
    bool owner() const { return owner_; }
    int permissions() const { return encrypted_ && !owner_ ? perms_ : -1; }
    bool usesXrefStream() const { return xrefStream_; }
    qint64 startXref() const { return startXref_; }
    QByteArray id() const;
    bool oldNumbers() const { return oldNumbers_; }         // objects that have been written over and over, in an old way
    bool openMetadata() const { return encrypted_ && !encryptMeta_; }
    int encryption() const { return v_; }
    int revision() const { return r_; }
    QByteArray encryptBytes(const QByteArray& in, int num, bool stream) const;
    void encrypt(Obj* o, int num, int depth = 0) const;     // as it is written into this file
    void keepOnly(qint64 cacheBytes) const;                 // forgets what it has read, if it is more

private:
    struct At {
        int type = 0;      // 1 at an offset, 2 in an object stream
        qint64 where = 0;  // the offset, or the stream's number
        int index = 0;     // in it
        int gen = 0;
    };
    bool readXref(qint64 at, QSet<qint64>* seen);
    void rebuild();
    void gather();
    bool unlock(const QString& password);
    QByteArray decryptBytes(const QByteArray& in, int num, int gen, bool stream) const;
    void decrypt(Obj* o, int num, int gen, int depth = 0) const;
    Obj readAt(qint64 at, int num, int* gen) const;
    std::shared_ptr<Bytes> bytes_;
    QByteArray data_;
    qint64 head_ = 0;
    QHash<int, At> xref_;
    mutable qint64 cached_ = 0;
    mutable QHash<int, Obj> cache_;
    mutable QHash<int, std::shared_ptr<QPair<QByteArray, QVector<QPair<int, int>>>>> objStreams_;
    mutable QSet<int> loading_;
    Dict trailer_;
    Error error_ = Fine;
    int size_ = 1;
    bool repaired_ = false, oldNumbers_ = false, encrypted_ = false, owner_ = false, xrefStream_ = false;
    qint64 startXref_ = 0;
    QByteArray key_;
    int v_ = 0, r_ = 0, perms_ = -1;
    bool aes_ = false, aesStrings_ = false, identity_ = false, identityStrings_ = false, encryptMeta_ = true;
};

QByteArray unpacked(const QByteArray& in, qint64 most);
QByteArray deflated(const QByteArray& in);
QByteArray number(double v);
// how a file is protected with a password: what goes into it, and the key it is written with
struct Lock {
    Obj dict;
    QByteArray key;
    int v = 5;
    static Lock make(const QString& user, const QString& owner, int permissions);      // AES with 256 bits
    static Lock older(const QByteArray& password, const QByteArray& id);               // with 128, which Windows' own reader knows
    QByteArray seal(const QByteArray& in, int num) const;
};
void write(const Obj& o, QByteArray* out, const QHash<int, int>* renumber = nullptr);
QString textOf(const QByteArray& s);  // a text string, whatever it is written in
}  // namespace pdf
