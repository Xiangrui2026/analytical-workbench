#include "domain/catalog.h"
#include "window.h"
#include "workspace.h"

#include <QApplication>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateEdit>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollBar>
#include <QStandardPaths>
#include <QUrl>
#include <stdexcept>
using namespace ui;
namespace {
void fill(QTableWidget* t, QVector<Obj> rows, QStringList fields) {
    t->setRowCount(rows.size());
    int i = 0;
    for (auto o : rows) {
        QStringList cells;
        for (auto k : fields)
            cells << asText(o[k]);
        populate(t, i++, cells);
    }
    if (t->rowCount())
        t->selectRow(0);
}
void wideColumn(QTableWidget* t, int index) {
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setSectionResizeMode(index, QHeaderView::Stretch);
}
QString showTime(QString s) {
    return QDateTime::fromString(s, Qt::ISODateWithMs).toLocalTime().toString("yyyy-MM-dd hh:mm:ss");
}
} // namespace
void Workspace::libraryPage() {
    auto l = card(body);
    auto search = line({}, "搜索名称、分析物、技术或证据编号");
    l->addWidget(row({search, button("新建方法", [this] { addMethod(); }, "secondary", "plus")}));
    auto rows = db.methods();
    auto t = table({"编号", "方法名称", "分析物", "适用基质", "能力"}, rows.size(), 8);
    l->addWidget(t);
    wideColumn(t, 1);
    auto details = card(body);
    auto title = label("", "heading"), principle = label(""), limitations = label("", "muted"),
         refs = label("", "micro");
    for (auto w : {title, principle, limitations, refs})
        details->addWidget(w);
    auto current = [this, t] { return db.methods().value(t->currentRow()); };
    auto start = button(
        "应用至任务",
        [this, current] {
            auto method = current();
            auto id = method.value("profile").toString();
            if (id == "photo") {
                openPhoto();
                return;
            }
            if (p.contains("basis")) {
                tip("请先新建项目，例行批次保留原方法。", true);
                return;
            }
            if (p.contains("design") &&
                !confirm(this, "使用方法模板", "更换任务模板后重新设计，旧版本将保留。", "应用"))
                return;
            if (p.contains("design"))
                revise("选用方法 " + asText(method.value("id")));
            p["methodNote"] = asText(method.value("id")) + " " + asText(method.value("title"));
            draft("profile", id);
            draft("task", "研究 " + asText(method.value("analyte")) + "，以 " +
                              asText(method.value("title")) + " 为候选，比较定量、筛查与复核。");
            if (!id.isEmpty()) {
                const auto& m = catalog::get(id);
                draft("threshold", m.threshold);
                draft("guard", m.guard);
                p.remove("scopeReview");
            }
            if (id.isEmpty())
                p["intakeNote"] = "已带入方法信息。当前方法需另建实验模型，请先核查证据。";
            save();
            render(0);
        },
        "primary", "arrow");
    auto include = button(
        "附为研究线索",
        [this, current] {
            auto m = current();
            if (m.isEmpty())
                return;
            if (p.contains("approval") || p.contains("basis")) {
                tip("当前方案已批准，可在新版本补充来源。", true);
                return;
            }
            p["methodNote"] = asText(m.value("id")) + " " + asText(m.value("title"));
            auto sources = p.value("sources").toArray();
            for (auto str : m.value("refs").toString().split(' ', Qt::SkipEmptyParts))
                if (!db.reference(str).isEmpty() && !sources.contains(str))
                    sources.append(str);
            remember("sources", sources, "加入方法卡片 " + asText(m.value("id")));
            tip("已将方法和可解析来源附到当前项目。");
        },
        "secondary");
    details->addWidget(row({include, nullptr, start}));
    auto display = [=] {
        auto m = current();
        title->setText(m.isEmpty() ? "未找到方法" : m.value("title").toString());
        principle->setText(m.value("principle").toString());
        limitations->setText(m.value("limits").toString());
        refs->setText("依据   " + m.value("refs").toString());
        start->setEnabled(!m.value("profile").toString().isEmpty());
        include->setEnabled(!m.isEmpty());
        start->setText(m.value("profile") == "photo" ? "打开图像快检" : "应用至任务");
    };
    connect(t, &QTableWidget::currentCellChanged, t, [display](int, int, int, int) { display(); });
    int i = 0;
    for (auto m : rows) {
        QString mode = m.value("profile") == "photo"             ? "图像"
                       : m.value("profile").toString().isEmpty() ? "仅参考"
                                                                 : "可模拟";
        populate(t, i++,
                 {asText(m.value("id")), asText(m.value("title")), asText(m.value("analyte")),
                  asText(m.value("matrix")), mode});
    }
    if (!rows.isEmpty())
        t->selectRow(0);
    connect(search, &QLineEdit::textChanged, t, [t, rows, display](const QString& s) {
        int selected = -1;
        for (int i = 0; i < rows.size(); ++i) {
            bool match = QString::fromUtf8(json(rows[i])).contains(s.trimmed(), Qt::CaseInsensitive);
            t->setRowHidden(i, !match);
            if (match && selected < 0)
                selected = i;
        }
        t->setCurrentCell(selected, 0);
        display();
    });
    tip(QString("本地方法库   ·   %1 张方法卡").arg(rows.size()));
}
void Workspace::addMethod() {
    QDialog d(this);
    d.setWindowTitle("手工登记方法");
    d.setMinimumWidth(550);
    auto l = column(&d, 24);
    auto title = line(), target = line(), matrix = line(), principle = line(), ref = line();
    auto limits = memo("", 76);
    l->addWidget(label("新建参考方法", "heading"));
    l->addWidget(field("方法名称", title));
    l->addWidget(row({field("分析物及形态", target), field("样品基质", matrix)}));
    l->addWidget(field("分析原理与仪器", principle));
    l->addWidget(field("量程、前处理、干扰与条件", limits));
    l->addWidget(field("来源编号、标准或 DOI", ref));
    l->addWidget(label("新方法先登记为待验证。登记文字不会生成仪器控制指令。", "muted"));
    l->addWidget(row({nullptr, button(
                                   "保存方法",
                                   [&] {
                                       for (auto input : {title, target, matrix, principle, ref})
                                           if (input->text().trimmed().isEmpty()) {
                                               alert(&d, "请填写方法及其依据。");
                                               return;
                                           }
                                       db.addMethod({{"id", "U" + uid().left(6)},
                                                     {"title", title->text()},
                                                     {"analyte", target->text()},
                                                     {"matrix", matrix->text()},
                                                     {"principle", principle->text()},
                                                     {"limits", limits->toPlainText()},
                                                     {"refs", ref->text()},
                                                     {"profile", ""},
                                                     {"time", stamp()}});
                                       d.accept();
                                   },
                                   "primary")}));
    if (d.exec() == QDialog::Accepted)
        render();
}

