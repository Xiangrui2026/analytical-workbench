#include "workspace.h"

#include <QFileDialog>
#include <QHeaderView>
#include <QJsonDocument>
#include <QSaveFile>
using namespace ui;

void Workspace::studyPage() {
    auto l = card(body, "一份独立任务计为一次试验",
                  "六种任务模板与七种情景，覆盖共享偏差、基质、混合、漂移、加性干扰和模型外误差。各策略使用"
                  "成对的任务和随机流。");
    auto n = numeric(p.value("benchmark").toObject()["samples"].toInt(12), 4, 600, 0, "项");
    n->setObjectName("benchN");
    l->addWidget(row({field("每组任务数", n), ui::stat("决策策略", "5 组", "含独立验证消融"),
                      ui::stat("单任务补测预算", asText(cfg()["budget"]) + " 点", "取自研究任务")}));
    l->addWidget(label("使用项目种子和预算，其余参数按固定基准生成。每次检查按 1 "
                       "点计，补测计入相对成本。所有性能均为合成情景结果。",
                       "muted"));
    auto b = p.value("benchmark").toObject();
    if (!b.isEmpty()) {
        auto s =
            card(body, "仅在校准组选择策略",
                 "比较总体错误放行概率的单侧上界，5 种预定策略作多重校正。独立测试组只评估，不重新选策略。",
                 "mint");
        s->addWidget(label(asText(b.value("selectedLabel")), "heading"));
        s->addWidget(label("情景目标 ≤ 5%    ·    种子 " + asText(b.value("seed")) + "    ·    每组 " +
                               asText(b.value("samples")) + " 个任务    ·    预算 " +
                               asText(b.value("budget")) + " 点",
                           "muted"));
        QStringList keys{"calibration", "test", "shift"}, names{"校准组", "独立测试组", "分布变化挑战"};
        for (int i = 0; i < keys.size(); ++i) {
            auto records = b.value("groups").toObject()[keys.at(i)].toArray();
            auto section = card(body, names.at(i),
                                i == 2 ? "增加仪器噪声，改变补测信号响应。校准组的保证不适用于此组。"
                                       : "错误放行指流程给出结论且任一目标相对误差超过 5%。暂缓单列。");
            auto tableView = table({"策略", "正确完成", "误放", "暂缓", "平均代价",
                                    i == 0 ? "校正上界" : "单项上界", "归因命中"},
                                   records.size());
            int j = 0;
            for (auto v : records) {
                auto r = v.toObject();
                populate(tableView, j++,
                         {asText(r.value("label")), asText(r.value("correct")), asText(r.value("wrong")),
                          asText(r.value("held")), showNumber(r.value("cost"), 4),
                          QString::number(100 * r[i ? "upper" : "simultaneous"].toDouble(), 'f', 2) + "%",
                          asText(r.value("attributions")) + " / " + asText(r.value("corrections"))});
            }
            tableView->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
            section->addWidget(tableView);
        }
        auto exportData = button(
            "导出逐项对照数据",
            [this, b] {
                auto file = QFileDialog::getSaveFileName(this, "保存对照研究", "ChemPilot-benchmark.json",
                                                         "JSON (*.json)");
                if (file.isEmpty())
                    return;
                QSaveFile out(file);
                auto raw = QJsonDocument(b).toJson();
                if (!out.open(QIODevice::WriteOnly) || out.write(raw) != raw.size() || !out.commit())
                    warn("对照数据写入失败。");
            },
            "secondary", "download");
        l->addWidget(row({exportData, nullptr}));
    }
    auto note = card(body, "研究边界");
    note->addWidget(label("一次错误放行按整项任务计，即使只有一个通道失败。分母包含暂缓任务。校准、独立测试"
                          "和分布变化组使用不同项目。仿真先验、故障频率和成本不代表真实实验室。",
                          "muted"));
    note->addWidget(label("框架与对照  ·  P10  P25–P32  G03  G04  S12", "micro"));
    tip("建议先做小规模检查，样本量不足时允许没有可选策略。");
    action(
        "运行成对对照",
        [this, n] {
            request("benchmark", {{"samples", n->value()}}, [this](Obj out) {
                if (p.contains("benchmark"))
                    db.snapshot(p, "保留上一轮流程对照结果");
                remember("benchmark", out, "完成成对流程对照");
                render(12);
            });
        },
        true, "play");
}
