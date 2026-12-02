// One tab: a text document, a whiteboard, a PDF or the start page.
#pragma once
#include <QDateTime>
#include <QJsonObject>
#include <QPointer>
#include "crypto.h"
#include <QWidget>

class QToolButton;

class Page : public QWidget {
    Q_OBJECT
public:
    enum Kind { Text, Board, Start, Compare, Pdf };

    explicit Page(QWidget* parent = nullptr);

    virtual Kind kind() const = 0;
    virtual QIcon icon() const = 0;
    virtual bool isModified() const { return false; }
    virtual bool isBlank() const { return false; }  // untouched and unnamed: may be replaced by an opened file
    virtual bool load(const QString&, QString*) { return false; }
    virtual bool save(const QString&, QString*) { return false; }
    virtual QString saveFilter() const { return {}; }
    virtual QString defaultSuffix() const { return {}; }

    // session: what it takes to bring this tab back, unsaved contents included
    virtual QJsonObject state(const QString&) const { return {}; }
    virtual void restore(const QJsonObject&, const QString&) {}

    virtual QSize contentSize() const { return {480, 360}; }  // for "fit to contents"
    virtual void undo() {}
    virtual void redo() {}
    virtual void cut() {}
    virtual void copy() {}
    virtual void paste() {}
    virtual void remove() {}
    virtual void selectAll() {}
    virtual void zoomIn() {}
    virtual void zoomOut() {}
    virtual void zoomReset() {}
    virtual void print() {}
    virtual void setCompact(bool) {}
    virtual QList<QWidget*> statusWidgets() { return {}; }  // shown on the right of the status bar

    QString title() const;
    QString path() const { return path_; }
    void setPath(const QString& p);
    QString uid() const { return uid_; }
    void setUid(const QString& u) { uid_ = u; }
    void setUntitledName(const QString& n) { untitled_ = n; }
    QString untitledName() const { return untitled_; }
    // protected with a password
    bool isProtected() const { return key_.isValid() || isLocked(); }
    bool isLocked() const { return !sealed_.isEmpty(); }
    void protect(const crypto::Key& k);
    void unprotect();
    void lock();                       // the contents leave the memory
    bool unlock(const QString& password);
    bool openSealed(QByteArray* data) const { const QByteArray d = *data; return key_.isValid() && crypto::openWith(d, key_, data); }
    Page* twinOf() const { return twin_; }  // another view of the same document
    bool changedOnDisk() const;  // since it was last read or written
    void stampDisk();
    bool pinned = false;         // its tab: small, first, and there again the next time
    int revision = 0;            // grows with every edit; the session saver compares it
    int savedRevision = -1;

signals:
    void titleChanged();
    void statusChanged();
    void message(const QString& text);
    void locking();
    void lockChanged();

protected:
    static QToolButton* statusButton(const QString& tip);
    QString path_, untitled_, uid_;
    QDateTime diskTime_;
    QPointer<Page> twin_;
    // for protecting them
    virtual QByteArray contents() { return {}; }
    virtual bool setContents(const QByteArray&) { return false; }
    virtual void emptyOut() {}
    virtual void setDirty(bool) {}
    void setSealed(const QByteArray& data, bool modified);
    crypto::Key key_;
    QByteArray sealed_;
    bool sealedModified_ = false;
    class LockScreen* lockScreen_ = nullptr;
    void resizeEvent(QResizeEvent* e) override;
};
