// Reads text aloud, with Windows' own voices.
#pragma once
#include <QObject>
#include <QTimer>
#include <QVector>

struct ISpVoice;

class Speech : public QObject {
    Q_OBJECT
public:
    explicit Speech(QObject* parent = nullptr);
    ~Speech() override;
    struct Voice {
        QString id, name;
    };
    bool available();
    QVector<Voice> voices();
    void speak(const QString& text);
    void pause();
    void resume();
    void stop();
    bool speaking() const { return on_; }
    bool paused() const { return paused_; }

signals:
    void word(int from, int length);  // where in the text it is
    void stateChanged();

private:
    void poll();
    void setUp();
    ISpVoice* v_ = nullptr;
    bool tried_ = false, on_ = false, paused_ = false;
    QTimer timer_;
    int lastFrom_ = -1;
};
