#include "plots.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <queue>
#include <stdexcept>

namespace {
double medianOf(std::vector<double>& vals) {
    if (vals.empty())
        return 0.0;
    const size_t mid = vals.size() / 2;
    std::nth_element(vals.begin(), vals.begin() + mid, vals.end());
    const double hi = vals[mid];
    if (vals.size() % 2 == 1)
        return hi;
    const double lo = *std::max_element(vals.begin(), vals.begin() + mid);
    return 0.5 * (lo + hi);
}

QColor roleColor(const Region& r) {
    if (r.stats.pixelCount > 0 && !r.qc.passed)
        return QColor("#c62828");
    if (r.concentration == 0)
        return QColor("#1565c0");
    if (r.concentration < 0)
        return QColor("#b45309");
    return QColor("#006b60");
}

QString defaultRoleTag(const Region& r, int stdIdx, int unkIdx) {
    if (!r.label.isEmpty())
        return r.label;
    if (r.concentration == 0)
        return "空白";
    if (r.concentration < 0)
        return QString("X%1").arg(unkIdx);
    return QString("S%1").arg(stdIdx);
}

QColor synthFeColor(double conc) {
    // Realistic warm amber/orange-red Fe(III)-phenanthroline / thiocyanate-like colorimetric response
    // obeying Beer-Lambert attenuation in B (primary) and G (secondary) with zero clipping.
    const double r = std::clamp(236.0 - 0.15 * conc, 40.0, 244.0);
    const double g = std::clamp(226.0 * std::pow(10.0, -0.0052 * conc), 35.0, 240.0);
    const double b = std::clamp(222.0 * std::pow(10.0, -0.0125 * conc), 25.0, 238.0);
    return QColor(qRound(r), qRound(g), qRound(b));
}
} // namespace

void Plot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), Qt::white);
    p.setPen(QColor("#536975"));
    if (points.empty()) {
        p.drawText(rect(), Qt::AlignCenter, "请先完成校准");
        return;
    }

    const bool drawRes = showResiduals && line.has_value() && points.size() >= 3 && height() >= 190;
    const int mainBottom = drawRes ? int(height() * 0.68) : height();

    double left = points[0].x, right = left, top = points[0].y, bottom = top;
    for (auto a : points) {
        left = std::min(left, a.x);
        right = std::max(right, a.x);
        bottom = std::min(bottom, a.y);
        top = std::max(top, a.y);
    }
    for (auto u : unknownPoints) {
        left = std::min(left, u.x);
        right = std::max(right, u.x);
        bottom = std::min(bottom, u.y);
        top = std::max(top, u.y);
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

    const QRectF panel(76, 36, std::max(40, width() - 110), std::max(40, mainBottom - 78));
    auto map = [&](double x, double y) {
        return QPointF(panel.left() + panel.width() * (x - left) / (right - left),
                       panel.bottom() - panel.height() * (y - bottom) / (top - bottom));
    };

    p.drawText(QRect(10, 3, width() - 20, 24), Qt::AlignLeft | Qt::AlignVCenter, yLabel);
    if (!subtitle.isEmpty()) {
        QFont f = p.font();
        f.setPointSizeF(std::max(8.5, f.pointSizeF() - 1.0));
        p.save();
        p.setFont(f);
        p.setPen(QColor("#006b60"));
        p.drawText(QRect(10, 3, width() - 20, 24), Qt::AlignRight | Qt::AlignVCenter, subtitle);
        p.restore();
    }
    p.drawText(QRect(0, mainBottom - 26, width() - 26, 22), Qt::AlignRight | Qt::AlignVCenter, xLabel);

    for (int i = 0; i <= 4; i++) {
        const double y = bottom + i * (top - bottom) / 4;
        const double x = left + i * (right - left) / 4;
        const auto pos = map(x, y);
        p.setPen(QColor("#dce7e7"));
        p.drawLine(map(left, y), map(right, y));
        p.setPen(QColor("#536975"));
        p.drawText(QRectF(0, pos.y() - 11, 66, 22), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(y, 'g', 4));
        p.drawText(QRectF(pos.x() - 32, panel.bottom() + 4, 64, 18), Qt::AlignCenter,
                   QString::number(x, 'g', 4));
    }

    p.setPen(QPen(QColor("#008371"), 2.5));
    if (line) {
        p.drawLine(map(left, line->evaluate(left)), map(right, line->evaluate(right)));
        p.setBrush(QColor("#113d51"));
        p.setPen(QPen(Qt::white, 1.5));
        for (auto a : points)
            p.drawEllipse(map(a.x, a.y), 5, 5);
        // Plot unknown samples as distinct orange diamonds
        p.setBrush(QColor("#d97706"));
        p.setPen(QPen(Qt::white, 1.5));
        for (auto u : unknownPoints) {
            const QPointF pt = map(u.x, u.y);
            QPolygonF diamond;
            diamond << QPointF(pt.x(), pt.y() - 6.5) << QPointF(pt.x() + 6.5, pt.y())
                    << QPointF(pt.x(), pt.y() + 6.5) << QPointF(pt.x() - 6.5, pt.y());
            p.drawPolygon(diamond);
        }
    } else {
        QPainterPath path(map(left, points.front().y));
        for (auto a : points)
            path.lineTo(map(a.x, a.y));
        p.drawPath(path);
    }

    if (drawRes) {
        const QRectF resPanel(76, mainBottom + 14, panel.width(), std::max(28, height() - mainBottom - 30));
        double maxAbs = 1e-4;
        std::vector<double> res;
        res.reserve(points.size());
        for (auto a : points) {
            const double r = a.y - line->evaluate(a.x);
            res.push_back(r);
            maxAbs = std::max(maxAbs, std::abs(r));
        }
        maxAbs *= 1.2;

        p.setPen(QColor("#64748b"));
        QFont small = p.font();
        small.setPointSizeF(std::max(8.0, small.pointSizeF() - 1.5));
        p.setFont(small);
        p.drawText(QRectF(4, resPanel.top() - 2, 66, 18), Qt::AlignRight | Qt::AlignVCenter, "残差");

        const double zeroY = resPanel.center().y();
        p.setPen(QPen(QColor("#cbd5e1"), 1, Qt::DashLine));
        p.drawLine(QPointF(resPanel.left(), zeroY), QPointF(resPanel.right(), zeroY));

        for (size_t i = 0; i < points.size(); ++i) {
            const double px = resPanel.left() + resPanel.width() * (points[i].x - left) / (right - left);
            const double py = zeroY - (resPanel.height() * 0.45) * (res[i] / maxAbs);
            p.setPen(QPen(QColor("#008371"), 1.6));
            p.drawLine(QPointF(px, zeroY), QPointF(px, py));
            p.setBrush(QColor("#113d51"));
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(px, py), 3.2, 3.2);
        }
    }
}

