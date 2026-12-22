#include "domain/catalog.h"
#include "report.h"
#include "workspace.h"

#include <QFileDialog>
#include <QHeaderView>
#include <QJsonDocument>
#include <QMessageBox>
#include <QScrollBar>
#include <QTimer>
#include <cmath>
#include <stdexcept>

using namespace ui;

namespace {
QTableWidget* recipeTable(const Arr& rows, bool actual) {
    auto t =
        table(actual ? QStringList{"工作液", "移取 mL", "定容 mL", "计算值", "使用值", "单位", "偏差 %"}
                     : QStringList{"工作液", "母液浓度", "移取 mL", "定容 mL", "目标浓度", "单位"},
              rows.size(), 7);
    int i = 0;
    for (auto v : rows) {
        auto r = v.toObject();
        if (actual)
            populate(t, i++,
                     {asText(r.value("label")), showNumber(r.value("actual"), 7),
                      showNumber(r.value("volume"), 7), showNumber(r.value("calculated"), 7),
                      showNumber(r.value("use"), 7), asText(r.value("unit")),
                      showNumber(r.value("deviation"), 4)});
        else
            populate(t, i++,
                     {asText(r.value("label")), showNumber(r.value("strength")),
                      showNumber(r.value("transfer"), 7), showNumber(r.value("final")),
                      showNumber(r.value("target")), asText(r.value("unit"))});
    }
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    return t;
}
void sopList(QVBoxLayout* layout, QStringList lines) {
    int i = 0;
    for (const auto& text : lines) {
        auto no = badge(QString("%1").arg(++i, 2, 10, QChar('0')), "neutral");
        auto w = label(text);
        layout->addWidget(row({no, w}, 14));
    }
}
QString formName(const QString& stage, const Obj& p) {
    return stage == "batch" ? stage + QString::number(p.value("runs").toArray().size()) : stage;
}
} // namespace
void Workspace::labsheet(QVBoxLayout* where, const QString& stage, int count, const Obj& trial) {
    const bool pilot = !trial.isEmpty();
    const auto design = (pilot ? trial : p).value("design").toObject();
    const bool prep = stage == "prep";
    Arr records = design[prep ? "rows" : "manual"].toArray();
    if (records.isEmpty())
        return;
    bool optical = false;
    for (auto r : records)
        if (r.toObject().contains("fields"))
            optical = true;
    const bool composed = (pilot ? trial : p).value("config").toObject()["profile"] == "composed";
    where->addWidget(
        label(!prep && composed
                  ? "外标按行输入对应组分的原始响应，滴定依次填初读、终读、空白（mL）。空白为零也请填 0。"
              : prep    ? "请填写实际移取量、定容体积与独立标定后的使用浓度。"
              : optical ? "按每行标明的次序填写三列。光度输入吸光度，峰位填 "
                          "nm。滴定依次填初读、终读、空白，单位 mL。空白为零也请填 0。"
                        : "每行记录一次独立滴定，使用 mL。空白即使为零也须填写。",
              "muted"));
    auto key = formName(stage, p);
    auto storage = pilot ? "pilotEntries" : "entries";
    int n = count * records.size();
    entryTable = table(prep      ? QStringList{"工作液", "单位", "实际移取 / mL", "实际定容 / mL", "标定值"}
                       : optical ? QStringList{"平行", "读数顺序", "读数 1", "读数 2", "读数 3"}
                                 : QStringList{"平行", "滴定样", "初读", "终读", "空白"},
                       n, 9);
    auto t = entryTable;
    t->setObjectName("manualTable");
    t->setSelectionBehavior(QAbstractItemView::SelectItems);
    t->setEditTriggers(QAbstractItemView::AllEditTriggers);
    t->setProperty("rows", records);
    t->setProperty("isPrep", prep);
    auto draftRows = p.value(storage).toObject()[key].toArray();
    for (int i = 0; i < n; ++i) {
        auto r = records.at(i % records.size()).toObject();
        auto cells = draftRows.at(i).toArray();
        QStringList items =
            prep ? QStringList{asText(r.value("label")), asText(r.value("unit"))}
                 : QStringList{QString::number(stage == "batch" ? p.value("runs").toArray().size() + 1
                                                                : i / records.size() + 1),
                               asText(r.value("label"))};
        items << cells.at(0).toString() << cells.at(1).toString() << cells.at(2).toString();
        populate(t, i, items, 2);
        if (r.contains("fields") && r.value("fields").toArray().size() == 2) {
            t->item(i, 4)->setFlags(Qt::NoItemFlags);
            t->item(i, 4)->setText("—");
        }
    }
    t->horizontalHeader()->setSectionResizeMode(prep ? 0 : 1, QHeaderView::ResizeToContents);
    connect(t, &QTableWidget::cellChanged, t, [this, t, key, storage](int, int) {
        Arr data;
        for (int i = 0; i < t->rowCount(); ++i)
            data.append(Arr{t->item(i, 2)->text(), t->item(i, 3)->text(), t->item(i, 4)->text()});
        Obj entries = p.value(storage).toObject();
        entries[key] = data;
        p[storage] = entries;
        autosave.start();
    });
    where->addWidget(t);
}
Arr Workspace::manualRows(int count) const {
    if (!entryTable)
        throw std::runtime_error("请先打开人工记录表。");
    bool prep = entryTable->property("isPrep").toBool();
    auto rows = entryTable->property("rows").toJsonArray();
    auto keys = prep ? QStringList{"transfer", "final", "standard"} : QStringList{"start", "end", "blank"};
    Arr result;
    if (!entryTable || entryTable->rowCount() != count * rows.size())
        throw std::runtime_error("人工读数表尚未就绪。");
    for (int rep = 0; rep < count; ++rep) {
        Obj record;
        for (int i = 0; i < rows.size(); ++i) {
            Obj entry;
            int rowNo = rep * rows.size() + i;
            const auto def = rows.at(i).toObject();
            const auto fields = def.contains("fields") ? strings(def.value("fields").toArray()) : keys;
            for (int j = 0; j < fields.size(); ++j) {
                bool ok = false;
                double v = entryTable->item(rowNo, j + 2)->text().trimmed().toDouble(&ok);
                if (!ok || !std::isfinite(v)) {
                    entryTable->setCurrentCell(rowNo, j + 2);
                    throw std::runtime_error(QString("第 %1 行的 %2 缺失或不是有效数值。")
                                                 .arg(rowNo + 1)
                                                 .arg(entryTable->horizontalHeaderItem(j + 2)->text())
                                                 .toStdString());
                }
                entry[fields[j]] = v;
            }
            record[asText(rows.at(i).toObject()["key"])] = entry;
        }
        result.append(record);
    }
    return result;
}
bool Workspace::pilotSelectionActive() const {
    const auto state = p.value("designerWork").toObject().value("state").toObject();
    const auto stage = state.value("stage").toString();
    return !manualEditor && !showBrief &&
           (stage == "pilot" || stage == "manualPrep" || stage == "manualPre" || stage == "manualVerify") &&
           state.value("inputHash") == hashOf(cfg());
}

