// Covers a protected page until its password is given.
#pragma once
#include <QWidget>

class Page;
class QLabel;
class QLineEdit;

class LockScreen : public QWidget {
    Q_OBJECT
public:
    explicit LockScreen(Page* page);
    void ask();

private:
    void attempt();
    Page* page_;
    QLineEdit* field_;
    QLabel* note_;
    int tries_ = 0;
};
