#include "domain/catalog.h"
#include "workspace.h"

#include <QHeaderView>
#include <QJsonDocument>
#include <stdexcept>

using namespace ui;
namespace {
bool legacyRequest(const Obj& state) {
    const auto stage = state.value("stage").toString();
    return (stage == "propose" || stage == "select" || stage == "judge") &&
           state.value("designProtocol").toInt() < 4;
}
QString searchTerms(QString text) {
    QStringList terms;
    const QList<QPair<QString, QString>> words = {{"酱油", "soy sauce"},
                                                  {"氨基酸态氮", "amino nitrogen"},
                                                  {"氨基酸", "free amino acids"},
                                                  {"总酸", "titratable acidity"},
                                                  {"水样", "water"},
                                                  {"铜", "copper"},
                                                  {"铁", "iron"},
                                                  {"硬度", "hardness"},
                                                  {"钙", "calcium"},
                                                  {"镁", "magnesium"},
                                                  {"维生素", "vitamin"},
                                                  {"果汁", "juice"},
                                                  {"牛奶", "milk"},
                                                  {"咖啡因", "caffeine"},
                                                  {"硝酸盐", "nitrate"},
                                                  {"磷酸盐", "phosphate"},
                                                  {"蛋白", "protein"},
                                                  {"氯离子", "chloride"},
                                                  {"葡萄糖", "glucose"},
                                                  {"滴定", "titration"},
                                                  {"光度", "spectrophotometry"}};
    for (auto [term, en] : words)
        if ((text.contains(term) || text.contains(en, Qt::CaseInsensitive)) &&
            !(term == "氨基酸" && text.contains("氨基酸态氮")))
            terms << en;
    return terms.isEmpty() ? QString{} : terms.join(" ") + " determination";
}
QString pretty(const Obj& data) {
    return QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Indented));
}
QString stageLabel(const QString& stage) {
    return QMap<QString, QString>{{"propose", "需求与方法设计"},
                                  {"select", "候选比较与选型"},
                                  {"judge", "预实验与验证判断"},
                                  {"pilot", "仿真通过 · 请选择预实验"},
                                  {"manualPrep", "人工配液"},
                                  {"manualPre", "预实验读数"},
                                  {"manualVerify", "独立验证读数"},
                                  {"inventory", "库存核对"},
                                  {"hold", "已暂停"},
                                  {"ready", "待复核"}}
        .value(stage, stage);
}
QString briefModel(const Obj& state) {
    return state.value("mode") == "llm"
               ? state.value("provider").toString() + " · " + state.value("model").toString()
               : "本地约束寻优 · 离线";
}
} // namespace

