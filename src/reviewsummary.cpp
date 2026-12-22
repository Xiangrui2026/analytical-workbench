#include "domain/catalog.h"
#include "report.h"
#include "workspace.h"

using namespace ui;

void Workspace::compactReview(const Obj& state) {
    const auto c = cfg(), d = p.value("design").toObject();
    const auto checks = state.value("checks").toObject(), judgement = state.value("judgment").toObject();
    const auto selected = state.value("selection").toObject().value("index").toInt();
    const auto method = state.value("overview").toArray().at(selected).toObject();
    const auto flow = d.value("samplePath").toObject();
    const auto stages = flow.value("steps").toObject();
    const bool remote = state.value("mode") == "llm";
    const auto source = remote ? asText(state.value("provider")) + "  /  " + asText(state.value("model"))
                               : "离线智能模拟 · 本地寻优";

    const auto study = checks.value("evaluation").toObject();
    int qualified = 0;
    for (const auto& item : study.value("methods").toArray())
        if (item.toObject().value("eligible").toBool() && !item.toObject().value("screen").toBool())
            ++qualified;

    auto overview = card(body, "白话结论 · " + catalog::resolve(c).name + "（" + asText(method.value("name")) + "）",
                         source + "    ·    " + asText(method.value("technique")) + "    ·    从 " +
                             QString::number(state.value("overview").toArray().size()) + " 个候选中优选",
                         "card");
    const QString plain = !asText(state.value("beginnerSummary")).trimmed().isEmpty()
                              ? asText(state.value("beginnerSummary")).trimmed()
                              : !asText(judgement.value("beginnerSummary")).trimmed().isEmpty()
                                    ? asText(judgement.value("beginnerSummary")).trimmed()
                                    : asText(d.value("beginnerSummary")).trimmed();
    const QString conclusion =
        !plain.isEmpty()
            ? plain
            : QString("系统已完成模拟选型与验证：共通过 %1 套候选方案，选定「%2」已完成 3 次预实验和 3 "
                      "档独立参考核查（验证最大偏差 %3%）。计划对样品 %4 执行 %5 次平行模拟测定。")
                  .arg(qualified)
                  .arg(asText(method.value("name")))
                  .arg(showNumber(checks.value("maxErrorPct"), 3))
                  .arg(asText(c.value("sample")))
                  .arg(asText(c.value("n")));
    overview->addWidget(label(conclusion, "body"));
    {
        const auto execModes = d.value("executionModes").toObject();
        const auto resolved = catalog::resolve(c);
        const bool hasTit = execModes.contains("hasTitration") ? execModes.value("hasTitration").toBool()
                                                               : resolved.hasTitration();
        const bool hasUv = execModes.contains("hasUvVis") ? execModes.value("hasUvVis").toBool()
                                                          : resolved.hasOptics();
        const QString prepStr = c.value("prepMode") == "manual" ? "手动配液（人工 SOP）" : "自动仪器配液（模拟接口）";
        QList<QWidget*> modeChips{badge("配液：" + prepStr, "neutral")};
        if (hasTit) {
            const QString titM = c.value("titrationMode").toString(c.value("titMode").toString("auto"));
            modeChips << badge("滴定：" + QString(titM == "manual" ? "手动滴定（人工 SOP）" : "自动仪器滴定（模拟接口）"),
                               "neutral");
        }
        if (hasUv)
            modeChips << badge("UV-Vis：仪器测定（模拟接口）", "good");
        modeChips << nullptr;
        overview->addWidget(row(modeChips, 8));
    }
    QStringList shownQuestions;
    if (c.value("profile") == "composed") {
        QStringList scope;
        for (auto item : c.value("assays").toArray()) {
            auto t = item.toObject();
            scope << asText(t.value("name")) + "  " + asText(t.value("estimate")) + " " +
                         asText(t.value("unit"));
        }
        overview->addWidget(label("本次模拟目标    " + scope.join("    /    "), "muted"));
        for (auto question : state.value("intent").toObject().value("questions").toArray()) {
            const auto q = question.toString().trimmed();
            if (!q.isEmpty()) {
                shownQuestions << q;
                overview->addWidget(label("注意：" + q, "warnText"));
            }
        }
    }
    const auto stateAssumptions = state.value("assumptions").toArray();
    const auto intentAssumptions = state.value("intent").toObject().value("assumptions").toArray();
    const auto assumptions = stateAssumptions.isEmpty() ? intentAssumptions : stateAssumptions;
    QStringList extraAssumptions;
    for (const auto& item : strings(assumptions)) {
        if (!shownQuestions.contains(item.trimmed()))
            extraAssumptions << item.trimmed();
    }
    if (!extraAssumptions.isEmpty())
        overview->addWidget(label("工程默认假设：" + extraAssumptions.join("；"), "micro"));
    if (!state.value("retrieval").toObject().isEmpty())
        overview->addWidget(label(state.value("retrieval").toObject()["note"].toString(), "micro"));

    auto risk = asText(judgement.value("review")).trimmed();
    overview->addWidget(label("关键前提与注意事项（仿真结果，未经实样验证）：" +
                                  (risk.size() > 110 ? risk.left(108) + "…" : risk),
                              "warnText"));

    auto nextBox = new QFrame;
    nextBox->setObjectName("stepsStrip");
    auto nextL = column(nextBox, 12, 6);
    nextL->addWidget(label("接下来会发生什么", "field"));
    nextL->addWidget(label(QString("① 你勾选下方确认框并点批准  →  ② 系统自动完成 %1 次平行模拟测定与质控检查  →  ③ 自动生成可复核 PDF 报告与原始数据归档。")
                               .arg(asText(c.value("n"))),
                           "muted"));
    overview->addWidget(nextBox);

    auto check = new QCheckBox("我已核对白话结论与仿真限制，批准本方案（仅限模拟测定）");
    check->setObjectName("approve");
    connect(check, &QCheckBox::toggled, nextButton, &QPushButton::setEnabled);
    if (!d.value("textAudit").toArray().isEmpty())
        overview->addWidget(label(strings(d.value("textAudit").toArray()).join("  "), "micro"));

    auto reasoning = button(
        "判断与风险",
        [this, risk, judgement] {
            dialogText(this, "模型判断与复核重点", asText(judgement.value("reason")) + "\n\n" + risk);
        },
        "secondary", "ai");
    auto sop = button(
        "查看完整 SOP", [this] { dialogText(this, "测定操作规程 · 模拟", report::steps(p).join("\n\n")); },
        "secondary", "file");
    beginnerSopCard(body, d, "", true);
    precisionEstimateCard(body, d, cfg());
    auto details = button(
        "候选与实验数据",
        [this] {
            expandedReview = true;
            render(5);
        },
        "secondary", "chart");
    details->setObjectName("reviewData");
    QList<QWidget*> actionButtons{sop, details, reasoning};
    if (d.value("hasColorimetric").toBool() || !d.value("colorimetricSpec").toArray().isEmpty()) {
        auto colorBtn = button("打开手机比色快检", [this] { openSmartColor(); }, "secondary", "photo");
        colorBtn->setObjectName("reviewSmartColor");
        actionButtons << colorBtn;
    }
    actionButtons << nullptr;
    if (!p.value("knownIssues").toArray().isEmpty()) {
        const auto issues = p.value("knownIssues").toArray();
        overview->addWidget(row({badge(QString("已标记问题 (%1) · 已迭代新版").arg(issues.size()), "warning"), nullptr}));
        for (const auto& item : issues) {
            const auto o = item.toObject();
            overview->addWidget(label("历史问题：" + asText(o.value("issue")) +
                                          (o.value("adjustment").toString().isEmpty()
                                               ? QString{}
                                               : "  →  调整：" + o.value("adjustment").toString()),
                                      "warnText"));
        }
    }
    overview->addWidget(row({check, nullptr}));
    auto noteInput = line(p.value("methodNote").toString(), "方法备注（可选，如适用基质边界、注意事项，将写入 PDF 报告）");
    noteInput->setObjectName("reviewMethodNote");
    connect(noteInput, &QLineEdit::textChanged, noteInput, [this](const QString& text) {
        p["methodNote"] = text;
        autosave.start();
    });
    overview->addWidget(field("方法备注", noteInput));
    overview->addWidget(row(actionButtons));

    const QString volUnit = asText(d.value("volumeUnit"));
    const double massG = d.value("totalMassG").toDouble();
    const QString sampleNeed =
        volUnit == "g" && massG > 0
            ? showNumber(massG, 5) + " g"
            : volUnit == "g/mL" && massG > 0
                  ? showNumber(massG, 4) + " g + " + showNumber(d.value("volume"), 4) + " mL"
                  : showNumber(d.value("volume"), 5) + " mL";
    body->addWidget(row(
        {ui::stat("独立方法评价", QString::number(study.value("n").toInt()) + " 次", "每套条件 · 配对模拟"),
         ui::stat("验证最大偏差", showNumber(checks.value("maxErrorPct"), 3) + " %", "3 个独立参考水平"),
         ui::stat("原样总需量", sampleNeed, "预实验及正式测定")}));

    auto detailCard = card(body, "前处理与采样交接（专业核查细节）", asText(stages.value("pretreatment")));
    auto extraBox = new QWidget;
    auto extraL = column(extraBox, 0, 8);
    extraL->addWidget(label(asText(flow.value("allocation")), "muted"));
    extraL->addWidget(label(asText(flow.value("limits")), "micro"));
    extraL->addWidget(rule());
    extraL->addWidget(label("采样：" + asText(stages.value("sampling")), "muted"));
    extraL->addWidget(label("保存：" + asText(stages.value("preservation")), "muted"));
    extraL->addWidget(label("质控：" + asText(stages.value("quality")), "muted"));
    extraL->addWidget(label("报告：" + asText(stages.value("reporting")), "muted"));
    extraBox->hide();
    auto toggle = button("展开采样与交接细节", [extraBox] { extraBox->setVisible(extraBox->isHidden()); }, "ghost");
    connect(toggle, &QPushButton::clicked, toggle,
            [toggle, extraBox] { toggle->setText(extraBox->isHidden() ? "展开采样与交接细节" : "收起采样与交接细节"); });
    detailCard->addWidget(row({toggle, nullptr, button("返回修改需求", [this] { go(0); }, "ghost")}));
    detailCard->addWidget(extraBox);

    iterateMethodCard(body, p);

    action(
        "批准方案并一键自动运行出报告",
        [this] {
            sign();
            if (page == 6)
                batch();
        },
        false, "check");
    tip("勾选上方确认框后，点击右下角即可一键自动运行并生成报告；方法也会自动存入方案库供后续复用。");
}

