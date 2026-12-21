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
                               : "离线模拟 · 本地寻优";
    auto overview = card(body, catalog::resolve(c).name + "    ·    " + asText(method.value("name")),
                         source + "    ·    " + asText(method.value("technique")) + "    ·    " +
                             QString::number(state.value("overview").toArray().size()) + " 个候选",
                         "mint");
    const auto study = checks.value("evaluation").toObject();
    int qualified = 0;
    for (const auto& item : study.value("methods").toArray())
        if (item.toObject().value("eligible").toBool() && !item.toObject().value("screen").toBool())
            ++qualified;
    const auto remark =
        QString("独立复评通过 %1 套。选定方案通过 3 次预实验和 3 个独立参考水平。").arg(qualified);
    overview->addWidget(label(remark + "    " + asText(c.value("sample")) + "  ·  正式测定 " +
                              asText(c.value("n")) + " 次"));
    if (c.value("profile") == "composed") {
        QStringList scope;
        for (auto item : c.value("assays").toArray()) {
            auto t = item.toObject();
            scope << asText(t.value("name")) + "  " + asText(t.value("estimate")) + " " +
                         asText(t.value("unit"));
        }
        overview->addWidget(label("模拟输入    " + scope.join("    /    "), "muted"));
        for (auto question : state.value("intent").toObject().value("questions").toArray())
            overview->addWidget(label(question.toString(), "warnText"));
    }
    if (!state.value("retrieval").toObject().isEmpty())
        overview->addWidget(label(state.value("retrieval").toObject()["note"].toString(), "micro"));
    auto risk = asText(judgement.value("review")).trimmed();
    auto reasoning = button(
        "判断与风险",
        [this, risk, judgement] {
            dialogText(this, "模型判断与复核重点", asText(judgement.value("reason")) + "\n\n" + risk);
        },
        "secondary", "ai");
    overview->addWidget(label(risk.size() > 100 ? risk.left(98) + "…" : risk, "warnText"));
    auto check = new QCheckBox("已审核，仅批准模拟测定");
    check->setObjectName("approve");
    connect(check, &QCheckBox::toggled, nextButton, &QPushButton::setEnabled);
    if (!d.value("textAudit").toArray().isEmpty())
        overview->addWidget(label(strings(d.value("textAudit").toArray()).join("  "), "micro"));
    auto sop = button(
        "查看完整 SOP", [this] { dialogText(this, "测定操作规程 · 模拟", report::steps(p).join("\n\n")); },
        "secondary", "file");
    auto details = button(
        "候选与实验数据",
        [this] {
            expandedReview = true;
            render(5);
        },
        "secondary", "chart");
    details->setObjectName("reviewData");
    overview->addWidget(row({sop, details, reasoning, nullptr, check}));
    body->addWidget(row(
        {ui::stat("独立方法评价", QString::number(study.value("n").toInt()) + " 次", "每套条件 · 配对模拟"),
         ui::stat("验证最大偏差", showNumber(checks.value("maxErrorPct"), 3) + " %", "3 个独立参考水平"),
         ui::stat("原样总需量", showNumber(d.value("volume"), 5) + " mL", "预实验及正式测定")}));
    auto prep = card(body, "试样前处理", asText(stages.value("pretreatment")));
    prep->addWidget(label(asText(flow.value("allocation")), "muted"));
    prep->addWidget(label(asText(flow.value("limits")), "micro"));
    auto custody = card(body, "采样与交接", asText(stages.value("sampling")));
    custody->addWidget(label(asText(stages.value("preservation")), "muted"));
    custody->addWidget(label(asText(stages.value("quality")), "muted"));
    custody->addWidget(label(asText(stages.value("reporting")), "muted"));
    custody->addWidget(row({button("返回需求", [this] { go(0); }, "ghost"), nullptr}));
    action(
        "批准并模拟测定",
        [this] {
            sign();
            if (page == 6)
                batch();
        },
        false, "check");
    tip("审核通过后自动保存方法。后续可在「复用方案」直接测定。");
}
