#include "domain/catalog.h"
#include "domain/routine.h"
#include "report.h"
#include "workspace.h"

#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonDocument>
#include <QScrollBar>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <memory>
#include <stdexcept>
using namespace ui;
namespace {
bool manual(const Obj& p) {
    const auto c = p.value("config").toObject();
    const auto titM = c.value("titrationMode").toString(c.value("titMode").toString("auto"));
    return titM == "manual" && !p.value("design").toObject()["manual"].toArray().isEmpty();
}
void runTable(QVBoxLayout* l, const Arr& runs, std::function<void(int)> show) {
    if (runs.isEmpty())
        return;
    QStringList headers = {"重复", "状态"};
    auto observations = runs.first().toObject()["observations"].toArray();
    for (auto v : observations) {
        auto o = v.toObject();
        headers << asText(o.value("name")) + " / " + asText(o.value("unit"));
    }
    auto t = table(headers, runs.size(), 6);
    int i = 0;
    for (auto v : runs) {
        auto r = v.toObject();
        QStringList items{QString("%1").arg(i + 1, 2, 10, QChar('0')),
                          r.value("ok").toBool() ? "通过" : "复核"};
        for (auto s : r.value("observations").toArray())
            items << showNumber(s.toObject()["value"], 7);
        populate(t, i++, items);
    }
    t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    t->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    for (int col = 2; col < headers.size(); col++)
        t->horizontalHeaderItem(col)->setToolTip(headers[col]);
    l->addWidget(t);
    QObject::connect(t, &QTableWidget::cellDoubleClicked, t, [show](int r, int) { show(r); });
    t->scrollToBottom();
}
} // namespace

void Workspace::directMeasurement(QString mode) {
    if (reached(p) != 6 || p.contains("draft") || p.contains("basis") ||
        !p.value("runs").toArray().isEmpty())
        throw std::runtime_error("只能在批准后、首个读数前选择执行方式。");
    auto source = db.plan(planId(p));
    auto sample = cfg();
    if (mode == "auto" && sample.value("prepMode") == "auto" && sample.value("titMode") == "auto") {
        batch();
        return;
    }
    if (mode == "manual" && sample.value("prepMode") == "manual" && sample.value("titMode") == "manual") {
        if (auto w = sheet->findChild<QTableWidget*>("manualTable"))
            reveal(w->objectName());
        return;
    }
    sample.remove("prepMode");
    sample.remove("titrationMode");
    sample.remove("titMode");
    sample.remove("uvVisMode");
    sample["execution"] = mode;
    newRoutine(source, routine::configure(source, sample), mode == "auto");
}

void Workspace::directMeasurementModes(QString prepMode, QString titMode) {
    if (reached(p) != 6 || p.contains("draft") || p.contains("basis") ||
        !p.value("runs").toArray().isEmpty())
        throw std::runtime_error("只能在批准后、首个读数前选择执行方式。");
    auto source = db.plan(planId(p));
    auto sample = cfg();
    const auto curPrep = sample.value("prepMode").toString("auto");
    const auto curTit = sample.value("titrationMode").toString(sample.value("titMode").toString("auto"));
    if (prepMode == "auto" && titMode == "auto" && curPrep == "auto" && curTit == "auto") {
        batch();
        return;
    }
    sample["prepMode"] = prepMode;
    sample["titrationMode"] = titMode;
    sample["uvVisMode"] = "instrument_sim";
    newRoutine(source, routine::configure(source, sample), prepMode == "auto" && titMode == "auto");
}