void Workspace::iterateMethodCard(QVBoxLayout* host, const Obj& sourceProject) {
    auto box = card(host, "记录实验问题并迭代新方法（闭环优化）",
                    "遇到新干扰、高盐边界或实测偏差？记录问题后自动存入「迭代经验向量库」，并生成新版本进入卡片式预实验复核。");
    box->setObjectName("iterateMethodCard");
    auto issueIn = line("", "本次实验出现的问题或现象（必填），例如：高盐样液终点拖尾、过滤后回收偏低");
    issueIn->setObjectName("iterateIssue");
    auto boundIn = line("", "新边界条件（可选），例如：离子强度 I > 0.3 mol/L 或 需先 0.45 µm 过滤");
    boundIn->setObjectName("iterateBoundary");
    auto noteIn = line(sourceProject.value("methodNote").toString(), "新方法备注（可选，随新版本保存并写入报告）");
    noteIn->setObjectName("iterateNote");
    box->addWidget(field("实验问题 / 现象", issueIn));
    box->addWidget(row({field("新边界条件（可选）", boundIn), field("新方法备注（可选）", noteIn)}, 10));
    auto btn = button(
        "AI 重新分析并生成迭代新方法（存入经验向量库）",
        [this, sourceProject, issueIn, boundIn, noteIn] {
            const QString issue = issueIn->text().trimmed();
            if (issue.isEmpty()) {
                tip("请先填写本次实验出现的问题或现象。", true);
                return;
            }
            Obj req{{"config", sourceProject.value("config").toObject()},
                    {"design", sourceProject.value("design").toObject()},
                    {"issue", issue},
                    {"boundaryCondition", boundIn->text().trimmed()},
                    {"methodNote", noteIn->text().trimmed()},
                    {"storePath", vectorStorePath()}};
            if (sourceProject.contains("designer"))
                req["state"] = sourceProject.value("designer").toObject();
            request("iterate_method", req, [this, issue, boundIn, noteIn](Obj out) {
                // Preserve old method with flagged issue in knownIssues + archive snapshot before evolving
                auto known = p.value("knownIssues").toArray();
                const auto adjs = strings(out.value("adjustmentsZh").toArray());
                known.append(Obj{{"at", stamp()},
                                 {"issue", issue},
                                 {"boundaryCondition", boundIn->text().trimmed()},
                                 {"adjustment", adjs.join("；")},
                                 {"newVersion", out.value("newVersion").toInt(2)}});
                p["knownIssues"] = known;
                db.snapshot(p, "归档老方法并标记实验问题：" + issue.left(60));

                auto newState = out.value("state").toObject();
                const auto evolvedCfg = out.value("config").toObject();
                if (!evolvedCfg.isEmpty())
                    draft("task", evolvedCfg.value("task"));
                newState["inputHash"] = hashOf(cfg());
                if (!out.value("methodNote").toString().isEmpty())
                    p["methodNote"] = out.value("methodNote").toString();
                else if (!noteIn->text().trimmed().isEmpty())
                    p["methodNote"] = noteIn->text().trimmed();
                showBrief = false;
                remember("designerWork", Obj{{"state", newState}},
                         QString("闭环迭代新方法（v%1 → v%2，老方法已归档并标记问题）")
                             .arg(out.value("parentVersion").toInt(1))
                             .arg(out.value("newVersion").toInt(2)));
                message = "已归档老方法并标记问题，经验已存入向量库，新版本已进入预实验。";
                render(0);
            });
        },
        "secondary", "ai");
    btn->setObjectName("iterateMethodBtn");
    box->addWidget(row({btn, nullptr}));
}