void Workspace::choosePilot(const Obj& state, QString mode) {
    if (!pilotSelectionActive() || state.value("stage") != "pilot")
        throw std::runtime_error("请先查看当前仿真结果。");
    Obj nextState = state;
    if (mode != "manual") {
        auto trial = nextState.value("trial").toObject();
        auto tCfg = trial.value("config").toObject();
        if (!promptTestDriverParams("预实验", tCfg))
            return;
        trial["config"] = tCfg;
        nextState["trial"] = trial;
    }
    designTurn({{"state", nextState}, {"pilotMode", mode}});
    tip(mode == "manual" ? "正在生成配液与预实验记录表…" : "正在模拟配液、预实验及独立验证…");
}
void Workspace::choosePilotModes(const Obj& state, QString prepMode, QString titMode) {
    if (!pilotSelectionActive() || state.value("stage") != "pilot")
        throw std::runtime_error("请先查看当前仿真结果。");
    Obj nextState = state;
    if (prepMode == "auto" || titMode == "auto") {
        auto trial = nextState.value("trial").toObject();
        auto tCfg = trial.value("config").toObject();
        if (!promptTestDriverParams("预实验", tCfg))
            return;
        trial["config"] = tCfg;
        nextState["trial"] = trial;
    }
    designTurn({{"state", nextState},
                {"prepMode", prepMode},
                {"titrationMode", titMode},
                {"uvVisMode", "instrument_sim"}});
    tip(prepMode == "manual" ? "正在生成手动配液记录表（后续仪器测定将按所选模式执行）…"
        : titMode == "manual" ? "正在执行自动仪器配液（模拟接口），完成后进入手动滴定…"
                              : "正在模拟配液、预实验及独立验证…");
}
void Workspace::beginnerSopCard(QVBoxLayout* host, const Obj& design, const QString& stageFilter,
                                bool startCollapsed, const Obj& exportSource) {
    const auto allSteps = design.value("beginnerSopGuide").toArray();
    if (allSteps.isEmpty())
        return;
    Arr filtered;
    for (const auto& item : allSteps) {
        const auto obj = item.toObject();
        const auto st = obj.value("stage").toString();
        if (stageFilter.isEmpty() || st == stageFilter || st == "qc" ||
            obj.value("source").toString() == "ai_guided")
            filtered.append(obj);
    }
    if (filtered.isEmpty())
        filtered = allSteps;

    auto box = card(host, "手把手一对一基元操作指南（零基础向导）",
                    "按步骤对应玻璃仪器逐条操作即可完成实验；支持一键导出打印版《操作指南 PDF》。");
    auto holder = new QWidget;
    auto list = new QVBoxLayout(holder);
    list->setContentsMargins(0, 4, 0, 0);
    list->setSpacing(10);
    int displayIdx = 0;
    for (const auto& item : filtered) {
        const auto s = item.toObject();
        ++displayIdx;
        auto stepFrame = new QFrame;
        stepFrame->setStyleSheet(
            "QFrame { background:#F8FAFC; border:1px solid #E2E8F0; border-radius:10px; }");
        auto sl = new QVBoxLayout(stepFrame);
        sl->setContentsMargins(14, 12, 14, 12);
        sl->setSpacing(6);

        QList<QWidget*> headWidgets{
            badge(QStringLiteral("第 %1 步").arg(displayIdx), "ok"),
            label(s.value("title").toString(), "heading"),
        };
        if (s.value("source").toString() == "ai_guided")
            headWidgets << badge("AI 专属指导", "info");
        headWidgets << nullptr;
        sl->addWidget(row(headWidgets, 8));

        const auto glass = s.value("glassware").toString();
        if (!glass.isEmpty()) {
            auto gLbl = label("对应器材与玻璃仪器：" + glass, "micro");
            gLbl->setStyleSheet("color:#0F766E; background:#F0FDFA; border:1px solid #CCFBF1; "
                                "border-radius:6px; padding:4px 9px;");
            gLbl->setWordWrap(true);
            sl->addWidget(gLbl);
        }

        auto act = label(s.value("action").toString(), "body");
        act->setWordWrap(true);
        sl->addWidget(act);

        const auto tipText = s.value("tip").toString();
        if (!tipText.isEmpty()) {
            auto tipLbl = label("避坑提示：" + tipText, "micro");
            tipLbl->setStyleSheet("color:#92400E; background:#FFFBEB; border:1px solid #FDE68A; "
                                  "border-radius:6px; padding:5px 9px;");
            tipLbl->setWordWrap(true);
            sl->addWidget(tipLbl);
        }
        const auto chkText = s.value("check").toString();
        if (!chkText.isEmpty()) {
            auto chkLbl = label("完成核对：" + chkText, "micro");
            chkLbl->setStyleSheet("color:#065F46; background:#ECFDF5; border:1px solid #A7F3D0; "
                                  "border-radius:6px; padding:5px 9px;");
            chkLbl->setWordWrap(true);
            sl->addWidget(chkLbl);
        }
        const auto fillText = s.value("fillGuide").toString();
        if (!fillText.isEmpty()) {
            auto fillLbl = label("填表指引：" + fillText, "micro");
            fillLbl->setStyleSheet("color:#0F766E; background:#E6F4F1; border:1px solid #99F6E4; "
                                   "border-radius:6px; padding:5px 9px; font-weight:600;");
            fillLbl->setWordWrap(true);
            sl->addWidget(fillLbl);
        }
        list->addWidget(stepFrame);
    }
    holder->setVisible(!startCollapsed);
    auto toggle = button(
        startCollapsed ? QStringLiteral("展开一对一指南（共 %1 步）").arg(filtered.size()) : "收起操作指南",
        []() {}, "ghost");
    QObject::connect(toggle, &QPushButton::clicked, toggle, [toggle, holder, count = filtered.size()] {
        const bool next = !holder->isVisible();
        holder->setVisible(next);
        toggle->setText(next ? "收起操作指南" : QStringLiteral("展开一对一指南（共 %1 步）").arg(count));
    });
    auto exportPdf = button(
        "导出操作指南 PDF",
        [this, design, exportSource] {
            auto dest = QFileDialog::getSaveFileName(this, "导出实验操作指南 PDF",
                                                     "ChemPilot-操作指南-SOP.pdf", "PDF 文档 (*.pdf)");
            if (dest.isEmpty())
                return;
            Obj snap = exportSource.isEmpty() ? p : exportSource;
            if (!snap.contains("design"))
                snap["design"] = design;
            if (report::sop(snap, dest))
                tip("已导出操作指南 PDF：" + dest);
            else
                QMessageBox::warning(this, "导出失败", "无法写入 PDF 文件，请检查目标路径是否被占用。");
        },
        "secondary", "file");
    exportPdf->setObjectName("exportSopGuidePdf");
    box->addWidget(row({toggle, exportPdf, nullptr}, 10));
    box->addWidget(holder);
}
void Workspace::precisionEstimateCard(QVBoxLayout* host, const Obj& design, const Obj& config) {
    const auto est = design.value("precisionEstimate").toObject();
    if (est.isEmpty())
        return;
    auto box = card(host, "后台动态模拟精度估算（Monte-Carlo · k=2）",
                    "后台自动运行 L4 动态物理仿真（滴定滞后过冲 / 杂散光非线性 / 称样移液误差传播），实时评估预计精度与误差瓶颈。");
    auto holder = new QWidget;
    auto inner = new QVBoxLayout(holder);
    inner->setContentsMargins(0, 0, 0, 0);
    inner->setSpacing(10);

    auto populate = [inner](const Obj& data) {
        while (auto* item = inner->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
        const double bias = data.value("predictedBiasPct").toDouble();
        const double rsd = data.value("predictedRsdPct").toDouble();
        const double uExp = data.value("expandedUncertaintyPct").toDouble();
        const int trials = data.value("trials").toInt(48);
        const QString grade = data.value("gradeZh").toString();
        const QString tone = uExp <= 1.5 ? "ok" : uExp <= 4.0 ? "warn" : "bad";

        auto makeChip = [](const QString& title, const QString& val, const QString& sub) {
            auto f = new QFrame;
            f->setStyleSheet("QFrame { background:#F8FAFC; border:1px solid #E2E8F0; border-radius:10px; }");
            auto fl = new QVBoxLayout(f);
            fl->setContentsMargins(12, 10, 12, 10);
            fl->setSpacing(2);
            fl->addWidget(label(title, "micro"));
            fl->addWidget(label(val, "heading"));
            fl->addWidget(label(sub, "micro"));
            return static_cast<QWidget*>(f);
        };
        inner->addWidget(row({makeChip("预计系统偏差", QString::number(bias, 'f', 2) + " %", "含动态过冲/杂散光"),
                              makeChip("预计精密度 RSD", QString::number(rsd, 'f', 2) + " %",
                                       QStringLiteral("N = %1 次动态模拟").arg(trials)),
                              makeChip("扩展不确定度 U", "±" + QString::number(uExp, 'f', 2) + " %", "k = 2（95% 置信）")},
                             12));
        inner->addWidget(row({badge(grade, tone), badge("SIMULATED · 动态预估", "info"),
                              label("主要误差瓶颈：" + data.value("dominantSourceZh").toString(), "heading"),
                              nullptr},
                             8));
        QStringList parts;
        for (const auto& bItem : data.value("breakdown").toArray()) {
            const auto bObj = bItem.toObject();
            parts << QStringLiteral("%1 %2%").arg(bObj.value("source").toString()).arg(bObj.value("pct").toDouble(), 0, 'f', 0);
        }
        if (!parts.isEmpty())
            inner->addWidget(label("方差贡献分解：" + parts.join("   ·   "), "muted"));
        const auto actSum = data.value("activitySummary").toObject();
        if (!actSum.isEmpty() && !actSum.value("summaryZh").toString().isEmpty()) {
            inner->addWidget(row({badge(actSum.value("labelZh").toString("活度修正"), "good"),
                                  label(actSum.value("summaryZh").toString(), "micro"), nullptr},
                                 8));
        }
        const auto optTip = data.value("optimizationTipZh").toString();
        if (!optTip.isEmpty()) {
            auto tipLbl = label(optTip, "micro");
            tipLbl->setStyleSheet("color:#0F766E; background:#F0FDFA; border:1px solid #CCFBF1; "
                                  "border-radius:6px; padding:6px 10px;");
            tipLbl->setWordWrap(true);
            inner->addWidget(tipLbl);
        }
    };
    populate(est);
    box->addWidget(holder);

    auto rerun = button(
        "后台高精度重算（N=120）",
        [this, config, populate] {
            if (lab.busy())
                return;
            tip("正在后台运行 N=120 次动态物理仿真估算精度…");
            request("estimate_precision", {{"config", config}, {"trials", 120}},
                    [this, populate](Obj fresh) {
                        populate(fresh);
                        tip("后台动态模拟精度估算已更新（N=120）。");
                    });
        },
        "secondary", "chart");
    rerun->setObjectName("rerunPrecisionSim");
    box->addWidget(row({rerun, label(est.value("disclaimer").toString(), "micro"), nullptr}, 10));
}
Arr Workspace::standardizationsForPrep() const {
    Arr out;
    const auto saved = p.value("stdResults").toObject();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (it.value().toObject().value("ok").toBool())
            out.append(it.value());
    return out;
}
void Workspace::standardizationCard(QVBoxLayout* host, const Obj& design, const Obj& config) {
    const auto specs = design.value("standardizationSpecs").toArray();
    Arr needed;
    for (const auto& item : specs)
        if (item.toObject().value("needsStandardization").toBool(true))
            needed.append(item);
    if (needed.isEmpty())
        return;
    const bool manualPrep = config.value("prepMode") == "manual";
    auto box = card(host, "滴定液标定（配液中的必要步骤）",
                    manualPrep ? "手动配液：用基准物质标定滴定液，填入 3 次平行结果后点「计算标定浓度并回填」。"
                               : "自动配液：机器会用基准物质自动完成标定；也可先点「一键自动标定」预览结果。",
                    "card");
    box->setSpacing(10);
    for (const auto& item : needed) {
        const auto spec = item.toObject();
        const QString sku = spec.value("sku").toString(spec.value("key").toString());
        const QString key = spec.value("key").toString(sku);
        auto sub = new QFrame;
        sub->setObjectName("stepsStrip");
        auto sl = column(sub, 12, 8);
        auto modeSel = select({"自动机器标定（模拟接口）", "手动滴定标定（人工 SOP）"}, manualPrep ? 1 : 0);
        modeSel->setObjectName("stdMode_" + sku);
        modeSel->setMaximumWidth(260);
        sl->addWidget(row({label(spec.value("name").toString() + "  ·  目标 " +
                                     showNumber(spec.value("targetMmolL")) + " mmol/L",
                                 "heading"),
                           nullptr, modeSel},
                          8));
        sl->addWidget(label("基准物：" + spec.value("primaryStandard").toString() + "  ·  推荐称量约 " +
                                showNumber(spec.value("recommendedMassMg"), 5) + " mg  ·  预计耗 " +
                                showNumber(spec.value("expectedVolumeMl")) + " mL",
                            "body"));
        sl->addWidget(label("指示剂：" + spec.value("indicator").toString() + "    终点：" +
                                spec.value("endpoint").toString(),
                            "muted"));
        sl->addWidget(label("计算：" + spec.value("formulaText").toString(), "micro"));
        auto resultBox = new QWidget;
        auto rl = column(resultBox, 0, 6);
        auto showResult = [this, rl](const Obj& r) {
            while (auto it = rl->takeAt(0)) {
                if (it->widget())
                    it->widget()->deleteLater();
                delete it;
            }
            if (r.isEmpty())
                return;
            const bool ok = r.value("ok").toBool();
            const QString origin = r.value("origin").toString();
            rl->addWidget(row({badge(ok ? "标定通过" : "标定未通过", ok ? "good" : "warning"),
                               badge(origin == "SIMULATED" ? "SIMULATED · 模拟接口" : "MANUAL · 未验证",
                                     "neutral"),
                               label("实测浓度 " + showNumber(r.value("meanMmolL"), 6) + " mmol/L  ·  RSD " +
                                         showNumber(r.value("rsdPct"), 3) + " %",
                                     "body"),
                               nullptr},
                              8));
            if (!r.value("summary").toString().isEmpty())
                rl->addWidget(label(r.value("summary").toString(), "micro"));
        };
        showResult(p.value("stdResults").toObject().value(sku).toObject());
        sl->addWidget(resultBox);

        auto store = [this, sku, key, showResult](Obj r) {
            auto all = p.value("stdResults").toObject();
            all[sku] = r;
            remember("stdResults", all, "记录滴定液标定 " + sku);
            showResult(r);
            if (r.value("ok").toBool() && entryTable && entryTable->property("isPrep").toBool()) {
                const auto rows = entryTable->property("rows").toJsonArray();
                for (int idx = 0; idx < rows.size() && idx < entryTable->rowCount(); ++idx) {
                    const auto rowObj = rows.at(idx).toObject();
                    if (rowObj.value("key").toString() == key || rowObj.value("sku").toString() == sku) {
                        if (auto cell = entryTable->item(idx, 4))
                            cell->setText(showNumber(r.value("meanMmolL"), 6));
                        tip("已将标定实测浓度 " + showNumber(r.value("meanMmolL"), 6) +
                            " mmol/L 自动回填至下方配液表。");
                        break;
                    }
                }
            }
        };

        auto autoPane = new QWidget;
        auto autoL = column(autoPane, 0, 6);
        auto autoBtn = button(
            "一键自动标定并回填浓度",
            [this, config, sku, store] {
                request("standardize_titrant", {{"config", config}, {"sku", sku}, {"mode", "auto"}},
                        [store](Obj r) { store(r); });
            },
            "primary", "play");
        autoBtn->setObjectName("stdAuto_" + sku);
        autoL->addWidget(row({autoBtn, nullptr}));

        auto manualPane = new QWidget;
        auto manL = column(manualPane, 0, 8);
        auto grid = new QTableWidget(3, 2);
        grid->setObjectName("stdTable_" + sku);
        grid->setHorizontalHeaderLabels({"基准物实际质量 (mg)", "滴定净耗体积 (mL)"});
        grid->setVerticalHeaderLabels({"平行 1", "平行 2", "平行 3"});
        grid->setMaximumHeight(150);
        grid->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        const auto prev = p.value("stdResults").toObject().value(sku).toObject().value("replicates").toArray();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 2; ++j) {
                const auto rep = prev.at(i).toObject();
                const auto v = rep.value(j == 0 ? "massMg" : "volumeMl");
                grid->setItem(i, j, new QTableWidgetItem(v.isDouble() ? showNumber(v, 8) : QString{}));
            }
        manL->addWidget(grid);
        auto calc = button(
            "计算标定浓度并回填",
            [this, config, sku, grid, store] {
                Arr reps;
                for (int i = 0; i < 3; ++i) {
                    Obj rep;
                    for (int j = 0; j < 2; ++j) {
                        bool ok = false;
                        const double v = grid->item(i, j)->text().trimmed().toDouble(&ok);
                        if (!ok || !std::isfinite(v) || v <= 0) {
                            grid->setCurrentCell(i, j);
                            throw std::runtime_error(
                                QString("平行 %1 的「%2」缺失或不是有效正数。")
                                    .arg(i + 1)
                                    .arg(grid->horizontalHeaderItem(j)->text())
                                    .toStdString());
                        }
                        rep[j == 0 ? "massMg" : "volumeMl"] = v;
                    }
                    reps.append(rep);
                }
                request("standardize_titrant",
                        {{"config", config}, {"sku", sku}, {"mode", "manual"}, {"replicates", reps}},
                        [store](Obj r) { store(r); });
            },
            "primary", "check");
        calc->setObjectName("stdCalc_" + sku);
        auto sopBtn = button(
            "导出标定 SOP PDF",
            [this, design] {
                auto dest = QFileDialog::getSaveFileName(this, "导出标定 SOP PDF", "ChemPilot-标定-SOP.pdf",
                                                         "PDF 文档 (*.pdf)");
                if (dest.isEmpty())
                    return;
                Obj snap = p;
                if (!snap.contains("design"))
                    snap["design"] = design;
                if (!report::sop(snap, dest))
                    throw std::runtime_error("无法写入 PDF 文件，请检查目标路径。");
                tip("已导出标定 SOP：" + dest);
            },
            "secondary", "file");
        manL->addWidget(row({calc, sopBtn, nullptr}));
        auto steps = new QWidget;
        auto stl = column(steps, 0, 4);
        int n = 0;
        for (const auto& s : spec.value("sopSteps").toArray()) {
            const auto o = s.toObject();
            stl->addWidget(label(QString("%1. %2：%3").arg(++n).arg(o.value("title").toString(),
                                                              o.value("action").toString()),
                                 "muted"));
            if (!o.value("fillGuide").toString().isEmpty())
                stl->addWidget(label("   → " + o.value("fillGuide").toString(), "status"));
        }
        steps->hide();
        auto toggle = button("展开标定操作步骤", [] {}, "ghost");
        connect(toggle, &QPushButton::clicked, toggle, [toggle, steps] {
            steps->setVisible(steps->isHidden());
            toggle->setText(steps->isHidden() ? "展开标定操作步骤" : "收起标定操作步骤");
        });
        manL->addWidget(toggle);
        manL->addWidget(steps);

        autoPane->setVisible(!manualPrep);
        manualPane->setVisible(manualPrep);
        connect(modeSel, &QComboBox::currentIndexChanged, modeSel, [autoPane, manualPane](int idx) {
            autoPane->setVisible(idx == 0);
            manualPane->setVisible(idx == 1);
        });
        sl->addWidget(autoPane);
        sl->addWidget(manualPane);
        box->addWidget(sub);
    }
}
void Workspace::pilotPage(const Obj& state) {
    const auto phase = state.value("stage").toString();
    const auto trial = state.value("trial").toObject();
    const auto d = trial.value("design").toObject(), cfg = trial.value("config").toObject();
    const bool choice = phase == "pilot", prep = phase == "manualPrep", verify = phase == "manualVerify";
    auto selection = state.value("selection").toObject();
    const auto selected = state.value("overview").toArray().at(selection.value("index").toInt()).toObject();
    auto banner =
        card(body, asText(selected.value("name")) + "    ·    " + asText(selected.value("technique")),
             asText(selection.value("reason")), "mint");
    auto pause = button(
        "返回需求",
        [this] {
            showBrief = true;
            render(0);
        },
        "ghost");
    auto sop = button(
        "查看预实验 SOP",
        [this, trial, d] {
            Obj view = trial;
            auto c = view.value("config").toObject();
            c["prepMode"] = "manual";
            c["titMode"] = "manual";
            c["uvMode"] = "manual";
            view["config"] = c;
            auto procedure = d;
            procedure["sop"] = d.value("manualVariant").toObject().value("sop");
            view["design"] = procedure;
            QStringList text;
            for (auto item : d.value("rows").toArray()) {
                auto r = item.toObject();
                text << asText(r.value("label")) + "    移取 " + asText(r.value("transfer")) +
                            " mL，定容至 " + asText(r.value("final")) + " mL，目标 " +
                            asText(r.value("target")) + " " + asText(r.value("unit"));
            }
            dialogText(this, "人工预实验 SOP · 研究演练",
                       text.join("\n") + "\n\n" + report::steps(view).join("\n\n"));
        },
        "secondary", "file");
    if (choice) {
        const auto overview = state.value("overview").toArray();
        const auto verifiedList = state.value("verifiedMethods").toArray();
        const auto candStatus = state.value("candidateStatus").toObject();
        const int curIdx = selection.value("index").toInt();
        const int aiPref = state.value("aiPreferredIndex").toInt(curIdx);
        const bool userPicked = selection.value("by").toString() == "user";

        QList<QWidget*> bannerRow{badge(userPicked ? "用户自选方案" : "AI 推荐方案", "good")};
        const auto vCtx = state.value("vectorContext").toObject();
        const int memCount = vCtx.value("userStandards").toArray().size() +
                             vCtx.value("iterationLessons").toArray().size() +
                             vCtx.value("onlineLiterature").toArray().size();
        if (memCount > 0)
            bannerRow << badge(QString("已注入经验与标准记忆（%1 条）").arg(memCount), "good");
        bannerRow << nullptr << sop << pause;
        banner->addWidget(row(bannerRow, 8));
        if (overview.size() > 1) {
            auto candBox = new QFrame;
            candBox->setObjectName("stepsStrip");
            auto cl = column(candBox, 10, 6);
            cl->addWidget(label("候选方法与预实验状态（可全测使全部可复用，或仅测当前选中 1 套）", "field"));
            for (int i = 0; i < overview.size(); ++i) {
                const auto item = overview.at(i).toObject();
                if (!item.value("eligible").toBool(true))
                    continue;
                QString st = candStatus.value(QString::number(i)).toString();
                if (st.isEmpty()) {
                    for (const auto& vm : verifiedList) {
                        const auto vo = vm.toObject();
                        if (vo.value("index").toInt(-1) == i) {
                            st = vo.value("status").toString();
                            break;
                        }
                    }
                }
                const QString stLabel = st == "verified"       ? "已验证·可复用"
                                        : st == "photo_pending" ? "待传照片"
                                        : st == "failed"        ? "未通过·不可复用"
                                                                : "未预实验·不可复用";
                const QString stStyle = st == "verified"       ? "good"
                                        : st == "photo_pending" ? "neutral"
                                                                : "warning";
                QList<QWidget*> cols{
                    label(asText(item.value("name")) + "  ·  " + asText(item.value("technique")), "body"),
                    badge("偏差 " + showNumber(item.value("worst"), 3) + "%", "neutral"),
                    badge(stLabel, stStyle),
                };
                if (i == aiPref)
                    cols << badge("AI 推荐", "good");
                cols << nullptr;
                if (i == curIdx) {
                    cols << badge("当前已选", "good");
                } else {
                    auto pickBtn = button(
                        "选用此方法",
                        [this, state, i] { designTurn({{"state", state}, {"selectCandidate", i}}); },
                        "secondary");
                    pickBtn->setObjectName("pickCandidate_" + QString::number(i));
                    cols << pickBtn;
                }
                cl->addWidget(row(cols, 8));
            }
            banner->addWidget(candBox);
        }

        const auto execModes = d.value("executionModes").toObject();
        const auto resolved = catalog::resolve(cfg);
        const bool hasTit = execModes.contains("hasTitration") ? execModes.value("hasTitration").toBool()
                                                               : resolved.hasTitration();
        const bool hasUv = execModes.contains("hasUvVis") ? execModes.value("hasUvVis").toBool()
                                                          : resolved.hasOptics();
        const bool requiresPhoto = execModes.value("colorimetricRequiresPhoto").toBool();

        if (requiresPhoto) {
            const bool hasPhoto = p.contains("photo") && !p.value("photo").toObject().isEmpty();
            auto gate = card(body, "手机比色 · 必须上传照片分析",
                             "手机比色方案必须先上传并分析实拍比色照片，不能用自动模拟代替实拍。", "card");
            gate->setObjectName("colorPhotoGate");
            gate->addWidget(row({badge(hasPhoto ? "已关联照片分析结果" : "待上传比色照片",
                                       hasPhoto ? "good" : "warning"),
                                 nullptr}));
            if (hasPhoto)
                gate->addWidget(label("当前照片结果：" + p.value("photo").toObject().value("result").toString(),
                                      "body"));
            auto openColor = button("上传照片 / 打开 Smart Color 图像分析", [this] { openSmartColor(); },
                                    hasPhoto ? "secondary" : "primary", "photo");
            openColor->setObjectName("openColorGateBtn");
            auto submitPhoto = button(
                "使用照片结果继续预实验",
                [this, state] {
                    designTurn({{"state", state}, {"photoResult", p.value("photo").toObject()}});
                },
                "primary", "check");
            submitPhoto->setObjectName("submitColorPhoto");
            submitPhoto->setEnabled(hasPhoto);
            gate->addWidget(row({openColor, submitPhoto, nullptr}, 10));
            action(
                "使用照片结果继续",
                [this, state] {
                    designTurn({{"state", state}, {"photoResult", p.value("photo").toObject()}});
                },
                hasPhoto, "check");
            tip(hasPhoto ? "已关联比色照片结果，点右下角继续。" : "请先点「上传照片 / 打开 Smart Color 图像分析」。");
        } else {
            auto prepSel = select({"自动仪器配液（模拟接口）", "手动配液（人工 SOP）"});
            prepSel->setObjectName("pilotPrepMode");
            auto titSel = select({"自动仪器滴定（模拟接口）", "手动滴定（人工 SOP）"});
            titSel->setObjectName("pilotTitMode");
            QList<QWidget*> modeControls{field("① 配液方式", prepSel)};
            if (hasTit) {
                modeControls << field("② 滴定方式", titSel);
            } else {
                delete titSel;
                titSel = nullptr;
            }
            const auto shortages = state.value("stockShortageRecommendations").toArray();
        if (!shortages.isEmpty()) {
            auto warnCard = card(body, "缺料好方案保留提示（未丢弃）",
                                 "以下候选方案在化学与量程上完全可行，仅因当前试剂库缺料暂未自动执行；补齐库存后即可启用。");
            for (const auto& sItem : shortages) {
                const auto so = sItem.toObject();
                warnCard->addWidget(row(
                    {badge("缺试剂", "warn"),
                     label(so.value("name").toString() + "（" + so.value("method").toString() + "）：" +
                               so.value("note").toString(),
                           "body"),
                     nullptr},
                    8));
            }
            warnCard->addWidget(row({button("前往试剂库存补料", [this] { go(9); }, "secondary"), nullptr}));
        }
        auto modeBox = card(body, "选择预实验执行方式（可自由组合）",
                                "配液与滴定可独立选择自动模拟或人工 SOP；UV-Vis 始终为仪器测定（模拟接口）。");
            modeBox->addWidget(row(modeControls, 14));
            if (hasUv) {
                auto uvBadge = badge("UV-Vis 仪器测定（模拟接口 · 固定仪器）", "good");
                uvBadge->setObjectName("pilotUvBadge");
                modeBox->addWidget(row({label("UV-Vis 通道", "field", false), uvBadge, nullptr}));
            }
            auto startMixed = button(
                "仅对当前选中做预实验",
                [this, state, prepSel, titSel] {
                    choosePilotModes(state, prepSel->currentIndex() == 1 ? "manual" : "auto",
                                     titSel && titSel->currentIndex() == 1 ? "manual" : "auto");
                },
                "primary", "play");
            startMixed->setObjectName("startPilotWithModes");
            auto pilotAllBtn = button(
                "全部候选做预实验（完整设计）",
                [this, state] {
                    designTurn({{"state", state}, {"pilotAll", true}});
                    tip("正在对全部可用候选方法运行预实验与 3 档独立验证，完成后均可在复用页自由切换…");
                },
                "secondary", "play");
            pilotAllBtn->setObjectName("pilotAllBtn");
            auto manual = button(
                "全人工 SOP 预实验", [this, state] { choosePilot(state, "manual"); }, "secondary", "file");
            manual->setObjectName("manualPilot");
            auto automatic =
                button("全自动模拟预实验", [this, state] { choosePilot(state, "auto"); }, "secondary", "play");
            automatic->setObjectName("autoPilot");
            QList<QWidget*> primaryBtns{startMixed};
            if (overview.size() > 1)
                primaryBtns << pilotAllBtn;
            else
                delete pilotAllBtn;
            primaryBtns << nullptr;
            modeBox->addWidget(row(primaryBtns, 8));
            modeBox->addWidget(row({automatic, manual, nullptr}, 8));
            action(
                "开始预实验",
                [this, state, prepSel, titSel] {
                    choosePilotModes(state, prepSel->currentIndex() == 1 ? "manual" : "auto",
                                     titSel && titSel->currentIndex() == 1 ? "manual" : "auto");
                },
                true, "play");
            tip("已保留候选、模拟数据和方法选择。可自选候选或自由组合配液与滴定方式后开始预实验。");
        }

        // Collapse heavy technical details by default so the page stays crisp and scannable
        auto detailsCard = card(body, "模拟读数、工作液清单与候选详情（专业核查）");
        auto detailsHolder = new QWidget;
        auto dl = column(detailsHolder, 0, 10);
        auto forecast = trial.value("forecast").toObject();
        auto run = forecast.value("runs").toArray().first().toObject();
        precisionEstimateCard(dl, d, cfg);
        dl->addWidget(readings(run));
        auto plot = curves(run);
        plot->hide();
        dl->addWidget(row({button("展开或收起模拟曲线", [plot] { plot->setVisible(plot->isHidden()); },
                                  "secondary", "chart"),
                           nullptr}));
        dl->addWidget(plot);
        dl->addWidget(label("计划配制的工作液", "field"));
        dl->addWidget(recipeTable(d.value("rows").toArray(), false));
        detailsHolder->hide();
        auto toggleDetails = button("展开模拟读数、工作液与候选详情", [] {}, "ghost");
        connect(toggleDetails, &QPushButton::clicked, toggleDetails, [toggleDetails, detailsHolder] {
            const bool show = detailsHolder->isHidden();
            detailsHolder->setVisible(show);
            toggleDetails->setText(show ? "收起模拟读数与工作液详情" : "展开模拟读数、工作液与候选详情");
        });
        detailsCard->addWidget(row({toggleDetails, nullptr}));
        detailsCard->addWidget(detailsHolder);
        memoryNoteBar(body, "预实验");
        return;
    }
    banner->addWidget(row({badge("人工 SOP"),
                           label(prep     ? "1 / 3    配制与标定"
                                 : verify ? "3 / 3    独立验证"
                                          : "2 / 3    预实验读数",
                                 "heading"),
                           nullptr, sop, pause}));
    if (prep) {
        auto back = button(
            "重选预实验方式", [this, state] { designTurn({{"state", state}, {"pilotMode", "reselect"}}); },
            "secondary");
        back->setObjectName("reselectPilot");
        banner->addWidget(row({back, label("配液提交前可切换，已填草稿保留。", "micro"), nullptr}));
        beginnerSopCard(body, d, "prep", false, trial);
        auto recipe =
            card(body, "按 SOP 配制工作液", "人工演练记录。请独立核对原液证书和用量，以下为计划值。");
        recipe->addWidget(recipeTable(d.value("rows").toArray(), false));
        standardizationCard(body, d, trial.value("config").toObject());
    } else {
        beginnerSopCard(body, d, "measure", false, trial);
    }
    auto input = card(body, prep     ? "填写实际配制记录"
                            : verify ? "按低、中、高顺序记录三个参考水平"
                                     : "填写 3 次平行预实验的读数");
    if (!prep) {
        input->addWidget(label(
            "按 SOP 保持条件一致。滴定核查净耗 8 mL，加标增量 2 mL。光度核查与加标浓度见 SOP，S0 是空白。",
            "muted"));
        if (verify) {
            QStringList levels;
            for (auto row : d.value("referenceLevels").toArray()) {
                QStringList values;
                for (auto k : row.toObject().keys())
                    values << k.toUpper() + " " + asText(row.toObject().value(k)) + " mg/L";
                if (!values.isEmpty())
                    levels << values.join("，");
            }
            if (!levels.isEmpty())
                input->addWidget(label("光度工作液三个参考水平    " + levels.join("    /    "), "status"));
            if (cfg.value("profile") == "composed")
                input->addWidget(
                    label("外标参考为各项上限的 16%、39%、72%。如有滴定，参考净耗为 3.5、7.1、12.8 mL。",
                          "status"));
            else if (cfg.value("profile") != "copper" && cfg.value("profile") != "iron" &&
                     cfg.value("profile") != "metals")
                input->addWidget(
                    label("滴定参考净耗 3.5、7.1、12.8 mL，选择性钙通道分别取其 62%。", "status"));
        }
    }
    labsheet(input, prep ? "prep" : verify ? "verify" : "pre", prep ? 1 : 3, trial);
    if (verify)
        analysisCard(trial.value("pre").toObject(), "预实验结果");
    if (!prep) {
        auto done = card(body, "已核对的工作液");
        done->addWidget(recipeTable(trial.value("prep").toObject().value("rows").toArray(), true));
    }
    input->addWidget(label("输入自动暂存。人工数据只按填写的原始读数计算，不用仿真补齐缺项。", "micro"));
    action(prep     ? "核对配液并继续"
           : verify ? "核查并提交判断"
                    : "计算预实验结果",
           [this, state, prep] {
               auto records = manualRows(prep ? 1 : 3);
               if (prep) {
                   auto row = records.at(0).toObject();
                   const auto stds = standardizationsForPrep();
                   if (!stds.isEmpty())
                       row["standardizations"] = stds;
                   designTurn({{"state", state}, {"readings", row}});
               } else {
                   designTurn({{"state", state}, {"readings", QJsonValue(records)}});
               }
           });
    tip("人工记录暂存于当前工程，仅通过核查后形成正式方案。");
}

