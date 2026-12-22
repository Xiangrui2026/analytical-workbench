#include "ui.h"

#include "plots.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QHeaderView>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyle>
#include <QWheelEvent>
#include <cmath>

namespace ui {
QString css() {
    QFile f(":/data/theme.qss");
    QString base;
    if (f.open(QIODevice::ReadOnly))
        base = QString::fromUtf8(f.readAll());
    return base + R"(
        /* ChemPilot 0.8 Modern Light-Neutral Design System */
        QMainWindow, QDialog, QWidget#root, QWidget#sheet, QScrollArea#bodyScroll, QScrollArea#bodyScroll > QWidget > QWidget {
            background: #f5f7fa;
        }
        QWidget { color: #0f172a; font-size: 14px; }
        QLabel#body { color: #334155; }
        QLabel#muted { color: #64748b; font-size: 13px; }
        QLabel#micro { color: #94a3b8; font-size: 12px; }
        QLabel#kicker { color: #0d9488; font-weight: 700; font-size: 11px; letter-spacing: 0.8px; }
        QLabel#title { color: #0f172a; font-weight: 700; font-size: 23px; }
        QLabel#heading { color: #0f172a; font-size: 16px; font-weight: 700; }
        QLabel#field { color: #475569; font-weight: 600; font-size: 12px; }
        QLabel#metric { color: #0f172a; font-size: 22px; font-weight: 700; }
        QLabel#warnText { color: #b45309; font-size: 13px; }
        QLabel#status { color: #0f766e; font-size: 13px; font-weight: 600; }
        QLabel#sideTitle { color: #94a3b8; font-size: 11px; font-weight: 700; padding-left: 10px; letter-spacing: 0.5px; }
        QLabel#sideNote { color: #94a3b8; font-size: 11px; }

        QFrame#sidebar { background: #f8fafc; border: none; border-right: 1px solid #e2e8f0; }
        QFrame#sideRule { background: #e2e8f0; border: none; }
        QFrame#bar { background: #ffffff; border: 0; border-bottom: 1px solid #f1f5f9; }
        QFrame#stepperBar { background: #ffffff; border: 0; border-bottom: 1px solid #e2e8f0; }
        QFrame#footer { background: #ffffff; border: 0; border-top: 1px solid #e2e8f0; }
        QFrame#rule { background: #e2e8f0; border: none; }

        QFrame#card, QFrame#stat { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 12px; }
        QFrame#mint { background: #f4fbf9; border: 1px solid #c6eae2; border-radius: 12px; }
        QFrame#warning { background: #fffbeb; border: 1px solid #fde68a; border-radius: 12px; }
        QFrame#guide { background: #f0fdfa; border: 1px solid #ccfbf1; border-radius: 9px; }
        QFrame#stepsStrip { background: #f8fafc; border: 1px solid #e2e8f0; border-radius: 9px; }

        QLabel#good, QLabel#neutral, QLabel#warning, QLabel#purple { border-radius: 10px; padding: 3px 10px; font-size: 12px; font-weight: 600; }
        QLabel#good { color: #0f766e; background: #ccfbf1; }
        QLabel#neutral { color: #475569; background: #f1f5f9; }
        QLabel#purple { color: #6d28d9; background: #f3e8ff; }
        QLabel#warning { color: #b45309; background: #fef3c7; }

        QPushButton { border-radius: 8px; font-weight: 600; padding: 7px 14px; min-height: 20px; border: 1px solid #cbd5e1; background: #ffffff; color: #1e293b; }
        QPushButton:hover { background: #f8fafc; border-color: #94a3b8; }
        QPushButton:pressed { background: #f1f5f9; }
        QPushButton#primary { background: #0d9488; border: 1px solid #0d9488; color: #ffffff; padding: 8px 18px; }
        QPushButton#primary:hover { background: #0f766e; border-color: #0f766e; }
        QPushButton#primary:pressed { background: #115e59; }
        QPushButton#ghost { background: transparent; border: 1px solid transparent; color: #0f766e; }
        QPushButton#ghost:hover { background: #f0fdfa; }
        QPushButton#danger { background: #fef2f2; color: #b91c1c; border: 1px solid #fecaca; }
        QPushButton#danger:hover { background: #fee2e2; }
        QPushButton:disabled, QPushButton#primary:disabled { color: #94a3b8; background: #f1f5f9; border: 1px solid #e2e8f0; }

        QPushButton#nav, QPushButton#navOn {
            padding: 4px 8px; text-align: center; border-radius: 9px; border: 1px solid transparent;
            min-height: 22px; font-size: 12px; font-weight: 500; color: #475569; background: transparent;
        }
        QPushButton#navOn {
            background: #e6f4f1; color: #0f766e; border: 1px solid #99f6e4; font-weight: 700;
        }
        QPushButton#tool, QPushButton#toolOn, QPushButton#projItem, QPushButton#projItemOn {
            padding: 5px 10px; text-align: left; border-radius: 8px; border: 1px solid transparent;
            min-height: 22px; font-size: 13px; font-weight: 500; color: #334155; background: transparent;
        }
        QPushButton#toolOn, QPushButton#projItemOn {
            background: #e6f4f1; color: #0f766e; border: 1px solid #b7e4dc; font-weight: 700;
        }
        QPushButton#nav:disabled { color: #cbd5e1; background: transparent; border: none; }
        QPushButton#nav:hover, QPushButton#tool:hover, QPushButton#projItem:hover { color: #0f172a; background: #eef2f6; }
        QPushButton#navOn:hover, QPushButton#toolOn:hover, QPushButton#projItemOn:hover { color: #0f766e; background: #dcf2ed; }