Region readRegion(const QImage& image, QRect area, double concentration, const QString& label) {
    if (!image.rect().contains(area) || area.width() < 3 || area.height() < 3)
        throw std::invalid_argument("请在照片内框选至少 3 × 3 像素。");
    chem::RGB sum{};
    std::vector<double> rs, gs, bs;
    const int totalCap = area.width() * area.height();
    rs.reserve(totalCap);
    gs.reserve(totalCap);
    bs.reserve(totalCap);

    int n = 0, clipped = 0, glare = 0, dark = 0, effective = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            const auto c = image.pixelColor(x, y);
            if (c.alpha() != 255)
                continue;
            const int r = c.red(), g = c.green(), b = c.blue();
            sum[0] += r;
            sum[1] += g;
            sum[2] += b;
            rs.push_back(r);
            gs.push_back(g);
            bs.push_back(b);
            ++n;

            const int mx = std::max({r, g, b});
            const int mn = std::min({r, g, b});
            const bool isClipped = (mx == 255 || mn == 0);
            const bool isGlare = (mx >= 252);
            const bool isDark = (mx <= 15 || mn == 0);
            if (isClipped)
                ++clipped;
            if (isGlare)
                ++glare;
            if (isDark)
                ++dark;
            if (!isClipped && !isGlare && !isDark)
                ++effective;
        }
    }
    if (n == 0)
        throw std::invalid_argument("区域内没有不透明像素。");

    chem::RGB mean{sum[0] / n, sum[1] / n, sum[2] / n};
    chem::RGB var{};
    for (int i = 0; i < n; ++i) {
        var[0] += (rs[i] - mean[0]) * (rs[i] - mean[0]);
        var[1] += (gs[i] - mean[1]) * (gs[i] - mean[1]);
        var[2] += (bs[i] - mean[2]) * (bs[i] - mean[2]);
    }
    chem::RegionStats stats;
    stats.mean = mean;
    stats.median = {medianOf(rs), medianOf(gs), medianOf(bs)};
    stats.stddev = {std::sqrt(var[0] / n), std::sqrt(var[1] / n), std::sqrt(var[2] / n)};
    stats.effectiveRatio = double(effective) / n;
    stats.glareRatio = double(glare) / n;
    stats.darkRatio = double(dark) / n;
    stats.clippedRatio = double(clipped) / n;
    stats.pixelCount = n;

    Region reg;
    reg.area = area;
    reg.color = mean;
    reg.clipped = stats.clippedRatio;
    reg.concentration = concentration;
    reg.label = label;
    reg.stats = stats;
    reg.qc = chem::evaluateRegionQc(stats, concentration == 0);
    return reg;
}

std::vector<QRect> suggestGridRois(QSize imageSize, int rows, int cols, double marginRatio, double insetRatio) {
    std::vector<QRect> out;
    if (!imageSize.isValid() || imageSize.width() < 12 || imageSize.height() < 12)
        return out;
    rows = std::max(1, rows);
    cols = std::max(1, cols);
    marginRatio = std::clamp(marginRatio, 0.0, 0.35);
    insetRatio = std::clamp(insetRatio, 0.05, 0.42);

    const double left = imageSize.width() * marginRatio;
    const double top = imageSize.height() * marginRatio;
    const double usableW = imageSize.width() * (1.0 - 2.0 * marginRatio);
    const double usableH = imageSize.height() * (1.0 - 2.0 * marginRatio);
    const double cellW = usableW / cols;
    const double cellH = usableH / rows;

    const QRect bounds(QPoint(0, 0), imageSize);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const double x = left + c * cellW + cellW * insetRatio;
            const double y = top + r * cellH + cellH * insetRatio;
            const double w = std::max(4.0, cellW * (1.0 - 2.0 * insetRatio));
            const double h = std::max(4.0, cellH * (1.0 - 2.0 * insetRatio));
            QRect rect = QRectF(x, y, w, h).toAlignedRect().intersected(bounds);
            if (rect.width() >= 3 && rect.height() >= 3)
                out.push_back(rect);
        }
    }
    return out;
}

