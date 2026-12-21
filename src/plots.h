#pragma once
#include "chem.h"

#include <QImage>
#include <QWidget>
#include <functional>
#include <optional>

class Plot : public QWidget {
public:
    using QWidget::QWidget;
    std::vector<chem::Point> points;
    std::optional<chem::Line> line;
    QString xLabel, yLabel;
    void paintEvent(QPaintEvent*) override;
};

struct Region {
    QRect area;
    chem::RGB color;
    double clipped;
    double concentration; // 0 blank, positive standard, negative unknown
};
Region readRegion(const QImage&, QRect, double concentration);

class Photo : public QWidget {
public:
    using QWidget::QWidget;
    QImage image;
    std::vector<Region> regions;
    std::function<void(QRect)> selected;

private:
    QRect frame;
    QPoint start, end;
    bool drawing = false;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
};
