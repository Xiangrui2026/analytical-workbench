#pragma once
#include "ui.h"

#include <QElapsedTimer>
#include <QTimer>

class StageTrack;

// A fixed strip outside the scrolling page. Only real workflow transitions
// advance the stage. The moving highlight indicates activity, never an ETA.
class ActivityStrip final : public QFrame {
public:
    explicit ActivityStrip(ui::Fn settings);
    void start(QString title, QString detail, int step = 0, int count = 0);
    void updateDetail(const QString& text) { caption->setText(text); }
    void finish();
    void notice(QString title, QString reason, QString advice = {}, bool settings = false);
    void clearNotice();
    bool active() const {
        return pulse.isActive();
    }

private:
    QLabel *headline, *caption, *timerText, *counter;
    QPushButton *settingsButton, *detailsButton, *dismiss;
    StageTrack* track;
    QElapsedTimer clock;
    QTimer pulse;
    QString fullText;
    void tick();
    void mode(bool warning);
};
