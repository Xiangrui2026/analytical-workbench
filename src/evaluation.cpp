#include "domain/catalog.h"
#include "workspace.h"

#include <QJsonDocument>
using namespace ui;

void Workspace::evaluationCard() {
    auto panel = card(
        body, "方法评价实验",
        "选定方法 → 同一组合成样品 → 比较偏差、精密度与回收率 → 人工复核。独立评价不改变既定质控门槛。");
    auto anchor = label("本次研究对照", "heading");
    anchor->setObjectName("methodEvaluation");
    panel->addWidget(anchor);
    const auto profile = catalog::resolve(cfg());
    QList<QPair<QString, QCheckBox*>> boxes;
    auto add = [&](QString id, QString title, bool enabled) {
        auto box = new QCheckBox(title.left(32));
        box->setObjectName("study_" + id);
        box->setChecked(enabled);
        boxes.append({id, box});
    };
    add("current", "当前 · " + profile.instruments, true);
    if (profile.id == "copper" || profile.id == "copper_tit") {
        add(profile.id == "copper" ? "copper_tit" : "copper",
            profile.id == "copper" ? "滴定法 · 单金属 EDTA" : "光度法 · UV-Vis", true);
        panel->addWidget(
            label("同一铜浓度对照。滴定假设已分离其他络合金属，不能直接用于复杂原水。", "warnText"));
    }
    if (profile.hasOptics()) {
        add("peak", "UV-Vis 峰位对准", false);
        add("raw", "RGB 原始响应", true);
        add("log", "RGB 表观吸光度", true);
        add("visual", "目视色阶分档", false);
    }
    if (profile.id != "composed" && profile.hasTitration()) {
        add("adaptive", "自适应滴定", false);
        add("fixed", "固定步长滴定", true);
        add("continuous", "恒速滴定", false);
    }
    const auto choices = p.value("designer").toObject().value("candidates").toArray();
    for (int i = 0; i < choices.size(); i++)
        add(QString("option%1").arg(i),
            "候选 · " + choices.at(i).toObject().value("name").toString().left(16), false);
    auto layout = new QGridLayout;
    for (int i = 0; i < boxes.size(); i++)
        layout->addWidget(boxes[i].second, i / 2, i % 2);
    panel->addLayout(layout);
    auto n = numeric(5, 3, 20, 0, " 次");
    auto start = button(
        "运行方法评价",
        [this, n, boxes] {
            Arr methods;
            for (auto item : boxes)
                if (item.second->isChecked())
                    methods.append(item.first);
            guard([&] { evaluateMethods(methods, n->value()); });
        },
        "secondary", "chart");
    start->setObjectName("runStudy");
    start->setEnabled(!p.contains("approval") && !p.contains("draft"));
    panel->addWidget(row({field("配对仿真次数", n), nullptr, start}));
    panel->addWidget(label(
        "快检单独列出。图像与色阶使用合成的 8 位色块，不代表相机实测。正式审批后记录只读。", "micro"));
    auto studies = p.value("methodStudies").toArray();
    if (studies.isEmpty())
        return;
    auto latest = studies.last().toObject();
    QList<QStringList> rows;
    for (auto item : latest.value("rows").toArray()) {
        auto method = item.toObject();
        auto stats = method.value("stats").toArray();
        for (auto sample : stats) {
            auto q = sample.toObject();
            QString decision = asText(q.value("error"));
            if (!q.contains("error")) {
                decision = method.value("screen").toBool()     ? "仅筛查"
                           : method.value("eligible").toBool() ? "通过"
                                                               : "需复查";
                if (q.contains("bandMatch"))
                    decision =
                        "分档 " + QString::number(q.value("bandMatch").toDouble() * 100, 'g', 3) + "%";
            }
            rows << QStringList{asText(method.value("name")),       asText(q.value("name")),
                                showNumber(q.value("bias"), 4),     showNumber(q.value("rsd"), 4),
                                showNumber(q.value("recovery"), 4), decision};
        }
        if (stats.isEmpty())
            rows << QStringList{asText(method.value("name")),
                                "—",
                                "—",
                                "—",
                                "—",
                                strings(method.value("errors").toArray()).join("，")};
    }
    auto grid = table({"方法", "目标物", "偏差 %", "RSD %", "回收 %", "适用性"}, rows.size(), 8);
    int i = 0;
    for (auto r : rows)
        populate(grid, i++, r);
    grid->setObjectName("studyResults");
    auto selectedMetrics = new QHBoxLayout;
    selectedMetrics->addWidget(label("显示指标", "micro"));
    for (int j = 2; j <= 4; ++j) {
        auto item = new QCheckBox(grid->horizontalHeaderItem(j)->text());
        item->setChecked(true);
        connect(item, &QCheckBox::toggled, grid, [j, grid](bool on) { grid->setColumnHidden(j, !on); });
        selectedMetrics->addWidget(item);
    }
    selectedMetrics->addStretch();
    panel->addLayout(selectedMetrics);
    panel->addWidget(grid);
    auto verdict = latest.value("judgment").toObject();
    if (!verdict.isEmpty()) {
        panel->addWidget(label("方法比较判断    " + asText(verdict.value("display")) + "    ·    " +
                                   asText(verdict.value("model")),
                               "status"));
        panel->addWidget(label(asText(verdict.value("reason"))));
    } else if (!p.contains("approval")) {
        auto judge =
            button("交给 AI 判断本次评价", [this] { guard([this] { judgeStudy(); }); }, "secondary", "ai");
        judge->setObjectName("judgeStudy");
        panel->addWidget(
            row({judge, label("单次请求，仅发送方法与仿真指标。不会替换已验证条件。", "micro"), nullptr}));
    }
    QStringList history;
    for (auto v : studies)
        history << asText(v.toObject().value("at")) + "    ·    n = " + asText(v.toObject().value("n"));
    auto prior = select(history, history.size() - 1);
    panel->addWidget(
        row({prior, button("查看该次原始评价数据", [this, prior, studies] {
                 dialogText(this, "方法评价与质控",
                            QString::fromUtf8(
                                QJsonDocument(studies.at(prior->currentIndex()).toObject()).toJson()));
             })}));
}

