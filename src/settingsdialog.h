#pragma once
#include <QDialog>
#include <QHash>
#include <QPointer>
#include <functional>

#include "settingssearch.h"

class KeyField;
namespace motion {
class SlideMark;
}
class MainWindow;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QScrollArea;
class QTimer;
class QStackedWidget;
class QVBoxLayout;
class SearchField;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(MainWindow* w, const QString& page = {});
    void showPage(const QString& name);
    void find(const QString& text);  // what fits takes the place of the pages
    bool searching() const { return searching_; }
    QStringList found() const;       // the titles, best first

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void showEvent(QShowEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    bool focusNextPrevChild(bool next) override;

private:
    struct Setting {  // something that can be found
        QWidget* row;
        QVBoxLayout* home;
        int page;
        QString title, text, group, also;  // in English, where there is English
        QLabel *titleLabel, *textLabel;
        QWidget *head = nullptr, *after = nullptr;  // go along with it
        KeyField* keys = nullptr;
        QString fixedKeys = {};
        bool command = false;  // a keyboard shortcut
        settingssearch::Words words = {};
        QString titleShown = {}, textShown = {};
        int score = 0;
    };
    struct Taken {
        QWidget* row;
        QVBoxLayout* home;
        int at;
        bool hidden, show;
    };
    Setting& add(QWidget* row, QVBoxLayout* home, const QString& title, const QString& text, QLabel* titleLabel, QLabel* textLabel);
    QWidget* makeRow(const QString& title, const QString& text, QWidget* control, QLabel** titleLabel, QLabel** textLabel);
    void build(int page);
    void index();
    void endSearch(bool back);
    void giveBack();
    void take(QWidget* row, QVBoxLayout* home, QVBoxLayout* to, bool show);
    void mark();
    void fill(const QStringList& query);
    void go(QWidget* row, int page);
    void openLanguage(const QString& name);
    QList<QWidget*> reachable() const;
    QVBoxLayout* addPage(const QString& name, const QString& icon, const QString& title, const QString& text);
    QVBoxLayout* card(QVBoxLayout* page, const QString& title = {});
    void row(QVBoxLayout* card, const QString& title, const QString& text, QWidget* control);
    class ToggleSwitch* toggle(QVBoxLayout* card, const QString& title, const QString& text, bool on, const std::function<void(bool)>& f);
    void appearance();
    void notes();
    void code();
    void boards();
    void window();
    void languages();
    void keyboard();
    void about();
    void accessibility();
    void assistant();
    void restartRow(QVBoxLayout* card, QWidget** row);
    void formulaRow(QVBoxLayout* c);
    void hotkeyRow(QVBoxLayout* card, const QString& id);
    void showLanguage(const QString& name);

    MainWindow* w_;
    QListWidget* nav_;
    QStackedWidget* stack_;
    struct PageInfo {
        QString name, icon;
        void (SettingsDialog::*build)();
        bool built = false;
    };
    QVector<PageInfo> pages_;
    int building_ = 0;
    QLabel *langTitle_, *runState_, *lspState_, *runHint_, *lspHint_;
    QLineEdit *runEdit_, *lspEdit_;
    QWidget* langBox_;
    QString lang_;
    QListWidget* langList_ = nullptr;
    ToggleSwitch* lessMotion_ = nullptr;
    class Segmented* animations_ = nullptr;
    motion::SlideMark* mark_ = nullptr;
    void placeMark();

    // ---- searching
    SearchField* field_;
    SearchField* keyFilter_ = nullptr;
    QScrollArea* results_;
    QWidget* holder_;            // what is only seen among the results
    QHash<QVBoxLayout*, QString> cardTitles_;
    QHash<QVBoxLayout*, QWidget*> heads_;
    QVector<Setting> settings_;
    QVector<int> shown_;
    QVector<Taken> taken_;
    QList<QPointer<QWidget>> blocks_;  // the results from top to bottom
    QStringList query_, languages_;
    QTimer* say_;
    QString said_;
    bool searching_ = false;
    int before_ = 0;
};