std::vector<QRect> detectColorRois(const QImage& image, int expectedCount, int rows, int cols) {
    if (image.isNull() || image.width() < 20 || image.height() < 20)
        return {};

    // Downsample for fast, robust connected-component ROI detection
    const int targetW = std::min(image.width(), 240);
    const int targetH = std::max(20, int(std::round(double(image.height()) * targetW / image.width())));
    const QImage small = image.scaled(targetW, targetH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);

    // Estimate background color from outer border (skip top/bottom 12% banners if present)
    const int yStart = int(targetH * 0.12);
    const int yEnd = std::max(yStart + 4, int(targetH * 0.88));
    std::vector<double> bgR, bgG, bgB;
    for (int y = yStart; y < yEnd; ++y) {
        for (int x : {1, 2, targetW - 3, targetW - 2}) {
            if (x >= 0 && x < targetW) {
                const auto c = small.pixelColor(x, y);
                bgR.push_back(c.red());
                bgG.push_back(c.green());
                bgB.push_back(c.blue());
            }
        }
    }
    const double mR = medianOf(bgR), mG = medianOf(bgG), mB = medianOf(bgB);

    // Build foreground mask inside central working region
    std::vector<uint8_t> mask(targetW * targetH, 0);
    for (int y = yStart; y < yEnd; ++y) {
        for (int x = 2; x < targetW - 2; ++x) {
            const auto c = small.pixelColor(x, y);
            const double dr = c.red() - mR;
            const double dg = c.green() - mG;
            const double db = c.blue() - mB;
            const double dist = std::sqrt(dr * dr + dg * dg + db * db);
            if (dist > 20.0)
                mask[y * targetW + x] = 1;
        }
    }

    // Extract connected components
    std::vector<uint8_t> visited(targetW * targetH, 0);
    struct Box {
        int minX, minY, maxX, maxY, area;
    };
    std::vector<Box> boxes;
    const int totalArea = targetW * targetH;
    const int minArea = std::max(18, int(totalArea * 0.008));
    const int maxArea = int(totalArea * 0.35);

    const int dx[4] = {1, -1, 0, 0};
    const int dy[4] = {0, 0, 1, -1};
    for (int y = yStart; y < yEnd; ++y) {
        for (int x = 2; x < targetW - 2; ++x) {
            const int idx = y * targetW + x;
            if (!mask[idx] || visited[idx])
                continue;
            std::queue<std::pair<int, int>> q;
            q.push({x, y});
            visited[idx] = 1;
            Box b{x, y, x, y, 0};
            while (!q.empty()) {
                auto [cx, cy] = q.front();
                q.pop();
                ++b.area;
                b.minX = std::min(b.minX, cx);
                b.minY = std::min(b.minY, cy);
                b.maxX = std::max(b.maxX, cx);
                b.maxY = std::max(b.maxY, cy);
                for (int k = 0; k < 4; ++k) {
                    const int nx = cx + dx[k], ny = cy + dy[k];
                    if (nx < 2 || nx >= targetW - 2 || ny < yStart || ny >= yEnd)
                        continue;
                    const int nIdx = ny * targetW + nx;
                    if (mask[nIdx] && !visited[nIdx]) {
                        visited[nIdx] = 1;
                        q.push({nx, ny});
                    }
                }
            }
            const int bw = b.maxX - b.minX + 1;
            const int bh = b.maxY - b.minY + 1;
            const double aspect = double(bw) / std::max(1, bh);
            const double fill = double(b.area) / std::max(1, bw * bh);
            if (b.area >= minArea && b.area <= maxArea && aspect >= 0.25 && aspect <= 4.0 && fill >= 0.45)
                boxes.push_back(b);
        }
    }

    // If detection found clean blocks, sort in reading order and map back to full-res interior ROIs
    if (boxes.size() >= 3 && boxes.size() <= 24) {
        int medianH = 20;
        std::vector<int> hs;
        for (const auto& b : boxes)
            hs.push_back(b.maxY - b.minY + 1);
        std::sort(hs.begin(), hs.end());
        medianH = hs[hs.size() / 2];

        std::sort(boxes.begin(), boxes.end(), [medianH](const Box& a, const Box& b) {
            const int ay = (a.minY + a.maxY) / 2;
            const int by = (b.minY + b.maxY) / 2;
            if (std::abs(ay - by) > std::max(6, medianH / 2))
                return ay < by;
            return (a.minX + a.maxX) < (b.minX + b.maxX);
        });

        const double sx = double(image.width()) / targetW;
        const double sy = double(image.height()) / targetH;
        std::vector<QRect> detected;
        for (const auto& b : boxes) {
            const double fullX = b.minX * sx;
            const double fullY = b.minY * sy;
            const double fullW = (b.maxX - b.minX + 1) * sx;
            const double fullH = (b.maxY - b.minY + 1) * sy;
            const double insetX = fullW * 0.22;
            const double insetY = fullH * 0.22;
            QRect r = QRectF(fullX + insetX, fullY + insetY, std::max(4.0, fullW - 2.0 * insetX),
                             std::max(4.0, fullH - 2.0 * insetY))
                          .toAlignedRect()
                          .intersected(image.rect());
            if (r.width() >= 3 && r.height() >= 3)
                detected.push_back(r);
        }
        if (detected.size() >= 3)
            return detected;
    }

    // Graceful fallback to evenly-spaced guided grid
    int gRows = rows;
    int gCols = cols;
    if (gRows <= 0 || gCols <= 0) {
        const int n = std::clamp(expectedCount, 4, 16);
        if (image.width() >= image.height() * 1.6) {
            gRows = (n >= 6) ? 2 : 1;
            gCols = (n + gRows - 1) / gRows;
        } else {
            gRows = int(std::floor(std::sqrt(double(n))));
            gCols = (n + gRows - 1) / gRows;
        }
    }
    return suggestGridRois(image.size(), gRows, gCols, 0.08, 0.22);
}

std::vector<Region> buildRegionsFromRois(const QImage& image, const std::vector<QRect>& rois,
                                         const std::vector<double>& standardConcs) {
    std::vector<Region> out;
    int stdIdx = 0;
    int unkIdx = 0;
    for (size_t i = 0; i < rois.size(); ++i) {
        double conc = -1.0;
        QString label;
        if (i < standardConcs.size()) {
            conc = standardConcs[i];
            if (conc == 0.0)
                label = "空白";
            else
                label = QString("S%1").arg(++stdIdx);
        } else {
            label = QString("X%1").arg(++unkIdx);
        }
        try {
            out.push_back(readRegion(image, rois[i], conc, label));
        } catch (const std::exception&) {
            // Skip invalid/out-of-bounds ROIs
        }
    }
    return out;
}

