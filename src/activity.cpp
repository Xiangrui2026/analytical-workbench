#include "activity.h"

#include <QPainter>
#include <QProgressBar>
#include <QStyle>
#include <cmath>

using namespace ui;

class StageTrack final : public QProgressBar {
public:
    StageTrack() {
        setObjectName("stageTrack");
        setTextVisible(false);
        setFixedHeight(10);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void advance(qint64 elapsed) {
        phase = (1 - std::cos(elapsed * 0.0035)) / 2;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter paint(this);
        paint.setRenderHint(QPainter::Antialiasing);
        paint.setPen(Qt::NoPen);
        const int steps = qMax(1, maximum());
        const auto gap = steps > 20 ? 2.0 : 5.0;
        const auto span = (width() + gap) / double(steps);
        for (int i = 0; i < steps; ++i) {
            QRectF slot(span * i, 1, span - gap, 8);
            paint.setBrush(i < value()    ? QColor("#078276")
                           : i == value() ? QColor("#a3ddd5")
                                          : QColor("#dde9ed"));
            paint.drawRoundedRect(slot, 3, 3);
            if (i == value()) {
                auto w = qMin(140., slot.width() * 0.42);
                paint.setBrush(QColor("#0ba591"));
                paint.drawRoundedRect(QRectF(slot.x() + (slot.width() - w) * phase, 1, w, 8), 3, 3);
            }
        }
    }

private:
    double phase = 0;
};

ActivityStrip::ActivityStrip(Fn settings) {
    auto stack = column(this, 0, 6);
    stack->setContentsMargins(26, 12, 26, 12);
    auto top = new QHBoxLayout;
    top->setSpacing(10);
    counter = label("", "good", false);
    headline = label("", "activityTitle");
    timerText = label("", "activityClock", false);
    top->addWidget(counter);
    top->addWidget(headline, 1);
    top->addWidget(timerText);
    detailsButton = button("查看详情", [this] { dialogText(this, "问题详情与处理建议", fullText); });
    settingsButton = button("模型设置", settings, "secondary", "ai");
    dismiss = button("收起", [this] { clearNotice(); }, "ghost");
    for (auto button : {settingsButton, detailsButton, dismiss})
        top->addWidget(button);
    stack->addLayout(top);
    caption = label("", "activityDetail");
    caption->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    stack->addWidget(caption);
    track = new StageTrack;
    stack->addWidget(track);
    pulse.setInterval(50);
    connect(&pulse, &QTimer::timeout, this, [this] { tick(); });
    hide();
}

void ActivityStrip::tick() {
    const auto ms = clock.elapsed();
    const auto text =
        QString("已用  %1:%2").arg(ms / 60000, 2, 10, QChar('0')).arg(ms / 1000 % 60, 2, 10, QChar('0'));
    if (text != timerText->text())
        timerText->setText(text);
    track->advance(ms);
}

void ActivityStrip::mode(bool warning) {
    setObjectName(warning ? "taskNotice" : "taskActivity");
    style()->unpolish(this);
    style()->polish(this);
    for (auto child : findChildren<QWidget*>()) {
        child->style()->unpolish(child);
        child->style()->polish(child);
    }
    detailsButton->setVisible(warning);
    dismiss->setVisible(warning);
    counter->setVisible(!warning);
    timerText->setVisible(!warning);
    track->setVisible(!warning);
}

void ActivityStrip::start(QString title, QString detail, int step, int count) {
    if (!clock.isValid())
        clock.start();
    mode(false);
    settingsButton->hide();
    fullText.clear();
    caption->setToolTip({});
    headline->setText(title);
    caption->setText(detail);
    bool staged = step > 0 && step <= count;
    counter->setText(staged ? QString("步骤  %1 / %2").arg(step).arg(count) : "进行中");
    track->setRange(0, staged ? count : 1);
    track->setValue(staged ? step - 1 : 0);
    track->setAccessibleName(counter->text() + "  " + title);
    tick();
    pulse.start();
    show();
}

void ActivityStrip::finish() {
    if (!active())
        return;
    pulse.stop();
    hide();
    // Consecutive callbacks in the same event keep the total elapsed time.
    QTimer::singleShot(0, this, [this] {
        if (!active())
            clock.invalidate();
    });
}

void ActivityStrip::notice(QString title, QString reason, QString advice, bool settings) {
    if (active())
        return;
    mode(true);
    settingsButton->setVisible(settings);
    headline->setText(title);
    fullText = QStringList{title, reason, advice}.join("\n\n").trimmed();
    auto summary = reason.simplified();
    if (summary.size() > 68)
        summary = summary.left(67) + "…";
    caption->setText(summary + (advice.isEmpty() ? QString{} : "\n" + advice));
    caption->setToolTip(fullText.toHtmlEscaped());
    show();
}

void ActivityStrip::clearNotice() {
    if (!active())
        hide();
}
