#include "workspace.h"

#include <QHeaderView>
#include <QScrollBar>

using namespace ui;

namespace {
// Keep solver-only fields out of the UI and out of accepted plan changes.
const QStringList permitted = {"aliquot", "dilution",   "wlFe",   "wlCu",     "path",
                               "step",    "controller", "mixSec", "estimator"};
QString frontLabel(const Obj& r, bool preferred) {
    if (!r.value("eligible").toBool())
        return "待修正";
    if (preferred)
        return "建议";
    return r.value("front").toBool() ? "可权衡" : "备选";
}
} // namespace

void Workspace::compareConditions() {
    if (p.contains("basis") || p.contains("draft")) {
        tip("先应用或撤销草稿，再比较同一目标下的条件。", true);
        return;
    }
    request("compare", {{"draws", 6}}, [this](Obj result) {
        result["baseline"] = hashOf(cfg());
        result["at"] = stamp();
        remember("comparison", result, "对候选条件开展配对仿真");
        render(1);
        reveal("candidates");
    });
}

void Workspace::comparisonCard() {
    auto panel = card(body);
    auto compare = button("比较条件", [this] { compareConditions(); }, "secondary", "chart");
    compare->setProperty("testId", "compare");
    panel->addWidget(row({label("用量、时间与误差", "heading"), compare}));
    auto result = p.value("comparison").toObject();
    bool accepted = false;
    if (result.isEmpty() && p.contains("selection")) {
        result = p.value("selection").toObject();
        accepted = true;
    }
    if (result.isEmpty()) {
        panel->addWidget(label("对同一组模拟样品比较候选条件。固定验收标准、平行次数和操作方式，查找节省原"
                               "样或缩短时间的机会。",
                               "muted"));
        return;
    }
    auto records = result.value("records").toArray();
    int best = result.value("preferred").toInt(-1);
    if (accepted)
        best = result.value("selected").toInt(-1);
    auto view = table({"候选", "原样 mL", "单次 s", "最大偏差 %", "通过 / 组", "模拟库存", "评价"},
                      records.size(), 8);
    view->setObjectName("candidates");
    view->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    int index = 0;
    for (auto v : records) {
        const auto r = v.toObject();
        int lacks = 0;
        for (auto x : db.requirements(r, true))
            if (!x.toObject()["ok"].toBool())
                ++lacks;
        QString status = accepted && index == best ? "已采用" : frontLabel(r, index == best);
        populate(
            view, index,
            {asText(r.value("name")), showNumber(r.value("volume")), showNumber(r.value("time"), 4),
             showNumber(r.value("worst"), 4),
             QString("%1 / %2").arg(r.value("trials").toArray().size()).arg(result.value("draws").toInt()),
             lacks ? QString("缺 %1 项").arg(lacks) : "可用", status});
        ++index;
    }
    panel->addWidget(view);
    panel->addWidget(label("预计用量含开发期分样。单次时间为虚拟设备串行耗时，排除人工和前处理。偏差取全部"
                           "情景与分析物的最大值。",
                           "micro"));
    panel->addWidget(label("可权衡条件采用 Pareto "
                           "比较。平衡偏好最小化三项中最大的归一化损失。备选仍可查看。快检路线独立保留。",
                           "micro"));
    auto detail = label("", "muted");
    auto apply = button(
        "应用所选条件", [this, view, result] { applyComparison(result, view->currentRow()); }, "secondary",
        "check");
    apply->setProperty("testId", "applyComparison");
    panel->addWidget(row({detail, apply}));
    auto update = [this, apply, detail, records, accepted, result](int row) {
        const auto r = records.at(row).toObject();
        const auto issues = strings(r.value("errors").toArray());
        detail->setText(asText(r.value("detail")) +
                        (issues.isEmpty() ? QString() : "\n" + issues.join(" · ")));
        apply->setEnabled(!accepted && r.value("eligible").toBool() &&
                          !r.value("patch").toObject().isEmpty() && !p.contains("draft") &&
                          result.value("baseline").toString() == hashOf(cfg()));
    };
    connect(view, &QTableWidget::currentCellChanged, view,
            [update](int row, int, int, int) { update(row); });
    view->selectRow(qMax(0, best));
    update(qMax(0, best));
}

void Workspace::applyComparison(Obj result, int index) {
    if (p.contains("draft") || result.value("baseline").toString() != hashOf(cfg())) {
        tip("方案条件已改变，请重新检查并比较。", true);
        return;
    }
    const auto choice = result.value("records").toArray().at(index).toObject();
    if (!choice.value("eligible").toBool() || !choice.value("front").isBool())
        return;
    const auto patch = choice.value("patch").toObject();
    if (patch.isEmpty())
        return;
    for (auto k : patch.keys())
        if (!permitted.contains(k))
            throw std::runtime_error("建议含不能修改的参数。");
    if (!testing &&
        !confirm(this, "应用条件并新建修订",
                 choice.value("detail").toString() + "\n原记录将保留，新版本需重新仿真、配液和验证。",
                 "应用并核查"))
        return;
    for (auto k : patch.keys())
        draft(k, patch.value(k));
    result["selected"] = index;
    result["selectedAt"] = stamp();
    makeDesign(1, [this, result] {
        remember("selection", result, "采用人工选定的条件并保存比较依据");
        render(1);
    });
}
