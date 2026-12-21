#include "domain/project.h"

#include <QRegularExpression>

// Reconcile model prose against the actual simulator. Keep original model turns
// in designer.events. Never edit approved methods, observations or machine QC.
bool reconcileDesign(Obj& project) {
    auto state = project.value("designer").toObject();
    auto design = project.value("design").toObject();
    if (project.contains("approval") || project.contains("basis") || design.contains("textAudit") ||
        state.value("mode") != "llm" || state.value("version") != "cp-designer/3")
        return false;
    const auto c = project.value("config").toObject();
    const auto profile = c.value("profile").toString();
    const bool hardness = profile == "panel" || profile == "hardness";
    const bool cu = profile == "copper_tit";
    Arr notes;
    bool endpointMismatch = false, unitMismatch = false;
    const QRegularExpression neutral(
        R"((?:pH\s*(?:[=＝为]\s*)?7(?:\.0+)?(?![\d.])[^。，；\n]{0,12}(?:终点|穿越|等当|等量点)|(?:终点|等当点)[^。，；\n]{0,12}pH\s*(?:[=＝为]\s*)?7(?:\.0+)?(?![\d.])))",
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression bias(
        R"((?:相对偏差|偏差|相对误差|bias)[^，。；\n]{0,26}\d\s*(?:mg|mmol)\s*/\s*L)",
        QRegularExpression::CaseInsensitiveOption);
    const QString endpoint = cu ? "已分离铜按 Cu(II) 络合响应判定终点，核查独立对照。"
                                : "总硬度在 pH 10 模拟条件下测定，钙另取一份在高 pH "
                                  "条件下测定。按络合响应判定终点，镁由差量计算。";
    auto checked = [&](QString text) {
        if ((hardness || cu) && neutral.match(text).hasMatch()) {
            endpointMismatch = true;
            QStringList keep;
            for (const auto& part : text.split(QRegularExpression("[；。]"), Qt::SkipEmptyParts))
                if (!neutral.match(part).hasMatch())
                    keep << part;
            text = (keep.isEmpty() ? QString() : keep.join("。") + "。") + endpoint;
        }
        if (bias.match(text).hasMatch()) {
            unitMismatch = true;
            text = "偏差按相对值（%）报告，见逐通道计算记录。";
        }
        return text;
    };
    auto cleanRecord = [&](Obj o) {
        for (const auto& k : o.keys())
            if (o.value(k).isString())
                o[k] = checked(o.value(k).toString());
        return o;
    };
    auto cleanSop = [&](Obj d) {
        auto steps = d.value("sop").toArray();
        for (int i = 0; i < steps.size(); ++i)
            steps[i] = checked(steps[i].toString());
        d["sop"] = steps;
        return d;
    };
    design = cleanSop(design);
    for (auto k : {"manualVariant", "autoVariant"})
        if (design.contains(k))
            design[k] = cleanSop(design.value(k).toObject());
    design["strategy"] = cleanRecord(design.value("strategy").toObject());
    auto flow = design.value("samplePath").toObject();
    flow["steps"] = cleanRecord(flow.value("steps").toObject());
    design["samplePath"] = flow;
    auto selection = state.value("selection").toObject();
    auto selected = state.value("overview").toArray().at(selection.value("index").toInt(-1)).toObject();
    auto reason = selection.value("reason").toString();
    if (checked(reason) != reason) {
        selection["reason"] = "选定 " + asText(selected.value("name")) + "。初筛最大绝对相对偏差 " +
                              showNumber(selected.value("worst"), 4) + "%，预计用时 " +
                              showNumber(selected.value("time"), 5) + " s，需原样 " +
                              showNumber(selected.value("volume"), 6) + " mL。逐通道结果见计算表。";
        state["selection"] = selection;
    }
    auto decision = cleanRecord(state.value("judgment").toObject());
    state["judgment"] = decision;
    if (endpointMismatch)
        notes.append("已按络合响应修正终点描述。酸碱滴定的中性终点不适用于此方法。");
    if (unitMismatch)
        notes.append("已移除模型解释中与统计量不一致的偏差单位。相对偏差以计算表的 % 为准。");
    if (notes.isEmpty())
        return false;
    auto studies = project.value("methodStudies").toArray();
    for (int i = 0; i < studies.size(); ++i) {
        auto study = studies.at(i).toObject();
        if (study.value("automatic").toBool()) {
            auto judgement = study.value("judgment").toObject();
            judgement["reason"] = decision.value("reason");
            study["judgment"] = judgement;
            studies[i] = study;
        }
    }
    if (!studies.isEmpty())
        project["methodStudies"] = studies;
    design["textAudit"] = notes;
    project["design"] = design;
    project["designer"] = state;
    logEvent(project, "核对模型说明与仪器模型。原答复保留在设计记录中。");
    return true;
}
