#include "window.h"

#include <QPdfWriter>
#include <QtWidgets>
#include <cmath>
#include <stdexcept>

namespace {
QString fmt(double n) {
    return QString::number(n, 'g', 7);
}
QDoubleSpinBox* number(QLayout* layout, double initial, double lo, double hi, int places = 2) {
    auto* spin = new QDoubleSpinBox;
    spin->setDecimals(places);
    spin->setRange(lo, hi);
    spin->setValue(initial);
    spin->setKeyboardTracking(false);
    spin->setSingleStep(places > 3 ? 0.01 : 1);
    layout->addWidget(spin);
    return spin;
}
QPushButton* action(QLayout* layout, const QString& text) {
    auto* button = new QPushButton(text);
    button->setCursor(Qt::PointingHandCursor);
    layout->addWidget(button);
    return button;
}
QLabel* label(QLayout* layout, const QString& text, const char* style = "") {
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(style);
    layout->addWidget(l);
    return l;
}
QString category(double c) {
    return c == 0 ? "空白" : c < 0 ? "未知样" : "标准液";
}
QString decision(chem::Decision d) {
    switch (d) {
    case chem::Decision::Low:
        return "低侧初筛";
    case chem::Decision::High:
        return "高侧 · 需确认";
    case chem::Decision::Confirm:
        return "临界 · 复测";
    case chem::Decision::Insufficient:
        return "阈值待验证";
    default:
        return "重拍";
    }
}
} // namespace

