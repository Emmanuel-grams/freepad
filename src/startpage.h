// What you see when there is nothing open: start something, or go on with something.
#pragma once
#include "page.h"

class QVBoxLayout;

class WelcomePage : public Page {
    Q_OBJECT
public:
    explicit WelcomePage(QWidget* parent = nullptr);
    Kind kind() const override { return Start; }
    QIcon icon() const override;
    bool isBlank() const override { return true; }
    void setRecent(const QStringList& files, const QStringList& folders);
    QList<QWidget*> parts() const;  // from top to bottom

signals:
    void newNote();
    void newCode();
    void newBoard();
    void openFile();
    void openFolder();
    void openRecent(const QString& path);
    void settings();

protected:
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    QWidget *cards_, *recentBox_, *tips_, *column_, *head_, *quick_;
    bool entered_ = false;
    QVBoxLayout* recent_;
};