void Workspace::evaluateMethods(Arr methods, int n) {
    if (p.contains("approval") || p.contains("draft") || reached(p) != 5 || methods.isEmpty())
        throw std::runtime_error("请在批准前选择至少一种方法。");
    Obj custom;
    auto options = p.value("designer").toObject().value("candidates").toArray();
    for (int i = 0; i < options.size(); i++)
        custom[QString("option%1").arg(i)] = options.at(i);
    request("method_experiment", {{"methods", methods}, {"custom", custom}, {"n", n}}, [this](Obj data) {
        auto studies = p.value("methodStudies").toArray();
        data["at"] = stamp();
        data["configHash"] = hashOf(cfg());
        studies.append(data);
        remember("methodStudies", studies, "完成配对方法评价，保存全部模拟结果");
        render(5);
        reveal("studyResults");
    });
}

void Workspace::judgeStudy() {
    auto studies = p.value("methodStudies").toArray();
    if (studies.isEmpty() || p.contains("approval") || p.contains("draft"))
        throw std::runtime_error("没有可判断的实验。");
    auto study = studies.last().toObject();
    if (study.contains("judgment"))
        throw std::runtime_error("已有判断，请先查看。");
    Arr methods;
    QMap<QString, QString> eligible;
    for (auto value : study.value("rows").toArray()) {
        auto item = value.toObject();
        auto name = asText(item.value("name"));
        auto id = asText(item.value("id"));
        if (item.value("eligible").toBool() && !item.value("screen").toBool())
            eligible[id] = name;
        Arr stats;
        for (auto it : item.value("stats").toArray()) {
            auto stat = it.toObject();
            stat.remove("readings");
            stats.append(stat);
        }
        methods.append(Obj{{"id", id},
                           {"name", name},
                           {"stats", stats},
                           {"eligible", eligible.contains(id)},
                           {"screen", item.value("screen")},
                           {"errors", item.value("errors")},
                           {"seconds", item.value("time")},
                           {"sampleMl", item.value("volume")}});
    }
    Obj input{{"stage", "evaluate"},
              {"methods", methods},
              {"goal", cfg().value("goal")},
              {"n", study.value("n")}};
    Arr messages{Obj{{"role", "system"},
                     {"content",
                      "你是方法实验设计者。按同一组合成样品的偏差、精密度、回收率和适用范围比较。保留筛查但"
                      "不能定量放行。只返回 JSON，字段为 id 和 reason。id 只能是 eligible 为真的方法编号或 "
                      "hold。reason 是有数据依据的中文结论及后续复核建议，不得宣称实测。"}},
                 Obj{{"role", "user"}, {"content", QString::fromUtf8(json(input))}}};
    modelChat(messages, [this, studies, study, eligible](QString response) mutable {
        auto decision = parse(response.toUtf8());
        auto id = decision.value("id").toString(), reason = decision.value("reason").toString().trimmed();
        if (decision.size() != 2 || (id != "hold" && !eligible.contains(id)) || reason.isEmpty() ||
            reason.size() > 1000)
            throw std::runtime_error("模型选择了不合格或仅供筛查的方法，或格式无效。未纳入工程。");
        decision["model"] = model;
        decision["provider"] = provider;
        decision["at"] = stamp();
        decision["display"] = id == "hold" ? "暂缓选择" : eligible.value(id);
        study["judgment"] = decision;
        studies[studies.size() - 1] = study;
        remember("methodStudies", studies, "保存方法比较判断，保留原始实验与既定方案");
        render(5);
        reveal("studyResults");
    });
}