Window::Window(std::function<void(QJsonObject, QImage)> attach, double limit, double guard,
               std::function<void(QJsonObject, QImage)> handoff) {
    setWindowTitle("ChemPilot  ·  分析化学工作台");
    setMinimumSize(960, 680);
    resize(1180, 810);
    setStyleSheet(R"(
        QWidget { font: 14px "Microsoft YaHei UI","Noto Sans CJK SC",sans-serif; color:#183c48; }
        QWidget#root { background:#f1f5f5; }
        QFrame#panel { background:white; border:1px solid #dce6e6; border-radius:12px; }
        QLabel#title { font-size:24px; font-weight:700; }
        QLabel#section { font-size:17px; font-weight:600; }
        QLabel#result { font-size:18px; font-weight:600; color:#07695e; background:#e9f6f1; padding:10px; border-radius:6px; }
        QLabel#hint { color:#526b73; font-size:13px; }
        QLabel#notice { color:#83430c; background:#fff2d8; padding:7px; border-radius:5px; }
        QPushButton, QComboBox, QDoubleSpinBox { background:white; border:1px solid #b7cdcf; border-radius:5px; padding:6px; min-height:20px; }
        QPushButton:hover { background:#e6f4ee; }
        QPushButton#primary { background:#006b60; color:white; border-color:#006b60; }
        QTableWidget { background:white; alternate-background-color:#f4f8f8; border:0; gridline-color:#e3ebeb; selection-background-color:#cdebe7; selection-color:#113c3d; }
        QHeaderView::section { background:#e9f1f2; color:#41606b; padding:6px; border:0; }
    )");
    auto* root = new QWidget;
    root->setObjectName("root");
    setCentralWidget(root);
    auto* base = new QVBoxLayout(root);
    base->setContentsMargins(22, 16, 22, 16);
    base->setSpacing(12);
    auto* top = new QHBoxLayout;
    base->addLayout(top);
    label(top, "ChemPilot", "title");
    mode = new QComboBox;
    mode->addItems({"手机比色", "虚拟滴定仪", "虚拟 UV-Vis"});
    mode->setMinimumWidth(170);
    top->addWidget(mode);
    top->addStretch();
    source = label(top, "", "hint");
    if (attach) {
        auto btn = action(top, "写入当前项目");
        connect(btn, &QPushButton::clicked, this, [this, attach] {
            if (mode->currentIndex() != 0 || !plot->line ||
                !std::any_of(photo->regions.begin(), photo->regions.end(),
                             [](const Region& r) { return r.concentration < 0; })) {
                notice->setText("请在手机比色中完成有效校准，并选取未知样。");
                return;
            }
            QStringList samples;
            for (int i = 0; i < table->rowCount(); ++i)
                if (table->item(i, 0)->text() == "未知样")
                    samples << table->item(i, 4)->text() + " mg/L · " + table->item(i, 5)->text();
            QJsonObject data{{"source", photoOrigin},
                             {"imageDigest", photoDigest},
                             {"parameters", QJsonArray::fromStringList(parameters)},
                             {"records", QJsonArray::fromStringList(records)},
                             {"result", result->text() + "    " + samples.join(" / ")}};
            attach(data, photo->image);
        });
    }
    if (handoff) {
        auto confirmBtn = action(top, "临界/高侧转精密确认");
        confirmBtn->setObjectName("primary");
        connect(confirmBtn, &QPushButton::clicked, this, [this, handoff] {
            if (mode->currentIndex() != 0 || !plot->line) {
                notice->setText("请先在手机比色中完成有效校准并选取未知样。");
                return;
            }
            int confirmCount = 0;
            double maxEst = threshold->value();
            QStringList samples;
            for (int i = 0; i < table->rowCount(); ++i) {
                if (table->item(i, 0)->text() == "未知样") {
                    const QString stateText = table->item(i, 5)->text();
                    const double v = table->item(i, 4)->text().toDouble();
                    if (stateText.contains("临界") || stateText.contains("高侧") || stateText.contains("超范围")) {
                        ++confirmCount;
                        if (v > maxEst)
                            maxEst = v;
                    }
                    samples << table->item(i, 4)->text() + " mg/L · " + stateText;
                }
            }
            QJsonObject data{{"source", photoOrigin},
                             {"imageDigest", photoDigest},
                             {"confirmCount", confirmCount},
                             {"maxEstimate", maxEst},
                             {"threshold", threshold->value()},
                             {"margin", margin->value()},
                             {"summary", result->text() + " · " + samples.join(" / ")},
                             {"result", result->text() + "    " + samples.join(" / ")}};
            handoff(data, photo->image);
        });
    }
    auto* csv = action(top, "导出 CSV");
    auto* pdf = action(top, "导出 PDF 草稿");
    pdf->setObjectName("primary");
    auto* columns = new QHBoxLayout;
    columns->setSpacing(14);
    base->addLayout(columns, 1);
    auto panel = [&](int stretch) {
        auto* box = new QFrame;
        box->setObjectName("panel");
        columns->addWidget(box, stretch);
        auto* layout = new QVBoxLayout(box);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(10);
        return layout;
    };
    auto* left = panel(4);
    auto* right = panel(6);
    pages = new QStackedWidget;
    left->addWidget(pages);
    auto page = [&] {
        auto* widget = new QWidget;
        pages->addWidget(widget);
        auto* layout = new QVBoxLayout(widget);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(9);
        return layout;
    };
    auto* color = page();
    auto* select = new QHBoxLayout;
    color->addLayout(select);
    auto* open = action(select, "打开照片");
    open->setObjectName("primary");
    auto* demo = action(select, "一键示例照");
    auto* autoRoi = action(select, "自动找框");
    auto* undo = action(select, "撤销取色");
    photo = new Photo;
    photo->setMinimumHeight(142);
    photo->setCursor(Qt::CrossCursor);
    color->addWidget(photo, 1);
    label(color, "选择角色后在图内拖框。需要一个空白、至少两档非零标准和未知样。新照片将替换当前记录。",
          "hint");
    auto* roleRow = new QHBoxLayout;
    color->addLayout(roleRow);
    role = new QComboBox;
    role->addItems({"空白", "标准液", "未知样"});
    roleRow->addWidget(role);
    conc = number(roleRow, 10, 0.001, 1e6, 3);
    conc->setSuffix(" mg/L");
    conc->setEnabled(false);
    connect(role, &QComboBox::currentIndexChanged, this, [this](int i) { conc->setEnabled(i == 1); });
    colorModel = new QComboBox;
    colorModel->addItems({"表观吸光度 · log₁₀(S₀ / S)", "直接比色 · S = wᵣR + wɢG + wᵦB"});
    color->addWidget(colorModel);
    connect(colorModel, &QComboBox::currentIndexChanged, this, [this] { recalculate(); });
    auto* rgb = new QHBoxLayout;
    color->addLayout(rgb);
    for (int i = 0; i < 3; i++) {
        weights[i] = number(rgb, i == 2 ? 1 : 0, -10, 10, 2);
        weights[i]->setPrefix(QString("RGB").mid(i, 1) + "  ");
        weights[i]->setSingleStep(0.1);
    }
    auto* gates = new QHBoxLayout;
    color->addLayout(gates);
    auto* a = new QVBoxLayout;
    auto* b = new QVBoxLayout;
    gates->addLayout(a);
    gates->addLayout(b);
    label(a, "阈值  mg/L");
    threshold = number(a, limit, 0, 1e6, 3);
    label(b, "复测半宽  mg/L");
    margin = number(b, guard, 0, 1e6, 3);
    label(color, "使用加权 RGB 均值比的负对数。阈值和半宽由用户设定，仅用于演示分流。", "hint");

    auto controls = [&](auto& items, QString heading, QStringList labels, std::array<double, 4> init,
                        std::array<double, 4> lo, std::array<double, 4> hi, QString info) {
        auto* layout = page();
        label(layout, heading, "section");
        for (int i = 0; i < 4; ++i) {
            label(layout, labels.at(i));
            items[i] = number(layout, init[i], lo[i], hi[i], &items == &acid ? 5 : 2);
        }
        label(layout, info, "hint");
        layout->addStretch();
    };
    controls(acid, "强酸与强碱  ·  理想模型",
             {"初始 HCl  /  mol/L", "取样体积  /  mL", "NaOH  /  mol/L", "加液步长  /  mL"},
             {0.1, 10, 0.1, 0.05}, {0.00001, 0.01, 0.00001, 0.001}, {1, 500, 1, 10},
             "25 ℃，理想稀溶液，Kw = 10⁻¹⁴。每步按总体积重新计算，显示至理论等当体积的 1.5 "
             "倍。未模拟混合、电极或传质。");
    controls(
        optics, "单峰吸收  ·  理想模型",
        {"浓度  /  µmol/L", "光程  /  cm", "峰中心  /  nm", "峰值摩尔吸光系数  /  L·mol⁻¹·cm⁻¹"},
        {40, 1, 510, 10000}, {0, 0.01, 390, 1}, {1000, 10, 790, 1e6},
        "按 Beer–Lambert 关系计算。合成高斯吸收带，σ = 25 nm，步长 1 nm。未使用具体物质的实测消光谱。");
    result = label(right, "", "result");
    hint = label(right, "", "hint");
    plot = new Plot;
    plot->setMinimumHeight(188);
    right->addWidget(plot, 5);
    table = new QTableWidget;
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->verticalHeader()->setDefaultSectionSize(29);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    right->addWidget(table, 4);
    notice = label(base, "", "notice");
    connect(open, &QPushButton::clicked, this, [this] {
        const auto path =
            QFileDialog::getOpenFileName(this, "打开本地照片", {}, "图片 (*.png *.jpg *.jpeg *.bmp)");
        if (!path.isEmpty() && !loadPhoto(path))
            QMessageBox::warning(this, "照片读取失败", "文件损坏、尺寸过大或格式不支持。");
    });
    connect(demo, &QPushButton::clicked, this, [this] { example(); });
    connect(autoRoi, &QPushButton::clicked, this, [this] {
        if (photo->image.isNull())
            return;
        auto rois = detectColorRois(photo->image, 6);
        if (rois.empty())
            rois = suggestGridRois(photo->image.size(), 2, 3);
        photo->regions = buildRegionsFromRois(photo->image, rois, {0, 10, 20, 30, 40});
        recalculate();
    });
    connect(undo, &QPushButton::clicked, this, [this] {
        if (!photo->regions.empty())
            photo->regions.pop_back();
        recalculate();
    });
    photo->selected = [this](QRect area) {
        const double c = role->currentIndex() == 0 ? 0 : role->currentIndex() == 1 ? conc->value() : -1;
        try {
            photo->regions.push_back(readRegion(photo->image, area, c));
            recalculate();
        } catch (const std::exception& e) {
            notice->setText(QString::fromUtf8(e.what()));
        }
    };
    connect(mode, &QComboBox::currentIndexChanged, this, [this](int i) {
        pages->setCurrentIndex(i);
        recalculate();
    });
    for (auto* spin : findChildren<QDoubleSpinBox*>())
        if (spin != conc)
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { recalculate(); });
    auto save = [this](bool asPdf) {
        auto filename = QFileDialog::getSaveFileName(
            this, "保存本地结果", asPdf ? "report.pdf" : "data.csv", asPdf ? "PDF (*.pdf)" : "CSV (*.csv)");
        if (filename.isEmpty())
            return;
        if (!(asPdf ? writePdf(filename) : writeCsv(filename)))
            QMessageBox::warning(this, "保存失败", "无法写入文件。");
    };
    connect(csv, &QPushButton::clicked, this, [=] { save(false); });
    connect(pdf, &QPushButton::clicked, this, [=] { save(true); });
    example();
}

void Window::example() {
    photoOrigin = "SIMULATED";
    photoDigest.clear();
    photo->image = QImage(660, 300, QImage::Format_RGB32);
    photo->image.fill(QColor("#f6f6f1"));
    photo->regions.clear();
    const double values[] = {0, 10, 20, 30, 40, 26};
    for (int i = 0; i < 6; ++i) {
        const QRect area(16 + (i % 3) * 218, 14 + (i / 3) * 147, 190, 125);
        QPainter p(&photo->image);
        p.fillRect(area,
                   QColor(235, int(218 - 2.4 * values[i]), qRound(222 * std::pow(10, -.012 * values[i]))));
        p.end();
        photo->regions.push_back(readRegion(photo->image, area, i == 5 ? -1 : values[i]));
    }
    role->setCurrentIndex(0);
    for (int i = 0; i < 3; i++)
        weights[i]->setValue(i == 2 ? 1 : 0);
    recalculate();
}

bool Window::loadPhoto(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64000000)
        return false;
    const auto bytes = file.readAll();
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > 32000000)
        return false;
    const auto img = reader.read();
    if (img.isNull())
        return false;
    photoOrigin = "IMPORTED · 未验证";
    photo->image = img;
    photoDigest = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    photo->regions.clear();
    role->setCurrentIndex(0);
    recalculate();
    return true;
}

void Window::recalculate() {
    const auto index = mode->currentIndex();
    photo->update();
    plot->points.clear();
    plot->line.reset();
    plot->update();
    records.clear();
    parameters.clear();
    table->setRowCount(0);
    source->setText(index == 0 ? photoOrigin : "SIMULATED");
    result->clear();
    hint->clear();
    notice->setText("科研原型  ·  当前结果未经方法验证，不能用于正式检测或合格判定。");
    auto headers = [this](const QStringList& fields) {
        table->setColumnCount(fields.size());
        table->setHorizontalHeaderLabels(fields);
    };
    auto row = [this](QStringList cells) {
        int idx = table->rowCount();
        table->insertRow(idx);
        for (int i = 0; i < cells.size(); ++i)
            table->setItem(idx, i, new QTableWidgetItem(cells[i]));
    };
    try {
        if (index == 0) {
            headers({"角色", "R", "G", "B", "mg/L", "处理"});
            plot->xLabel = "浓度 / mg/L";
            const bool direct = colorModel->currentIndex() == 1;
            plot->yLabel = direct ? "加权 RGB 信号" : "表观吸光度";
            const chem::RGB w = {weights[0]->value(), weights[1]->value(), weights[2]->value()};
            parameters = {"wR=" + fmt(w[0]), "wG=" + fmt(w[1]), "wB=" + fmt(w[2]),
                          "threshold_mg_L=" + fmt(threshold->value()),
                          "margin_mg_L=" + fmt(margin->value())};
            parameters << (direct ? "model=weighted_rgb" : "model=log_ratio");
            if (!photoDigest.isEmpty())
                parameters << "SHA256=" + photoDigest;
            records << "role,x_px,y_px,width_px,height_px,R,G,B,clipped_fraction,standard_mg_L";
            int blanks = 0, unknowns = 0;
            chem::RGB blank{};
            auto signalOf = [&](const chem::RGB& rgb) {
                if (direct)
                    return w[0] * rgb[0] + w[1] * rgb[1] + w[2] * rgb[2];
                return chem::absorbance(blank, rgb, w);
            };
            double lo = std::numeric_limits<double>::infinity();
            for (const auto& r : photo->regions) {
                const auto c = r.concentration;
                const QString v = c < 0 ? "" : fmt(c);
                const QStringList channels = {fmt(r.color[0]), fmt(r.color[1]), fmt(r.color[2])};
                const auto& q = r.area;
                records << QStringList{category(c),
                                       QString::number(q.x()),
                                       QString::number(q.y()),
                                       QString::number(q.width()),
                                       QString::number(q.height()),
                                       channels.join(','),
                                       fmt(r.clipped),
                                       v}
                               .join(',');
                row({category(c), channels[0], channels[1], channels[2], v, "待校准"});
                if (c == 0) {
                    ++blanks;
                    blank = r.color;
                } else if (c > 0)
                    lo = std::min(c, lo);
                else
                    ++unknowns;
            }
            if (blanks != 1)
                throw std::invalid_argument("需要且只允许一个空白区域，可撤销后重选。");
            for (const auto& r : photo->regions)
                if (r.concentration >= 0) {
                    if (r.clipped > .05)
                        throw std::invalid_argument("标准或空白有超过 5% 的像素通道触底或饱和，请重选。");
                    plot->points.push_back({r.concentration, signalOf(r.color)});
                }
            const auto fit = chem::fit(plot->points);
            if (!direct && fit.m <= 0)
                throw std::invalid_argument("当前模型要求表观吸光度随浓度上升，请检查权重或标准液。");
            plot->line = fit;
            result->setText(
                QString(direct ? "S = %1 C %2 %3     ·     R² = %4" : "A = %1 C %2 %3     ·     R² = %4")
                    .arg(fmt(fit.m), fit.b < 0 ? "−" : "+", fmt(std::abs(fit.b)), fmt(fit.r2)));
            hint->setText(QString("非零标准范围 %1–%2 mg/L    ·    未知样 %3    ·    线性拟合含空白")
                              .arg(fmt(lo), fmt(fit.high))
                              .arg(unknowns));
            records << "" << "index,signal,estimate_mg_L,decision";
            int i = 0;
            for (const auto& r : photo->regions) {
                QString signal, estimate, state = "校准点";
                try {
                    if (r.clipped > .05)
                        throw std::invalid_argument("clipped");
                    const auto response = signalOf(r.color);
                    signal = fmt(response);
                    if (r.concentration < 0) {
                        const auto v = fit.inverse(response);
                        if (v < lo || v > fit.high)
                            state = "超范围";
                        else {
                            estimate = fmt(v);
                            state = decision(
                                chem::screen(v, threshold->value(), margin->value(), lo, fit.high, true));
                        }
                    }
                } catch (const std::invalid_argument&) {
                    state = "请重拍";
                }
                if (r.concentration < 0)
                    table->item(i, 4)->setText(estimate);
                table->item(i, 5)->setText(state);
                records << QStringList{QString::number(++i), signal, estimate, state}.join(',');
            }
            table->scrollToBottom();
        } else {
            const auto& controls = index == 1 ? acid : optics;
            QStringList names = index == 1
                                    ? QStringList{"HCl_M", "sample_mL", "NaOH_M", "step_mL"}
                                    : QStringList{"C_umol_L", "path_cm", "peak_nm", "epsilon_L_mol_cm"};
            double args[4];
            for (int i = 0; i < 4; ++i) {
                args[i] = controls[i]->value();
                parameters << names[i] + "=" + fmt(args[i]);
            }
            if (index == 1) {
                chem::Titration sim{args[0], args[1], args[2], args[3]};
                plot->points = sim.run();
                plot->xLabel = "加入 NaOH / mL";
                plot->yLabel = "pH";
                result->setText("理论等当体积   " + fmt(sim.equivalence()) + " mL");
                headers({"体积 / mL", "pH"});
                records << "added_mL,pH";
                parameters << "temperature_C=25" << "Kw=1e-14";
            } else {
                plot->points = chem::spectrum(args[0], args[1], args[2], args[3]);
                plot->xLabel = "波长 / nm";
                plot->yLabel = "吸光度";
                result->setText("理论峰值吸光度   " + fmt(args[0] * 1e-6 * args[1] * args[3]));
                headers({"波长 / nm", "吸光度"});
                records << "nm,absorbance";
                parameters << "sigma_nm=25";
            }
            const int stride = int((plot->points.size() + 499) / 500);
            int j = 0;
            for (auto point : plot->points) {
                const QString x = fmt(point.x), y = fmt(point.y);
                if (j++ % stride == 0 || j == int(plot->points.size()))
                    row({x, y});
                records << x + "," + y;
            }
            table->scrollToTop();
            hint->setText(QString("%1 个计算点  ·  表格显示 %2 个点  ·  CSV 保留全部计算点")
                              .arg(plot->points.size())
                              .arg(table->rowCount()));
        }
    } catch (const std::exception& e) {
        plot->points.clear();
        plot->line.reset();
        result->setText("等待有效输入");
        notice->setText(QString::fromUtf8(e.what()));
    }
}

bool Window::writeCsv(const QString& path) const {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    QStringList lines{"# ChemPilot 0.1 | " + mode->currentText() + " | " + source->text(),
                      "# " + parameters.join(" | "), "# " + result->text(), "# " + notice->text()};
    lines += records;
    const QByteArray data = QByteArray::fromHex("efbbbf") + lines.join("\r\n").toUtf8() + "\r\n";
    return f.write(data) == data.size() && f.commit();
}

bool Window::writePdf(const QString& path) const {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    {
        QPdfWriter writer(&f);
        writer.setResolution(96);
        writer.setPageSize(QPageSize(QPageSize::A4));
        QPainter p(&writer);
        if (!p.isActive())
            return false;
        const int w = writer.width();
        p.setPen(QColor("#153b49"));
        p.setFont(QFont("Microsoft YaHei", 15, QFont::Bold));
        p.drawText(15, 35, "ChemPilot   /   " + mode->currentText() + "   ·   研究草稿");
        p.setFont(QFont("Microsoft YaHei", 10));
        p.drawText(15, 66,
                   source->text() + "   |   " + QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        p.drawText(QRect(15, 80, w - 30, 80), Qt::TextWrapAnywhere, parameters.join("   "));
        p.drawText(15, 174, result->text());
        p.drawText(15, 200, hint->text());
        p.drawText(QRect(15, 214, w - 30, 55), Qt::TextWordWrap, notice->text());
        auto pix = plot->grab();
        p.drawPixmap(QRect(QPoint(15, 275), pix.size().scaled(w - 30, 335, Qt::KeepAspectRatio)), pix);
        int y = 635;
        auto heading = [&] {
            p.drawText(15, y, mode->currentText() + "   /   " + source->text() + "   /   未验证");
            y += 26;
            const int count = table->columnCount();
            for (int j = 0; j < count; ++j)
                p.drawText(15 + j * (w - 30) / count, y, table->horizontalHeaderItem(j)->text());
            y += 25;
        };
        heading();
        const int count = table->columnCount();
        for (int i = 0; i < table->rowCount(); ++i) {
            if (y > writer.height() - 40) {
                if (!writer.newPage())
                    return false;
                y = 36;
                heading();
            }
            for (int j = 0; j < count; ++j)
                p.drawText(15 + j * (w - 30) / count, y, table->item(i, j)->text());
            y += 22;
        }
        if (!p.end())
            return false;
    }
    return f.commit();
}

bool Window::exportDemo(const QString& folder) const {
    return centralWidget()->grab().save(folder + "/desktop.png") && writePdf(folder + "/example.pdf") &&
           writeCsv(folder + "/example.csv");
}

bool Window::selfTest(const QString& folder) {
    show();
    QApplication::processEvents();
    if (!plot->line || table->rowCount() != 6 || table->item(5, 5)->text() != "临界 · 复测")
        return false;
    const QString path = folder + "/sample.png";
    if (!photo->image.save(path) || !loadPhoto(path) || plot->line)
        return false;
    for (int i = 0; i < 6; i++) {
        role->setCurrentIndex(i == 0 ? 0 : i == 5 ? 2 : 1);
        if (i > 0 && i < 5)
            conc->setValue(10 * i);
        photo->selected(QRect(40 + (i % 3) * 218, 35 + (i / 3) * 147, 60, 50));
    }
    if (!plot->line || !source->text().startsWith("IMPORTED") || table->item(5, 5)->text() != "临界 · 复测")
        return false;
    const auto report = folder + "/test.pdf";
    if (!writePdf(report) || !writeCsv(folder + "/test.csv"))
        return false;
    QFile f(report);
    if (!f.open(QIODevice::ReadOnly) || f.read(5) != "%PDF-")
        return false;
    mode->setCurrentIndex(1);
    if (plot->points.size() != 301 || source->text() != "SIMULATED")
        return false;
    mode->setCurrentIndex(2);
    if (plot->points.size() != 481 || std::abs(plot->points[160].y - .4) > 1e-12)
        return false;
    mode->setCurrentIndex(0);
    colorModel->setCurrentIndex(1);
    if (!plot->line || plot->line->m >= 0 || !parameters.contains("model=weighted_rgb"))
        return false;
    weights[2]->setValue(0);
    return !plot->line && result->text() == "等待有效输入";
}