void Workspace::preparationPage() {
    auto d = p.value("design").toObject(), prep = p.value("prep").toObject();
    bool tit = !d.value("manual").toArray().isEmpty();
    const bool routine = p.contains("basis");
    if (routine) {
        auto info = card(body, "沿用已批准的模拟方案",
                         asText(cfg()["sample"]) + "    ·    " + asText(cfg()["matrix"]), "mint");
        info->addWidget(
            row({label("沿用方法及验证依据，本批单独配液与核查。预计少用 " +
                       showNumber(d.value("avoidedSampleMl")) + " mL 原样。"),
                 button(
                     "本批 SOP", [this] { dialogText(this, "本批 SOP", report::steps(p).join("\n\n")); },
                     "secondary", "file")}));
        QStringList items;
        for (auto v : d.value("avoided").toArray()) {
            auto r = v.toObject();
            items << asText(r.value("name")) + " " + asText(r.value("qty")) + " " + asText(r.value("unit"));
        }
        info->addWidget(
            label("相对同样重复数的完整开发流程，预计减少的备料上限    " + items.join("  ·  "), "muted"));
    }
    auto l = card(body, "操作方式",
                  routine ? "按本批已选模式执行。调整自动或手工模式需另建批次或修订。"
                          : "配液与滴定可独立选择自动仪器（模拟接口）或手动 SOP；UV-Vis 始终为仪器测定（模拟接口）。");
    auto a = choice("prepMode", {"自动仪器配液（模拟接口）", "手动配液（人工 SOP）"}, {"auto", "manual"});
    auto b = choice("titMode", {"自动仪器滴定（模拟接口）", "手动滴定（人工 SOP）"}, {"auto", "manual"});
    a->setEnabled(!routine && prep.isEmpty());
    b->setEnabled(!routine && prep.isEmpty());
    const auto resolved = catalog::resolve(cfg());
    if (!tit)
        b->hide();
    if (tit)
        l->addWidget(row({field("① 配液方式", a), field("② 滴定方式", b)}));
    else {
        l->addWidget(field("① 配液方式", a));
        delete b;
    }
    if (resolved.hasOptics()) {
        auto uvBadge = badge("UV-Vis 仪器测定（模拟接口 · 固定仪器）", "good");
        uvBadge->setObjectName("prepUvBadge");
        l->addWidget(row({label("UV-Vis 通道", "field", false), uvBadge, nullptr}));
    }
    auto update = [this] {
        if (p.contains("draft")) {
            request("design", {}, [this](Obj out) {
                const QString why = "调整配液或滴定模式，同步本版操作规程";
                auto next = revisedProject(p, why, 2);
                next["design"] = out;
                db.archiveAndSave(p, next, why);
                p = next;
                selectedRun = 0;
                render(out.value("ok").toBool() ? 3 : 1);
            });
            return;
        }
        render(3);
    };
    auto changed = [this, update](int) { QTimer::singleShot(0, this, [this, update] { guard(update); }); };
    connect(a, &QComboBox::currentIndexChanged, a, changed);
    if (tit)
        connect(b, &QComboBox::currentIndexChanged, b, changed);
    auto recipes =
        card(body, "工作液配制 SOP",
             "此表按虚拟母液有效浓度计算。所有数值属于模拟批次，真实配液须另核证书、容器及安全规程。");
    sopList(
        recipes,
        {"按物料表核对编码、批号、有效期与母液证书。计算 V₁ = C₂ × V₂ / C₁。各标准独立移取。",
         "选择匹配量程的容量器具，分别转移至对应容量瓶，以指定稀释液定容，混匀，标注样品号、浓度和批次。",
         "另备试剂空白和独立核查液。滴定液先标定。按使用值计算结果，偏差超限时停止。"});
    recipes->addWidget(recipeTable(d.value("rows").toArray(), false));
    recipes->addWidget(label("S0 "
                             "为空白。此处按已知浓度的母液稀释，不从固体称量。保存期限、废液分类和试剂相容"
                             "性按经审核的实验室规程确认。",
                             "micro"));
    if (prep.isEmpty())
        standardizationCard(body, d, cfg());
    if (prep.isEmpty() && cfg()["prepMode"] == "manual") {
        auto input = card(body, "人工配液记录");
        labsheet(input, "prep", 1);
    }
    if (!prep.isEmpty()) {
        auto ok = prep.value("ok").toBool();
        auto done = card(body, ok ? "已核对配液记录" : "标定偏差超限",
                         ok ? "试剂批次已绑定，整批物料一次性从模拟台账备出。"
                            : strings(prep.value("errors").toArray()).join("  ·  "));
        auto t = recipeTable(prep.value("rows").toArray(), true);
        t->setObjectName("prepResults");
        done->addWidget(t);
        done->addWidget(row({badge(asText(prep.value("source"))), nullptr, button("重新配液", [this] {
                                 if (!testing &&
                                     !confirm(this, "重新配液",
                                              "保留上版记录和已备物料消耗。新配液需再次从演示库存备料。",
                                              "新建修订"))
                                     return;
                                 if (p.contains("basis")) {
                                     if (p.value("prep").toObject()["ok"].toBool()) {
                                         nextBatch();
                                         return;
                                     }
                                     auto old = p;
                                     auto next = p;
                                     next.remove("prep");
                                     next.remove("entries");
                                     logEvent(next, "重填未通过的本批配液记录");
                                     db.archiveAndSave(old, next, "配液偏差超限");
                                     p = next;
                                     render(3);
                                     return;
                                 }
                                 revise("重新配液", 2);
                                 render(3);
                             })}));
    }
    auto request =
        card(body, prep.value("ok").toBool() ? "本批物料追踪" : "模拟库存预检",
             routine ? "仅核算本批测定和质控用量。"
                     : "包含预实验、独立验证和计划批次的物料上限。相应的实际库存可在试剂库存页核对。");
    auto items = prep.value("ok").toBool() ? prep.value("lots").toArray() : db.requirements(d, true);
    auto t = table(prep.value("ok").toBool() ? QStringList{"试剂", "批号", "数量", "单位", "到期日"}
                                             : QStringList{"试剂", "所需", "可用", "单位", "状态"},
                   items.size(), 6);
    bool enough = true;
    int i = 0;
    for (auto v : items) {
        auto r = v.toObject();
        if (prep.value("ok").toBool())
            populate(t, i++,
                     {asText(r.value("name")), asText(r.value("lot")), showNumber(r.value("amount"), 7),
                      asText(r.value("unit")), asText(r.value("expiry"))});
        else {
            bool ok = r.value("ok").toBool();
            enough &= ok;
            populate(t, i++,
                     {asText(r.value("name")), showNumber(r.value("qty")), showNumber(r.value("available")),
                      asText(r.value("unit")), ok ? "可用" : "不足"});
        }
    }
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    request->addWidget(t);
    request->addWidget(row({nullptr, button(
                                         "打开库存",
                                         [this] {
                                             inventoryDemo = true;
                                             go(9);
                                         },
                                         "ghost", "stock")}));
    if (!enough)
        tip("有物料缺失或过期，请核对模拟库存。", true);
    memoryNoteBar(body, "配液");
    if (routine && !prep.isEmpty())
        action("进入重复测定", [this] { qualifyRoutine(false); }, prep.value("ok").toBool());
    else if (!prep.isEmpty())
        action("进入预实验", [this] { go(4); }, prep.value("ok").toBool());
    else
        action(
            cfg()["prepMode"] == "manual" ? "核对配液记录" : "执行自动配液", [this] { prepare(); }, enough,
            "play");
}
void Workspace::prepare() {
    Obj more;
    if (cfg()["prepMode"] == "manual") {
        auto row = manualRows(1).at(0).toObject();
        const auto stds = standardizationsForPrep();
        if (!stds.isEmpty())
            row["standardizations"] = stds;
        more["manual"] = row;
    }
    request("prepare", more, [this](Obj d) {
        db.applyPreparation(p, d);
        if (p.contains("basis") && d.value("ok").toBool()) {
            qualifyRoutine(false);
            return;
        }
        render(3);
        reveal("prepResults");
    });
}
void Workspace::experiment(QString stage) {
    Obj more;
    if (cfg()["titMode"] == "manual" && entryTable)
        more["manual"] = manualRows(3);
    request(stage, more, [this, stage](Obj out) {
        bool ok = out.value("summary").toObject()["ok"].toBool();
        remember(stage, out,
                 (stage == "pre" ? QString("预实验") : QString("独立模拟验证")) + (ok ? "通过" : "未通过"));
        render(4);
        if (!ok)
            reveal("diagnosis");
        else
            reveal("results-" + stage);
    });
}
void Workspace::diagnostics(QVBoxLayout* l, const Obj& obj) {
    if (obj.isEmpty())
        return;
    auto header = label("补充实验与原因排查", "heading");
    header->setObjectName("diagnosis");
    l->addWidget(header);
    l->addWidget(
        label("受影响的结果  ·  " + strings(obj.value("affected").toArray()).join("、"), "warnText"));
    auto probs = obj.value("ranks").toArray();
    QStringList text;
    for (int i = 0; i < qMin(3, int(probs.size())); ++i) {
        auto o = probs.at(i).toObject();
        text << asText(o.value("name")) + "  " + QString::number(o.value("p").toDouble() * 100, 'f', 1) +
                    "%";
    }
    l->addWidget(label("情景后验权重   " + text.join("     "), "muted"));
    auto hist = obj.value("history").toArray();
    if (!hist.isEmpty()) {
        auto t = table({"鉴别实验", "信息增益 / bit", "代价", "差异信号", "结论"}, hist.size(), 5);
        int i = 0;
        for (auto v : hist) {
            auto r = v.toObject();
            populate(t, i++,
                     {asText(r.value("name")), showNumber(r.value("gain"), 4), showNumber(r.value("cost")),
                      showNumber(r.value("signal"), 4), r.value("positive").toBool() ? "支持" : "未支持"});
        }
        t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        l->addWidget(t);
    }
    l->addWidget(label("已用 " + showNumber(obj.value("cost")) +
                           " 点。候选措施依据模拟先验及鉴别实验，不能作为实际故障概率。",
                       "micro"));
    auto id = obj.value("action").toString();
    l->addWidget(label(obj.value("label").toString(), "field"));
    if (p.contains("basis")) {
        l->addWidget(row(
            {button("基于原方案复查", [this] { derive(db.plan(planId(p), false)); }, "primary"), nullptr}));
    } else if (!id.isEmpty()) {
        l->addWidget(
            row({button("生成修订并复查方案", [this, id] { changeControl(id); }, "primary"), nullptr}));
    } else
        l->addWidget(row({button("返回仿真检查条件", [this] { go(2); }), nullptr}));
}
void Workspace::changeControl(QString id) {
    auto c = cfg();
    auto items = c.value("actions").toArray();
    if (!items.contains(id))
        items.append(id);
    if (!testing &&
        !confirm(this, "应用补充措施",
                 "保留失败原始记录。系统将生成新的模拟版本，重新配液、预实验和独立验证。", "生成修订"))
        return;
    draft("actions", items);
    draft("seed", c.value("seed").toInt() % 1999999999 + 1);
    makeDesign(2);
}
void Workspace::analysisCard(const Obj& out, QString title) {
    auto sum = out.value("summary").toObject();
    bool pass = sum.value("ok").toBool();
    auto l = card(body);
    auto runs = out.value("runs").toArray();
    auto h = label(title, "heading");
    h->setObjectName("results-" + sum.value("stage").toString());
    l->addWidget(row({h, badge(pass ? "通过" : "暂停 · 待复核", pass ? "good" : "warning")}));
    l->addWidget(stats(sum));
    if (sum.value("stage") == "verify")
        l->addWidget(
            label("三个不同的参考水平按反算偏差检查。各列为测得浓度，完整指派值和单位见读数。", "micro"));
    else
        l->addWidget(label("u* 为重复性与假设共用误差合成的标准不确定度示例，未覆盖全部来源。", "micro"));
    if (!pass)
        l->addWidget(label(strings(sum.value("failures").toArray()).join("   /   "), "warnText"));
    diagnostics(l, out.value("diagnosis").toObject());
    if (!runs.isEmpty()) {
        auto sel = select({});
        for (int i = 0; i < runs.size(); ++i)
            sel->addItem("第 " + QString::number(i + 1) + " 次");
        auto box = new QWidget;
        auto details = column(box);
        auto refresh = [=](int i) {
            while (auto item = details->takeAt(0)) {
                if (item->widget())
                    item->widget()->deleteLater();
                delete item;
            }
            auto r = runs.at(i).toObject();
            details->addWidget(readings(r));
            if (sum.value("stage") == "verify") {
                QStringList assigned;
                for (auto v : r.value("observations").toArray()) {
                    auto q = v.toObject();
                    assigned << asText(q.value("name")) + "  " + showNumber(q.value("assigned")) + " " +
                                    asText(q.value("unit"));
                }
                details->addWidget(label("指派值   " + assigned.join("   /   "), "muted"));
            }
            details->addWidget(curves(r));
        };
        connect(sel, &QComboBox::currentIndexChanged, sel, refresh);
        auto toggle = button(
            "展开原始检查",
            [=] {
                if (box->isHidden()) {
                    refresh(sel->currentIndex());
                    box->show();
                } else
                    box->hide();
            },
            "secondary", "chart");
        connect(toggle, &QPushButton::clicked, toggle,
                [=] { toggle->setText(box->isHidden() ? "展开原始检查" : "收起原始检查"); });
        box->hide();
        sel->setMaximumWidth(145);
        l->addWidget(row({sel, toggle,
                          button(
                              "查看读数表",
                              [this, sel, runs] {
                                  dialogText(
                                      this, "原始记录 · JSON",
                                      QString::fromUtf8(
                                          QJsonDocument(runs.at(sel->currentIndex()).toObject()).toJson()));
                              },
                              "ghost", "file"),
                          nullptr}));
        l->addWidget(box);
    }
}
void Workspace::experimentPage() {
    auto c = cfg();
    auto pre = p.value("pre").toObject();
    auto verify = p.value("verify").toObject();
    bool preOk = pre.value("summary").toObject()["ok"].toBool(),
         verified = verify.value("summary").toObject()["ok"].toBool();
    auto l = card(body, "本轮实验条件");
    l->addWidget(
        row({badge(c.value("sample").toString(), "neutral"), badge("预实验 × 3"),
             badge("独立水平 × 3", "purple"), nullptr,
             button(
                 "操作 SOP", [this] { dialogText(this, "预实验实操表", report::steps(p).join("\n\n")); },
                 "secondary", "file")}));
    l->addWidget(
        label(c.value("matrix").toString() + "  ·  " +
                  (c.value("spike").toBool() ? "含基质加标和独立核查" : "仅独立核查，缺少加标证据"),
              "muted"));
    if (!pre.isEmpty())
        analysisCard(pre, "01   预实验");
    if (!verify.isEmpty())
        analysisCard(verify, "02   独立模拟验证");
    auto stage = pre.isEmpty() ? "pre" : "verify";
    if (pre.isEmpty() || (preOk && verify.isEmpty())) {
        bool manual =
            c.value("titMode") == "manual" && !p.value("design").toObject()["manual"].toArray().isEmpty();
        auto input = card(
            body, pre.isEmpty() ? "01   记录预实验" : "02   独立验证",
            pre.isEmpty() ? "同一研究样品取三份平行。核查空白、量程、回收和精密度。"
                          : "以三份不同浓度的独立参考样进行挑战。验证前冻结判据，参考值不传给终点控制器。");
        if (manual) {
            auto d = p.value("design").toObject();
            input->addWidget(label(strings(d.value("sop").toArray()).join("\n"), "muted"));
            if (!pre.isEmpty())
                input->addWidget(label("三个参考水平对应滴定剂净耗 3.5、7.1、12.8 "
                                       "mL，选择性钙通道取相应值的 62%。独立核查均按 8.000 mL。",
                                       "muted"));
            labsheet(input, stage, 3);
        } else
            input->addWidget(
                label("虚拟仪器将记录各次读数及质控。故障时暂停后续审批，保存错误和补测结果。", "muted"));
        action(
            pre.isEmpty() ? "运行预实验" : "执行独立验证", [this, stage] { experiment(stage); }, true,
            "play");
    } else if (verified)
        action("生成实验 SOP", [this] { go(5); });
    else {
        action("修订试验条件", [this] { go(2); });
        tip("未通过质控。请核对原因，重新设计后验证。", true);
    }
}
void Workspace::reviewPage() {
    auto c = cfg(), d = p.value("design").toObject();
    bool signedOff = p.value("approval").toObject()["hash"].toString() == methodHash(p);
    auto state = p.value("designer").toObject();
    bool automatic = state.value("autonomous").toBool();
    if (automatic && !expandedReview && !signedOff) {
        compactReview(state);
        return;
    }
    auto header = card(body);
    if (automatic && !signedOff)
        header->addWidget(button(
            "返回审核摘要",
            [this] {
                expandedReview = false;
                render(5);
            },
            "secondary"));
    header->addWidget(row({label(c.value("name").toString(), "heading"),
                           badge(signedOff ? "已确认" : "等待确认", signedOff ? "good" : "warning")}));
    header->addWidget(label("样品 " + asText(c.value("sample")) + "    ·    操作人 " +
                            asText(c.value("operator")) + "    ·    版本 " + asText(p.value("version")) +
                            "    ·    正式重复 " + asText(c.value("n")) + " 次"));
    header->addWidget(label("模拟方案指纹    " + methodHash(p).left(20) + "…", "micro"));
    if (p.contains("designer"))
        designRecord(p.value("designer").toObject());
    header->addWidget(
        row({button("设计依据",
                    [this] {
                        if (p.contains("designer"))
                            reveal("designTrace");
                        else
                            go(1);
                    }),
             button(
                 "方法评价实验", [this] { reveal("methodEvaluation"); }, "secondary", "chart"),
             button("配液与 SOP", [this] { reveal("reviewRecipe"); }),
             button("预实验数据", [this] { go(4); }), nullptr}));
    evaluationCard();
    auto material = card(body, "工作液配制与核查");
    auto recipe = recipeTable(p.value("prep").toObject()["rows"].toArray(), true);
    recipe->setObjectName("reviewRecipe");
    material->addWidget(recipe);
    auto procedure =
        card(body, "实验操作规程", "以下为仿真与人工记录的研究草稿，不能直接用于真实仪器控制。");
    sopList(procedure, report::steps(p));
    auto review = card(body, "最终测定方案");
    review->addWidget(stats(p.value("pre").toObject()["summary"].toObject()));
    review->addWidget(
        label("独立参考水平的偏差与预设质控均已通过。所有已确认的快检路线只用于筛查。", "muted"));
    if (!signedOff) {
        auto note = memo(p.value("sopNote").toString(), 72);
        note->setPlaceholderText("记录方法限制、人工复核意见或版本说明");
        connect(note, &QPlainTextEdit::textChanged, note, [this, note] {
            p["sopNote"] = note->toPlainText();
            autosave.start();
        });
        review->addWidget(note);
    } else
        review->addWidget(label("确认时间  " + p.value("approval").toObject()["at"].toString() + "   " +
                                p.value("sopNote").toString()));
    review->addWidget(row({button(
                               "导出 SOP PDF",
                               [this] {
                                   auto file = QFileDialog::getSaveFileName(
                                       this, "导出 SOP", "ChemPilot-SOP.pdf", "PDF (*.pdf)");
                                   if (!file.isEmpty() && !report::sop(p, file))
                                       warn("写入 SOP 失败。");
                               },
                               "secondary", "download"),
                           nullptr}));
    if (signedOff)
        action("进入重复测定", [this] { go(6); });
    else {
        if (p.contains("designer")) {
            review->addWidget(label(
                "本次批准同时保存自动测定和人工 SOP。人工数据标注为未验证，后续每批可分别选择。", "muted"));
        }
        auto check = new QCheckBox("已核对方法、配液、验证及限制，仅批准本版本的模拟运行");
        review->addWidget(check);
        check->setObjectName("approve");
        connect(check, &QCheckBox::toggled, nextButton, &QPushButton::setEnabled);
        action(
            automatic ? "批准方案并一键自动运行出报告" : "确认最终方案",
            [this, automatic] {
                sign();
                if (automatic && page == 6)
                    batch();
            },
            false, "check");
    }
}
void Workspace::sign() {
    if (reached(p) != 5 || p.contains("draft")) {
        warn("上游数据已改变，请重新核对。");
        return;
    }
    flush();
    db.approve(p);
    selectedPlan = planId(p);
    message = "已存入方案库，可跨样品复用。";
    render(6);
}
