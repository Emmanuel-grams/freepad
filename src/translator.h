// Puts the chosen language's words on controls as they appear: labels, buttons, menus, tooltips, lists to choose from.
#pragma once
#include <QObject>

class Translator : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    static void install();  // does nothing while the app speaks English

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
};
