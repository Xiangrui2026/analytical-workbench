#include "domain/catalog.h"
#include "workspace.h"

#include <QFileDialog>
#include <QHeaderView>
#include <QScrollBar>
#include <QStandardPaths>

using namespace ui;
namespace {
void addInputs(QVBoxLayout* l, QList<QWidget*> list, int cols = 3) {
    auto g = new QGridLayout;
    g->setSpacing(12);
    int k = 0;
    for (auto w : list) {
        g->addWidget(w, k / cols, k % cols);
        ++k;
    }
    for (int i = 0; i < cols; i++)
        g->setColumnStretch(i, 1);
    l->addLayout(g);
}
QWidget* pairs(QString key, QString value) {
    auto w = label(key, "micro", false);
    w->setMinimumWidth(75);
    return row({w, label(value, "body")});
}
} // namespace
void Workspace::manualTaskPage() {
    body->addWidget(row({button(
                             "返回自动设计",
                             [this] {
                                 manualEditor = false;
                                 render(0);
                             },
                             "secondary", "ai"),
                         nullptr}));
    auto hor = new QHBoxLayout;
    hor->setSpacing(16);
    body->addLayout(hor);
    auto main = card(hor);
    main->setSpacing(14);
    auto doc = button("导入文档", [this] { importDoc(); }, "secondary", "file");
    main->addWidget(row({label("任务简报", "heading"), nullptr, doc}));
    main->addWidget(row({field("研究项目", edit("name")), field("样品编号", edit("sample"))}, 14));
    auto brief = area("task", 95);
    main->addWidget(field("研究需求", brief));
    if (p.contains("document")) {
        auto file = p.value("document").toObject();
        main->addWidget(label(file.value("file").toString() + "  ·  SHA-256  " +
                                  file.value("digest").toString().left(14) +
                                  (file.value("truncated").toBool() ? "  ·  已截取前部，请核对" : ""),
                              "micro"));
    }
    auto match = button("识别目标", [this] { refreshIntake(); }, "ghost", "search");
    auto pick = choice("profile", catalog::names(), catalog::keys());
    main->addWidget(row({field("执行模板", pick), field(" ", match)}, 8));
    main->addWidget(
        row({field("样品基质与处理前提", edit("matrix")), field("操作人", edit("operator"))}, 14));
    if (p.contains("intakeNote"))
        main->addWidget(label(p.value("intakeNote").toString(), "warnText"));
    auto right = new QVBoxLayout;
    right->setSpacing(14);
    hor->addLayout(right);
    hor->setStretch(0, 13);
    hor->setStretch(1, 7);
    auto hero = card(right, {}, {}, "hero");
    auto a = label("", "light");
    auto b = label("", "micro");
    b->setStyleSheet("color:#c8e6e5;");
    auto k = label("实验路径   /   PREVIEW", "kicker");
    k->setStyleSheet("color:#79e3cb;");
    hero->addWidget(k);
    hero->addWidget(illustration());
    hero->addWidget(a);
    hero->addWidget(b);
    auto redraw = [a, b](int i) {
        if (i < 0 || i >= catalog::all().size())
            return;
        const auto& method = catalog::all().at(i);
        a->setText(method.instruments);
        b->setText(method.scope + "   ·   含独立核查");
    };
    connect(pick, &QComboBox::currentIndexChanged, pick, [this, brief](int i) {
        if (i < 0)
            return;
        const auto& m = catalog::all().at(i);
        draft("threshold", m.threshold);
        draft("guard", m.guard);
        for (const auto& old : catalog::all()) {
            if (brief->toPlainText() == old.task) {
                brief->setPlainText(m.task);
                break;
            }
        }
    });
    redraw(pick->currentIndex());
    connect(pick, &QComboBox::currentIndexChanged, pick, redraw);
    auto options = card(right, "分析偏好");
    options->addWidget(
        choice("goal", {"平衡比较", "超快速筛查优先", "精密测定优先"}, {"balanced", "fast", "precise"}));
    options->addWidget(label("并列保留定性、半定量、定量与现场筛查。快检不会单独放行。", "muted"));
    right->addStretch();
    auto operation = card(body, "实验规模");
    addInputs(operation, {field("可用原样", num("sampleMl", 1, 1000000, 1, "mL")),
                          field("正式平行次数", num("n", 1, 60, 0, "次")),
                          field("鉴别实验预算", num("budget", 1, 200, 0, "点"))});
    operation->addWidget(label("预实验和独立验证各 3 次。预算为模拟比较单位，独立验证另备样品。", "micro"));
    if (p.contains("methodNote"))
        operation->addWidget(label("采用的方法卡片  ·  " + p.value("methodNote").toString(), "muted"));
    tip("支持 PDF、DOCX、TXT、Markdown  ·  默认离线");
    action(p.contains("design") && !p.contains("draft") ? "查看分析策略" : "生成分析策略",
           [this] { makeDesign(); });
    if (p.value("scopeReview").toBool()) {
        auto review = new QCheckBox("仅对所选模拟模板开展研究，未覆盖的目标保留待审");
        main->addWidget(review);
        nextButton->setEnabled(false);
        connect(review, &QCheckBox::toggled, review, [this](bool yes) {
            p["scopeReview"] = !yes;
            nextButton->setEnabled(yes);
            autosave.start();
        });
    }
}
void Workspace::refreshIntake() {
    request("interpret", {{"text", cfg()["task"]}}, [this](Obj v) {
        auto key = v.value("profile").toString();
        if (!key.isEmpty()) {
            if (key != cfg().value("profile")) {
                const auto& method = catalog::get(key);
                draft("threshold", method.threshold);
                draft("guard", method.guard);
            }
            draft("profile", key);
            draft("goal", v.value("goal"));
        }
        p["scopeReview"] = key.isEmpty() || !v.value("questions").toArray().isEmpty();
        QStringList comments = strings(v.value("questions").toArray());
        p["intakeNote"] =
            comments.isEmpty() ? "已按关键词匹配，请核对模板和样品形态。" : comments.join("  ");
        save();
        render(0);
    });
}
void Workspace::importDoc() {
    auto name =
        QFileDialog::getOpenFileName(this, "导入研究需求", {}, "任务文档 (*.pdf *.docx *.md *.txt)");
    if (name.isEmpty())
        return;
    request("document", {{"path", name}}, [this](Obj result) {
        if (!confirm(this, "载入文档正文",
                     "保留文件名与 SHA-256。将以下提取文字用作任务简报，原始文件保留在原处。\n\n" +
                         result.value("text").toString().left(400),
                     "使用文字"))
            return;
        if (p.contains("design"))
            revise("导入新版研究需求");
        draft("task", result.take("text"));
        p["document"] = result;
        save();
        refreshIntake();
    });
}
void Workspace::designPage() {
    auto c = cfg(), design = p.value("design").toObject();
    auto profile = c.value("profile").toString();
    const auto method = catalog::resolve(c);
    bool ok = design.value("ok").toBool(), dirty = p.contains("draft");
    auto items = design.value("routes").toArray();
    const QString volUnit = asText(design.value("volumeUnit"));
    const double massG = design.value("totalMassG").toDouble();
    const QString minNeed =
        volUnit == "g" && massG > 0
            ? showNumber(massG, 5) + " g"
            : volUnit == "g/mL" && massG > 0
                  ? showNumber(massG, 4) + " g + " + showNumber(design.value("volume"), 4) + " mL"
                  : showNumber(design.value("volume")) + " mL";
    auto summary =
        row({ui::stat("分样通道", QString::number(items.size() / 3), method.instruments),
             ui::stat("预计最小原样", minNeed, "独立验证另备"),
             ui::stat("证据与方法来源", QString::number(design.value("refs").toArray().size()),
                      "含指南与技术来源")},
            14);
    body->addWidget(summary);
    const QString designPlain = asText(design.value("beginnerSummary")).trimmed();
    if (!designPlain.isEmpty()) {
        auto plainCard = card(body, "白话方案摘要", designPlain, "mint");
        if (design.value("hasColorimetric").toBool())
            plainCard->addWidget(
                row({button("打开手机比色快检", [this] { openSmartColor(); }, "secondary", "photo"), nullptr}));
    }
    auto list = card(body);
    list->addWidget(row({label("全流程候选", "heading"), badge("A  精密", "neutral"),
                         badge("B  快速", "good"), badge("C  初筛", "purple")}));
    auto routes = table({"层级", "目标", "手段", "输出", "约束与复核", "依据"}, items.size(), 6);
    int ix = 0;
    for (auto r : items)
        populate(routes, ix++, strings(r.toArray()));
    auto h = routes->horizontalHeader();
    for (int i : {0, 1, 2, 3, 5})
        h->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    list->addWidget(routes);
    for (auto n : design.value("notes").toArray())
        list->addWidget(label("•  " + n.toString(), "muted"));
    list->addWidget(row({button(
                             "查方法库", [this] { go(8); }, "ghost", "book"),
                         button(
                             "联网找论文", [this] { go(10); }, "ghost", "search"),
                         button("请求模型评议", [this] { go(11); }, "ghost", "ai"), nullptr}));
    if (p.contains("aiReview")) {
        auto ai = card(body, "已采纳的设计备注", "由人确认，不能改变仪器命令或数值。");
        ai->addWidget(label(p.value("aiReview").toObject()["answer"].toString()));
    }
    if (profile == "composed") {
        designRecord(p.value("designer").toObject());
        if (!dirty)
            action("查看仿真与复核", [this] { go(2); });
        else
            action("返回需求", [this] { go(0); });
        return;
    }
    comparisonCard();
    auto amounts = card(body, "分档与复核阈值",
                        "设定首要目标的高侧起点与临界复核半宽，用于两阶段筛查与复核判定。");
    QList<QWidget*> fields;
    fields << field(method.primary + " · 高侧起点", num("threshold", 0, 5000, 3, method.unit))
           << field("临界复核半宽", num("guard", 0, 5000, 3, method.unit));
    addInputs(amounts, fields, 2);
    auto constraint = card(body, {}, {}, ok ? "mint" : "warning");
    constraint->addWidget(row({label("量程与资源预检", "heading"),
                               badge(ok ? "设计可模拟" : "待修订", ok ? "good" : "warning")}));
    for (auto item : design.value("constraints").toArray()) {
        auto o = item.toObject();
        constraint->addWidget(row(
            {badge(o.value("ok").toBool() ? "通过" : "复核", o.value("ok").toBool() ? "good" : "warning"),
             label(o.value("name").toString() + "   ·   " + o.value("detail").toString(), "muted")}));
    }
    auto stock = db.requirements(design, true);
    int shortages = 0;
    for (auto v : stock)
        if (!v.toObject()["ok"].toBool())
            ++shortages;
    constraint->addWidget(pairs("模拟库存", shortages
                                                ? QString("%1 种备料不足，请在配液前核对。").arg(shortages)
                                                : QString("已核对 %1 种备料。").arg(stock.size())));
    auto pre = card(body, "关键条件", "修改参数后请重新检查。超出量程时可更改取样体积、稀释或工作液浓度。");
    QList<QWidget*> controls;
    if (method.hasOptics()) {
        controls << field("光度稀释倍数", num("dilution", 1, 50, 2, "倍"))
                 << field("光程", num("path", 1, 50, 2, "mm"));
        if (method.channels.contains("fe"))
            controls << field("Fe 测量波长", num("wlFe", 190, 1100, 1, "nm"));
        if (method.channels.contains("cu"))
            controls << field("Cu 测量波长", num("wlCu", 190, 1100, 1, "nm"));
    }
    if (method.hasTitration())
        controls << field("滴定取样", num("aliquot", 1, 50, 3, "mL"))
                 << field(profile == "acid" ? "NaOH 工作液" : "EDTA 工作液",
                          profile == "acid"         ? num("titrant", 5, 500, 3, "mmol/L")
                          : profile == "copper_tit" ? num("cuEdta", 0.05, 5, 3, "mmol/L")
                                                    : num("edta", 1, 50, 3, "mmol/L"));
    controls << field("可用原样", num("sampleMl", 1, 1000000, 1, "mL"));
    addInputs(pre, controls);
    auto graph = card(body, "误差影响范围", "选择一个共用来源，检查哪些测量或推导量会受到影响。");
    auto impact = design.value("impact").toObject();
    auto keys = impact.keys();
    auto menu = select(keys, qMax(0, int(keys.indexOf("移液器"))));
    menu->setMaximumWidth(270);
    auto preview = label("", "muted");
    auto refresh = [=](int i) { preview->setText(strings(impact[keys.value(i)].toArray()).join("  ·  ")); };
    refresh(menu->currentIndex());
    connect(menu, &QComboBox::currentIndexChanged, menu, refresh);
    graph->addWidget(row({menu, preview}));
    graph->addWidget(label("依据  " + strings(design.value("refs").toArray()).join("  "), "micro"));
    if (ok && !dirty)
        action("进入虚拟仿真", [this] { go(2); });
    else {
        tip("请先核对量程与样量，再继续。", true);
        action("重新检查方案", [this] { makeDesign(); });
    }
}
void Workspace::simulationPage() {
    auto c = cfg();
    auto profile = c.value("profile").toString();
    if (profile == "composed") {
        auto head =
            card(body, "分路模拟", "以下读数只用于数值可行性评价。各项假设和适用条件见已生成的 SOP。");
        for (auto constraint : p.value("design").toObject()["constraints"].toArray()) {
            auto row = constraint.toObject();
            head->addWidget(
                label(asText(row.value("name")) + "    " + asText(row.value("detail")), "muted"));
        }
        analysisCard(p.value("forecast").toObject(), "条件预测");
        action("查看配液记录", [this] { go(3); });
        return;
    }
    auto block = card(body, "模拟条件",
                      "理想档保留有限步长与读出分辨率。高精度和压力档加入随机误差，所有参数均为仿真假设。");
    addInputs(block, {field("误差情景", choice("scenario", {"理想基准", "高精度模拟", "压力测试"},
                                               {"ideal", "precision", "stress"})),
                      field("随机种子", num("seed", 1, 2e9, 0)),
                      field("每步等待", num("mixSec", .1, 30, 1, "s")),
                      field("溶液活度模型", choice("activityModel",
                                                   {"理想溶液对照 (Ideal)", "Davies 方程 (I ≤ 0.5 M)",
                                                    "Extended Debye–Hückel", "SIT 高盐模型 (I ≤ 3.5 M)",
                                                    "Pitzer 模型 (I ≤ 6.0 M)"},
                                                   {"ideal", "davies", "debye_huckel", "sit", "pitzer"})),
                      field("离子强度 I", num("ionicStrength", 0, 6.0, 3, "mol/L"))});
    if (catalog::get(profile).hasTitration()) {
        block->addWidget(rule());
        block->addWidget(row({label("虚拟滴定仪", "field"), badge("20 mL  ·  0.001 mL", "neutral")}));
        addInputs(block, {field("加液策略", choice("controller",
                                                   {"斜率自适应", "固定步长", "恒速 0.25 mL/s", "阈值减速"},
                                                   {"adaptive", "fixed", "continuous", "threshold"})),
                          field("最大步长", num("step", .005, .5, 3, "mL")),
                          field("分样体积", num("aliquot", 1, 50, 3, "mL"))});
    }
    if (catalog::get(profile).channels.contains("total")) {
        block->addWidget(field("络合终点估计 · 自动滴定",
                               choice("estimator", {"局部物料平衡 · 仅斜率自适应", "固定 pM 穿越插值"},
                                      {"balance", "crossing"})));
        block->addWidget(
            label("仅用滴定管指示体积和传感器信号。数据不足或残差过大时回退到穿越插值。", "micro"));
    }
    if (catalog::get(profile).hasOptics()) {
        block->addWidget(rule());
        block->addWidget(row({label("虚拟 UV-Vis", "field"), badge("0.0001 Abs", "neutral")}));
        QList<QWidget*> fields{field("比色皿光程", num("path", 1, 50, 2, "mm"))};
        if (profile != "copper")
            fields << field("Fe 测量波长", num("wlFe", 190, 1100, 1, "nm"));
        if (profile != "iron")
            fields << field("Cu 测量波长", num("wlCu", 190, 1100, 1, "nm"));
        addInputs(block, fields);
    }
    auto qc =
        card(body, "预设验收条件", "这些阈值用于比较研究方案，未经实样验证。每次试验均保留独立核查。");
    addInputs(qc, {field("配液最大偏差", num("prepLimit", .01, 10, 2, "%")),
                   field("核查 / 回收容差", num("tolerance", .1, 30, 2, "%")),
                   field("平行 RSD 上限", num("maxRsd", .01, 30, 2, "%"))});
    if (catalog::get(profile).hasOptics())
        addInputs(qc,
                  {field("校准 R² 下限", num("minR2", .8, 1, 5)),
                   field("光谱空白上限", num("blank", .0001, .2, 4, "Abs"))},
                  2);
    auto check = new QCheckBox("加入基质加标回收试验");
    check->setChecked(c.value("spike").toBool());
    connect(check, &QCheckBox::toggled, check, [this](bool value) { draft("spike", value); });
    qc->addWidget(check);
    auto challenge =
        card(body, "盲故障挑战", "仅用于检验处置流程。诊断模块接收质控结果和补测信号，独立于故障标签。");
    addInputs(
        challenge,
        {field("注入机制", choice("fault",
                                  {"不注入", "标液共因偏差", "基质抑制", "基线漂移", "混匀滞后", "加性干扰",
                                   "模型外偏差"},
                                  {"none", "stock", "matrix", "drift", "lag", "interferent", "unknown"})),
         field("起始阶段",
               choice("stageFault", {"预实验", "独立验证", "正式批次"}, {"pre", "verify", "batch"}))},
        2);
    if (p.contains("forecast")) {
        auto out = p.value("forecast").toObject();
        auto run = out.value("runs").toArray().at(0).toObject();
        auto l = card(body, "理论值与读出偏差", "预测使用独立模拟种子，不提前加入后续盲故障。");
        auto obs = run.value("observations").toArray();
        auto t = table({"目标", "理论值", "反算值", "单位", "偏差 %"}, obs.size());
        int i = 0;
        for (auto o : obs) {
            auto r = o.toObject();
            populate(t, i++,
                     {asText(r.value("name")), showNumber(r.value("assigned"), 6),
                      showNumber(r.value("value"), 6), asText(r.value("unit")),
                      showNumber(r.value("errorPct"))});
        }
        t->setObjectName("curve");
        l->addWidget(t);
        l->addWidget(curves(run));
        l->addWidget(readings(run));
        l->addWidget(
            label("固定 pH 络合模型未计算全部沉淀和活度。合成谱峰、时间常数和随机分布须用真实记录校准。",
                  "muted"));
        if (!out.value("summary").toObject()["ok"].toBool())
            tip("仿真出现质控异常，请检查参数再开展预实验。", true);
    }
    memoryNoteBar(body, "仿真");
    if (p.contains("draft"))
        action("应用并仿真", [this] { makeDesign(2, [this] { simulate(); }); });
    else if (!p.contains("forecast"))
        action("运行仿真", [this] { simulate(); }, true, "play");
    else
        action("进入配液准备", [this] { go(3); });
}
