#include "plots.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <stdexcept>

void Plot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Qt::white);
    p.setPen(QColor("#536975"));
    if (points.empty()) {
        p.drawText(rect(), Qt::AlignCenter, "请先完成校准");
        return;
    }
    double left = points[0].x, right = left, top = points[0].y, bottom = top;
    for (auto a : points) {
        left = std::min(left, a.x);
        right = std::max(right, a.x);
        bottom = std::min(bottom, a.y);
        top = std::max(top, a.y);
    }
    if (line) {
        for (double y : {line->evaluate(left), line->evaluate(right)}) {
            bottom = std::min(bottom, y);
            top = std::max(top, y);
        }
    }
    if (top - bottom < 1e-12)
        top = bottom + 1;
    if (right - left < 1e-12)
        right = left + 1;
    const QRectF panel(76, 38, width() - 110, height() - 96);
    auto map = [&](double x, double y) {
        return QPointF(panel.left() + panel.width() * (x - left) / (right - left),
                       panel.bottom() - panel.height() * (y - bottom) / (top - bottom));
    };
    p.drawText(QRect(10, 3, width() - 20, 26), Qt::AlignLeft | Qt::AlignVCenter, yLabel);
    p.drawText(QRect(0, height() - 28, width() - 26, 24), Qt::AlignRight | Qt::AlignVCenter, xLabel);
    for (int i = 0; i <= 4; i++) {
        const double y = bottom + i * (top - bottom) / 4, x = left + i * (right - left) / 4;
        const auto pos = map(x, y);
        p.setPen(QColor("#dce7e7"));
        p.drawLine(map(left, y), map(right, y));
        p.setPen(QColor("#536975"));
        p.drawText(QRectF(0, pos.y() - 11, 66, 22), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(y, 'g', 4));
        p.drawText(QRectF(pos.x() - 32, panel.bottom() + 5, 64, 20), Qt::AlignCenter,
                   QString::number(x, 'g', 4));
    }
    p.setPen(QPen(QColor("#008371"), 2.5));
    if (line) {
        p.drawLine(map(left, line->evaluate(left)), map(right, line->evaluate(right)));
        p.setBrush(QColor("#113d51"));
        p.setPen(QPen(Qt::white, 1.5));
        for (auto a : points)
            p.drawEllipse(map(a.x, a.y), 5, 5);
    } else {
        QPainterPath path(map(left, points.front().y));
        for (auto a : points)
            path.lineTo(map(a.x, a.y));
        p.drawPath(path);
    }
}

Region readRegion(const QImage& image, QRect area, double concentration) {
    if (!image.rect().contains(area) || area.width() < 3 || area.height() < 3)
        throw std::invalid_argument("请在照片内框选至少 3 × 3 像素。");
    chem::RGB sum{};
    double n = 0, clipped = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x) {
            const auto c = image.pixelColor(x, y);
            if (c.alpha() != 255)
                continue;
            sum[0] += c.red();
            sum[1] += c.green();
            sum[2] += c.blue();
            ++n;
            if (std::max({c.red(), c.green(), c.blue()}) == 255 ||
                std::min({c.red(), c.green(), c.blue()}) == 0)
                ++clipped;
        }
    if (!n)
        throw std::invalid_argument("区域内没有不透明像素。");
    for (auto& value : sum)
        value /= n;
    return {area, sum, clipped / n, concentration};
}

void Photo::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#ebf1f1"));
    if (image.isNull())
        return;
    frame = QRect(QPoint(), image.size().scaled(size(), Qt::KeepAspectRatio));
    frame.moveCenter(rect().center());
    p.drawImage(frame, image);
    const double sx = double(frame.width()) / image.width(), sy = double(frame.height()) / image.height();
    int i = 0;
    for (const auto& r : regions) {
        const QRectF b(frame.x() + r.area.x() * sx, frame.y() + r.area.y() * sy, r.area.width() * sx,
                       r.area.height() * sy);
        const QColor color(r.concentration < 0 ? "#9b4710" : "#005e58");
        p.setPen(QPen(color, 2));
        p.drawRect(b);
        QRectF label(b.left(), b.top(), 23, 21);
        p.fillRect(label, color);
        p.setPen(Qt::white);
        p.drawText(label, Qt::AlignCenter, QString::number(++i));
    }
    if (drawing) {
        p.setPen(QPen(QColor("#073d55"), 2, Qt::DashLine));
        p.drawRect(QRect(start, end).normalized());
    }
}
void Photo::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !frame.contains(e->pos()))
        return;
    drawing = true;
    start = end = e->pos();
    update();
}
void Photo::mouseMoveEvent(QMouseEvent* e) {
    if (drawing) {
        end = e->pos();
        update();
    }
}
void Photo::mouseReleaseEvent(QMouseEvent* e) {
    if (!drawing)
        return;
    drawing = false;
    update();
    QRect b = QRect(start, e->pos()).normalized().intersected(frame);
    if (b.width() < 3 || b.height() < 3 || !selected)
        return;
    double sx = double(image.width()) / frame.width(), sy = double(image.height()) / frame.height();
    selected(QRectF((b.x() - frame.x()) * sx, (b.y() - frame.y()) * sy, b.width() * sx, b.height() * sy)
                 .toAlignedRect()
                 .intersected(image.rect()));
}
