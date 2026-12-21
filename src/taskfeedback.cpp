#include "workspace.h"

namespace {
int modelStep(const QString& stage) {
    return stage == "judge" ? 5 : stage == "select" ? 3 : 1;
}

QString modelStage(const QString& stage) {
    return stage == "judge"    ? "判断预实验与验证结果"
           : stage == "select" ? "比较候选并选型"
                               : "设计候选方案";
}
} // namespace

void Workspace::localActivity(const QString& command, const Obj& input) {
    if (command == "auto_design") {
        auto state = input["state"].toObject();
        auto stage = state["stage"].toString();
        bool offline = input["mode"] == "local" || state["mode"] == "local";
        if (offline) {
            activity->start(stage.isEmpty() ? "离线生成候选条件" : "本地模拟与质控检查",
                            "使用本地数值模型，不调用在线服务。");
        } else if (stage.isEmpty()) {
            activity->start("整理需求与测定目标", "正在准备候选设计所需的条件。", 1, 5);
        } else if (stage == "propose" || stage == "inventory") {
            activity->start("计算候选方案", "核查试样用量、模拟库存与各方案的响应。", 2, 5);
        } else if (stage == "judge") {
            activity->start("核对模型判断", "核对质控数据和修订要求。通过后进入人工审核。", 5, 5);
        } else {
            activity->start("模拟与实验核查", "按选定条件计算，并核查本阶段的读数。", 4, 5);
        }
        return;
    }
    if (command == "batch") {
        int n = cfg()["n"].toInt(), i = input["index"].toInt();
        activity->start(input.contains("manual") ? "校验人工读数" : "模拟测定中",
                        QString("已保存 %1 / %2 次测定。停止会保留已完成的读数。").arg(i).arg(n), i + 1, n);
        return;
    }
    static const QMap<QString, QString> titles{{"benchmark", "运行配对对照研究"},
                                               {"compare", "比较候选条件"},
                                               {"interpret", "解析任务"},
                                               {"document", "读取本地文档"},
                                               {"design", "生成测定方案"},
                                               {"forecast", "运行虚拟仿真"},
                                               {"prepare", "核对配液记录"},
                                               {"pre", "处理预实验数据"},
                                               {"verify", "进行独立验证"},
                                               {"summarize", "汇总测定结果与质控数据"},
                                               {"method_experiment", "运行方法评价"},
                                               {"batch_check", "检查复用条件与库存"}};
    activity->start(titles.value(command, "正在处理本地任务"), command == "benchmark"
                                                                   ? "对照计算可能需要几分钟，可随时停止。"
                                                                   : "本地计算中，可随时停止。");
}

void Workspace::webActivity(bool modelRequest, bool designRequest) {
    if (!modelRequest) {
        activity->start("检索文献题录",
                        page == 0 ? "正在查询 Crossref。检索失败将直接设计，点击停止可取消整个流程。"
                                  : "正在查询 " + engine + "，题录将按 DOI 去重。");
    } else if (!designRequest) {
        activity->start("等待模型回复", "正在等待 " + provider + " 完成请求。");
    } else {
        const auto work = p["designerWork"].toObject(), state = work["state"].toObject();
        const auto stage = state["stage"].toString();
        auto title = work.contains("issue") ? "AI 正在修正回复" : "AI 正在" + modelStage(stage);
        auto detail = QString("%1  ·  第 %2 轮  ·  %3")
                          .arg(provider)
                          .arg(state["round"].toInt(1))
                          .arg(work.contains("issue") ? work["issue"].toString().simplified().left(54)
                                                      : "等待模型返回，停止后可从当前步骤继续。");
        activity->start(title, detail, modelStep(stage), 5);
    }
}

void Workspace::designNotice(const Obj& work) {
    auto state = work["state"].toObject();
    auto stage = state["stage"].toString();
    if (state["inputHash"] != hashOf(cfg()))
        return;
    if (stage == "hold") {
        activity->notice("设计已暂停", state["reason"].toString(),
                         state.contains("concept") ? "已保存研究构想。可查看构想或修改需求后重新设计。"
                                                   : "可在设计记录中查看依据，调整需求后重新设计。");
        return;
    }
    bool network = work.contains("serviceIssue");
    if (!network && !work.contains("issue"))
        return;
    QString title = QString("第 %1 步 · %2%3")
                        .arg(modelStep(stage))
                        .arg(stage == "judge"    ? "实验判断"
                             : stage == "select" ? "候选选型"
                                                 : "方案设计")
                        .arg(work["cancelled"].toBool() ? "已停止" : "未完成");
    auto reason = work[network ? "serviceIssue" : "issue"].toString();
    if (!network && reason.contains("JSON"))
        reason = "模型返回的格式无法读取。无需修改实验需求。\n" + reason;
    auto advice = network ? "已保留进度。在右下角继续当前设计即可，不会重复之前的计算。"
                          : "已保留进度。点击右下角“带反馈重试本步”，将把检查结果交给模型修正。";
    activity->notice(title, reason, advice, true);
}

void Workspace::webProblem(QString reason, bool designRequest, bool cancelled) {
    if (!cancelled)
        errorText = reason;
    if (!designRequest) {
        tip(reason, !cancelled);
        return;
    }
    auto work = p.value("designerWork").toObject();
    if (!work.contains("messages")) {
        tip(reason, true);
        return;
    }
    // Store our own diagnostic only. Never persist a provider's HTTP body or headers.
    work["serviceIssue"] = reason;
    work["cancelled"] = cancelled;
    remember("designerWork", work,
             cancelled ? "停止模型请求，保留当前步骤" : "模型请求未完成，保留当前步骤");
    render(0);
}