DemoPhotoBundle generateDemoColorPhoto(const QString& scenario) {
    DemoPhotoBundle bundle;
    bundle.originTag = "SIMULATED DEMO";
    bundle.threshold = 25.0;
    bundle.margin = 3.0;
    bundle.descriptionZh =
        "合成示例照片（Fe(III) 显色初筛演示，含空白 + 4 档标准液 + 3 个未知样，分别覆盖初筛通过、临界复测与高侧确认）";

    const int W = 780, H = 440;
    QImage img(W, H, QImage::Format_RGB32);
    img.fill(QColor("#f3f5f4"));

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);

    // Top watermark banner (unmistakably marked SIMULATED DEMO)
    p.fillRect(0, 0, W, 40, QColor("#123a46"));
    p.setPen(Qt::white);
    p.setFont(QFont("Microsoft YaHei UI", 11, QFont::Bold));
    p.drawText(QRect(14, 0, W - 28, 40), Qt::AlignVCenter | Qt::AlignLeft,
               "SIMULATED DEMO  ·  合成示例照片（非实测数据）");
    p.setFont(QFont("Microsoft YaHei UI", 9));
    p.setPen(QColor("#bfe5de"));
    p.drawText(QRect(14, 0, W - 28, 40), Qt::AlignVCenter | Qt::AlignRight,
               scenario == "fe_screening" ? "Fe(III) 比色初筛示例" : "Smart Color 示例");

    struct CellSpec {
        QString tag;
        QString caption;
        double trueConc;
        double assignedConc; // >=0 calibration, <0 unknown
    };
    const std::vector<CellSpec> cells = {
        {"空白", "空白 · 0 mg/L", 0.0, 0.0},      {"S1", "S1 · 10 mg/L", 10.0, 10.0},
        {"S2", "S2 · 20 mg/L", 20.0, 20.0},     {"S3", "S3 · 30 mg/L", 30.0, 30.0},
        {"S4", "S4 · 40 mg/L", 40.0, 40.0},     {"X1", "X1 · 未知样1", 12.5, -1.0},
        {"X2", "X2 · 未知样2", 26.2, -1.0},     {"X3", "X3 · 未知样3", 35.0, -1.0},
    };

    const int marginX = 28, marginY = 58;
    const int gapX = 22, gapY = 24;
    const int cols = 4, rows = 2;
    const int cellW = (W - 2 * marginX - (cols - 1) * gapX) / cols;
    const int cellH = (H - marginY - 38 - (rows - 1) * gapY) / rows;

    std::vector<QRect> liquidCenters;
    for (int i = 0; i < int(cells.size()); ++i) {
        const int r = i / cols;
        const int c = i % cols;
        const int x = marginX + c * (cellW + gapX);
        const int y = marginY + r * (cellH + gapY);

        // Outer cuvette/well holder frame
        const QRect liquidRect(x + 8, y + 6, cellW - 16, cellH - 34);
        const QColor base = synthFeColor(cells[i].trueConc);
        QLinearGradient grad(liquidRect.topLeft(), liquidRect.bottomLeft());
        grad.setColorAt(0.0, base.lighter(102));
        grad.setColorAt(0.5, base);
        grad.setColorAt(1.0, base.darker(103));
        p.setPen(QPen(QColor("#b8c8ca"), 1.5));
        p.setBrush(grad);
        p.drawRoundedRect(liquidRect, 10, 10);

        // Caption below cuvette
        p.setPen(QColor("#244652"));
        p.setFont(QFont("Microsoft YaHei UI", 9, QFont::DemiBold));
        p.drawText(QRect(x, liquidRect.bottom() + 4, cellW, 22), Qt::AlignCenter, cells[i].caption);

        // Safe interior ROI rect
        const int insetX = liquidRect.width() / 5;
        const int insetY = liquidRect.height() / 5;
        liquidCenters.push_back(liquidRect.adjusted(insetX, insetY, -insetX, -insetY));
    }

    // Bottom disclaimer strip
    p.setPen(QColor("#607982"));
    p.setFont(QFont("Microsoft YaHei UI", 8));
    p.drawText(QRect(14, H - 26, W - 28, 20), Qt::AlignCenter,
               "SIMULATED DEMO · 程序合成色块仅供演示流程，不可用于真实实验定量或合格判定");
    p.end();

    bundle.image = img;
    for (size_t i = 0; i < cells.size(); ++i) {
        bundle.regions.push_back(readRegion(img, liquidCenters[i], cells[i].assignedConc, cells[i].tag));
    }
    return bundle;
}

