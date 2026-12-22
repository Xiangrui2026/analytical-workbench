#include "domain/catalog.h"
#include "domain/routine.h"
#include "report.h"
#include "workspace.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QHeaderView>
#include <QRadioButton>

using namespace ui;

namespace {
QString localDate(const QJsonValue& date) {
    return QDateTime::fromString(date.toString(), Qt::ISODateWithMs)
        .toLocalTime()
        .toString("yyyy-MM-dd hh:mm");
}
} // namespace

void Workspace::nextBatch() {
    selectedPlan = planId(p);
    go(14);
}

void Workspace::derive(const Obj& source) {
    flush();
    auto fresh = routine::derive(source);
    db.save(fresh);
    selectProject(fresh.value("id").toString());
}

void Workspace::plansPage() {
    auto list = db.plans();
    if (list.isEmpty()) {
        auto empty = card(body, "还没有可复用的方案",
                          "首次完成预实验、独立验证和 SOP 审批后，方法版本会自动保存到这里。", "mint");
        empty->addWidget(label("以后只需登记新样品，备料并通过批内质控即可出报告。"));
        action("继续当前设计", [this] { go(p.value("step").toInt()); });
        return;
    }
    auto panel = card(body);
    auto selectPlan = select({});
    for (const auto& plan : list) {
        auto id = plan.value("id").toString();
        selectPlan->addItem(
            (!plan.value("retired").toString().isEmpty() ? QString("已停用  ·  ") : QString{}) +
                asText(plan.value("name")) + "   /   v" + asText(plan.value("revision")) + "   ·   " +
                id.left(10),
            id);
    }
    int index = qMax(0, selectPlan->findData(selectedPlan));
    selectPlan->setCurrentIndex(index);
    selectedPlan = selectPlan->currentData().toString();
    connect(selectPlan, &QComboBox::activated, selectPlan, [this, selectPlan](int) {
        selectedPlan = selectPlan->currentData().toString();
        render(14);
    });
    const auto info = list.at(index);
    const bool active = info.value("retired").toString().isEmpty();
    const auto source = db.plan(selectedPlan, false);
    const auto cfg = source.value("config").toObject();
    panel->addWidget(row(
        {selectPlan,
         button(
             "查看原 SOP",
             [this, source] { dialogText(this, "已批准的操作规程", report::steps(source).join("\n\n")); },
             "secondary", "file"),
         button("派生新设计", [this, source] { derive(source); }, "ghost", "plus")}));
    auto modes = QString(cfg.value("prepMode") == "manual" ? "人工配液" : "自动配液");
    if (source.value("design").toObject().contains("autoVariant"))
        modes = "可选人工 SOP 或全自动";
    else if (!source.value("design").toObject()["manual"].toArray().isEmpty())
        modes += cfg.value("titMode") == "manual" ? "  /  手工滴定" : "  /  自动滴定";
    panel->addWidget(row({badge(active ? "已批准 · 模拟" : "已停用", active ? "good" : "warning"),
                          label(localDate(info.value("approved")) + "    ·    " + modes + "    ·    已建 " +
                                    asText(info.value("uses")) + " 个例行批次",
                                "muted")}));
    panel->addWidget(
        label("适用基质    " + asText(cfg.value("matrix")) + "    /    " + asText(cfg.value("task"))));
    if (!source.value("methodNote").toString().trimmed().isEmpty())
        panel->addWidget(label("方法备注    " + source.value("methodNote").toString().trimmed(), "status"));
    const auto oldIssues = source.value("knownIssues").toArray().isEmpty()
                               ? source.value("flaggedIssues").toArray()
                               : source.value("knownIssues").toArray();
    if (!oldIssues.isEmpty()) {
        panel->addWidget(
            row({badge(QString("已标记问题 (%1) · 已迭代新版").arg(oldIssues.size()), "warning"), nullptr}));
        for (const auto& item : oldIssues) {
            const auto o = item.toObject();
            panel->addWidget(label("问题记录：" + asText(o.value("issue")) +
                                       (o.value("adjustment").toString().isEmpty()
                                            ? QString{}
                                            : "  →  " + o.value("adjustment").toString()),
                                   "warnText"));
        }
    }
    if (active) {
        auto form = card(body, "新样品", "样品信息与平行次数只对本批生效。");
        auto name = line("S-" + uid().left(6).toUpper()), who = line(asText(cfg.value("operator")));
        name->setObjectName("newSample");
        name->setMaxLength(90);
        auto n = numeric(cfg.value("n").toInt(), 1, 60, 0, "次"),
             available = numeric(cfg.value("sampleMl").toDouble(), 1, 1000000, 2, "mL");
        n->setObjectName("repeats");
        form->addWidget(row({field("样品编号", name), field("操作人", who), field("平行次数", n),
                             field("可用原样", available)}));
        QMap<QString, QDoubleSpinBox*> values;
        if (testing) {
            auto testInputs = new QWidget;
            auto tl = column(testInputs, 0, 0);
            for (const auto& item : catalog::resolve(cfg).inputs) {
                auto box = numeric(cfg.value(item.key).toDouble(), item.minimum, item.maximum, 4, item.unit);
                box->setObjectName("input_" + item.key);
                values.insert(item.key, box);
                tl->addWidget(box);
            }
            testInputs->hide();
            form->addWidget(testInputs);
        }
        auto consent = new QCheckBox("已核对样品基质、适用范围及操作条件与原方案一致");
        consent->setObjectName("scopeCheck");
        form->addWidget(consent);

        auto verifiedMethods = source.value("design").toObject().value("verifiedMethods").toArray();
        if (verifiedMethods.isEmpty())
            verifiedMethods = source.value("designer").toObject().value("verifiedMethods").toArray();
        auto chosenMethodIdx = std::make_shared<int>(-1);
        if (!verifiedMethods.isEmpty()) {
            auto mCard = card(body, "选择本次复用方法（支持按新样品快速分析推荐）",
                              "仅「已验证 · 可复用」的方法可供选用；未做预实验或待传照的方法已锁定以防误用。");
            mCard->setObjectName("routineMethodsCard");
            auto sampleNote = line("", "本次新样品情况说明（可选），例如：样液略浑浊、赶时间初筛、要求高精度");
            sampleNote->setObjectName("routineSampleNote");
            auto goalSel = select({"均衡比较", "超快速筛查优先", "精密测定优先"}, 0);
            goalSel->setObjectName("routineGoal");
            goalSel->setMaximumWidth(175);
            auto recReason = label("", "status");
            recReason->setObjectName("recommendReason");
            recReason->hide();
            auto warnBox = new QWidget;
            auto warnL = column(warnBox, 0, 4);
            warnBox->hide();

            auto group = new QButtonGroup(mCard->parentWidget());
            QMap<int, QRadioButton*> radios;
            const int defaultSel =
                source.value("designer").toObject().value("selection").toObject().value("index").toInt(-1);
            for (const auto& item : verifiedMethods) {
                const auto vo = item.toObject();
                const int idx = vo.value("index").toInt(-1);
                const bool reusable = vo.value("reusable").toBool() && vo.value("status").toString() == "verified";
                const QString stZh = vo.value("statusZh").toString(reusable ? "已验证 · 可复用" : "未做预实验 · 不可复用");
                auto rb = new QRadioButton(asText(vo.value("name")) + "  ·  " + asText(vo.value("technique")));
                rb->setObjectName("reuseMethod_" + QString::number(idx));
                rb->setEnabled(reusable);
                group->addButton(rb, idx);
                radios.insert(idx, rb);
                if (reusable && (*chosenMethodIdx < 0 || idx == defaultSel)) {
                    rb->setChecked(true);
                    *chosenMethodIdx = idx;
                }
                connect(rb, &QRadioButton::toggled, rb, [chosenMethodIdx, idx](bool on) {
                    if (on)
                        *chosenMethodIdx = idx;
                });
                QList<QWidget*> cols{rb, badge(stZh, reusable ? "good" : "warning")};
                if (vo.value("maxErrorPct").isDouble())
                    cols << badge("偏差 " + showNumber(vo.value("maxErrorPct"), 3) + "%", "neutral");
                if (vo.value("volume").isDouble())
                    cols << badge(showNumber(vo.value("volume"), 3) + " mL", "neutral");
                cols << nullptr;
                mCard->addWidget(row(cols, 8));
            }
            auto recBtn = button(
                "按新样品快速分析并推荐",
                [this, verifiedMethods, goalSel, sampleNote, available, radios, recReason, warnBox, warnL,
                 chosenMethodIdx, source] {
                    static const QStringList goalKeys{"balanced", "fast", "precise"};
                    Obj req{{"methods", verifiedMethods},
                            {"goal", goalKeys.value(goalSel->currentIndex(), "balanced")},
                            {"sampleMl", available->value()},
                            {"sampleNote", sampleNote->text().trimmed()},
                            {"storePath", vectorStorePath()}};
                    request("recommend_routine", req,
                            [this, radios, recReason, warnBox, warnL, chosenMethodIdx, source](Obj out) {
                                const int best = out.value("recommendedIndex").toInt(-1);
                                if (radios.contains(best) && radios[best]->isEnabled()) {
                                    radios[best]->setChecked(true);
                                    *chosenMethodIdx = best;
                                }
                                recReason->setText("智能推荐：" + out.value("reasonZh").toString());
                                recReason->show();
                                while (auto it = warnL->takeAt(0)) {
                                    if (it->widget())
                                        it->widget()->deleteLater();
                                    delete it;
                                }
                                const auto warns = strings(out.value("differenceWarnings").toArray());
                                for (const auto& w : warns)
                                    warnL->addWidget(label("注意：" + w, "warnText"));
                                if (out.value("needsNewVersion").toBool()) {
                                    warnL->addWidget(row(
                                        {label("新样品可能超出当前方案适用边界，建议派生新设计。", "warnText"),
                                         button("派生新设计", [this, source] { derive(source); }, "secondary",
                                                "plus"),
                                         nullptr},
                                        8));
                                }
                                warnBox->setVisible(!warns.isEmpty() || out.value("needsNewVersion").toBool());
                            });
                },
                "secondary", "ai");
            recBtn->setObjectName("recommendRoutineBtn");
            mCard->insertWidget(2, row({sampleNote, goalSel, recBtn}, 8));
            mCard->addWidget(recReason);
            mCard->addWidget(warnBox);
        }
        const bool automatic =
            source.value("design").toObject().value("executionOptions").toArray().contains("auto") ||
            cfg.value("prepMode") == "auto" &&
                (cfg.value("titMode") == "auto" ||
                 source.value("design").toObject()["manual"].toArray().isEmpty());
        auto quick = new QCheckBox("核查通过后自动备料并开始测定，仅扣减模拟库存");
        quick->setObjectName("runNow");
        quick->setVisible(automatic);
        const bool canSwitch =
            source.value("design").toObject().value("executionOptions").toArray().contains("manual");
        const auto dObj = source.value("design").toObject();
        const auto execModes = dObj.value("executionModes").toObject();
        const auto resolved = catalog::resolve(cfg);
        const bool hasTit = execModes.contains("hasTitration") ? execModes.value("hasTitration").toBool()
                                                               : resolved.hasTitration();
        const bool hasUv = execModes.contains("hasUvVis") ? execModes.value("hasUvVis").toBool()
                                                          : resolved.hasOptics();
        auto mode = select({"全自动 · 虚拟配液与仪器", "人工 SOP · 手工记录", "自定义组合（配液/滴定独立选择）"});
        mode->setObjectName("executionMode");
        auto prepModeSel = select({"自动仪器配液（模拟接口）", "手动配液（人工 SOP）"});
        prepModeSel->setObjectName("routinePrepMode");
        auto titModeSel = select({"自动仪器滴定（模拟接口）", "手动滴定（人工 SOP）"});
        titModeSel->setObjectName("routineTitMode");
        if (canSwitch) {
            form->addWidget(field("本批执行方式", mode));
            auto customBox = new QWidget;
            auto customL = column(customBox, 0, 8);
            QList<QWidget*> cols{field("① 配液方式", prepModeSel)};
            if (hasTit) {
                cols << field("② 滴定方式", titModeSel);
            } else {
                titModeSel->hide();
            }
            customL->addWidget(row(cols, 12));
            if (hasUv) {
                auto uvBadge = badge("UV-Vis 仪器测定（模拟接口 · 固定仪器）", "good");
                uvBadge->setObjectName("routineUvBadge");
                customL->addWidget(row({label("UV-Vis 通道", "field", false), uvBadge, nullptr}));
            }
            customBox->hide();
            form->addWidget(customBox);
            form->addWidget(label(
                "可选择全自动、全人工，或自由组合配液与滴定方式；UV-Vis 始终为仪器测定（模拟接口）。",
                "micro"));
            connect(mode, &QComboBox::currentIndexChanged, quick, [quick, customBox](int i) {
                quick->setChecked(false);
                quick->setVisible(i == 0);
                customBox->setVisible(i == 2);
            });
        } else {
            delete mode;
            delete prepModeSel;
            delete titModeSel;
            mode = nullptr;
            prepModeSel = nullptr;
            titModeSel = nullptr;
        }
        form->addWidget(quick);
        auto note = card(body, {}, {}, "mint");
        note->addWidget(row({ui::stat("模型与外部检索", "0 次", "本批全程离线"),
                             ui::stat("免做开发实验", "6 组", "预实验 3 组与验证 3 组"),
                             ui::stat("保留批内核查", "每次", "校准、空白及独立核查")}));
        action(
            "创建复用批次",
            [this, name, who, n, available, values, source, cfg, automatic, quick, consent, mode, prepModeSel,
             titModeSel, hasTit, chosenMethodIdx] {
                Obj sample{{"sample", name->text().trimmed()},
                           {"operator", who->text().trimmed()},
                           {"n", n->value()},
                           {"sampleMl", available->value()}};
                if (*chosenMethodIdx >= 0)
                    sample["selectedMethodIndex"] = *chosenMethodIdx;
                for (const auto& item : catalog::resolve(cfg).inputs)
                    sample[item.key] = values.contains(item.key) ? values[item.key]->value() : cfg.value(item.key);
                bool runAutoNow = automatic && quick->isChecked() && (!mode || mode->currentIndex() == 0);
                if (mode) {
                    if (mode->currentIndex() == 2) {
                        const QString pM = prepModeSel->currentIndex() == 1 ? "manual" : "auto";
                        const QString tM = hasTit && titModeSel->currentIndex() == 1 ? "manual" : "auto";
                        sample["prepMode"] = pM;
                        sample["titrationMode"] = tM;
                        sample["uvVisMode"] = "instrument_sim";
                        runAutoNow = (pM == "auto" && tM == "auto");
                    } else {
                        sample["execution"] = mode->currentIndex() == 1 ? "manual" : "auto";
                    }
                }
                if (!consent->isChecked())
                    return;
                Obj routineCfg = routine::configure(source, sample);
                if (runAutoNow && !promptTestDriverParams("复用测定", routineCfg))
                    return;
                newRoutine(source, routineCfg, runAutoNow);
            },
            false, "arrow");
        connect(consent, &QCheckBox::toggled, nextButton, &QPushButton::setEnabled);
        connect(quick, &QCheckBox::toggled, nextButton,
                [this](bool yes) { nextButton->setText(yes ? "复用并开始测定" : "创建复用批次"); });
        tip("如需改变方法、基质或判据，请派生新设计。");
        iterateMethodCard(body, source);
    } else {
        card(body, "已暂停该版本",
             asText(info.value("reason")) + "  既有批次保留。请检查后派生新设计并重新验证。", "warning");
        action("派生新设计", [this, source] { derive(source); });
    }
    auto children = db.planBatches(selectedPlan);
    if (!children.isEmpty()) {
        auto history = card(body, "例行批次", "双击样品查看该批次的进度、结果和报告。");
        auto t = table({"样品", "批次项目", "建立时间", "上次保存"}, children.size(), 5);
        int i = 0;
        for (const auto& item : children)
            populate(t, i++,
                     {asText(item.value("sample")), item.value("project").toString().left(12),
                      localDate(item.value("created")), localDate(item.value("updated"))});
        connect(t, &QTableWidget::cellDoubleClicked, t, [this, children](int i, int) {
            selectProject(children.at(i).value("project").toString());
        });
        history->addWidget(t);
    }
    if (active)
        body->addWidget(row({label("停用后保留原记录，无法再用此版本启动新测定。", "micro"),
                             button(
                                 "停用此版本",
                                 [this] {
                                     auto reason = textInput(this, "停用当前版本",
                                                             "请记录停用原因。已完成批次保留。");
                                     if (!reason.isEmpty()) {
                                         db.retire(selectedPlan, reason);
                                         render(14);
                                     }
                                 },
                                 "ghost")}));
}