void Workspace::stockPage() {
    auto l = card(body);
    auto scope = select({"真实实验室台账", "模拟试剂柜"}, inventoryDemo ? 1 : 0);
    scope->setMaximumWidth(175);
    connect(scope, &QComboBox::activated, scope, [this](int i) {
        inventoryDemo = i;
        render();
    });
    auto filter = line({}, "按名称、批号或位置过滤");
    auto stock = db.stock(inventoryDemo);
    auto importCsvBtn = button(
        "CSV 批量导入",
        [this] {
            const QString path = QFileDialog::getOpenFileName(this, "选择试剂台账 CSV 文件", {},
                                                              "CSV 表格 (*.csv);;所有文件 (*.*)");
            if (path.isEmpty())
                return;
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                tip("无法打开所选 CSV 文件。", true);
                return;
            }
            QString text = QString::fromUtf8(f.readAll());
            if (text.startsWith(QChar(0xFEFF)))
                text.remove(0, 1);
            auto splitCsvLine = [](const QString& ln) -> QStringList {
                QStringList cells;
                QString cur;
                bool inQuotes = false;
                for (int i = 0; i < ln.size(); ++i) {
                    const QChar c = ln[i];
                    if (inQuotes) {
                        if (c == '"' && i + 1 < ln.size() && ln[i + 1] == '"') {
                            cur += '"';
                            ++i;
                        } else if (c == '"') {
                            inQuotes = false;
                        } else {
                            cur += c;
                        }
                    } else if (c == '"') {
                        inQuotes = true;
                    } else if (c == ',') {
                        cells << cur.trimmed();
                        cur.clear();
                    } else {
                        cur += c;
                    }
                }
                cells << cur.trimmed();
                return cells;
            };

            const QStringList lines = text.split(QRegularExpression("\r\n|\n|\r"), Qt::SkipEmptyParts);
            if (lines.isEmpty()) {
                tip("CSV 文件为空。", true);
                return;
            }
            // Detect header row
            QMap<QString, int> col;
            const QStringList first = splitCsvLine(lines.first());
            auto normKey = [](QString h) -> QString {
                h = h.trimmed().toLower();
                if (h == "sku" || h == "编码" || h == "物料编码")
                    return "sku";
                if (h == "name" || h == "试剂" || h == "试剂名称" || h == "名称")
                    return "name";
                if (h == "lot" || h == "批号")
                    return "lot";
                if (h == "amount" || h == "qty" || h == "余量" || h == "数量")
                    return "amount";
                if (h == "unit" || h == "单位")
                    return "unit";
                if (h == "cas")
                    return "cas";
                if (h == "strength" || h == "规格" || h == "浓度" || h == "纯度")
                    return "strength";
                if (h == "expiry" || h == "有效期" || h == "有效期至")
                    return "expiry";
                if (h == "location" || h == "位置" || h == "存放位置")
                    return "location";
                return {};
            };
            bool hasHeader = false;
            for (int i = 0; i < first.size(); ++i) {
                const QString k = normKey(first[i]);
                if (!k.isEmpty()) {
                    col[k] = i;
                    hasHeader = true;
                }
            }
            if (!hasHeader) {
                // Default column order: sku,name,lot,amount,unit,cas,strength,expiry,location
                col = {{"sku", 0},      {"name", 1},   {"lot", 2},      {"amount", 3},  {"unit", 4},
                       {"cas", 5},      {"strength", 6}, {"expiry", 7}, {"location", 8}};
            }

            auto cellAt = [&](const QStringList& rowCells, const QString& key) -> QString {
                if (!col.contains(key))
                    return {};
                const int idx = col[key];
                return idx >= 0 && idx < rowCells.size() ? rowCells[idx].trimmed() : QString{};
            };

            int imported = 0, skipped = 0;
            const QString defaultExp = QDate::currentDate().addYears(1).toString(Qt::ISODate);
            for (int r = hasHeader ? 1 : 0; r < lines.size(); ++r) {
                const QStringList cells = splitCsvLine(lines[r]);
                const QString name = cellAt(cells, "name");
                bool okNum = false;
                const double amt = cellAt(cells, "amount").toDouble(&okNum);
                if (name.isEmpty() || !okNum || amt < 0) {
                    ++skipped;
                    continue;
                }
                QString sku = cellAt(cells, "sku");
                if (sku.isEmpty())
                    sku = QString("CSV-%1").arg(imported + 1, 3, 10, QChar('0'));
                QString unit = cellAt(cells, "unit");
                if (unit.isEmpty())
                    unit = "mL";
                QString exp = cellAt(cells, "expiry");
                if (exp.isEmpty())
                    exp = defaultExp;
                db.receive({{"demo", inventoryDemo},
                            {"sku", sku},
                            {"name", name},
                            {"lot", cellAt(cells, "lot")},
                            {"amount", amt},
                            {"unit", unit},
                            {"cas", cellAt(cells, "cas")},
                            {"strength", cellAt(cells, "strength")},
                            {"expiry", exp},
                            {"location", cellAt(cells, "location")}});
                ++imported;
            }
            render();
            tip(QString("已批量导入 %1 条试剂记录（跳过 %2 行无效数据）。").arg(imported).arg(skipped),
                imported == 0);
        },
        "ghost");
    importCsvBtn->setObjectName("importStockCsvBtn");
    auto tplCsvBtn = button(
        "CSV 模板",
        [this] {
            const QString out =
                QFileDialog::getSaveFileName(this, "导出试剂批量导入 CSV 模板", "chempilot_reagents_template.csv",
                                             "CSV 表格 (*.csv)");
            if (out.isEmpty())
                return;
            QFile f(out);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                tip("无法写入 CSV 模板文件。", true);
                return;
            }
            const QString sample =
                "\xEF\xBB\xBF"
                "编码,试剂,批号,余量,单位,CAS,规格,有效期,位置\n"
                "STD-NAOH-01,氢氧化钠标准溶液,20260401,500,mL,1310-73-2,0.1000 mol/L,2027-04-01,试剂柜A-01\n"
                "STD-EDTA-05,EDTA-2Na 标准溶液,20260402,500,mL,6381-92-6,0.0500 mol/L,2027-04-01,试剂柜A-02\n";
            f.write(sample.toUtf8());
            f.close();
            tip("已导出试剂 CSV 导入模板：" + QFileInfo(out).fileName());
        },
        "ghost");
    l->addWidget(row({scope, filter, button("登记入库", [this] { stockDialog(); }, "primary", "plus"), importCsvBtn,
                      tplCsvBtn}));
    if (stock.isEmpty())
        l->addWidget(label("真实台账尚无记录。可从登记入库开始，或切换到模拟试剂柜查看示例。", "muted"));
    else {
        auto t = table({"试剂", "编码", "批号", "余量", "单位", "有效期", "位置", "状态"}, stock.size(), 7);
        wideColumn(t, 0);
        l->addWidget(t);
        int i = 0;
        for (auto r : stock) {
            bool expired = r.value("expiry").toString() < QDate::currentDate().toString(Qt::ISODate);
            populate(t, i++,
                     {asText(r.value("name")), asText(r.value("sku")), asText(r.value("lot")),
                      showNumber(r.value("amount"), 8), asText(r.value("unit")), asText(r.value("expiry")),
                      asText(r.value("location")),
                      expired                            ? "已过期"
                      : r.value("amount").toDouble() > 0 ? "可用"
                                                         : "不足"});
        }
        auto detail = label("", "muted");
        connect(t, &QTableWidget::currentCellChanged, t, [detail, stock](int i, int, int, int) {
            auto r = stock.value(i);
            detail->setText(asText(r.value("name")) + "    ·    CAS " + r.value("cas").toString() +
                            "    ·    规格 " + r.value("strength").toString());
        });
        t->selectRow(0);
        connect(filter, &QLineEdit::textChanged, t, [t, stock](QString s) {
            for (int i = 0; i < stock.size(); ++i)
                t->setRowHidden(
                    i, !QString::fromUtf8(json(stock[i])).contains(s.trimmed(), Qt::CaseInsensitive));
            t->setCurrentCell(-1, -1);
        });
        auto adjust = button("盘点 / 领用", [this, t, stock] {
            if (t->currentRow() < 0) {
                tip("请选择一行试剂。", true);
                return;
            }
            auto r = stock.at(t->currentRow());
            QDialog d(this);
            d.setWindowTitle("库存变动");
            d.setMinimumWidth(420);
            auto l = column(&d, 24);
            l->addWidget(label(asText(r.value("name")), "heading"));
            auto n = numeric(0, -r.value("amount").toDouble(), 1e8, 5, asText(r.value("unit")));
            auto reason = line();
            l->addWidget(field("数量变动，领用为负，补货为正", n));
            l->addWidget(field("操作原因或关联批次", reason));
            l->addWidget(row({nullptr, button(
                                           "记录变动",
                                           [&] {
                                               db.adjust(r.value("id").toString(), n->value(),
                                                         reason->text());
                                               d.accept();
                                           },
                                           "primary")}));
            if (d.exec() == QDialog::Accepted)
                render();
        });
        l->addWidget(row({detail, adjust}));
    }
    if (p.contains("design")) {
        auto d = card(body, "当前方案备料核对",
                      "按物料编码、单位、指定母液浓度和有效期核对。中间空格忽略，单位不自动折算。纯度和证书"
                      "须人工核实。");
        auto needs = db.requirements(p.value("design").toObject(), inventoryDemo);
        auto t = table({"物料", "编码", "整批计划", "当前可用", "单位", "状态"}, needs.size(), 5);
        wideColumn(t, 0);
        int j = 0;
        for (auto v : needs) {
            auto q = v.toObject();
            populate(t, j++,
                     {asText(q.value("name")), asText(q.value("sku")), asText(q.value("qty")),
                      asText(q.value("available")), asText(q.value("unit")),
                      q.value("ok").toBool() ? "可用" : "不足"});
        }
        d->addWidget(t);
    }
    auto ledger = db.movements(inventoryDemo);
    if (!ledger.isEmpty()) {
        auto history = card(body, "最近变动");
        auto t = table({"本地时间", "物料", "批号", "变化", "单位", "原因"}, ledger.size(), 6);
        int j = 0;
        for (auto r : ledger)
            populate(t, j++,
                     {showTime(r.value("stamp").toString()), asText(r.value("name")),
                      asText(r.value("lot")), showNumber(r.value("delta"), 7), asText(r.value("unit")),
                      asText(r.value("reason"))});
        wideColumn(t, 1);
        history->addWidget(t);
    }
    tip(inventoryDemo ? "这是模拟试剂柜。用量含预留上限。" : "模拟测定不会扣减真实库存。");
}
void Workspace::stockDialog() {
    QDialog d(this);
    d.setMinimumWidth(570);
    d.setWindowTitle("登记新批次");
    auto l = column(&d, 24);
    l->addWidget(label(inventoryDemo ? "模拟试剂柜 · 新批次" : "实验室 · 新批次", "heading"));
    auto sku = line({}, "自定义编码"), name = line(), lot = line(), cas = line(), strength = line(),
         loc = line();
    auto unit = select({"mL", "g", "mg", "L", "kg", "份", "瓶"});
    auto n = numeric(0, 0, 1e8, 5);
    auto expiry = new QDateEdit(QDate::currentDate());
    expiry->setDisplayFormat("yyyy-MM-dd");
    expiry->setCalendarPopup(true);
    auto options = select({"手工输入试剂"});
    auto catalog = db.stock(true);
    QSet<QString> used;
    for (auto m : catalog) {
        auto k = m.value("sku").toString();
        if (used.contains(k))
            continue;
        used.insert(k);
        options->addItem(m.value("name").toString(), QVariant::fromValue(m));
    }
    connect(options, &QComboBox::activated, &d, [=](int) {
        auto item = options->currentData().toJsonObject();
        sku->setText(item.value("sku").toString());
        name->setText(item.value("name").toString());
        unit->setCurrentText(item.value("unit").toString());
        strength->setText(item.value("strength").toString());
    });
    l->addWidget(field("匹配物料目录或手工输入", options));
    l->addWidget(row({field("试剂名称", name), field("物料编码", sku)}));
    l->addWidget(row({field("批号", lot), field("CAS（可选）", cas)}));
    l->addWidget(row({field("数量", n), field("单位", unit), field("有效期至", expiry)}));
    l->addWidget(row({field("浓度、纯度或规格", strength), field("存放位置", loc)}));
    l->addWidget(row({nullptr, button(
                                   "登记批次",
                                   [&] {
                                       db.receive({{"demo", inventoryDemo},
                                                   {"sku", sku->text().trimmed()},
                                                   {"name", name->text().trimmed()},
                                                   {"lot", lot->text().trimmed()},
                                                   {"amount", n->value()},
                                                   {"unit", unit->currentText()},
                                                   {"cas", cas->text()},
                                                   {"strength", strength->text()},
                                                   {"expiry", expiry->date().toString(Qt::ISODate)},
                                                   {"location", loc->text()}});
                                       d.accept();
                                   },
                                   "primary")}));
    if (d.exec() == QDialog::Accepted)
        render();
}
void Workspace::historyPage() {
    auto l = card(body, "本项目事件");
    auto events = p.value("events").toArray();
    auto t = table({"时间", "版本", "操作人", "操作"}, events.size(), 9);
    int index = 0;
    for (int i = events.size() - 1; i >= 0; --i) {
        auto row = events.at(i).toObject();
        populate(t, index++,
                 {showTime(asText(row.value("at"))), asText(row.value("revision")),
                  asText(row.value("operator")), asText(row.value("text"))});
    }
    wideColumn(t, 3);
    l->addWidget(t);
    auto v = card(body, "修订快照", "旧版记录只读保留，含失败与未完成的测定。");
    auto versions = db.versions(p.value("id").toString());
    if (versions.isEmpty())
        v->addWidget(label("第一次修改方案后，旧记录会出现在这里。", "muted"));
    for (auto item : versions) {
        v->addWidget(
            row({badge("v" + asText(item.value("version")), "neutral"),
                 label(showTime(asText(item.value("stamp"))) + "   " + asText(item.value("note"))),
                 button("查看快照",
                        [this, item] {
                            auto rec = db.archived(asText(item.value("id")));
                            dialogText(this, "原始快照", QString::fromUtf8(QJsonDocument(rec).toJson()));
                        }),
                 button(
                     "另存 JSON",
                     [this, item] {
                         auto rec = db.archived(asText(item.value("id")));
                         auto dest = QFileDialog::getSaveFileName(
                             this, "另存版本", "revision-" + asText(item.value("version")) + ".json",
                             "JSON (*.json)");
                         if (dest.isEmpty())
                             return;
                         auto data = QJsonDocument(rec).toJson();
                         QSaveFile f(dest);
                         if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
                             warn("无法写入归档。");
                     },
                     "ghost")}));
    }
    v->addWidget(label("本地数据库   " + QDir::toNativeSeparators(db.path + "/pilot.sqlite"), "micro"));
}
void Workspace::openPhoto() {
    auto c = cfg();
    auto profile = c.value("profile").toString();
    bool same = profile != "acid" && profile != "hardness";
    auto tool = new Window(
        [this](Obj state, QImage img) { guard([this, state, img] { transferPhoto(state, img); }); },
        same ? c.value("threshold").toDouble() : 25, same ? c.value("guard").toDouble() : 3);
    tool->setParent(this, Qt::Window);
    tool->setWindowModality(Qt::WindowModal);
    tool->setAttribute(Qt::WA_DeleteOnClose);
    tool->setWindowTitle("ChemPilot   /   图像快检与理想模型");
    tool->show();
}
void Workspace::transferPhoto(Obj state, const QImage& img) {
    if (p.contains("approval") || p.contains("basis")) {
        alert(this, "当前方案已确认，请在新修订中加入图像，或把快检结果单独导出。");
        return;
    }
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    if (!img.save(&buf, "PNG"))
        throw std::runtime_error("无法保存图像。");
    QString digest = QCryptographicHash::hash(png, QCryptographicHash::Sha256).toHex();
    QDir dir(db.path + "/images");
    dir.mkpath(".");
    QSaveFile f(dir.filePath(digest + ".png"));
    if (!f.open(QIODevice::WriteOnly) || f.write(png) != png.size() || !f.commit())
        throw std::runtime_error("图像归档失败。");
    state["png"] = digest;
    state["at"] = stamp();
    state["sample"] = cfg()["sample"];
    state["profile"] = cfg()["profile"];
    if (p.contains("photo"))
        db.snapshot(p, "替换图像快检记录");
    remember("photo", state, "附入独立快检结果 " + digest.left(10));
    if (auto tool = qApp->activeModalWidget())
        tool->close();
    message = "已关联快检原图与数据。图像结果单独报告。";
    render();
}
