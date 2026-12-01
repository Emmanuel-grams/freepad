// Asks for a new password, twice.
#pragma once
#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

class PasswordDialog : public QDialog {
    Q_OBJECT
public:
    explicit PasswordDialog(QWidget* parent);
    QString password() const;

private:
    void refresh();
    QLineEdit *a_, *b_;
    QLabel* note_;
    QPushButton* ok_;
};