void Workspace::newRoutine(const Obj& source, Obj config, bool runNow) {
    request("batch_check", {{"config", config}, {"engine", source.value("design").toObject()["engine"]}},
            [this, source, config, runNow](Obj check) {
                auto next = routine::create(source, config, check);
                db.startRoutine(next);
                selectProject(next.value("id").toString());
                if (!runNow)
                    return;
                for (auto v : db.requirements(check, true))
                    if (!v.toObject()["ok"].toBool()) {
                        tip("模拟库存不足。请核对后重试。", true);
                        return;
                    }
                request("prepare", {}, [this](Obj prep) {
                    db.applyPreparation(p, prep);
                    if (!prep.value("ok").toBool()) {
                        render(3);
                        return;
                    }
                    qualifyRoutine(true);
                });
            });
}

void Workspace::qualifyRoutine(bool runNow) {
    db.checkRoutine(p);
    if (!p.contains("approval")) {
        auto next = routine::authorize(p);
        db.save(next);
        p = next;
    }
    render(6);
    if (runNow)
        batch();
}

bool Workspace::promptTestDriverParams(const QString& stageLabel, Obj& targetCfg) {
    if (testing || qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen")
        return true;
    if (!titratorDriver.startsWith("sim_") && !uvVisDriver.startsWith("sim_"))
        return true;
    const auto method = catalog::resolve(targetCfg);
    if (method.inputs.isEmpty())
        return true;
    QDialog d(this);
    d.setWindowTitle("[测试驱动] 虚拟仪器待测样本输入 · " + stageLabel);
    d.setMinimumWidth(460);
    auto dl = column(&d, 20, 12);
    dl->addWidget(badge("当前运行测试驱动（真实仪器接入后直接采集，不弹此窗）", "neutral"));
    dl->addWidget(label("请填写或确认本次虚拟仪器待测样本的测试输入值：", "muted"));
    QMap<QString, QDoubleSpinBox*> editors;
    for (const auto& item : method.inputs) {
        auto ed = numeric(targetCfg.value(item.key).toDouble(), item.minimum, item.maximum, 4, item.unit);
        editors.insert(item.key, ed);
        dl->addWidget(field(item.name, ed));
    }
    dl->addWidget(row({nullptr, button("取消", [&] { d.reject(); }, "secondary"),
                       button("确认并开始测定", [&] { d.accept(); }, "primary", "play")},
                      8));
    if (d.exec() != QDialog::Accepted)
        return false;
    for (auto it = editors.cbegin(); it != editors.cend(); ++it)
        targetCfg[it.key()] = it.value()->value();
    return true;
}