void Photo::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#ebf1f1"));
    if (image.isNull()) {
        p.setPen(QColor("#536975"));
        p.drawText(rect(), Qt::AlignCenter, "请上传比色照片，或点击“一键试用示例照片”");
        return;
    }
    frame = QRect(QPoint(), image.size().scaled(size(), Qt::KeepAspectRatio));
    frame.moveCenter(rect().center());
    p.drawImage(frame, image);
    const double sx = double(frame.width()) / image.width();
    const double sy = double(frame.height()) / image.height();

    int stdIdx = 0, unkIdx = 0;
    for (int idx = 0; idx < int(regions.size()); ++idx) {
        const auto& r = regions[idx];
        if (r.concentration > 0)
            ++stdIdx;
        else if (r.concentration < 0)
            ++unkIdx;

        const QRectF b(frame.x() + r.area.x() * sx, frame.y() + r.area.y() * sy, r.area.width() * sx,
                       r.area.height() * sy);
        const bool qcFail = r.stats.pixelCount > 0 && !r.qc.passed;
        const QColor color = roleColor(r);

        QPen pen(color, idx == selectedIndex ? 3.0 : 2.0, qcFail ? Qt::DashLine : Qt::SolidLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(b);

        // Role badge on top-left
        const QString tag = defaultRoleTag(r, stdIdx, unkIdx);
        QFont f = p.font();
        f.setPointSizeF(8.5);
        f.setBold(true);
        p.setFont(f);
        const int tagW = std::max(24, p.fontMetrics().horizontalAdvance(tag) + 10);
        const QRectF labelRect(b.left(), b.top(), tagW, 19);
        p.fillRect(labelRect, color);
        p.setPen(Qt::white);
        p.drawText(labelRect, Qt::AlignCenter, tag);

        // Live QC badge dot on top-right
        if (r.stats.pixelCount > 0) {
            const QRectF qcDot(b.right() - 16, b.top() + 2, 14, 14);
            p.setPen(Qt::NoPen);
            p.setBrush(qcFail ? QColor("#c62828")
                              : (r.qc.warnings.empty() ? QColor("#16a34a") : QColor("#d97706")));
            p.drawEllipse(qcDot);
            if (!qcFail && r.qc.warnings.empty()) {
                // Draw a crisp vector checkmark (avoids missing-glyph tofu boxes on Windows/offscreen fonts)
                p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                const QPointF tick[3] = {
                    QPointF(qcDot.left() + 3.2, qcDot.top() + 7.2),
                    QPointF(qcDot.left() + 6.0, qcDot.top() + 10.2),
                    QPointF(qcDot.left() + 10.8, qcDot.top() + 4.2),
                };
                p.drawPolyline(tick, 3);
            } else {
                p.setPen(Qt::white);
                p.drawText(qcDot, Qt::AlignCenter, qcFail ? "!" : "~");
            }
        }
    }

    if (drawing) {
        p.setPen(QPen(QColor("#073d55"), 2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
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
    const QRect b = QRect(start, e->pos()).normalized().intersected(frame);
    if (b.width() < 3 || b.height() < 3) {
        // Click without drag: check if user clicked an existing ROI
        if (regionClicked && !image.isNull() && frame.width() > 0 && frame.height() > 0) {
            const double sx = double(image.width()) / frame.width();
            const double sy = double(image.height()) / frame.height();
            const QPoint imgPt(int((e->pos().x() - frame.x()) * sx), int((e->pos().y() - frame.y()) * sy));
            for (int i = int(regions.size()) - 1; i >= 0; --i) {
                if (regions[i].area.contains(imgPt)) {
                    selectedIndex = i;
                    update();
                    regionClicked(i);
                    return;
                }
            }
        }
        return;
    }
    if (!selected)
        return;
    const double sx = double(image.width()) / frame.width();
    const double sy = double(image.height()) / frame.height();
    selected(QRectF((b.x() - frame.x()) * sx, (b.y() - frame.y()) * sy, b.width() * sx, b.height() * sy)
                 .toAlignedRect()
                 .intersected(image.rect()));
}

SmartColorWidget::SmartColorWidget(QWidget* parent, double threshold, double margin) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    // Top beginner action strip
    auto* topBar = new QHBoxLayout;
    topBar->setSpacing(6);
    auto* demoBtn = new QPushButton("试用示例");
    demoBtn->setObjectName("smartColorDemoBtn");
    demoBtn->setCursor(Qt::PointingHandCursor);
    auto* openBtn = new QPushButton("单张上传");
    openBtn->setCursor(Qt::PointingHandCursor);
    auto* batchOpenBtn = new QPushButton("批量多图连续测定");
    batchOpenBtn->setObjectName("smartColorBatchOpenBtn");
    batchOpenBtn->setCursor(Qt::PointingHandCursor);
    auto* autoRoiBtn = new QPushButton("自动 ROI");
    autoRoiBtn->setObjectName("smartColorAutoRoiBtn");
    autoRoiBtn->setCursor(Qt::PointingHandCursor);
    gridPreset_ = new QComboBox;
    gridPreset_->addItems({"网格 2×4", "网格 1×6", "网格 2×3"});
    auto* gridBtn = new QPushButton("网格");
    gridBtn->setCursor(Qt::PointingHandCursor);
    auto* undoBtn = new QPushButton("撤销");
    undoBtn->setCursor(Qt::PointingHandCursor);
    originBadge_ = new QLabel("SIMULATED DEMO");
    originBadge_->setStyleSheet(
        "background:#e8f1f3; color:#183c48; padding:4px 8px; border-radius:4px; font-weight:600;");

    topBar->addWidget(demoBtn);
    topBar->addWidget(openBtn);
    topBar->addWidget(batchOpenBtn);
    topBar->addWidget(autoRoiBtn);
    topBar->addWidget(gridPreset_);
    topBar->addWidget(gridBtn);
    topBar->addWidget(undoBtn);
    topBar->addStretch();
    topBar->addWidget(originBadge_);
    root->addLayout(topBar);

    // Live QC banner
    qcBanner_ = new QLabel;
    qcBanner_->setWordWrap(true);
    qcBanner_->setStyleSheet(
        "background:#e9f6f1; color:#07695e; padding:8px 10px; border-radius:6px; font-weight:600;");
    root->addWidget(qcBanner_);

    // Main split: left = photo + manual controls, right = calibration plot + verdicts table
    auto* cols = new QHBoxLayout;
    cols->setSpacing(12);
    root->addLayout(cols, 1);

    auto* leftCol = new QVBoxLayout;
    leftCol->setSpacing(8);
    cols->addLayout(leftCol, 5);

    photo_ = new Photo;
    photo_->setMinimumHeight(220);
    photo_->setCursor(Qt::CrossCursor);
    leftCol->addWidget(photo_, 1);

    auto* manualRow = new QHBoxLayout;
    role_ = new QComboBox;
    role_->addItems({"空白 (0)", "标准液 (S)", "未知样 (X)"});
    conc_ = new QDoubleSpinBox;
    conc_->setRange(0.001, 1e6);
    conc_->setDecimals(3);
    conc_->setValue(10.0);
    conc_->setSuffix(" " + unitLabel_);
    conc_->setEnabled(false);
    modelSelect_ = new QComboBox;
    modelSelect_->addItems({"自动优选模型（推荐）", "蓝通道表观吸光度", "绿通道表观吸光度", "红通道表观吸光度",
                            "优化加权 RGB 表观吸光度", "优化加权 RGB 直接比色"});
    manualRow->addWidget(role_);
    manualRow->addWidget(conc_);
    manualRow->addWidget(modelSelect_, 1);
    leftCol->addLayout(manualRow);

    auto* gateRow = new QHBoxLayout;
    gateRow->addWidget(new QLabel("判定阈值:"));
    threshold_ = new QDoubleSpinBox;
    threshold_->setRange(0, 1e6);
    threshold_->setDecimals(3);
    threshold_->setValue(threshold);
    threshold_->setSuffix(" " + unitLabel_);
    gateRow->addWidget(threshold_);
    gateRow->addWidget(new QLabel("临界复测半宽:"));
    margin_ = new QDoubleSpinBox;
    margin_->setRange(0, 1e6);
    margin_->setDecimals(3);
    margin_->setValue(margin);
    margin_->setSuffix(" " + unitLabel_);
    gateRow->addWidget(margin_);
    leftCol->addLayout(gateRow);

    auto* rightCol = new QVBoxLayout;
    rightCol->setSpacing(8);
    cols->addLayout(rightCol, 6);

    summaryLabel_ = new QLabel;
    summaryLabel_->setWordWrap(true);
    summaryLabel_->setStyleSheet(
        "background:#f0f9f7; color:#0b4f4a; padding:8px 10px; border-radius:6px; font-weight:600;");
    rightCol->addWidget(summaryLabel_);

    modelReason_ = new QLabel;
    modelReason_->setWordWrap(true);
    modelReason_->setStyleSheet("color:#47606b; font-size:12px;");
    rightCol->addWidget(modelReason_);

    plot_ = new Plot;
    plot_->setMinimumHeight(210);
    plot_->showResiduals = true;
    rightCol->addWidget(plot_, 5);

    table_ = new QTableWidget(0, 5);
    table_->setHorizontalHeaderLabels({"编号", "角色", "RGB 均值", "预测浓度", "质控与初筛结论"});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setAlternatingRowColors(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    rightCol->addWidget(table_, 4);

    // Batch multi-photo summary panel (visible after importing multiple photos)
    batchPanel_ = new QWidget;
    auto* batchLay = new QVBoxLayout(batchPanel_);
    batchLay->setContentsMargins(0, 4, 0, 0);
    batchLay->setSpacing(6);
    batchSummary_ = new QLabel;
    batchSummary_->setWordWrap(true);
    batchSummary_->setStyleSheet(
        "background:#eff6ff; color:#1e3a8a; padding:6px 10px; border-radius:6px; font-weight:600;");
    batchLay->addWidget(batchSummary_);
    batchTable_ = new QTableWidget(0, 5);
    batchTable_->setObjectName("smartColorBatchTable");
    batchTable_->setHorizontalHeaderLabels({"照片文件", "状态", "优选模型 / R²", "未知样估算", "连续测定结论"});
    batchTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    batchTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    batchTable_->setAlternatingRowColors(true);
    batchTable_->setMaximumHeight(150);
    batchTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    batchTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    batchLay->addWidget(batchTable_);
    batchPanel_->setVisible(false);
    root->addWidget(batchPanel_);

    // Bottom handoff bar
    auto* bottomBar = new QHBoxLayout;
    bottomBar->addStretch();
    attachBtn_ = new QPushButton("写入当前项目");
    attachBtn_->setCursor(Qt::PointingHandCursor);
    confirmBtn_ = new QPushButton("临界/高侧转精密确认");
    confirmBtn_->setObjectName("smartColorConfirmBtn");
    confirmBtn_->setCursor(Qt::PointingHandCursor);
    bottomBar->addWidget(attachBtn_);
    bottomBar->addWidget(confirmBtn_);
    root->addLayout(bottomBar);

    // Wiring
    connect(demoBtn, &QPushButton::clicked, this, [this] { loadDemoPhoto(); });
    connect(openBtn, &QPushButton::clicked, this, [this] {
        const QString path =
            QFileDialog::getOpenFileName(this, "打开比色照片", {}, "图片 (*.png *.jpg *.jpeg *.bmp)");
        if (!path.isEmpty() && !loadPhotoFile(path))
            QMessageBox::warning(this, "照片读取失败", "文件损坏、尺寸过大或格式不支持。");
    });
    connect(batchOpenBtn, &QPushButton::clicked, this, [this] {
        const QStringList paths =
            QFileDialog::getOpenFileNames(this, "批量选择多张比色照片（连续测定）", {}, "图片 (*.png *.jpg *.jpeg *.bmp)");
        if (paths.isEmpty())
            return;
        const int okCount = loadPhotoBatch(paths);
        if (okCount == 0)
            QMessageBox::warning(this, "批量测定失败", "所选照片均无法读取或未检测到有效校准色块。");
    });
    connect(batchTable_, &QTableWidget::cellClicked, this, [this](int row, int) {
        if (row >= 0 && row < batchPaths_.size())
            loadPhotoFile(batchPaths_[row]);
    });
    connect(autoRoiBtn, &QPushButton::clicked, this, [this] { runAutoRoi(); });
    connect(gridBtn, &QPushButton::clicked, this, [this] {
        const int idx = gridPreset_->currentIndex();
        if (idx == 0)
            applyGridRoi(2, 4);
        else if (idx == 1)
            applyGridRoi(1, 6);
        else
            applyGridRoi(2, 3);
    });
    connect(undoBtn, &QPushButton::clicked, this, [this] {
        if (!photo_->regions.empty())
            photo_->regions.pop_back();
        recalculate();
    });
    connect(role_, &QComboBox::currentIndexChanged, this, [this](int i) { conc_->setEnabled(i == 1); });
    connect(modelSelect_, &QComboBox::currentIndexChanged, this, [this] { recalculate(); });
    connect(threshold_, &QDoubleSpinBox::valueChanged, this, [this] { recalculate(); });
    connect(margin_, &QDoubleSpinBox::valueChanged, this, [this] { recalculate(); });

    photo_->selected = [this](QRect area) {
        const double c = role_->currentIndex() == 0 ? 0.0 : role_->currentIndex() == 1 ? conc_->value() : -1.0;
        try {
            photo_->regions.push_back(readRegion(photo_->image, area, c));
            recalculate();
        } catch (const std::exception& e) {
            qcBanner_->setText(QString::fromUtf8(e.what()));
        }
    };
    connect(attachBtn_, &QPushButton::clicked, this, [this] {
        if (onAttachToProject && analysis_.ok)
            onAttachToProject(buildProjectState(), photo_->image);
    });
    connect(confirmBtn_, &QPushButton::clicked, this, [this] {
        if (onRequestPrecisionConfirm && analysis_.ok)
            onRequestPrecisionConfirm(buildPrecisionHandoff());
    });

    loadDemoPhoto();
}

void SmartColorWidget::loadDemoPhoto(const QString& scenario) {
    auto bundle = generateDemoColorPhoto(scenario);
    photo_->image = bundle.image;
    photo_->regions = bundle.regions;
    photo_->selectedIndex = -1;
    originTag_ = bundle.originTag;
    photoDigest_.clear();
    originBadge_->setText(originTag_);
    threshold_->setValue(bundle.threshold);
    margin_->setValue(bundle.margin);
    recalculate();
}

bool SmartColorWidget::loadPhotoFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64000000)
        return false;
    const QByteArray bytes = file.readAll();
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QSize sz = reader.size();
    if (!sz.isValid() || qint64(sz.width()) * sz.height() > 32000000)
        return false;
    const QImage img = reader.read();
    if (img.isNull())
        return false;

    photo_->image = img;
    photo_->regions.clear();
    photo_->selectedIndex = -1;
    originTag_ = "IMPORTED · 未验证";
    photoDigest_ = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    originBadge_->setText(originTag_);
    runAutoRoi();
    return true;
}

int SmartColorWidget::loadPhotoBatch(const QStringList& paths) {
    batchPaths_.clear();
    batchResults_ = QJsonArray{};
    batchTable_->setRowCount(0);
    int okCount = 0, confirmTotal = 0, failCount = 0;
    QString lastOkPath;

    for (const QString& path : paths) {
        const QString fname = QFileInfo(path).fileName();
        batchPaths_.append(path);
        const int row = batchTable_->rowCount();
        batchTable_->insertRow(row);
        batchTable_->setItem(row, 0, new QTableWidgetItem(fname));

        if (!loadPhotoFile(path)) {
            ++failCount;
            batchTable_->setItem(row, 1, new QTableWidgetItem("读取失败"));
            batchTable_->setItem(row, 2, new QTableWidgetItem("—"));
            batchTable_->setItem(row, 3, new QTableWidgetItem("—"));
            batchTable_->setItem(row, 4, new QTableWidgetItem("文件损坏或格式不支持"));
            batchResults_.append(QJsonObject{{"file", fname}, {"ok", false}, {"error", "读取失败"}});
            continue;
        }
        if (!analysis_.ok) {
            ++failCount;
            const QString err = QString::fromStdString(analysis_.errorZh);
            batchTable_->setItem(row, 1, new QTableWidgetItem("校准未通过"));
            batchTable_->setItem(row, 2, new QTableWidgetItem("—"));
            batchTable_->setItem(row, 3, new QTableWidgetItem("—"));
            batchTable_->setItem(row, 4, new QTableWidgetItem(err));
            batchResults_.append(QJsonObject{{"file", fname}, {"ok", false}, {"error", err}});
            continue;
        }
        ++okCount;
        confirmTotal += analysis_.confirmCount;
        lastOkPath = path;

        QStringList unkVals;
        for (const auto& sa : analysis_.samples) {
            if (sa.concentration < 0 && sa.hasEstimate)
                unkVals << QString("%1=%2").arg(QString::fromStdString(sa.label),
                                                QString::number(sa.estimate, 'f', 2));
        }
        const QString statusTxt = analysis_.repeatCount > 0    ? "部分重拍"
                                  : analysis_.confirmCount > 0 ? "需复核"
                                                               : "通过";
        const QString modelTxt = QString("%1 (R²=%2)")
                                     .arg(QString::fromStdString(analysis_.model.nameZh))
                                     .arg(analysis_.model.line.r2, 0, 'f', 4);
        const QString unkTxt = unkVals.isEmpty() ? "无未知样" : unkVals.join("，") + " " + unitLabel_;
        const QString summaryTxt = QString::fromStdString(analysis_.summaryZh);

        batchTable_->setItem(row, 1, new QTableWidgetItem(statusTxt));
        batchTable_->setItem(row, 2, new QTableWidgetItem(modelTxt));
        batchTable_->setItem(row, 3, new QTableWidgetItem(unkTxt));
        batchTable_->setItem(row, 4, new QTableWidgetItem(summaryTxt));

        QJsonObject item = buildProjectState();
        item.insert("file", fname);
        item.insert("ok", true);
        batchResults_.append(item);
    }

    batchSummary_->setText(QString("多图连续测定完成：共 %1 张照片，成功 %2 张，失败/未通过 %3 张，需精密复核样本 %4 个（点击任意行可切换查看该图与曲线）。")
                               .arg(paths.size())
                               .arg(okCount)
                               .arg(failCount)
                               .arg(confirmTotal));
    batchPanel_->setVisible(!paths.isEmpty());
    if (!lastOkPath.isEmpty())
        loadPhotoFile(lastOkPath);
    return okCount;
}

void SmartColorWidget::runAutoRoi() {
    if (photo_->image.isNull())
        return;
    const auto rois = detectColorRois(photo_->image, int(standardLadder_.size()) + 3);
    photo_->regions = buildRegionsFromRois(photo_->image, rois, standardLadder_);
    recalculate();
}

void SmartColorWidget::applyGridRoi(int rows, int cols) {
    if (photo_->image.isNull())
        return;
    const auto rois = suggestGridRois(photo_->image.size(), rows, cols);
    photo_->regions = buildRegionsFromRois(photo_->image, rois, standardLadder_);
    recalculate();
}

void SmartColorWidget::configureFromSpec(const QJsonObject& spec) {
    if (spec.contains("unit") && !spec.value("unit").toString().isEmpty()) {
        unitLabel_ = spec.value("unit").toString();
        conc_->setSuffix(" " + unitLabel_);
        threshold_->setSuffix(" " + unitLabel_);
        margin_->setSuffix(" " + unitLabel_);
    }
    if (spec.contains("threshold") && spec.value("threshold").isDouble())
        threshold_->setValue(spec.value("threshold").toDouble());
    if (spec.contains("retestHalfWidth") && spec.value("retestHalfWidth").isDouble())
        margin_->setValue(spec.value("retestHalfWidth").toDouble());
    if (spec.contains("standards") && spec.value("standards").isArray()) {
        std::vector<double> ladder;
        for (const auto& v : spec.value("standards").toArray())
            ladder.push_back(v.toDouble());
        if (ladder.size() >= 3)
            standardLadder_ = std::move(ladder);
    }
    recalculate();
}

void SmartColorWidget::recalculate() {
    photo_->update();
    plot_->points.clear();
    plot_->unknownPoints.clear();
    plot_->line.reset();
    plot_->subtitle.clear();
    table_->setRowCount(0);

    std::vector<chem::ColorSample> samples;
    samples.reserve(photo_->regions.size());
    int stdIdx = 0, unkIdx = 0;
    for (auto& r : photo_->regions) {
        if (r.concentration > 0)
            ++stdIdx;
        else if (r.concentration < 0)
            ++unkIdx;
        chem::ColorSample cs;
        cs.label = defaultRoleTag(r, stdIdx, unkIdx).toStdString();
        cs.concentration = r.concentration;
        cs.stats = r.stats;
        cs.qc = r.qc;
        samples.push_back(std::move(cs));
    }

    chem::ColorModelKind preferred = chem::ColorModelKind::Auto;
    switch (modelSelect_->currentIndex()) {
    case 1:
        preferred = chem::ColorModelKind::LogB;
        break;
    case 2:
        preferred = chem::ColorModelKind::LogG;
        break;
    case 3:
        preferred = chem::ColorModelKind::LogR;
        break;
    case 4:
        preferred = chem::ColorModelKind::LogWeightedRGB;
        break;
    case 5:
        preferred = chem::ColorModelKind::DirectWeightedRGB;
        break;
    default:
        preferred = chem::ColorModelKind::Auto;
        break;
    }

    analysis_ = chem::analyzeColorimetry(samples, threshold_->value(), margin_->value(), preferred);

    if (!analysis_.ok) {
        qcBanner_->setStyleSheet(
            "background:#fff2d8; color:#83430c; padding:8px 10px; border-radius:6px; font-weight:600;");
        qcBanner_->setText("质控/校准提示：" + QString::fromStdString(analysis_.errorZh));
        summaryLabel_->setText("等待有效空白与至少 2 档标准液完成校准。");
        modelReason_->clear();
        attachBtn_->setEnabled(false);
        confirmBtn_->setEnabled(false);
        plot_->update();
        return;
    }

    if (analysis_.repeatCount > 0) {
        qcBanner_->setStyleSheet(
            "background:#fff2d8; color:#83430c; padding:8px 10px; border-radius:6px; font-weight:600;");
        qcBanner_->setText(QString("校准质控通过，但有 %1 个未知样照片质控不通过，请避开反光或重新框选后重拍。")
                               .arg(analysis_.repeatCount));
    } else {
        qcBanner_->setStyleSheet(
            "background:#e9f6f1; color:#07695e; padding:8px 10px; border-radius:6px; font-weight:600;");
        qcBanner_->setText("图像质控通过 · 自动校准与两阶段初筛已完成");
    }

    summaryLabel_->setText(QString::fromStdString(analysis_.summaryZh));
    modelReason_->setText(QString::fromStdString(analysis_.model.formulaZh + "    ·    " +
                                                 analysis_.model.reasonZh));

    plot_->xLabel = "浓度 / " + unitLabel_;
    plot_->yLabel = analysis_.model.isAbsorbance ? "表观吸光度" : "加权 RGB 信号";
    plot_->subtitle = QString("R² = %1").arg(analysis_.model.line.r2, 0, 'f', 4);
    if (std::isfinite(analysis_.model.loocvRmse))
        plot_->subtitle += QString(" · LOOCV RMSE = %1").arg(analysis_.model.loocvRmse, 0, 'f', 2);
    plot_->points = analysis_.model.points;
    plot_->line = analysis_.model.line;

    for (size_t i = 0; i < analysis_.samples.size() && i < photo_->regions.size(); ++i) {
        const auto& sa = analysis_.samples[i];
        auto& reg = photo_->regions[i];
        reg.verdictZh = QString::fromStdString(sa.verdictZh);
        reg.decision = sa.decision;
        reg.needsConfirm = sa.needsPrecisionConfirm;
        if (sa.hasEstimate) {
            reg.estimate = sa.estimate;
            plot_->unknownPoints.push_back({sa.estimate, sa.signal});
        } else {
            reg.estimate.reset();
        }

        const int row = table_->rowCount();
        table_->insertRow(row);
        const QString roleText = sa.concentration == 0 ? "空白" : sa.concentration > 0 ? "标准液" : "未知样";
        const QString rgbText = QString("%1, %2, %3")
                                    .arg(qRound(reg.color[0]))
                                    .arg(qRound(reg.color[1]))
                                    .arg(qRound(reg.color[2]));
        const QString concText = sa.concentration >= 0
                                     ? QString::number(sa.concentration, 'g', 5) + " " + unitLabel_
                                     : (sa.hasEstimate ? QString::number(sa.estimate, 'f', 2) + " " + unitLabel_
                                                       : "—");
        table_->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(sa.label)));
        table_->setItem(row, 1, new QTableWidgetItem(roleText));
        table_->setItem(row, 2, new QTableWidgetItem(rgbText));
        table_->setItem(row, 3, new QTableWidgetItem(concText));
        table_->setItem(row, 4, new QTableWidgetItem(reg.verdictZh));
    }

    attachBtn_->setEnabled(analysis_.ok && analysis_.unknownCount > 0);
    confirmBtn_->setEnabled(analysis_.ok && analysis_.confirmCount > 0);
    photo_->update();
    plot_->update();
}

