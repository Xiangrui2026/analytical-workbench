#include "domain/catalog.h"
#include "domain/routine.h"
#include "report.h"
#include "workspace.h"

#include <QDateTime>
#include <QHeaderView>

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
    if (active) {
        auto form = card(body, "新样品",
                         "样品信息与平行次数只对本批生效。浓度用于驱动虚拟设备和核查量程，不是测定结果。");
        auto name = line("S-" + uid().left(6).toUpper()), who = line(asText(cfg.value("operator")));
        name->setObjectName("newSample");
        name->setMaxLength(90);
        auto n = numeric(cfg.value("n").toInt(), 1, 60, 0, "次"),
             available = numeric(cfg.value("sampleMl").toDouble(), 1, 1000000, 2, "mL");
        n->setObjectName("repeats");
        form->addWidget(row({field("样品编号", name), field("操作人", who), field("平行次数", n),
                             field("可用原样", available)}));
        QMap<QString, QDoubleSpinBox*> values;
        QList<QWidget*> inputs;
        for (const auto& item : catalog::resolve(cfg).inputs) {
            auto box = numeric(cfg.value(item.key).toDouble(), item.minimum, item.maximum, 4, item.unit);
            box->setObjectName("input_" + item.key);
            values.insert(item.key, box);
            inputs << field(item.name + "   ·   模拟输入", box);
        }
        while (!inputs.isEmpty()) {
            form->addWidget(row(inputs.mid(0, 3)));
            inputs = inputs.mid(3);
        }
        auto consent = new QCheckBox("已核对样品基质、适用范围及操作条件与原方案一致");
        consent->setObjectName("scopeCheck");
        form->addWidget(consent);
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
        auto mode = select({"全自动 · 虚拟配液与仪器", "人工 SOP · 手工记录"});
        mode->setObjectName("executionMode");
        if (canSwitch) {
            form->addWidget(field("本批执行方式", mode));
            form->addWidget(label(
                source.value("design").toObject().contains("autoVariant")
                    ? "按本批选择执行，人工 SOP 可记录配液、光度与滴定原始数据。无需重新设计或预实验。"
                    : "旧版人工规程支持配液与滴定，光度仍由虚拟 UV-Vis 读取。",
                "micro"));
            connect(mode, &QComboBox::currentIndexChanged, quick, [quick](int i) {
                quick->setChecked(false);
                quick->setVisible(i == 0);
            });
        } else {
            delete mode;
            mode = nullptr;
        }
        form->addWidget(quick);
        auto note = card(body, {}, {}, "mint");
        note->addWidget(row({ui::stat("模型与外部检索", "0 次", "本批全程离线"),
                             ui::stat("免做开发实验", "6 组", "预实验 3 组与验证 3 组"),
                             ui::stat("保留批内核查", "每次", "校准、空白及独立核查")}));
        action(
            "创建复用批次",
            [this, name, who, n, available, values, source, automatic, quick, consent, mode] {
                Obj sample{{"sample", name->text().trimmed()},
                           {"operator", who->text().trimmed()},
                           {"n", n->value()},
                           {"sampleMl", available->value()}};
                for (auto it = values.cbegin(); it != values.cend(); ++it)
                    sample[it.key()] = it.value()->value();
                if (mode)
                    sample["execution"] = mode->currentIndex() == 1 ? "manual" : "auto";
                if (consent->isChecked())
                    newRoutine(source, routine::configure(source, sample),
                               automatic && quick->isChecked() && (!mode || mode->currentIndex() == 0));
            },
            false, "arrow");
        connect(consent, &QCheckBox::toggled, nextButton, &QPushButton::setEnabled);
        connect(quick, &QCheckBox::toggled, nextButton,
                [this](bool yes) { nextButton->setText(yes ? "复用并开始测定" : "创建复用批次"); });
        tip("如需改变方法、基质或判据，请派生新设计。");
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
