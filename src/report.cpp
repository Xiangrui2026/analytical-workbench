#include "report.h"

#include "domain/catalog.h"
#include "domain/routine.h"
#include "reporting/bundle.h"
#include "reporting/paper.h"

#include <QDir>
#include <QMap>
#include <QSaveFile>
#include <cmath>
#include <stdexcept>

namespace report {
using namespace detail;
namespace {
QString num(QJsonValue x) {
    return showNumber(x, 7);
}
void procedure(Paper& out, const Obj& p) {
    auto c = p.value("config").toObject();
    out.heading("工作液与物料");
    out.para("按 C₁V₁ = C₂V₂ 独立稀释。体积均为 mL，各行标定值和母液同单位。模拟预案仅用于研究。", 19, sub);
    QList<QStringList> mixes;
    for (auto v : p.value("prep").toObject()["rows"].toArray()) {
        auto r = v.toObject();
        mixes << fieldList(r,
                           {"label", "strength", "transfer", "actual", "volume", "target", "use", "unit"});
    }
    out.table({"工作液", "母液", "计划移取", "实际移取", "定容", "目标", "使用值", "单位"}, mixes,
              {19, 10, 12, 13, 11, 9, 14, 12});
    out.para("备料编号    " + p.value("prep").toObject()["ticket"].toString(), 18, sub);
    QStringList lots;
    for (auto a : p.value("prep").toObject()["lots"].toArray()) {
        Obj r = a.toObject();
        lots << asText(r.value("sku")) + " / " + asText(r.value("lot")) + " / " + num(r.value("amount")) +
                    " " + asText(r.value("unit"));
    }
    out.para(lots.join("      "), 18, sub);
    const auto stds = p.value("prep").toObject().value("standardizations").toArray();
    if (!stds.isEmpty()) {
        out.heading("滴定液标定记录");
        QList<QStringList> stdRows;
        for (const auto& v : stds) {
            const auto r = v.toObject();
            QStringList reps;
            for (const auto& rep : r.value("replicates").toArray()) {
                const auto o = rep.toObject();
                reps << QString("%1 mg / %2 mL → %3")
                            .arg(num(o.value("massMg")), num(o.value("volumeMl")), num(o.value("mmolL")));
            }
            stdRows << QStringList{asText(r.value("name")),
                                   asText(r.value("primaryStandard")),
                                   r.value("mode") == "manual" ? "手动标定 (MANUAL)" : "自动标定 (SIMULATED)",
                                   num(r.value("meanMmolL")) + " mmol/L",
                                   num(r.value("rsdPct")) + " %",
                                   r.value("ok").toBool() ? "通过" : "超限"};
            if (!reps.isEmpty())
                out.para(asText(r.value("name")) + " 3 次平行：" + reps.join("   |   "), 17, sub);
        }
        out.table({"滴定液", "基准物质", "标定方式", "实测浓度", "RSD", "结论"}, stdRows,
                  {18, 22, 22, 16, 10, 12});
    } else {
        const auto stdSpecs = p.value("design").toObject().value("standardizationSpecs").toArray();
        if (!stdSpecs.isEmpty()) {
            out.heading("滴定液标定预案（配液环节）");
            for (const auto& v : stdSpecs) {
                const auto s = v.toObject();
                out.para(asText(s.value("name")) + "  ·  基准物：" + asText(s.value("primaryStandard")) +
                             "（推荐约 " + num(s.value("recommendedMassMg")) + " mg，预计耗 " +
                             num(s.value("expectedVolumeMl")) + " mL）  ·  终点：" + asText(s.value("endpoint")),
                         18, sub);
            }
        }
    }
    if (c.value("uvMode") == "manual" && catalog::resolve(c).hasOptics())
        out.para("光度数据为人工输入，未生成合成光谱。", 18, sub);
    out.heading("分样与操作规程");
    int index = 0;
    for (auto s : steps(p))
        out.para(QString("%1    ").arg(++index, 2, 10, QChar('0')) + s, 20);
    const auto guide = p.value("design").toObject().value("beginnerSopGuide").toArray();
    if (!guide.isEmpty()) {
        out.heading("手把手一对一基元操作指南（对应玻璃仪器 · 零基础打印版）");
        int gIdx = 0;
        for (const auto& item : guide) {
            const auto s = item.toObject();
            out.para(QString("第 %1 步  ").arg(++gIdx) + s.value("title").toString(), 20, green, true);
            if (!s.value("glassware").toString().isEmpty())
                out.para("对应玻璃仪器与器材：" + s.value("glassware").toString(), 18, sub, true);
            out.para(s.value("action").toString(), 19);
            if (!s.value("tip").toString().isEmpty())
                out.para("避坑提示：" + s.value("tip").toString(), 18, amber);
            if (!s.value("check").toString().isEmpty())
                out.para("完成核对：" + s.value("check").toString(), 18, sub);
        }
    }
    const auto prec = p.value("design").toObject().value("precisionEstimate").toObject();
    if (!prec.isEmpty()) {
        out.heading("后台动态模拟精度估算（Monte-Carlo · k=2 · SIMULATED）");
        out.para(QStringLiteral("预计系统偏差 %1%   ·   预计精密度 RSD %2%   ·   扩展不确定度 U(k=2) ±%3%   ·   %4")
                     .arg(prec.value("predictedBiasPct").toDouble(), 0, 'f', 2)
                     .arg(prec.value("predictedRsdPct").toDouble(), 0, 'f', 2)
                     .arg(prec.value("expandedUncertaintyPct").toDouble(), 0, 'f', 2)
                     .arg(prec.value("gradeZh").toString()),
                 19, green, true);
        out.para("主要误差瓶颈：" + prec.value("dominantSourceZh").toString(), 18, sub);
        if (!prec.value("optimizationTipZh").toString().isEmpty())
            out.para(prec.value("optimizationTipZh").toString(), 18, sub);
    }
    const auto strategy = p.value("design").toObject().value("strategy").toObject();
    if (!strategy.isEmpty()) {
        out.heading("分析路径与确认条件");
        for (auto k : {"qualitative", "screening", "quantitative", "interference", "confirmation"})
            out.para(strategy.value(k).toString(), 19, sub);
    }
    out.heading("方法边界与复核");
    for (auto note : p.value("design").toObject().value("textAudit").toArray())
        out.para(note.toString(), 18, amber);
    for (auto n : p.value("design").toObject()["notes"].toArray())
        out.para(n.toString(), 19, sub);
    if (p.contains("designer")) {
        const auto state = p.value("designer").toObject();
        out.heading("设计与实验判断");
        out.para(state.value("mode") == "llm"
                     ? "模型  " + asText(state.value("provider")) + " / " + asText(state.value("model"))
                     : "离线自动寻优",
                 19, sub);
        out.para("以下为设计判断摘要。相对偏差单位为 %，以独立计算表为准。原始模型回复见工程内的设计记录。",
                 18, sub);
        out.para(state.value("selection").toObject().value("reason").toString(), 19);
        out.para(state.value("judgment").toObject().value("reason").toString(), 19);
        out.para("复核重点  " + state.value("judgment").toObject().value("review").toString(), 19, sub);
    }
    if (!p.value("methodNote").toString().trimmed().isEmpty())
        out.para("方法备注   " + p.value("methodNote").toString().trimmed(), 19, sub);
    const auto flagged = p.value("knownIssues").toArray().isEmpty() ? p.value("flaggedIssues").toArray()
                                                                    : p.value("knownIssues").toArray();
    if (!flagged.isEmpty()) {
        out.heading("已标记实验问题与迭代反馈");
        for (const auto& item : flagged) {
            const auto o = item.toObject();
            out.para("• " + asText(o.value("issue")) +
                         (o.value("boundaryCondition").toString().isEmpty()
                              ? QString{}
                              : "（边界：" + o.value("boundaryCondition").toString() + "）") +
                         (o.value("adjustment").toString().isEmpty()
                              ? QString{}
                              : "  →  调整：" + o.value("adjustment").toString()),
                     18, amber);
        }
    }
    if (p.contains("sopNote"))
        out.para("人工意见   " + p.value("sopNote").toString(), 19, sub);
    out.para("模拟通过不构成真实方法验证。固体配制、储存、废液相容性及真机控制均需按经审核的实验室操作规程"
             "另行核实。",
             19, amber);
    out.para("依据   " + refCodes(p).join("  "), 17, sub);
    const auto design = p.value("design").toObject();
    out.para("软件    ChemPilot " + QCoreApplication::applicationVersion() + "    ·    " +
                 asText(design.value("version")) + "    ·    " +
                 asText(design.value("engine").toObject()["version"]),
             17, sub);
}
QString title(const Obj& p) {
    return p.value("config").toObject()["name"].toString();
}
void describe(Paper& out, const Obj& p) {
    auto c = p.value("config").toObject();
    out.para(title(p), 33, ink, true);
    out.para("任务    " + asText(c.value("task")).left(210) +
                 (c.value("task").toString().size() > 210 ? "…（详见原始记录）" : ""),
             19, sub);
    out.para("样品 " + asText(c.value("sample")) + "      版本 v" + asText(p.value("version")) +
                 "      操作人 " + asText(c.value("operator")) + "      基质 " + asText(c.value("matrix")),
             20, sub);
    auto method = catalog::resolve(c);
    const QString titMode = c.value("titrationMode").toString(c.value("titMode").toString("auto"));
    const bool uvInstrumentSim = c.value("uvVisMode") == "instrument_sim" || c.value("uvMode") != "manual";
    out.para("配液 " + QString(c.value("prepMode") == "manual" ? "手动配液（人工 SOP）" : "自动仪器配液（模拟接口）") +
                 "    滴定 " +
                 (!method.hasTitration() ? "不适用"
                  : titMode == "manual"  ? "手动滴定（人工 SOP）"
                                         : "自动仪器滴定（模拟接口）") +
                 (method.id == "composed" ? "    外标/光度 " : "    UV-Vis ") +
                 (!method.hasOptics() && !method.channels.contains("curve") ? "不适用"
                  : uvInstrumentSim                                         ? "UV-Vis 仪器（模拟接口）"
                                                                            : "人工录入") +
                 "    误差档 " + asText(c.value("scenario")) + "    随机种子 " +
                 QString::number(c.value("seed").toInt()),
             19, sub);
    out.para(p.contains("basis") ? "本批执行 SHA-256    " + methodHash(p)
                                 : "最终方案 SHA-256    " + methodHash(p),
             17, sub);
    if (p.contains("basis"))
        out.para("复用方案 SHA-256    " + planId(p), 17, sub);
    if (p.contains("approval"))
        out.para("模拟授权    " + asText(p.value("approval").toObject()["at"]) + "    " +
                     asText(p.value("approval").toObject()["operator"]),
                 18, sub);
    else
        out.para("未批准的 SOP 草案", 20, amber, true);
}
void summaryTable(Paper& out, const Obj& summary) {
    QList<QStringList> records;
    for (auto v : summary.value("stats").toArray()) {
        auto r = v.toObject();
        records << QStringList{
            asText(r.value("name")),      num(r.value("mean")),          asText(r.value("unit")),
            showNumber(r.value("sd"), 4), showNumber(r.value("rsd"), 4), showNumber(r.value("u"), 4),
            asText(r.value("qual")),      asText(r.value("band")),       asText(r.value("decision"))};
    }
    out.table({"目标", "均值", "单位", "SD", "RSD %", "u*", "定性", "分档", "阈值"}, records,
              {12, 11, 13, 11, 10, 11, 10, 13, 10});
}
void results(Paper& out, const Obj& p) {
    auto s = p.value("summary").toObject(), c = p.value("config").toObject();
    auto runs = p.value("runs").toArray();
    bool ok = s.value("ok").toBool() && runs.size() == c.value("n").toInt();
    out.para("批次    " + p.value("batchId").toString() + "    /    " + asText(p.value("frozenAt")), 18,
             sub);
    out.heading(ok ? "01    模拟测定汇总" : "01    质控异常，冻结全部结论");
    out.para(QString("计划 %1 次，保存 %2 次。").arg(c.value("n").toInt()).arg(runs.size()) +
                 (ok ? "判据通过仅指本模拟任务。" : "以下为异常审计数据，不予放行。"),
             20, ok ? green : amber, true);
    if (!ok)
        out.para(textList(s.value("failures").toArray()).join("   /   ") + "   " +
                     p.value("diagnosis").toObject()["label"].toString(),
                 18, amber);
    summaryTable(out, s);
    out.para("定性仅指特定假设下的分析响应，未验证检测限或特异性。分档区间与目标行同单位。首行高侧起点 " +
                 num(c.value("threshold")) + "，复核半宽至少 " + num(c.value("guard")) +
                 "，并与两倍 u* 取较大值。",
             18, sub);
    out.para("SD 用 n − 1 作分母。u* = √[SD²/n + (均值 × 共用相对分量)²]，理想、高精度、压力档取 "
             "0、0.1%、0.5%。仅展示共用分量与重复性，单次不估计 SD。",
             18, sub);
    if (s.value("covariance").isDouble())
        out.para("镁用成对摩尔差量计算，保留总量与钙的相关性。样本协方差 " + num(s.value("covariance")) +
                     " (mmol/L)²。",
                 18, sub);
    out.heading("02    逐次读数");
    QStringList keys = {"重复", "质控"};
    QList<int> sizes = {10, 13};
    auto columns = runs.first().toObject()["observations"].toArray();
    for (auto v : columns) {
        auto r = v.toObject();
        keys << asText(r.value("name")) + "\n" + asText(r.value("unit"));
        sizes << 17;
    }
    QList<QStringList> values;
    for (auto v : runs) {
        auto run = v.toObject();
        QStringList row{QString::number(run.value("index").toInt() + 1),
                        run.value("ok").toBool() ? "通过" : "复核"};
        for (auto o : run.value("observations").toArray())
            row << num(o.toObject()["value"]);
        values << row;
    }
    out.table(keys, values, sizes);
    if (p.contains("photo")) {
        Obj photo = p.value("photo").toObject();
        out.para("图像快检 · " + asText(photo.value("source")) + "    " + asText(photo.value("result")) +
                     "。单独记录，未并入模拟均值。",
                 18, sub);
    }
    if (p.contains("basis")) {
        auto b = p.value("basis").toObject(), d = p.value("design").toObject();
        out.heading("03    已批准方法与本批核查");
        out.para(asText(b.value("name")) + "    v" + asText(b.value("version")) + "    " +
                     asText(b.value("approvedBy")) + "    " + asText(b.value("approvedAt")),
                 18, sub);
        out.para("原方案保留方法开发与独立验证记录，本批单独配液、校准与质控。与同样重复数的完整开发流程相"
                 "比，省去 3 组预实验和 3 组验证，预计少用 " +
                     num(d.value("avoidedSampleMl")) + " mL 原样。",
                 19, sub);
        for (auto item : d.value("constraints").toArray()) {
            auto r = item.toObject();
            out.para(asText(r.value("name")) + "    " + asText(r.value("detail")), 18, sub);
        }
    } else {
        out.space(445);
        out.heading("03    预实验与验证");
        summaryTable(out, p.value("pre").toObject()["summary"].toObject());
        QList<QStringList> validation;
        for (auto v : p.value("verify").toObject()["runs"].toArray()) {
            auto r = v.toObject();
            for (auto o : r.value("observations").toArray()) {
                auto item = o.toObject();
                validation << QStringList{QString::number(r.value("index").toInt() + 1),
                                          asText(item.value("name")),
                                          num(item.value("assigned")),
                                          num(item.value("value")),
                                          asText(item.value("unit")),
                                          num(item.value("errorPct"))};
            }
        }
        out.table({"水平", "目标", "指派值", "反算值", "单位", "偏差 %"}, validation,
                  {8, 20, 17, 17, 20, 18});
    }
    auto studies = p.value("methodStudies").toArray();
    if (!studies.isEmpty()) {
        auto study = studies.last().toObject();
        out.heading("方法评价实验 · 最近一次");
        out.para("同一组模拟样品，每种条件 " + asText(study.value("n")) + " 次。已保存 " +
                     QString::number(studies.size()) + " 组评价，完整记录见 raw.json。快检只用于筛查。",
                 18, sub);
        QList<QStringList> rows;
        for (auto item : study.value("rows").toArray()) {
            auto method = item.toObject();
            auto stats = method.value("stats").toArray();
            if (stats.isEmpty())
                rows << QStringList{asText(method.value("name")), "—", "—", "—", "—", "条件不满足"};
            for (auto stat : stats) {
                auto entry = stat.toObject();
                auto state = method.value("screen").toBool()     ? "仅筛查"
                             : method.value("eligible").toBool() ? "通过"
                                                                 : "复查";
                rows << QStringList{
                    asText(method.value("name")),           asText(entry.value("name")),
                    showNumber(entry.value("bias"), 4),     showNumber(entry.value("rsd"), 4),
                    showNumber(entry.value("recovery"), 4), entry.contains("error") ? "超范围" : state};
            }
        }
        out.table({"测定方法", "目标物", "偏差 %", "RSD %", "回收 %", "适用性"}, rows,
                  {25, 18, 14, 13, 13, 17});
        auto judge = study.value("judgment").toObject();
        if (!judge.isEmpty())
            out.para("模型判断   " + asText(judge.value("display")) + "    " +
                         asText(judge.value("reason")),
                     18, sub);
    }
    out.space(595);
    out.heading("04    首次测定的仪器记录");
    auto raw = runs.first().toObject()["raw"].toObject();
    for (auto k : raw.keys()) {
        out.space(522);
        auto r = raw[k].toObject();
        if (r.value("kind") == "curve") {
            out.para(asText(r.value("name")) + "    分项外标 · " + asText(r.value("unit")), 20, sub);
            QList<QStringList> parts;
            for (auto val : r.value("components").toArray()) {
                const auto t = val.toObject();
                parts << fieldList(t, {"name", "value", "r2", "refPct", "recPct"});
            }
            out.table({"项目", "回算浓度", "R²", "核查 %", "回收 %"}, parts, {23, 22, 17, 19, 19});
            out.para("本次分项合计    " + num(r.value("value")) + " " + asText(r.value("unit")) +
                         "    各平行、标准与原始响应见数据附件。",
                     18, sub);
        } else if (r.contains("scan")) {
            if (r.value("origin") == "MANUAL_UNVERIFIED") {
                out.chart(k.toUpper() + "    人工输入标准曲线  R² = " + num(r.value("r2")),
                          r.value("points").toArray(), "浓度 mg/L", "吸光度");
                out.para("人工峰位 " + num(r.value("observedPeak")) + " nm    阴性吸光度 " +
                             num(r.value("negativeAbs")) + "    样品吸光度 " +
                             num(r.value("sample").toArray().at(1)),
                         18, sub);
                continue;
            }
            out.chart(k.toUpper() + "    λ = " + num(r.value("wave")) +
                          " nm      R² = " + num(r.value("r2")) + "      k = " + num(r.value("slope")) +
                          "      b = " + num(r.value("intercept")),
                      r.value("scan").toArray(), "波长 nm", "吸光度");
            out.para("标准残差    " + textList(r.value("residuals").toArray()).join("   "), 17, sub);
        } else {
            auto reading = r.value("raw").toArray().at(0).toObject();
            if (r.contains("endpoint"))
                out.para(asText(r.value("name")) + "    pH " + num(r["endpoint"]) +
                             " · 仅计算体积与当量，未模拟滴定曲线。",
                         19, sub);
            else if (!reading.value("trace").toArray().isEmpty())
                out.chart(k.toUpper() + "     " + asText(reading.value("origin")),
                          reading.value("trace").toArray(), "体积 mL", k == "acid" ? "pH" : "pM");
            if (reading.contains("crossing")) {
                auto fit = reading.value("balance").toObject();
                QString line = "阈值穿越 " + num(reading.value("crossing")) + " mL";
                if (fit.value("accepted").toBool())
                    line +=
                        "   ·   采用局部物料平衡，残差 " + showNumber(fit.value("residualMl"), 4) + " mL";
                else if (!fit.isEmpty())
                    line += "   ·   回退到插值，原因 " + fit.value("reason").toString();
                out.para(line, 18, sub);
            }
            out.para(k + "   初读 " + num(reading.value("initial")) + " mL    终读 " +
                         num(reading.value("final")) + " mL    空白 " + num(reading.value("blank")) +
                         " mL    净耗 " + num(reading.value("net")) + " mL",
                     18, sub);
        }
        out.para(
            "独立核查 " + num(r.value("refPct")) + " %    " +
                (c.value("spike").toBool() ? "加标回收 " + num(r.value("recPct")) + " %" : "未启用加标"),
            18, sub);
    }
    out.para(
        "完整读数、设备轨迹和质控检查分别保存在 observations.csv、curves.csv、quality.csv 和 raw.json。",
        18, sub);
    out.space(350);
    out.heading("05    批内质控与筛查边界");
    QMap<QString, QStringList> checks;
    QMap<QString, int> tally;
    for (auto run : runs) {
        for (auto q : run.toObject()["qc"].toArray()) {
            Obj row = q.toObject();
            auto id = row.value("name").toString();
            ++tally[id];
            if (!row.value("ok").toBool())
                checks[id] << QString::number(run.toObject()["index"].toInt() + 1);
        }
    }
    int total = 0;
    for (auto n : tally)
        total += n;
    out.para("逐次检查 " + QString::number(total) + " 项，涉及 " + QString::number(tally.size()) +
                 " 个判据。平行精密度另行核查。",
             19, sub);
    for (auto it = checks.cbegin(); it != checks.cend(); ++it)
        out.para(it.key() + "    异常重复序号 " + it.value().join("、"), 18, amber);
    if (p.contains("diagnosis"))
        out.para("鉴别建议    " + p.value("diagnosis").toObject()["label"].toString(), 19, amber);
    QList<QStringList> routes;
    for (auto v : p.value("design").toObject()["routes"].toArray()) {
        auto r = textList(v.toArray());
        routes << QStringList{r.value(0), r.value(1), r.value(2), r.value(3), r.value(4)};
    }
    out.para("列出候选路线。只有本批实际记录的分析通道进入统计。快速筛查不能单独作定量结论。", 18, sub);
    out.table({"层级", "目标", "方法", "用途", "条件与复核"}, routes, {7, 14, 22, 20, 37});
}
} // namespace
QStringList steps(const Obj& p) {
    auto c = p.value("config").toObject();
    auto list = routine::procedure(p);
    list.prepend("登记样品 " + asText(c.value("sample")) + "，核对基质与处理前提。" +
                 asText(c.value("matrix")));
    if (c.value("prepMode") == "manual")
        list.prepend("人工配液记录　核对工作液表，填写实际移取、定容及标定值。");
    if (c.value("profile") != "composed" && c.value("titMode") != "manual" &&
        catalog::resolve(c).hasTitration())
        list.append("滴定策略 " + asText(c.value("controller")) + "，最大步长 " + num(c.value("step")) +
                    " mL，等待 " + num(c.value("mixSec")) + " s。每个循环上限 20 mL。");
    return list;
}
static bool writeSop(const Obj& p, const QString& file, const QFont& font) {
    QSaveFile dev(file);
    if (!dev.open(QIODevice::WriteOnly))
        return false;
    {
        Paper out(&dev, p, "ChemPilot 实验操作规程", font);
        out.para("操作规程   /   SOP", 19, green, true);
        describe(out, p);
        procedure(out, p);
        out.finish();
    }
    return dev.commit();
}
bool sop(const Obj& p, const QString& file) {
    return writeSop(p, file, QApplication::font());
}
void writeDocuments(const Obj& p, const Arr& evidence, const QDir& path, const QFont& font) {
    require(writeSop(p, path.filePath("SOP.pdf"), font), "操作规程写入失败。");
    auto file = path.filePath("ChemPilot.pdf");
    QSaveFile dev(file);
    require(dev.open(QIODevice::WriteOnly), "PDF 文件被占用或无法写入。");
    {
        Paper out(&dev, p, "ChemPilot · " + title(p), font);
        describe(out, p);
        results(out, p);
        out.newPage();
        procedure(out, p);
        out.space(300);
        out.heading("研究依据与引用回查");
        out.para("以下来源用于方案原理、软件设计或比较框架。模拟噪声、响应峰形、判据及故障机制为情景假设，"
                 "不代表这些文献报告的实验性能。",
                 19, sub);
        for (auto v : evidence) {
            auto r = v.toObject();
            out.space(145);
            out.para("[" + asText(r.value("id")) + "]   " + asText(r.value("title")), 18, ink, true, 2);
            auto doi = r.value("doi").toString();
            out.para((doi.isEmpty() ? r.value("url").toString() : "DOI  " + doi) + "    " +
                         r.value("level").toString(),
                     16, sub, 4);
            if (!r.value("use").toString().isEmpty())
                out.para("用途   " + r.value("use").toString(), 16, green, false, 14);
        }
        out.finish();
    }
    require(dev.commit(), "PDF 写入失败。");
}
} // namespace report