void Workspace::taskPage() {
    if (pilotSelectionActive()) {
        pilotPage(p.value("designerWork").toObject().value("state").toObject());
        return;
    }
    if (manualEditor) {
        manualTaskPage();
        return;
    }
    const bool frozen = p.contains("approval");
    const bool edited = p.contains("draft");
    auto intro = card(body, "你希望测定什么？",
                      "写明样品、待测物、范围和用途。可选填原样体积、平行次数和精度偏好。");
    auto note = area("task", 100);
    note->setPlaceholderText("例如，水样中铜约 1.6 mg/L，平行 3 次。现场先快检，再定量复核。");
    intro->addWidget(note);
    auto matrix = edit("matrix");
    intro->addWidget(row({field("基质与前提", matrix), field("样品编号", edit("sample")),
                          button("导入文档", [this] { importDoc(); }, "secondary", "file")}));
    if (p.contains("document"))
        intro->addWidget(
            label("已提取 " + asText(p.value("document").toObject().value("file")) + "，发送前请核对简报。",
                  "micro"));
    auto plan =
        card(body, "自动设计 · 只需最终审核",
             "前处理与候选方案  →  模拟选型  →  配液、预实验与验证  →  审核后模拟测定并归档", "mint");
    auto setup = button("模型设置", [this] { go(11); }, "secondary", "ai");
    auto local =
        button("离线自动试跑", [this] { guard([this] { beginDesign(false); }); }, "secondary", "play");
    local->setObjectName("offlineDesign");
    auto more = button(
        "手动设计与高级条件",
        [this] {
            manualEditor = true;
            render(0);
        },
        "ghost");
    more->setObjectName("manualEditor");
    plan->addWidget(row({label(provider + "  /  " + model, "heading"), nullptr, setup, local, more}));
    auto manual = new QCheckBox("预实验前暂停，改用人工 SOP 或查看模拟数据");
    manual->setChecked(pauseAtPilot);
    manual->setObjectName("pauseAtPilot");
    connect(manual, &QCheckBox::toggled, this, [this](bool on) { pauseAtPilot = on; });
    auto search = new QCheckBox("设计前查论文");
    search->setObjectName("searchOnDesign");
    search->setChecked(searchOnDesign);
    auto term = line(designSearchTerm, "只向 Crossref 发送此处的检索词。留空时直接设计");
    term->setObjectName("designSearchTerm");
    term->setMaxLength(180);
    term->setVisible(searchOnDesign);
    auto suggest = [this, note, matrix, term] {
        if (!term->isModified() && searchOnDesign) {
            static const auto example = parse(readResource("lab/profile.json"))["matrix"].toString();
            auto sample = matrix->text() == example ? QString{} : matrix->text();
            designSearchTerm = searchTerms(note->toPlainText() + " " + sample);
            term->setText(designSearchTerm);
        }
    };
    connect(search, &QCheckBox::toggled, term, [this, term, suggest](bool enabled) {
        searchOnDesign = enabled;
        term->setVisible(enabled);
        if (enabled && !term->isModified())
            suggest();
    });
    connect(note, &QPlainTextEdit::textChanged, term, suggest);
    connect(matrix, &QLineEdit::textChanged, term, suggest);
    connect(term, &QLineEdit::textEdited, term, [this](QString s) { designSearchTerm = s; });
    plan->addWidget(row({search, manual, nullptr}));
    plan->addWidget(term);
    plan->addWidget(label("默认按原理直接设计。可选查题录，仅发送框内检索词。一般 3 次模型请求，可修订 1 "
                          "轮，格式错误自动纠正 1 次。离线试跑不调用模型。",
                          "micro"));
    if (p.contains("designerWork")) {
        auto pending = p.value("designerWork").toObject();
        auto state = pending.value("state").toObject();
        if (legacyRequest(state)) {
            auto info =
                card(body, "需求已保留，可用新版重新设计",
                     "旧版请求与当前引擎不兼容。重新设计会保留旧版本。如需接着处理旧数据，请使用原版本。",
                     "warning");
            if (pending.contains("issue"))
                info->addWidget(label("上次停止原因　" + pending.value("issue").toString(), "micro"));
        } else if (state.value("stage") == "pilot" ||
                   state.value("stage").toString().startsWith("manual")) {
            auto resume = card(body, "已保存预实验进度", stageLabel(state.value("stage").toString()));
            resume->addWidget(button("继续预实验", [this, state] {
                if (state.value("inputHash") != hashOf(cfg())) {
                    tip("需求已修改。恢复原需求后可继续，或按新需求重新设计。", true);
                    return;
                }
                showBrief = false;
                render(0);
            }));
        } else
            designRecord(state, true);
        if (state.value("stage") == "ready") {
            auto save = card(body, "方案已生成", "上次未能写入库存与工程。核查模拟库存后可直接重试保存。");
            save->addWidget(button("重新保存方案", [this, state] { installDesign(state); }));
        }
        if (!legacyRequest(state) && pending.contains("messages")) {
            auto l = card(body, "已保存的模型请求", "可查看本步输入。继续设计请使用右下角按钮。");
            l->addWidget(row({button("查看待发数据",
                                     [this, pending] {
                                         dialogText(this, "本次模型输入",
                                                    pending.value("messages")
                                                        .toArray()
                                                        .last()
                                                        .toObject()
                                                        .value("content")
                                                        .toString());
                                     }),
                              nullptr}));
        }
    }
    if (p.contains("designer") && !edited)
        designRecord(p.value("designer").toObject());
    if (p.contains("design")) {
        auto r = card(body, "工程中的方法", "重新设计会保留旧版本。原批准方案可直接用于新样品。");
        r->addWidget(row(
            {button("查看当前策略", [this] { go(1); }), button("复用已批准方法", [this] { go(14); }),
             nullptr,
             button(
                 "重新用模型设计", [this] { guard([this] { beginDesign(true); }); }, "secondary", "ai")}));
    }
    const auto saved = p.value("designerWork").toObject();
    const auto pendingStage = saved.value("state").toObject().value("stage").toString();
    const bool sameTask = saved.value("state").toObject().value("inputHash") == hashOf(cfg());
    if (sameTask && (pendingStage == "pilot" || pendingStage.startsWith("manual"))) {
        action("继续预实验", [this] {
            if (p.value("designerWork").toObject().value("state").toObject().value("inputHash") !=
                hashOf(cfg())) {
                tip("需求已修改，请先核对当前任务。", true);
                render(0);
                return;
            }
            showBrief = false;
            render(0);
        });
    } else if (sameTask && pendingStage == "ready") {
        action("重新保存方案", [this, saved] { installDesign(saved.value("state").toObject()); });
    } else if (saved.contains("messages") && sameTask) {
        action(
            legacyRequest(saved["state"].toObject()) ? "用新版 AI 重新设计"
            : saved.contains("issue")                ? "带反馈重试本步"
                                                     : "继续当前设计",
            [this, saved] { resumeDesign(saved); }, true, "ai");
    } else if (!edited && reached(p) >= 5)
        action(frozen ? "查看批准方法" : "复核方案与实验数据", [this] {
            if (p.contains("draft")) {
                render(0);
                return;
            }
            go(5);
        });
    else
        action("用 AI 自动设计", [this] { beginDesign(true); }, true, "ai");
    if (sameTask && legacyRequest(saved["state"].toObject())) {
        tip("可使用当前需求重新设计，也可先离线试跑。");
        activity->notice("已恢复旧版需求", "旧版只支持水样方案。新版会按当前需求重建设计，原记录将保留。",
                         "上次停止原因　" +
                             saved["issue"].toString("旧版请求与当前引擎不兼容。").simplified().left(60));
    } else if (sameTask &&
               (saved.contains("serviceIssue") || saved.contains("issue") || pendingStage == "hold")) {
        tip(pendingStage == "hold" ? "设计记录已保存，请核对暂停原因。"
                                   : "进度已保存。继续本步会重新请求模型。");
        designNotice(saved);
    } else
        tip("模型接收需求、基质、方法条件、题录与质控摘要。离线试跑不会联网。");
}

