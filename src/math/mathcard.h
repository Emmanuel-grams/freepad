// A problem and all there is to say about it: the answer, other ways to write it, a graph, the steps.
#pragma once
#include <QColor>
#include <QImage>
#include <QPair>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

#include "../popups.h"
#include "engine.h"
#include "reader.h"

class MathView;
class PlotView;
class QLineEdit;
class QMenu;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

class MathCard : public Popup {
    Q_OBJECT
public:
    struct Ask {
        QString problem;
        cas::Options options;
        std::function<cas::Names()> names;  // asked for beside the window's thread
        cas::Answer answer;                 // if it is known already
        QString shown;                      // the same with its currency
        QString insertText;                 // what the button says
        std::function<void(const cas::Answer& a, const QString& problem, bool changed)> insert;
        QString latex;                      // as it was read
        QImage seen;                        // what it is read from
        std::function<reader::Reading(const reader::Cancelled&)> readIt;  // first, beside the window's thread
        QVector<QPair<QString, std::function<void(const cas::Answer& a, const QString& problem)>>> more;
        QColor ink;                         // what is put there is written in it
        std::function<void(const QImage& picture, const QString& what)> place;  // onto a whiteboard
    };
    explicit MathCard(QWidget* parent);
    ~MathCard() override;
    void open(const Ask& ask, const QRect& anchor);  // on the screen
    const cas::Answer& answer() const { return answer_; }
    bool working() const { return running_; }
    const reader::Reading& reading() const { return reading_; }
    QLineEdit* field() const { return field_; }
    PlotView* plot() const { return plot_; }
    void showSteps(bool on);
    bool stepsShown() const { return stepsOn_; }
    QString copyText() const;
    QString copySteps() const;
    static QImage picture(const cas::T& math, double px, const QColor& c, double scale, bool decimalComma);
    static QString errorText(const QString& e);  // in the chosen language
    static QString oneLine(const QString& problem);
    static void remember(bool stepsShown);

signals:
    void answered();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void work();
    void readFirst();
    void setAnswer(const cas::Answer& a);
    void place();
    void copy(const QString& s);
    void fillMore(QMenu* m);
    cas::T mainMath() const;
    Ask ask_;
    cas::Answer answer_;
    reader::Reading reading_;
    std::shared_ptr<std::atomic<bool>> gone_;
    QRect anchor_;
    bool above_ = false, changed_ = false, running_ = false, stepsOn_ = false, shownOnce_ = false;
    int generation_ = 0;
    QTimer wait_;
    QLineEdit* field_;
    QLabel *kind_, *seen_;
    QScrollArea* scroll_;
    QWidget *body_ = nullptr, *steps_ = nullptr;
    QToolButton *stepsBtn_ = nullptr, *more_;
    PlotView* plot_ = nullptr;
    QPushButton *insert_, *copy_;
};