void Workspace::memoryNoteBar(QVBoxLayout* host, const QString& stageTag) {
    auto bar = new QFrame;
    bar->setObjectName("stepsStrip");
    auto l = new QHBoxLayout(bar);
    l->setContentsMargins(10, 6, 10, 6);
    l->setSpacing(8);
    auto input = line("", "记录本步遇到的实验问题、异常现象或改进经验（将存入向量记忆库供后续 AI 设计自动参考）…");
    input->setObjectName("memoryInput_" + stageTag);
    auto saveBtn = button(
        "记入经验记忆",
        [this, input, stageTag] {
            const QString text = input->text().trimmed();
            if (text.isEmpty()) {
                tip("请先输入本步遇到的问题或经验事实。", true);
                return;
            }
            request("vector_archive_run",
                    {{"storePath", vectorStorePath()},
                     {"title", cfg().value("name").toString("实验记录") + " · " + stageTag},
                     {"stage", stageTag},
                     {"issue", text},
                     {"matrix", cfg().value("matrix").toString()},
                     {"summary", "阶段：" + stageTag + " | 样品：" + cfg().value("sample").toString() + " | 事实：" + text}},
                    [this, input](Obj) {
                        input->clear();
                        tip("已写入经验记忆库，后续 AI 设计将自动参考本条事实。");
                    });
        },
        "secondary", "ai");
    saveBtn->setObjectName("saveMemoryBtn_" + stageTag);
    connect(input, &QLineEdit::returnPressed, saveBtn, &QPushButton::click);
    l->addWidget(badge("经验记忆", "neutral"), 0);
    l->addWidget(input, 1);
    l->addWidget(saveBtn, 0);
    host->addWidget(bar);
}