QJsonObject SmartColorWidget::buildProjectState() const {
    QJsonArray sampleList;
    for (const auto& sa : analysis_.samples) {
        if (sa.concentration < 0) {
            sampleList.append(QJsonObject{{"label", QString::fromStdString(sa.label)},
                                          {"estimate", sa.hasEstimate ? sa.estimate : 0.0},
                                          {"hasEstimate", sa.hasEstimate},
                                          {"verdict", QString::fromStdString(sa.verdictZh)},
                                          {"needsConfirm", sa.needsPrecisionConfirm},
                                          {"qcPassed", sa.qc.passed}});
        }
    }
    QJsonObject out{{"source", originTag_},
                    {"imageDigest", photoDigest_},
                    {"model", QString::fromStdString(analysis_.model.id)},
                    {"modelName", QString::fromStdString(analysis_.model.nameZh)},
                    {"formula", QString::fromStdString(analysis_.model.formulaZh)},
                    {"r2", analysis_.model.line.r2},
                    {"result", QString::fromStdString(analysis_.summaryZh)},
                    {"samples", sampleList}};
    if (!batchResults_.isEmpty())
        out.insert("batchResults", batchResults_);
    return out;
}

QJsonObject SmartColorWidget::buildPrecisionHandoff() const {
    QJsonArray confirmSamples;
    double maxEst = 0.0;
    for (const auto& sa : analysis_.samples) {
        if (sa.concentration < 0 && sa.needsPrecisionConfirm) {
            if (sa.hasEstimate)
                maxEst = std::max(maxEst, sa.estimate);
            confirmSamples.append(QJsonObject{{"label", QString::fromStdString(sa.label)},
                                              {"estimate", sa.hasEstimate ? sa.estimate : 0.0},
                                              {"verdict", QString::fromStdString(sa.verdictZh)}});
        }
    }
    return QJsonObject{{"confirmCount", analysis_.confirmCount},
                       {"unknownCount", analysis_.unknownCount},
                       {"maxEstimate", maxEst},
                       {"threshold", threshold_->value()},
                       {"margin", margin_->value()},
                       {"unit", unitLabel_},
                       {"model", QString::fromStdString(analysis_.model.nameZh)},
                       {"summary", QString::fromStdString(analysis_.summaryZh)},
                       {"samples", confirmSamples}};
}
