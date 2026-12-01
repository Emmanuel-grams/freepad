#include "page.h"

#include "lockscreen.h"

#include <QFileInfo>
#include <QToolButton>
#include <QUuid>

Page::Page(QWidget* parent) : QWidget(parent) { uid_ = QUuid::createUuid().toString(QUuid::Id128).left(12); }

QString Page::title() const { return path_.isEmpty() ? untitled_ : QFileInfo(path_).fileName(); }

void Page::setPath(const QString& p) {
    path_ = p;
    stampDisk();
    emit titleChanged();
}

void Page::stampDisk() { diskTime_ = path_.isEmpty() ? QDateTime() : QFileInfo(path_).lastModified(); }

bool Page::changedOnDisk() const {
    if (path_.isEmpty() || !diskTime_.isValid()) return false;
    const QFileInfo fi(path_);
    return fi.exists() && fi.lastModified() != diskTime_;
}

QToolButton* Page::statusButton(const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName("statusButton");
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    b->setPopupMode(QToolButton::InstantPopup);
    return b;
}

void Page::protect(const crypto::Key& k) {
    key_ = k;
    ++revision;
    setDirty(true);
    emit titleChanged();
    emit lockChanged();
}

void Page::unprotect() {
    if (isLocked()) return;
    key_.wipe();
    ++revision;
    setDirty(true);
    emit titleChanged();
    emit lockChanged();
}

void Page::setSealed(const QByteArray& data, bool modified) {
    sealed_ = data;
    sealedModified_ = modified;
    key_.wipe();
    emptyOut();
    if (!lockScreen_) lockScreen_ = new LockScreen(this);
    lockScreen_->ask();
    emit titleChanged();
    emit lockChanged();
}

void Page::lock() {
    if (!key_.isValid() || isLocked()) return;
    emit locking();  // other views of it close
    const bool modified = isModified();
    const QByteArray data = crypto::seal(contents(), key_, kind() == Board ? "board" : "text");
    if (data.isEmpty()) return;
    setSealed(data, modified);
}

bool Page::unlock(const QString& password) {
    QByteArray plain;
    crypto::Key k;
    if (!crypto::open(sealed_, password, &plain, &k, nullptr)) return false;
    const QByteArray was = sealed_;
    const bool modified = sealedModified_;
    sealed_.clear();
    if (!setContents(plain)) {
        sealed_ = was;
        return false;
    }
    key_ = k;
    setDirty(modified);
    if (lockScreen_) lockScreen_->hide();
    setFocus();
    emit titleChanged();
    emit lockChanged();
    return true;
}

void Page::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    if (lockScreen_ && lockScreen_->isVisible()) lockScreen_->setGeometry(rect());
}