void Workspace::batchPage() {
    auto c = cfg(), approval = p.value("approval").toObject();
    auto runs = p.value("runs").toArray();
    int n = c.value("n").toInt(), count = runs.size();
    bool ended = p.contains("summary");
    const auto dObj = p.value("design").toObject();
    if (ended && !p.value("summary").toObject().value("ok").toBool()) {
        const auto failList = strings(p.value("summary").toObject().value("failures").toArray()).join("；");
        auto failCard = card(body, "本次测定未通过质控",
                             failList.isEmpty() ? "请查看质控与诊断明细，或携带失败数据返回重新设计。" : failList,
                             "warning");
        auto retryBtn = button(
            "本次测定未通过质控 · 携带失败数据返回重新设计",
            [this, failList] {
                p["pilotFailureFeedback"] =
                    failList.isEmpty() ? QString("正式测定未通过质控，请根据失败数据调整方案并重新预实验。") : failList;
                save();
                go(0);
            },
            "primary", "ai");
        retryBtn->setObjectName("batchFailRedesignBtn");
        failCard->addWidget(row({retryBtn, nullptr}));
    }
    const bool requiresPhoto = dObj.value("executionModes").toObject().value("colorimetricRequiresPhoto").toBool();
    const bool hasPhoto = p.contains("photo") && !p.value("photo").toObject().isEmpty();
    if (requiresPhoto && !ended) {
        auto gate = card(body, "手机比色 · 必须上传照片分析",
                         "手机比色测定需要上传并分析实拍比色照片，不能用自动模拟代替实拍。", "card");
        gate->addWidget(row({badge(hasPhoto ? "已关联照片分析结果" : "待上传比色照片",
                                   hasPhoto ? "good" : "warning"),
                             button("上传照片 / 打开 Smart Color 图像分析", [this] { openSmartColor(); },
                                    hasPhoto ? "secondary" : "primary", "photo"),
                             nullptr},
                            10));
        if (hasPhoto)
            gate->addWidget(label("照片结果：" + p.value("photo").toObject().value("result").toString(), "body"));
    }
    if (p.contains("designer") && !running && !count && !ended && !requiresPhoto) {
        const auto d = p.value("design").toObject();
        const auto execModes = d.value("executionModes").toObject();
        const auto resolved = catalog::resolve(c);
        const bool hasTit = execModes.contains("hasTitration") ? execModes.value("hasTitration").toBool()
                                                               : resolved.hasTitration();
        const bool hasUv = execModes.contains("hasUvVis") ? execModes.value("hasUvVis").toBool()
                                                          : resolved.hasOptics();
        auto pick = card(body, "选择本次测定方式（配液与滴定可自由组合）",
                         "沿用已批准方法。切换模式会为同一样品独立备料，保留原始预实验和验证，无需再设计。");
        auto prepSel = select({"自动仪器配液（模拟接口）", "手动配液（人工 SOP）"},
                              c.value("prepMode") == "manual" ? 1 : 0);
        prepSel->setObjectName("batchPrepMode");
        auto titSel = select({"自动仪器滴定（模拟接口）", "手动滴定（人工 SOP）"},
                             c.value("titrationMode").toString(c.value("titMode").toString()) == "manual" ? 1 : 0);
        titSel->setObjectName("batchTitMode");
        QList<QWidget*> cols{field("① 配液方式", prepSel)};
        if (hasTit) {
            cols << field("② 滴定方式", titSel);
        } else {
            delete titSel;
            titSel = nullptr;
        }
        pick->addWidget(row(cols, 14));
        if (hasUv) {
            auto uvBadge = badge("UV-Vis 仪器测定（模拟接口 · 固定仪器）", "good");
            uvBadge->setObjectName("batchUvBadge");
            pick->addWidget(row({label("UV-Vis 通道", "field", false), uvBadge, nullptr}));
        }
        auto startMixed = button(
            "按所选模式开始测定",
            [this, prepSel, titSel] {
                directMeasurementModes(prepSel->currentIndex() == 1 ? "manual" : "auto",
                                       titSel && titSel->currentIndex() == 1 ? "manual" : "auto");
            },
            "primary", "play");
        startMixed->setObjectName("startBatchWithModes");
        auto hand = button("全人工 SOP 测定", [this] { directMeasurement("manual"); }, "secondary", "file");
        hand->setObjectName("measureManual");
        auto autoRun = button("全自动测定", [this] { directMeasurement("auto"); }, "secondary", "play");
        autoRun->setObjectName("measureAuto");
        pick->addWidget(row({startMixed, autoRun, hand, nullptr, button("用新样品测定", [this] {
                                 selectedPlan = planId(p);
                                 go(14);
                             }, "ghost")}));
    }
    auto l = card(body);
    progress = new QProgressBar;
    progress->setRange(0, n);
    progress->setValue(count);
    progress->setTextVisible(false);
    progress->setFixedHeight(10);
    l->addWidget(row({label(QString("正式测定    %1 / %2").arg(count).arg(n), "heading"),
                      badge(ended     ? "已结束"
                            : running ? "进行中"
                            : count   ? "可继续"
                                      : "等待开始",
                            running ? "good" : "neutral")}));
    l->addWidget(progress);
    l->addWidget(label("样品 " + asText(c.value("sample")) + "    ·    方案 " +
                           approval.value("hash").toString().left(12) + "    ·    配液批次 " +
                           p.value("prep").toObject()["ticket"].toString().left(8),
                       "muted"));
    if (manual(p) && !ended && count < n) {
        auto input =
            card(body, "第 " + QString::number(count + 1) + " 次人工测定",
                 "逐次输入实际读数。滴定的独立核查净耗为 8 mL，加标当量为 2 mL。光度参数请查看操作规程。");
        beginnerSopCard(body, p.value("design").toObject(), "measure", false);
        input->addWidget(button(
            "查看本批 SOP", [this] { dialogText(this, "人工测定 SOP", report::steps(p).join("\n\n")); }));
        labsheet(input, "batch", 1);
    }
    if (!runs.isEmpty()) {
        auto record = card(body, "已保存的测定", "双击任一行查看当次原始数据。");
        runTable(record, runs, [this, runs](int r) {
            dialogText(this, "第 " + QString::number(r + 1) + " 次原始数据",
                       QString::fromUtf8(QJsonDocument(runs.at(r).toObject()).toJson()));
        });
        auto last = runs.last().toObject();
        record->addWidget(curves(last));
        record->addWidget(readings(last));
    } else {
        auto info = card(body, "执行顺序");
        int index = 1;
        for (const auto& line : QStringList{
                 "检查批准版本和备料记录，按操作规程校准。", "分别采集各条路径的样品、空白和独立核查读数。",
                 "对每次读数做质控。发现异常时冻结批次。",
                 "计算平行精密度、分档和复核结果，自动归档 PDF、CSV 和原始记录。"}) {
            info->addWidget(row({badge(QString::number(index++), "neutral"), label(line)}));
        }
        info->addWidget(row(
            {button(
                 "查看完整 SOP", [this] { dialogText(this, "批次操作", report::steps(p).join("\n\n")); },
                 "ghost", "file"),
             nullptr}));
    }
    memoryNoteBar(body, "正式测定");
    tip("暂停在当前重复完成后生效。停止会放弃尚未完成的读数。");
    if (ended)
        action("查看报告", [this] { go(7); });
    else if (running) {
        action(
            paused ? "等待暂停" : "暂停",
            [this] {
                paused = true;
                nextButton->setText("等待暂停");
                nextButton->setEnabled(false);
                tip("本次完成后暂停。");
            },
            !paused, "");
    } else
        action(
            requiresPhoto && !hasPhoto ? "请先上传比色照片"
            : count >= n               ? "继续数据处理"
            : manual(p)                ? "保存本次读数"
            : count                    ? "继续执行"
                                       : "开始自动测定",
            [this] { batch(); }, !(requiresPhoto && !hasPhoto), "play");
}