        QLineEdit, QPlainTextEdit, QTextEdit, QDoubleSpinBox, QSpinBox, QComboBox, QDateEdit {
            background: #ffffff; border: 1px solid #cbd5e1; border-radius: 8px; padding: 6px 10px; min-height: 20px;
            selection-background-color: #0d9488; selection-color: #ffffff; color: #0f172a;
        }
        QLineEdit:hover, QPlainTextEdit:hover, QDoubleSpinBox:hover, QComboBox:hover { border-color: #94a3b8; }
        QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus, QComboBox:focus {
            border-color: #0d9488; background: #ffffff;
        }

        QTableWidget { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 10px; gridline-color: #f1f5f9; alternate-background-color: #f8fafc; selection-background-color: #ccfbf1; selection-color: #134e4a; font-size: 13px; }
        QHeaderView::section { padding: 7px 6px; background: #f8fafc; color: #475569; font-size: 12px; font-weight: 600; border: none; border-bottom: 1px solid #e2e8f0; }
        QTableWidget::item { padding: 4px 6px; border-bottom: 1px solid #f1f5f9; }

        QScrollBar:vertical { background: transparent; width: 6px; margin: 2px 1px; }
        QScrollBar::handle:vertical { background: #cbd5e1; min-height: 28px; border-radius: 3px; }
        QScrollBar::handle:vertical:hover { background: #94a3b8; }
        QScrollBar:horizontal { background: transparent; height: 6px; margin: 1px 2px; }
        QScrollBar::handle:horizontal { background: #cbd5e1; min-width: 28px; border-radius: 3px; }

        QPushButton#starterCard { text-align: left; background: #ffffff; border: 1px solid #e2e8f0; border-radius: 10px; padding: 8px 12px; color: #0f172a; font-weight: 500; font-size: 13px; }
        QPushButton#starterCard:hover { background: #f0fdfa; border: 1px solid #0d9488; }
        QPushButton#starterCard:pressed { background: #ccfbf1; }

        QFrame#richBox { background: #ffffff; border: 1.5px solid #cbd5e1; border-radius: 11px; }
        QFrame#richBox[focused="true"] { border: 1.5px solid #0d9488; }
        QFrame#richBar { background: #f8fafc; border: none; border-bottom: 1px solid #e2e8f0; border-top-left-radius: 10px; border-top-right-radius: 10px; }
        QPushButton[richBtn="true"] { background: #ffffff; border: 1px solid #e2e8f0; border-radius: 11px; padding: 3px 10px; min-height: 18px; font-size: 12px; font-weight: 600; color: #334155; }
        QPushButton[richBtn="true"]:hover { background: #f0fdfa; border-color: #5eead4; color: #0f766e; }
        QTextEdit[richInner="true"] { background: transparent; border: none; padding: 10px 14px; min-height: 165px; font-size: 14px; color: #0f172a; }
        QTextEdit[richInner="true"]:focus { background: transparent; border: none; }

        QFrame#taskActivity { background: #f0fdfa; border: none; border-bottom: 1px solid #99f6e4; }
        QFrame#taskNotice { background: #fffbeb; border: none; border-bottom: 1px solid #fde68a; }
    )";
}
namespace {
template <class T> class ScrollSafe : public T {
    void wheelEvent(QWheelEvent* e) override {
        e->ignore();
    }
};
QFont fontAt(int px, int weight = 500) {
    QFont f = qApp->font();
    f.setPixelSize(px);
    f.setWeight(QFont::Weight(weight));
    return f;
}
void drawAppMark(QPainter& p, const QRectF& box) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const double s = box.width();
    const double r = s * 0.26;
    QLinearGradient bg(box.topLeft(), box.bottomRight());
    bg.setColorAt(0.0, QColor("#0f766e"));
    bg.setColorAt(0.55, QColor("#0d9488"));
    bg.setColorAt(1.0, QColor("#14b8a6"));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(box, r, r);

    // Subtle top-left glass sheen
    QLinearGradient sheen(box.topLeft(), QPointF(box.left(), box.top() + s * 0.48));
    sheen.setColorAt(0.0, QColor(255, 255, 255, 48));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(sheen);
    p.drawRoundedRect(box.adjusted(s * 0.04, s * 0.04, -s * 0.04, -s * 0.52), r * 0.85, r * 0.85);

    auto pt = [&](double nx, double ny) { return QPointF(box.left() + nx * s, box.top() + ny * s); };

    // Glowing liquid fill inside conical flask
    QPainterPath liquid;
    liquid.moveTo(pt(0.32, 0.62));
    liquid.lineTo(pt(0.68, 0.62));
    liquid.lineTo(pt(0.76, 0.77));
    liquid.quadTo(pt(0.78, 0.83), pt(0.69, 0.83));
    liquid.lineTo(pt(0.31, 0.83));
    liquid.quadTo(pt(0.22, 0.83), pt(0.24, 0.77));
    liquid.closeSubpath();
    p.setBrush(QColor(167, 243, 208, 175));
    p.drawPath(liquid);

    // Flask outline
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#ffffff"), std::max(1.6, s * 0.062), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath flask;
    flask.moveTo(pt(0.37, 0.22));
    flask.lineTo(pt(0.63, 0.22));
    flask.moveTo(pt(0.42, 0.22));
    flask.lineTo(pt(0.42, 0.42));
    flask.lineTo(pt(0.24, 0.76));
    flask.quadTo(pt(0.21, 0.83), pt(0.30, 0.83));
    flask.lineTo(pt(0.70, 0.83));
    flask.quadTo(pt(0.79, 0.83), pt(0.76, 0.76));
    flask.lineTo(pt(0.58, 0.42));
    flask.lineTo(pt(0.58, 0.22));
    p.drawPath(flask);

    // Bubbles
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#ffffff"));
    p.drawEllipse(pt(0.46, 0.72), s * 0.036, s * 0.036);
    p.drawEllipse(pt(0.57, 0.67), s * 0.024, s * 0.024);

    // Crisp 4-point AI sparkle star at top-right
    QPainterPath star;
    const QPointF c = pt(0.78, 0.24);
    const double R = s * 0.125, k = s * 0.036;
    star.moveTo(c.x(), c.y() - R);
    star.quadTo(c.x() + k * 0.4, c.y() - k * 0.4, c.x() + R, c.y());
    star.quadTo(c.x() + k * 0.4, c.y() + k * 0.4, c.x(), c.y() + R);
    star.quadTo(c.x() - k * 0.4, c.y() + k * 0.4, c.x() - R, c.y());
    star.quadTo(c.x() - k * 0.4, c.y() - k * 0.4, c.x(), c.y() - R);
    p.setBrush(QColor("#fef08a"));
    p.drawPath(star);
    p.restore();
}
class Brand final : public QWidget {
public:
    Brand() {
        setFixedHeight(62);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        drawAppMark(p, QRectF(5, 10, 40, 40));
        p.setPen(QColor("#0f172a"));
        p.setFont(fontAt(20, 700));
        p.drawText(54, 29, "ChemPilot");
        p.setFont(fontAt(11, 500));
        p.setPen(QColor("#64748b"));
        p.drawText(55, 46, "AI 分析化学工作台");
    }
};
class Illustration final : public QWidget {
public:
    Illustration() {
        setMinimumHeight(146);
        setMaximumHeight(190);
        setMinimumWidth(220);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setWindow(0, 0, 300, 164);
        for (int x = 0; x < 310; x += 18)
            for (int y = 2; y < 164; y += 18) {
                p.setPen(QColor(170, 230, 235, 48));
                p.drawPoint(x, y);
            }
        // A sample holder with three graduated cuvettes and a wavelength sweep.
        p.setPen(QPen(QColor(171, 228, 224, 56), 1));
        for (int y : {45, 82, 119})
            p.drawLine(0, y, 300, y);
        QPainterPath scan;
        scan.moveTo(0, 113);
        for (int x = 0; x <= 300; x++) {
            double y = 115 - 80 * std::exp(-std::pow((x - 84.) / 20., 2)) -
                       27 * std::exp(-std::pow((x - 135.) / 16., 2));
            scan.lineTo(x, y);
        }
        p.setPen(QPen(QColor("#63dac9"), 2.5));
        p.drawPath(scan);
        p.setPen(QPen(QColor("#81c3b8"), 1, Qt::DashLine));
        p.drawLine(84, 18, 84, 133);
        p.setBrush(QColor("#cafae5"));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(84, 35), 4, 4);
        for (int i = 0; i < 3; ++i) {
            QRectF r(160 + i * 40, 28 + i * 7, 30, 108);
            p.setBrush(QColor(180, 237, 232, 34));
            p.setPen(QPen(QColor("#8fbebd"), 1.4));
            p.drawRoundedRect(r, 4, 4);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(i == 0 ? "#8de9ce" : i == 1 ? "#42c1ae" : "#ffbe78"));
            auto fluid = r.adjusted(4, 32 + i * 5, -4, -5);
            p.drawRoundedRect(fluid, 3, 3);
            p.setPen(QPen(QColor(255, 255, 255, 150), 1));
            for (int k = 2; k < 9; ++k)
                p.drawLine(int(r.left() + 3), int(r.top() + k * 10), int(r.left() + (k % 3 == 0 ? 14 : 9)),
                           int(r.top() + k * 10));
            p.setBrush(QColor("#235663"));
            p.drawRoundedRect(r.adjusted(-1, -2, 1, -98), 2, 2);
        }
        p.setPen(QColor("#a5dacf"));
        p.setFont(fontAt(10));
        p.drawText(3, 146, "λ    /    nm");
    }
};
} // namespace
QWidget* brand() {
    return new Brand;
}
QIcon appIcon() {
    QIcon icon;
    for (int sz : {32, 64, 128}) {
        QPixmap pm(sz, sz);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        drawAppMark(p, QRectF(sz * 0.04, sz * 0.04, sz * 0.92, sz * 0.92));
        icon.addPixmap(pm);
    }
    return icon;
}
QWidget* illustration() {
    return new Illustration;
}
QIcon glyph(QString key, QString color) {
    QPixmap buf(48, 48);
    buf.fill(Qt::transparent);
    QPainter p(&buf);
    p.scale(2, 2);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor(color), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int a, int b, int c, int d) { p.drawLine(a, b, c, d); };
    auto box = [&](int x, int y, int w, int h) { p.drawRoundedRect(QRectF(x, y, w, h), 2, 2); };
    if (key == "book") {
        box(3, 3, 17, 18);
        line(8, 3, 8, 21);
        line(12, 8, 16, 8);
        line(12, 12, 17, 12);
    } else if (key == "stock") {
        box(5, 7, 14, 14);
        box(7, 3, 10, 4);
        line(5, 12, 19, 12);
        line(9, 16, 14, 16);
    } else if (key == "search") {
        p.drawEllipse(QRectF(3, 3, 13, 13));
        line(14, 14, 21, 21);
    } else if (key == "ai") {
        for (int i : {0, 1, 2, 3}) {
            p.translate(12, 12);
            p.rotate(90);
            p.translate(-12, -12);
            line(12, 2, 15, 9);
            line(15, 9, 22, 12);
        }
    } else if (key == "chart") {
        line(3, 3, 3, 20);
        line(3, 20, 22, 20);
        line(6, 15, 11, 8);
        line(11, 8, 15, 12);
        line(15, 12, 21, 4);
    } else if (key == "clock") {
        p.drawEllipse(QRectF(3, 3, 18, 18));
        line(12, 7, 12, 12);
        line(12, 12, 16, 14);
    } else if (key == "photo") {
        box(2, 6, 20, 14);
        p.drawEllipse(QRectF(8, 9, 8, 8));
        line(8, 4, 16, 4);
    } else if (key == "file") {
        box(5, 3, 14, 18);
        line(9, 8, 15, 8);
        line(9, 12, 15, 12);
        line(9, 16, 13, 16);
    } else if (key == "arrow") {
        line(3, 12, 20, 12);
        line(14, 6, 20, 12);
        line(14, 18, 20, 12);
    } else if (key == "play") {
        p.setBrush(QColor(color));
        p.drawPolygon(QPolygon({{6, 4}, {20, 12}, {6, 20}}));
    } else if (key == "download") {
        line(12, 3, 12, 16);
        line(7, 11, 12, 16);
        line(17, 11, 12, 16);
        line(4, 20, 20, 20);
    } else if (key == "plus") {
        line(12, 4, 12, 20);
        line(4, 12, 20, 12);
    } else if (key == "check") {
        line(4, 12, 10, 18);
        line(10, 18, 21, 6);
    }
    return QIcon(buf);
}
QIcon number(int n, bool active, bool done) {
    QPixmap buf(64, 64);
    buf.fill(Qt::transparent);
    QPainter p(&buf);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2, 2);
    p.setPen(QPen(QColor(active ? "#0d9488" : done ? "#99f6e4" : "#cbd5e1"), 1.2));
    p.setBrush(QColor(active ? "#0d9488" : done ? "#ccfbf1" : "#f1f5f9"));
    p.drawEllipse(QRectF(3, 3, 26, 26));
    p.setFont(fontAt(12, 700));
    p.setPen(QColor(active ? "#ffffff" : done ? "#0f766e" : "#64748b"));
    if (done && !active) {
        p.setPen(QPen(QColor("#0f766e"), 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(10, 16, 14, 20);
        p.drawLine(14, 20, 22, 12);
    } else
        p.drawText(QRect(0, 0, 32, 32), Qt::AlignCenter, QString::number(n));
    p.end();
    QIcon result(buf);
    result.addPixmap(buf, QIcon::Disabled);
    return result;
}
QLabel* label(QString value, QString type, bool wrap) {
    auto w = new QLabel;
    w->setObjectName(type);
    w->setTextFormat(Qt::PlainText);
    w->setText(value);
    w->setWordWrap(wrap);
    w->setMinimumWidth(0);
    w->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (wrap)
        w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return w;
}
QWidget* row(QList<QWidget*> widgets, int gap) {
    auto w = new QWidget;
    auto lay = new QHBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(gap);
    for (auto item : widgets) {
        if (item)
            lay->addWidget(item);
        else
            lay->addStretch();
    }
    return w;
}
QVBoxLayout* column(QWidget* w, int pad, int gap) {
    auto l = new QVBoxLayout(w);
    l->setContentsMargins(pad, pad, pad, pad);
    l->setSpacing(gap);
    return l;
}
QVBoxLayout* card(QBoxLayout* parent, QString title, QString note, QString style) {
    auto f = new QFrame;
    f->setObjectName(style);
    auto l = column(f, 19, 12);
    if (!title.isEmpty())
        l->addWidget(label(title, "heading"));
    if (!note.isEmpty())
        l->addWidget(label(note, "muted"));
    parent->addWidget(f);
    return l;
}
QFrame* rule() {
    auto f = new QFrame;
    f->setFixedHeight(1);
    f->setObjectName("rule");
    return f;
}
QPushButton* button(QString title, Fn f, QString style, QString icon) {
    auto w = new QPushButton(title);
    w->setObjectName(style);
    w->setCursor(Qt::PointingHandCursor);
    if (!icon.isEmpty()) {
        w->setIcon(glyph(icon, style == "primary" ? "white" : "#27796f"));
        w->setIconSize(QSize(17, 17));
    }
    w->setAutoDefault(false);
    if (f)
        QObject::connect(w, &QPushButton::clicked, w, [f, w] {
            try {
                f();
            } catch (const std::exception& e) {
                alert(w->window(), QString::fromUtf8(e.what()));
            }
        });
    return w;
}
QComboBox* select(QStringList items, int current) {
    auto b = new ScrollSafe<QComboBox>;
    b->addItems(items);
    b->setCurrentIndex(current);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    b->setMinimumWidth(90);
    b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    return b;
}
QLineEdit* line(QString value, QString hint) {
    auto w = new QLineEdit(value);
    w->setPlaceholderText(hint);
    return w;
}
QPlainTextEdit* memo(QString value, int h) {
    auto w = new QPlainTextEdit;
    w->setPlainText(value);
    w->setFixedHeight(h);
    return w;
}
QDoubleSpinBox* numeric(double v, double low, double high, int decimals, QString unit) {
    auto w = new ScrollSafe<QDoubleSpinBox>;
    w->setButtonSymbols(QAbstractSpinBox::NoButtons);
    w->setDecimals(decimals);
    w->setRange(low, high);
    w->setValue(v);
    w->setSingleStep(decimals > 0 ? std::pow(10., -decimals) : 1);
    w->setGroupSeparatorShown(false);
    w->setKeyboardTracking(false);
    w->setAlignment(Qt::AlignLeft);
    if (!unit.isEmpty())
        w->setSuffix("  " + unit);
    w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    w->setMinimumWidth(92);
    return w;
}
QWidget* field(QString text, QWidget* input) {
    auto w = new QWidget;
    auto l = column(w, 0, 6);
    l->addWidget(label(text, "field"));
    l->addWidget(input);
    w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return w;
}
QTableWidget* table(QStringList labels, int count, int visible) {
    auto w = new QTableWidget(count, labels.size());
    w->setHorizontalHeaderLabels(labels);
    w->setShowGrid(false);
    w->setAlternatingRowColors(true);
    w->verticalHeader()->hide();
    w->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    w->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    w->horizontalHeader()->setMinimumSectionSize(70);
    w->verticalHeader()->setDefaultSectionSize(35);
    w->setSelectionMode(QAbstractItemView::SingleSelection);
    w->setSelectionBehavior(QAbstractItemView::SelectRows);
    w->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    w->setTextElideMode(Qt::ElideRight);
    w->setWordWrap(false);
    w->setFixedHeight(46 + std::min(visible, std::max(1, count)) * 35);
    return w;
}
void populate(QTableWidget* t, int r, const QStringList& values, int first) {
    if (t->rowCount() <= r)
        t->setRowCount(r + 1);
    for (int i = 0; i < t->columnCount(); i++) {
        auto cell = new QTableWidgetItem(values.value(i));
        cell->setToolTip(cell->text().toHtmlEscaped());
        if (first < 0 || i < first)
            cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
        else
            cell->setBackground(QColor("#f0faf8"));
        if (cell->text() == "通过" || cell->text() == "可用")
            cell->setForeground(QColor("#08766b"));
        if (cell->text() == "复核" || cell->text() == "暂停" || cell->text() == "不足")
            cell->setForeground(QColor("#aa4b1e"));
        t->setItem(r, i, cell);
    }
}
QWidget* badge(QString text, QString type) {
    auto w = label(text, type, false);
    w->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    return w;
}
QWidget* stat(QString name, QString value, QString note) {
    auto frame = new QFrame;
    frame->setObjectName("stat");
    auto l = column(frame, 16, 5);
    l->addWidget(label(name, "muted"));
    l->addWidget(label(value, "metric"));
    if (!note.isEmpty())
        l->addWidget(label(note, "micro"));
    return frame;
}
QStringList strings(Arr a) {
    QStringList list;
    for (auto item : a)
        list << asText(item);
    return list;
}

QWidget* curves(const Obj& run) {
    auto traces = run.value("traces").toArray();
    if (traces.isEmpty())
        return label("未采集连续曲线。人工测定请查看原始读数。", "muted");
    auto w = new QWidget;
    auto l = column(w, 0, 8);
    auto menu = select({});
    for (auto t : traces)
        menu->addItem(t.toObject()["name"].toString());
    auto plot = new Plot;
    plot->setFixedHeight(238);
    auto detail = label("", "muted");
    auto refresh = [=](int index) {
        const auto t = traces.at(index).toObject();
        auto raw = run.value("raw").toObject()[t.value("source").toString()].toObject();
        auto type = t.value("type").toString();
        Arr pts = raw[type].toArray();
        plot->line.reset();
        if (type == "component") {
            auto component = raw.value("components").toArray().at(t.value("component").toInt()).toObject();
            pts = component.value("points").toArray();
            detail->setText(asText(component.value("name")) + "    " +
                            showNumber(component.value("value"), 6) + " " + asText(raw.value("unit")) +
                            "    R² = " + showNumber(component.value("r2"), 8));
        } else if (type == "trace") {
            auto r = raw.value("raw").toArray().at(0).toObject();
            pts = r.value("trace").toArray();
            detail->setText("终点 " + showNumber(r.value("final"), 6) + " mL     理论净当量 " +
                            showNumber(r.value("theoretical"), 6) + " mL     空白 " +
                            showNumber(r.value("blank")) + " mL     停止 " + showNumber(r.value("stop")) +
                            " mL");
        } else
            detail->setText("λ = " + showNumber(raw.value("wave")) +
                            " nm      k = " + showNumber(raw.value("slope"), 6) +
                            "      b = " + showNumber(raw.value("intercept")) +
                            "      R² = " + showNumber(raw.value("r2"), 8));
        plot->points.clear();
        for (auto v : pts) {
            auto a = v.toArray();
            plot->points.push_back({a.at(0).toDouble(), a.at(1).toDouble()});
        }
        if ((type == "points" || type == "component") && plot->points.size() > 2)
            plot->line = chem::fit(plot->points);
        plot->xLabel = t.value("x").toString();
        plot->yLabel = t.value("y").toString();
        plot->update();
    };
    QObject::connect(menu, &QComboBox::currentIndexChanged, w, refresh);
    refresh(0);
    menu->setMinimumWidth(210);
    menu->setMaximumWidth(380);
    l->addWidget(row(
        {menu, nullptr, badge(run.value("origin") == "SIMULATED" ? "模拟曲线" : "记录曲线", "neutral")}));
    l->addWidget(plot);
    l->addWidget(detail);
    return w;
}
QWidget* readings(const Obj& run) {
    auto a = run.value("qc").toArray();
    auto w = table({"质量检查", "读数", "判据", "状态"}, a.size(), 7);
    int r = 0;
    for (auto v : a) {
        auto q = v.toObject();
        populate(w, r++,
                 {asText(q.value("name")), showNumber(q.value("value"), 7), asText(q.value("criterion")),
                  q.value("ok").toBool() ? "通过" : "复核"});
    }
    w->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    return w;
}
QWidget* stats(const Obj& summary) {
    auto a = summary.value("stats").toArray();
    bool verify = summary.value("stage") == "verify";
    auto t =
        table(verify ? QStringList{"项目", "低水平", "中水平", "高水平", "最大偏差 %"}
                     : QStringList{"项目", "均值", "单位", "SD", "RSD %", "u*", "定性", "分档", "阈值"},
              a.size(), 7);
    int r = 0;
    for (auto v : a) {
        auto s = v.toObject();
        if (verify) {
            auto xs = s.value("series").toArray();
            populate(t, r++,
                     {asText(s.value("name")), showNumber(xs.at(0)), showNumber(xs.at(1)),
                      showNumber(xs.at(2)), showNumber(s.value("maxBias"))});
        } else
            populate(t, r++,
                     {asText(s.value("name")), showNumber(s.value("mean"), 6), asText(s.value("unit")),
                      showNumber(s.value("sd"), 4), showNumber(s.value("rsd"), 4),
                      showNumber(s.value("u"), 4), asText(s.value("qual")), asText(s.value("band")),
                      asText(s.value("decision"))});
    }
    if (!verify)
        for (auto col : {0, 2, 7})
            t->horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    return t;
}
static bool prompt(QWidget* parent, QString title, QString desc, QString yes, bool cancel,
                   QString* result = nullptr) {
    QDialog d(parent);
    d.setMinimumWidth(460);
    d.setMaximumWidth(650);
    d.setWindowTitle("ChemPilot");
    auto l = column(&d, 24, 16);
    l->addWidget(label(title, "heading"));
    l->addWidget(label(desc.left(1500), "body"));
    auto editor = result ? line() : nullptr;
    if (editor)
        l->addWidget(editor);
    auto ok = button(yes, [&] { d.accept(); }, "primary");
    auto back = button("取消", [&] { d.reject(); });
    l->addWidget(row({nullptr, cancel ? back : nullptr, ok}));
    if (!cancel)
        delete back;
    if (d.exec() != QDialog::Accepted)
        return false;
    if (editor)
        *result = editor->text().trimmed();
    return true;
}
bool confirm(QWidget* parent, QString h, QString text, QString yes) {
    return prompt(parent, h, text, yes, true);
}
void alert(QWidget* parent, QString text) {
    prompt(parent, "请检查当前操作", text, "知道了", false);
}
QString textInput(QWidget* parent, QString h, QString text) {
    QString v;
    prompt(parent, h, text, "确定", true, &v);
    return v;
}
void dialogText(QWidget* parent, QString title, QString detail) {
    QDialog d(parent);
    d.resize(780, 590);
    d.setWindowTitle(title);
    auto l = column(&d, 24);
    l->addWidget(label(title, "heading"));
    auto b = new QPlainTextEdit;
    b->setReadOnly(true);
    b->setPlainText(detail);
    l->addWidget(b);
    auto copy = button("复制全文", {});
    QObject::connect(copy, &QPushButton::clicked, copy, [copy, b] {
        QApplication::clipboard()->setText(b->toPlainText());
        copy->setText("已复制");
    });
    l->addWidget(row({copy, nullptr, button("关闭", [&] { d.accept(); }, "primary")}));
    d.exec();
}
} // namespace ui
