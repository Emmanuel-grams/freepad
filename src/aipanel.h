// The assistant's side panel, and its suggestions while typing.
#pragma once
#include <QNetworkReply>
#include <QPointer>
#include <QTextBrowser>
#include <QTimer>
#include <QWidget>

#include "ai.h"

class Editor;
class EmptyState;
class QPlainTextEdit;
class QStackedWidget;
class QToolButton;
class TextPage;

class AiPanel : public QWidget {
    Q_OBJECT
public:
    explicit AiPanel(QWidget* parent = nullptr);
    AiChat* chat() const { return chat_; }
    void ask(const QString& text, const QString& context = {}, const QString& contextName = {});
    void refresh();
    std::function<bool(QString* name, QString* language, QString* text, QString* selection)> document;  // false: there is none, or it is protected
    QPlainTextEdit* field() const { return field_; }
    QString shownText() const { return view_->toPlainText(); }
    static QStringList codeIn(const QString& markdown);

signals:
    void insertWanted(const QString& code);
    void settingsWanted();
    void said(const QString& text);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Turn {
        bool mine = false;
        QString text, about, note;
        bool bad = false;
    };
    void send();
    void render();
    QChar mode() const;
    AiChat* chat_;
    QVector<Turn> turns_;
    QTextBrowser* view_;
    QPlainTextEdit* field_;
    QToolButton *sendBtn_, *withFile_, *withSel_;
    QStackedWidget* stack_;
    EmptyState* empty_;
    QTimer timer_;
    QStringList code_;  // the blocks shown, for their links
};

// Grey text after the cursor: Tab takes it.
class GhostWriter : public QObject {
    Q_OBJECT
public:
    explicit GhostWriter(TextPage* page);

private:
    void ask();
    TextPage* page_;
    QPointer<Editor> ed_;
    QPointer<QNetworkReply> reply_;
    QTimer timer_;
};