void Workspace::batch() {
    if (running || lab.busy())
        return;
    if (p.contains("draft") || reached(p) != 6 ||
        p.value("approval").toObject()["hash"].toString() != methodHash(p))
        throw std::runtime_error("审批记录与当前方案不一致，请重新确认。");
    db.checkRoutine(p);
    if (!p.contains("batchId"))
        remember("batchId", uid(), "建立正式模拟批次");
    auto existing = p.value("runs").toArray();
    if (existing.size() >= cfg()["n"].toInt() ||
        (!existing.isEmpty() && !existing.last().toObject()["ok"].toBool())) {
        finishBatch();
        return;
    }
    if (manual(p))
        manualRows(1);
    else if (existing.isEmpty()) {
        auto c = p.value("config").toObject();
        if (!promptTestDriverParams("正式测定", c))
            return;
        p["config"] = c;
        save();
    }
    running = true;
    paused = false;
    action(
        "暂停",
        [this] {
            paused = true;
            nextButton->setText("等待暂停");
            nextButton->setEnabled(false);
            tip("本次完成后暂停。");
        },
        true, "");
    queueOne();
}
void Workspace::queueOne() {
    if (!running || lab.busy())
        return;
    if (paused) {
        running = false;
        paused = false;
        busy(false);
        logEvent(p, "按重复边界暂停");
        save();
        render(6);
        return;
    }
    int index = p.value("runs").toArray().size();
    if (index >= cfg()["n"].toInt())
        return finishBatch();
    Obj args{{"index", index}};
    if (manual(p))
        args["manual"] = manualRows(1).at(0);
    tip(QString("正在测定第 %1 份分样…").arg(index + 1));
    auto key = p.value("batchId").toString() + "/" + QString::number(index);
    request("batch", args, [this, index, key](Obj out) {
        if (!running)
            return;
        Arr runs = p.value("runs").toArray();
        if (runs.size() != index || out.value("index").toInt() != index || out.value("stage") != "batch")
            throw std::runtime_error("运行序号冲突。");
        out["at"] = stamp();
        out["runId"] = key;
        runs.append(out);
        remember("runs", runs, QString("完成第 %1 次测定").arg(index + 1));
        if (!out.value("ok").toBool() || runs.size() >= cfg()["n"].toInt())
            return finishBatch();
        if (manual(p) || paused) {
            running = false;
            paused = false;
            busy(false);
            logEvent(p, "读数已保存，等待继续");
            save();
            render(6);
            return;
        }
        render(6);
        busy(true);
        QTimer::singleShot(testing ? 1 : 450, this, [this, key] {
            if (!running || p.value("runs").toArray().isEmpty() ||
                p.value("runs").toArray().last().toObject()["runId"] != key)
                return;
            guard([this] { queueOne(); });
        });
    });
}
void Workspace::finishBatch() {
    running = false;
    paused = false;
    busy(false);
    request("summarize", {{"runs", p.value("runs")}}, [this](Obj out) {
        auto next = p;
        if (out.contains("diagnosis"))
            next["diagnosis"] = out.value("diagnosis");
        next["frozenAt"] = stamp();
        next["summary"] = out.value("summary");
        logEvent(next, out.value("summary").toObject()["ok"].toBool() ? "数据处理完成"
                                                                      : "质控异常，冻结当前批次");
        db.finish(next);
        p = next;
        finishReport();
    });
}
void Workspace::finishReport(QString path) {
    if (saving)
        return;
    const bool automatic = path.isEmpty();
    if (automatic)
        path = db.path + "/reports/" + p.value("id").toString() + "/" + p.value("batchId").toString();
    // Read Qt SQL and GUI state on their owner thread. Export from immutable
    // copies, then record the path only after the staging folder is committed.
    auto references = report::referencesFor(db, p);
    struct Result {
        QString file, error;
    };
    auto result = std::make_shared<Result>();
    auto writer = QThread::create([record = p, references, baseFont = font(), path, result] {
        try {
            result->file = report::exportBundle(record, references, baseFont, path);
        } catch (const std::exception& e) {
            result->error = QString::fromUtf8(e.what());
        } catch (...) {
            result->error = "归档工作线程异常。";
        }
    });
    connect(writer, &QThread::finished, writer, &QObject::deleteLater);
    connect(writer, &QThread::finished, this, [this, automatic, path, result] {
        saving = false;
        busy(false);
        guard([&] {
            if (!result->error.isEmpty()) {
                render(7);
                warn("批次已保存，报告写入失败。请重新生成或另选存储位置。\n" + result->error);
                return;
            }
            lastExport = result->file;
            if (automatic || !QFileInfo::exists(p.value("file").toString()))
                remember("file", lastExport, automatic ? "自动归档 PDF、读数和证据快照" : "重新导出报告");
            if (!automatic)
                message = "已保存到 " + path;
            render(7);
        });
    });
    saving = true;
    busy(true);
    activity->start("正在生成报告", "测定记录已保存。正在排版 PDF、整理原始读数并校验归档。");
    tip("请等待归档完成后再关闭窗口。");
    writer->start();
}
void Workspace::saveAs() {
    auto dir = QFileDialog::getExistingDirectory(this, "选择导出目录");
    if (!dir.isEmpty())
        finishReport(dir + "/ChemPilot-" + p.value("batchId").toString().left(8) + "-" + uid().left(5));
}
void Workspace::reportPage() {
    auto s = p.value("summary").toObject();
    auto runs = p.value("runs").toArray();
    bool ok = s.value("ok").toBool() && runs.size() == cfg()["n"].toInt();
    auto banner = card(body, {}, {}, ok ? "mint" : "warning");
    banner->addWidget(row({label(ok ? "模拟批次完成" : "质控异常，结果冻结", "heading"),
                           badge("仅供研究 · 未经实样验证", ok ? "neutral" : "warning")}));
    auto file = p.value("file").toString();
    banner->addWidget(label(cfg()["sample"].toString() + "    /    " +
                                p.value("batchId").toString().left(12) + "    /    " +
                                QString::number(runs.size()) + " 次已记录",
                            "muted"));
    if (QFileInfo::exists(file)) {
        banner->addWidget(row({button(
                                   "打开 PDF",
                                   [this, file] {
                                       if (!QDesktopServices::openUrl(QUrl::fromLocalFile(file)))
                                           warn("无法启动 PDF 阅读器。");
                                   },
                                   "secondary", "file"),
                               button("查看归档文件",
                                      [file] {
                                          QDesktopServices::openUrl(
                                              QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
                                      }),
                               button("导出至…", [this] { saveAs(); }, "ghost", "download"), nullptr}));
    } else
        banner->addWidget(row({button("重新生成归档", [this] { finishReport(); }),
                               button("另存报告", [this] { saveAs(); }), nullptr}));
    auto l = card(body, "测定汇总",
                  "定性仅表明该方法下的信号响应。半定量区间沿用该行单位。主目标单独判断阈值。");
    l->addWidget(stats(s));
    l->addWidget(label(
        "u* 为示例标准不确定度，含平行分量及假设的共用分量。单次读数不估计重复性。该报告不能作为合规结论。",
        "muted"));
    if (!ok) {
        l->addWidget(label(strings(s.value("failures").toArray()).join("  ·  "), "warnText"));
        diagnostics(l, p.value("diagnosis").toObject());
    }
    if (p.contains("photo")) {
        auto ph = p.value("photo").toObject();
        auto link = card(body, "图像快检记录", asText(ph.value("source")) + " · 独立记录，未并入模拟均值");
        link->addWidget(label(ph.value("result").toString()));
    }
    auto raw = card(body, "逐次读数", "双击表格行可查看完整 JSON 文件中的该次记录。");
    runTable(raw, runs, [this, runs](int i) {
        dialogText(this, "原始读数", QString::fromUtf8(QJsonDocument(runs.at(i).toObject()).toJson()));
    });
    auto chosen = select({});
    for (int i = 0; i < runs.size(); ++i)
        chosen->addItem(QString("重复 %1").arg(i + 1));
    chosen->setCurrentIndex(qBound(0, selectedRun, int(runs.size()) - 1));
    chosen->setMaximumWidth(218);
    raw->addWidget(chosen);
    auto selected = runs.at(chosen->currentIndex()).toObject();
    raw->addWidget(curves(selected));
    raw->addWidget(readings(selected));
    connect(chosen, &QComboBox::activated, chosen, [this](int i) {
        selectedRun = i;
        int y = scroll->verticalScrollBar()->value();
        render(7);
        QTimer::singleShot(0, this, [this, y] { scroll->verticalScrollBar()->setValue(y); });
    });
    memoryNoteBar(body, "结果报告");
    tip("已保存原始曲线、判据、仪器配置、审批和引用。");
    action(ok ? "复用方案测新样品" : "复查停用方案", [this] { nextBatch(); }, true, "plus");
}