void Workspace::beginDesign(bool external) {
    flush();
    showBrief = false;
    if (p.contains("basis") || cfg().value("task").toString().trimmed().isEmpty())
        throw std::runtime_error("请在独立测定工程中填写研究需求。");
    if (external && (model.trimmed().isEmpty() || endpoint.trimmed().isEmpty() ||
                     (provider != "兼容服务" && token.isEmpty()))) {
        message = "请自行填写服务与密钥。返回设计入口后再启动，不会自动发送。";
        render(11);
        return;
    }
    if (external && searchOnDesign) {
        findDesignPapers(designSearchTerm.trimmed());
        return;
    }
    startDesign(external);
}
void Workspace::startDesign(bool external, const Obj& retrieval) {
    if (p.contains("designerWork")) {
        db.snapshot(p, "保留上次中断或暂缓的自动设计");
        p.remove("designerWork");
        p.remove("pilotEntries");
        save();
    }
    Arr evidence;
    for (auto item : retrieval.value("items").toArray()) {
        auto ref = item.toObject();
        evidence.append(Obj{{"id", ref["id"]},
                            {"title", ref["title"].toString().left(200)},
                            {"year", ref["year"]},
                            {"doi", ref["doi"]},
                            {"level", ref["level"]}});
    }
    for (auto r : db.methods()) {
        const auto id = r.value("id").toString();
        if (!QStringList{"M01", "M02", "M03", "M04", "M05", "M06", "M07", "M08", "M09", "M23", "M24", "M25"}
                 .contains(id))
            continue;
        evidence.append(Obj{{"id", id},
                            {"title", r.value("title")},
                            {"limits", r.value("limits")},
                            {"refs", r.value("refs")}});
    }
    for (auto id : p.value("sources").toArray()) {
        auto ref = db.reference(id.toString());
        evidence.append(Obj{
            {"id", id}, {"title", ref.value("title").toString().left(180)}, {"level", ref.value("level")}});
        if (evidence.size() >= 24)
            break;
    }
    expandedReview = false;
    designTurn({{"mode", external ? "llm" : "local"},
                {"evidence", evidence},
                {"autonomous", !pauseAtPilot},
                {"retrieval", retrieval}});
}
void Workspace::designTurn(Obj input) {
    request("auto_design", input, [this](Obj response) { handleTurn(response); });
    if (lab.busy())
        tip("可随时停止，已保存的步骤会保留。");
}
void Workspace::handleTurn(Obj output) {
    auto state = output.value("state").toObject();
    const auto phase = state.value("stage").toString();
    if (!state.contains("inputHash")) {
        state["inputHash"] = hashOf(cfg());
        state["started"] = stamp();
        if (state.value("mode") == "llm") {
            state["provider"] = provider;
            state["model"] = model;
            state["addressHash"] = hashOf(Obj{{"address", endpoint}});
        }
    }
    if (state.value("inputHash") != hashOf(cfg()))
        throw std::runtime_error("任务条件已改变，请重新设计。");
    if (output.contains("messages") && state["intent"].toObject()["profile"] != "composed") {
        auto msgs = output.value("messages").toArray();
        auto system = msgs.at(0).toObject();
        system["content"] =
            system.value("content").toString() +
            " 仪器约定：pH 7 穿越仅用于一元强酸。硬度和钙为不同分样，用络合响应确定终点。统计字段 "
            "bias、worst、errorPct、rsd、recovery 均以 % 表示。不要在偏差后写浓度单位。";
        msgs[0] = system;
        output["messages"] = msgs;
    }
    if (phase == "inventory") {
        Arr checks;
        for (auto r : state.value("records").toArray())
            checks.append(db.requirements(r.toObject(), true));
        designTurn({{"state", state}, {"inventory", checks}});
    } else if (phase == "ready") {
        output["state"] = state;
        remember("designerWork", output, "设计判断已完成，待存入工程");
        try {
            installDesign(state);
        } catch (...) {
            render(0);
            throw;
        }
    } else {
        output["state"] = state;
        const auto previous = p.value("designerWork").toObject().value("state").toObject();
        if (phase == "pilot" && previous.value("stage") != "manualPrep")
            p.remove("pilotEntries");
        showBrief = false;
        remember("designerWork", output, "自动设计 · " + stageLabel(phase));
        render(0);
        if (phase == "hold") {
            reveal("designTrace");
        } else if (output.contains("messages")) {
            if (state.value("provider") != provider || state.value("model") != model ||
                (provider != "兼容服务" && token.isEmpty())) {
                tip("请在模型设置恢复当前服务后继续。实验数据已保存。", true);
                return;
            }
            sendDesignTurn(output);
        }
    }
}
void Workspace::resumeDesign(Obj pending) {
    auto state = pending.value("state").toObject();
    if (state.value("inputHash") != hashOf(cfg()))
        throw std::runtime_error("任务条件已改变，请重新设计。");
    if ((provider != "兼容服务" && token.isEmpty()) || endpoint.isEmpty() || model.isEmpty()) {
        message = "请自行填写模型凭据，返回后继续本步。";
        render(11);
        return;
    }
    if (legacyRequest(state)) {
        // Avoid spending a model request on a checkpoint the new engine cannot evaluate.
        beginDesign(true);
        return;
    }
    sendDesignTurn(pending);
}
void Workspace::designIssue(const QString& message) {
    auto work = p.value("designerWork").toObject();
    auto msgs = work.value("messages").toArray();
    if (msgs.size() < 2) {
        warn(message);
        return;
    }
    auto context = parse(msgs.at(1).toObject().value("content").toString().toUtf8());
    context["validationFeedback"] = message.left(480);
    context["repair"] = "仅修复本阶段的响应。按 schema 输出一个 JSON 对象。保持已确定的目标，使用 "
                        "permittedProfiles，参数仅选当前方法允许的键。";
    msgs[1] = Obj{{"role", "user"}, {"content", QString::fromUtf8(json(context))}};
    work["messages"] = msgs;
    work.remove("serviceIssue");
    work.remove("cancelled");
    work["issue"] = message.left(500);
    auto state = work.value("state").toObject();
    auto repairs = state.value("repairs").toArray();
    const bool retry = state.value("autonomous").toBool() && repairs.isEmpty() &&
                       !message.contains("引擎已变更") && !message.contains("超时");
    if (retry) {
        repairs.append(
            Obj{{"at", stamp()}, {"stage", state.value("stage")}, {"reason", message.left(300)}});
        state["repairs"] = repairs;
        work["state"] = state;
    }
    remember("designerWork", work, "设计检查未通过，保留当前步骤和修正提示");
    if (retry) {
        sendDesignTurn(work);
        tip("已反馈具体问题，模型正在自动修正本步。");
        return;
    }
    render(0);
}
void Workspace::sendDesignTurn(Obj pending) {
    auto state = pending.value("state").toObject();
    if (state.value("inputHash") != hashOf(cfg()) || state.value("provider") != provider ||
        state.value("model") != model || state.value("addressHash") != hashOf(Obj{{"address", endpoint}}))
        throw std::runtime_error("请恢复原需求和模型设置，或开始新设计。");
    auto messages = pending.value("messages").toArray();
    modelChat(
        messages,
        [this, state, messages](QString answer) mutable {
            auto inputs = state.value("requests").toArray();
            inputs.append(Obj{{"at", stamp()},
                              {"stage", state.value("stage")},
                              {"sha256", hashOf(Obj{{"messages", messages}})}});
            state["requests"] = inputs;
            designTurn({{"state", state}, {"answer", answer}});
        },
        true);
    tip(QString("模型正在处理 %1    ·    第 %2 轮")
            .arg(stageLabel(state.value("stage").toString()))
            .arg(state.value("round").toInt()));
}
void Workspace::installDesign(Obj state) {
    if (state.value("inputHash") != hashOf(cfg()))
        throw std::runtime_error("当前需求与待保存的方案不一致。请恢复原需求或重新设计。");
    auto trial = state.take("trial").toObject();
    if (!state.value("checks").toObject().value("ok").toBool() ||
        !trial.value("verify").toObject().value("summary").toObject().value("ok").toBool())
        throw std::runtime_error("尚未通过独立验证。");
    const auto why = briefModel(state) + " 完成设计、计算与验证判断，等待人工复核";
    auto original = p;
    original.remove("designerWork");
    original.remove("pilotEntries");
    auto before = original;
    before["draft"] = trial.value("config");
    auto next = revisedProject(before, why, 0);
    next.remove("scopeReview");
    next.remove("intakeNote");
    next.remove("methodNote");
    state["completed"] = stamp();
    next["designer"] = state;
    auto sources = next.value("sources").toArray();
    for (auto item : state.value("retrieval").toObject()["items"].toArray()) {
        const auto id = item.toObject()["id"].toString();
        if (!id.isEmpty() && !sources.contains(id))
            sources.append(id);
    }
    if (!sources.isEmpty())
        next["sources"] = sources;
    if (trial.contains("study")) {
        auto study = trial.value("study").toObject();
        auto selected = state.value("selection").toObject()["index"].toInt();
        auto chosen = state.value("overview").toArray().at(selected).toObject();
        study["at"] = stamp();
        study["judgment"] = Obj{{"id", study.value("selected")},
                                {"display", chosen.value("name")},
                                {"reason", state.value("judgment").toObject().value("reason")},
                                {"model", briefModel(state)}};
        next["methodStudies"] = Arr{study};
    }
    for (auto k : {"design", "forecast", "pre", "verify"})
        next[k] = trial.value(k);
    next["step"] = 5;
    for (auto e : state.value("events").toArray()) {
        auto a = e.toObject();
        logEvent(next, stageLabel(a.value("stage").toString()) + " · " +
                           a.value("reply").toObject().value("reason").toString());
    }
    reconcileDesign(next);
    db.applyPreparation(next, trial.value("prep").toObject(),
                        original.contains("design") ? original : Obj{});
    p = next;
    selectedRun = 0;
    updateSelector();
    expandedReview = false;
    message = "计算与验证完成。请审核处理步骤、数据与适用范围。";
    render(5);
}
void Workspace::designRecord(const Obj& state, bool pending) {
    auto decision = state.value("judgment").toObject();
    const auto target = state.value("base").toObject();
    auto panel =
        card(body, pending ? "自动设计进度" : "方法设计与实验判断",
             briefModel(state) + "    ·    " + QString::number(state.value("round").toInt()) + " 轮");
    auto trace = label(pending ? state.value("reason").toString(stageLabel(state.value("stage").toString()))
                               : decision.value("reason").toString(),
                       pending ? "warnText" : "status");
    trace->setObjectName("designTrace");
    panel->addWidget(trace);
    if (state.contains("concept"))
        panel->addWidget(label("研究构想 · 尚未模拟\n" + state["concept"].toString(), "body"));
    auto search = state.value("retrieval").toObject();
    if (!search.isEmpty()) {
        panel->addWidget(label(search["note"].toString(), "micro"));
        for (auto item : search["items"].toArray()) {
            auto r = item.toObject();
            panel->addWidget(label(r["id"].toString() + "   " + r["year"].toString() + "   " +
                                       r["title"].toString() + "   " + r["doi"].toString(),
                                   "micro"));
        }
    }
    for (auto line : state.value("notices").toArray())
        panel->addWidget(label(line.toString(), "micro"));
    auto proposal = state.value("proposal").toObject();
    if (!proposal.isEmpty()) {
        const auto method = catalog::resolve(pending ? target : cfg());
        QStringList fields;
        for (auto item : method.inputs)
            fields << item.name + " " + asText(target.value(item.key)) + " " + item.unit;
        panel->addWidget(label(method.name + "    ·    模拟输入   " + fields.join("    ") +
                                   "    ·    可用 " + asText(target.value("sampleMl")) + " mL",
                               "muted"));
        panel->addWidget(label(proposal.value("reason").toString()));
        if (!state.value("intent").toObject().value("questions").toArray().isEmpty())
            panel->addWidget(
                label(strings(state.value("intent").toObject().value("questions").toArray()).join("  "),
                      "warnText"));
        auto strategy = pending ? proposal.value("strategy").toObject()
                                : p.value("design").toObject().value("strategy").toObject();
        if (!pending)
            for (auto item : p.value("design").toObject().value("textAudit").toArray())
                panel->addWidget(label(item.toString(), "warnText"));
        for (auto key :
             QStringList{"qualitative", "screening", "quantitative", "interference", "confirmation"}) {
            auto caption = QMap<QString, QString>{{"qualitative", "定性"},
                                                  {"screening", "快检"},
                                                  {"quantitative", "定量"},
                                                  {"interference", "干扰"},
                                                  {"confirmation", "复核"}}
                               .value(key);
            panel->addWidget(label(caption + "    " + strategy.value(key).toString()));
        }
    }
    const auto rows = state.value("overview").toArray();
    if (!rows.isEmpty()) {
        auto tableView =
            table({"候选条件", "方法", "初筛偏差 %", "预计秒", "样量 mL", "结论"}, rows.size(), 4);
        tableView->setObjectName("candidateTable");
        auto evaluations =
            state.value("checks").toObject().value("evaluation").toObject().value("methods").toArray();
        int i = 0;
        for (auto row : rows) {
            auto v = row.toObject();
            auto status =
                v.value("eligible").toBool() ? "通过" : strings(v.value("errors").toArray()).join("，");
            bool chosen = state.value("selection").toObject().value("index").toInt(-1) == i;
            if (chosen)
                status = "选定";
            if (v.value("eligible").toBool() && i < evaluations.size()) {
                auto result = evaluations.at(i).toObject();
                status =
                    result.value("eligible").toBool() ? (chosen ? "复评选定" : "复评通过") : "复评未过";
            }
            auto name = QString::number(i) + "  " + asText(v.value("name"));
            populate(tableView, i++,
                     {name, asText(v.value("technique")), showNumber(v.value("worst")),
                      showNumber(v.value("time")), showNumber(v.value("volume")), status});
        }
        panel->addWidget(tableView);
        if (!evaluations.isEmpty())
            panel->addWidget(label(
                "初筛与独立复评使用不同模拟样本。模型说明仅供复核，偏差单位为 %，以计算表为准。", "micro"));
    }
    if (state.contains("selection"))
        panel->addWidget(label(state.value("selection").toObject().value("reason").toString(), "muted"));
    if (!decision.isEmpty())
        panel->addWidget(label("请复核    " + decision.value("review").toString(), "warnText"));
    panel->addWidget(
        row({button("查看计算与质控明细",
                    [this, state] {
                        dialogText(this, "机器数据",
                                   pretty(Obj{{"candidates", state.value("overview")},
                                              {"checks", state.value("checks")}}));
                    }),
             button("查看每轮判断与修订",
                    [this, state] {
                        QStringList text;
                        for (auto item : state.value("events").toArray()) {
                            auto event = item.toObject();
                            text << QString("第 %1 轮   ").arg(event.value("round").toInt()) +
                                        stageLabel(event.value("stage").toString()) + "\n" +
                                        pretty(event.value("reply").toObject());
                        }
                        for (auto item : state.value("history").toArray())
                            text << "上轮比较与失败数据\n" +
                                        pretty(Obj{{"checks", item.toObject().value("checks")},
                                                   {"overview", item.toObject().value("overview")}});
                        dialogText(this, "自动设计记录", text.join("\n"));
                    }),
             nullptr}));
}
