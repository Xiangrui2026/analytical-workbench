#pragma once
#include "domain/project.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QRegularExpression>
#include <cmath>
#include <stdexcept>

namespace report::detail {
const QColor ink("#122f48"), sub("#486178"), green("#07756a"), light("#eaf3f5"), amber("#a04e21");
inline void require(bool ok, QString what) {
    if (!ok)
        throw std::runtime_error(what.toStdString());
}
class Paper {
    const QFont baseFont;
    QPdfWriter writer;
    QPainter painter;
    int page = 0, x = 80, y = 0, w = 0, h = 0;
    QString shortId, origin;
    void font(int size, bool bold = false) {
        auto f = baseFont;
        f.setPixelSize(size);
        f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
        painter.setFont(f);
    }
    void line(int yPos) {
        painter.setPen(QPen(QColor("#ccdde7"), 1));
        painter.drawLine(x, yPos, x + w, yPos);
    }

public:
    Paper(QIODevice* target, const Obj& p, QString title, const QFont& fontTemplate)
        : baseFont(fontTemplate), writer(target), shortId(p.value("id").toString().left(8)) {
        origin = provenance(p) == "SIMULATED" ? "模拟研究记录  /  SIMULATED"
                                              : "含人工录入  /  MIXED · UNVERIFIED";
        writer.setPageSize(QPageSize(QPageSize::A4));
        writer.setResolution(144);
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));
        writer.setCreator("ChemPilot · Analytical Workbench");
        writer.setTitle(title);
        require(painter.begin(&writer), "无法开始 PDF 排版。");
        painter.setRenderHint(QPainter::Antialiasing);
        w = writer.width() - 2 * x;
        h = writer.height() - 120;
        newPage();
    }
    void newPage() {
        if (page)
            require(writer.newPage(), "PDF 分页失败。");
        ++page;
        painter.fillRect(QRect(0, 0, writer.width(), 10), green);
        painter.setPen(ink);
        font(29, true);
        painter.drawText(x, 68, "ChemPilot");
        font(18);
        painter.setPen(sub);
        painter.drawText(x + 180, 67, "分析化学工作台    /    " + shortId);
        painter.setPen(green);
        font(17, true);
        painter.drawText(QRect(x, 28, w, 55), Qt::AlignVCenter | Qt::AlignRight, origin);
        line(92);
        line(h + 30);
        font(17);
        painter.setPen(sub);
        painter.drawText(x, h + 71,
                         "研究草稿    ·    含模拟或人工录入数据，未经实样验证，不能作为检测证明");
        painter.drawText(QRect(x, h + 39, w, 50), Qt::AlignRight | Qt::AlignVCenter,
                         QString("%1").arg(page, 2, 10, QChar('0')));
        y = 124;
    }
    void space(int height) {
        if (y + height > h)
            newPage();
    }
    void para(QString s, int size = 21, QColor color = ink, bool strong = false, int gap = 12) {
        if (s.isEmpty())
            return;
        for (auto block : s.split('\n')) {
            font(size, strong);
            QFontMetrics fm(painter.font());
            int flags = Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop;
            for (const auto& word : block.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
                if (fm.horizontalAdvance(word) > w) {
                    flags |= Qt::TextWrapAnywhere;
                    break;
                }
            }
            // Break long free text into page-sized blocks without clipping.
            while (!block.isEmpty()) {
                int chars = std::min(400, int(block.size()));
                while (chars < block.size() && chars > 1 && block.at(chars).isLowSurrogate())
                    --chars;
                QString part = block.left(chars);
                int height = fm.boundingRect(QRect(0, 0, w, 100000), flags, part).height() + 6;
                space(height);
                font(size, strong);
                painter.setPen(color);
                painter.drawText(QRect(x, y, w, height), flags, part);
                y += height;
                block.remove(0, chars);
            }
        }
        y += gap;
    }
    void heading(QString s) {
        space(218);
        y += 12;
        paintBar();
        font(26, true);
        painter.setPen(ink);
        painter.drawText(QRect(x + 18, y, w - 18, 39), Qt::AlignVCenter, s);
        y += 55;
    }
    void paintBar() {
        painter.fillRect(x, y + 4, 6, 31, green);
    }
    void table(QStringList keys, QList<QStringList> rows, QList<int> widths) {
        int total = 0;
        for (auto t : widths)
            total += t;
        // Keep numbers and units together, including negative exponents.
        // Use exactly the same font metrics for measuring and painting cells.
        auto cellFont = [&](QString text, int width, bool heading) {
            bool number = false;
            text.toDouble(&number);
            bool compact =
                number || text.startsWith("mg/L") || text.startsWith("mmol/") || text.startsWith('[');
            int size = 18;
            font(size, heading);
            if (compact) {
                while (size > 13 && QFontMetricsF(painter.font()).horizontalAdvance(text) > width - 1)
                    font(--size, heading);
            }
        };
        auto heights = [&](const QStringList& list, bool head = false) {
            int size = 40;
            for (int i = 0; i < keys.size(); ++i) {
                int width = w * widths[i] / total - 14;
                cellFont(list.value(i), width, head);
                auto box = QFontMetrics(painter.font())
                               .boundingRect(QRect(0, 0, width, 9999), Qt::TextWrapAnywhere | Qt::AlignLeft,
                                             list.value(i));
                size = std::max(size, box.height() + 16);
            }
            return size;
        };
        auto render = [&](const QStringList& items, int hh, bool head, int index) {
            painter.fillRect(x, y, w, hh, head ? ink : index % 2 ? QColor("#f2f7fb") : QColor("#fbfcfd"));
            painter.setPen(head ? Qt::white : ink);
            font(18, head);
            int pos = x;
            for (int j = 0; j < items.size() && j < widths.size(); ++j) {
                int ww = w * widths.at(j) / total;
                cellFont(items.at(j), ww - 14, head);
                painter.drawText(QRect(pos + 7, y + 2, ww - 14, hh - 4),
                                 Qt::TextWrapAnywhere | Qt::AlignLeft | Qt::AlignVCenter, items.at(j));
                pos += ww;
            }
            y += hh;
        };
        int th = heights(keys, true) + 4;
        int k = 0;
        for (auto line : rows) {
            int hh = heights(line);
            if (k == 0 || y + hh > h) {
                space(hh + th);
                render(keys, th, true, 0);
            }
            render(line, hh, false, k++);
        }
        y += 16;
    }
    void chart(const QString& text, const Arr& pts, QString xaxis, QString yaxis) {
        if (pts.size() < 2)
            return;
        space(358);
        para(text, 21, ink, true, 6);
        QRectF axes(x + 96, y + 18, w - 158, 203);
        double low = 1e100, high = -low, bottom = low, top = -low;
        for (auto p : pts) {
            auto a = p.toArray();
            double xx = a.at(0).toDouble(), v = a.at(1).toDouble();
            low = std::min(low, xx);
            high = std::max(high, xx);
            top = std::max(top, v);
            bottom = std::min(bottom, v);
        }
        if (high <= low || top <= bottom)
            return;
        auto map = [&](double u, double v) {
            return QPointF(axes.x() + (u - low) * axes.width() / (high - low),
                           axes.bottom() - (v - bottom) * axes.height() / (top - bottom));
        };
        font(16);
        for (int i = 0; i < 5; ++i) {
            auto d = bottom + i * (top - bottom) / 4;
            auto c = low + i * (high - low) / 4;
            painter.setPen(QColor("#d9e7ed"));
            painter.drawLine(map(low, d), map(high, d));
            painter.setPen(sub);
            painter.drawText(QRectF(x - 2, map(low, d).y() - 13, 90, 30), Qt::AlignRight,
                             QString::number(d, 'g', 4));
            painter.drawText(QRectF(map(c, bottom).x() - 44, axes.bottom() + 10, 88, 30), Qt::AlignHCenter,
                             QString::number(c, 'g', 4));
        }
        QPainterPath series;
        bool first = true;
        for (auto p : pts) {
            auto a = p.toArray();
            auto q = map(a.at(0).toDouble(), a.at(1).toDouble());
            if (first)
                series.moveTo(q);
            else
                series.lineTo(q);
            first = false;
        }
        painter.setPen(QPen(green, 3));
        painter.drawPath(series);
        painter.setPen(sub);
        painter.drawText(QRectF(x, y + 270, w, 32), Qt::AlignCenter, yaxis + "    /    " + xaxis);
        y += 312;
    }
    void finish() {
        require(painter.end(), "PDF 文件生成失败。");
    }
};

} // namespace report::detail
