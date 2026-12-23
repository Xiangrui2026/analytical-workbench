#include "workspace.h"

#include "report.h"
#include "window.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFileDialog>
#include <QNetworkReply>
#include <QScreen>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>

using namespace ui;
namespace {
const QStringList pages = {"研究任务",   "分析策略", "虚拟仿真",   "配液准备",   "预实验与验证",
                           "SOP 与审批", "重复测定", "结果与报告", "方法库",     "试剂库存",
                           "文献与来源", "AI 管理",  "对照研究",   "版本与记录", "方案复用",
                           "设备管理"};
const QStringList headings = {
    "定义分析任务",        "分析策略与约束", "虚拟仪器与仿真", "配液与标定",     "预实验与独立验证",
    "实验 SOP 与最终方案", "批次执行",       "分析结果与报告", "分析方法库",     "实验室试剂库存",
    "文献与证据",          "AI 管理（多模型配置）", "流程对照研究", "版本与操作记录", "复用已批准的方案",
    "设备管理（仪器驱动）"};
const QStringList hints = {"描述需求。自动设计与实验计算完成后，由你复核。",
                           "核查定性、分档、定量和复核路径，以及每条路径的适用条件。",
                           "调整测量条件，比较仪器模拟读数与理论目标。",
                           "按工作液清单核对批次，记录操作值和实际使用浓度。",
                           "预实验用于发现问题，验证使用三个独立配制的模拟参考水平。",
                           "复核数据和操作条件，确认此次虚拟测定的范围。",
                           "按已确认的版本逐次执行。每个完成的重复单独保存。",
                           "从批次汇总回到每次原始读数、质控和来源。",
                           "查看原理、基质与适用范围。只有配有仿真模型的条目可直接执行。",
                           "真实药品与演示物料分别管理，模拟只使用演示物料。",
                           "从本地证据及联网题录中选择项目所需的来源。",
                           "选择参与方法设计、仿真选型和验证判断的模型。",
                           "比较固定检查与按信息收益选择补充实验的表现。",
                           "按版本回查方案、原始读数、修订和审批。",
                           "选择已验证的模拟方案，核对新样品。每批独立备料、校准、质控和归档。",
                           "统一管理自动滴定仪与 UV-Vis 分光光度计驱动，支持一键自检与真机切换。"};
const QStringList glyphs = {"book", "stock", "search", "ai", "chart", "clock", "file", "play"};
} // namespace
Workspace::Workspace(const QString& folder) : db(folder), lab(this), web(this) {
    setWindowTitle("ChemPilot   ·   AI 分析化学工作台");
    setWindowIcon(appIcon());
    setStyleSheet(css());
    setMinimumSize(1024, 660);
    resize(QSize(1380, 890).boundedTo(QGuiApplication::primaryScreen()->availableGeometry().size()));
    auto projects = db.projects();
    if (projects.isEmpty()) {
        p = freshProject();
        db.save(p);
    } else
        p = db.project(projects.first()["id"].toString());
    autosave.setSingleShot(true);
    autosave.setInterval(400);
    connect(&autosave, &QTimer::timeout, this, [this] { guard([this] { save(); }); });
    frame();
    loadApiSettings();
    updateSelector();
    page = p.contains("designerWork") ? 0 : qBound(0, p.value("step").toInt(), reached(p));
    render();
}
void Workspace::guard(ui::Fn f) {
    try {
        f();
    } catch (const std::exception& e) {
        warn(QString::fromUtf8(e.what()));
    }
}
void Workspace::warn(QString text) {
    errorText = text;
    tip(text, true);
    if (page == 0 && p.value("designerWork").toObject().contains("messages"))
        activity->notice("设计未完成", text, "已保留当前步骤。核对设置后，可继续本步。", true);
}
void Workspace::frame() {
    auto root = new QWidget;
    root->setObjectName("root");
    setCentralWidget(root);
    auto main = new QHBoxLayout(root);
    main->setSpacing(0);
    main->setContentsMargins(0, 0, 0, 0);
    auto side = new QFrame;
    side->setObjectName("sidebar");
    side->setFixedWidth(232);
    main->addWidget(side);
    auto rail = column(side, 0, 0);
    rail->setContentsMargins(13, 13, 13, 12);
    rail->addWidget(brand());
    rail->addSpacing(8);
    auto newProjBtn = button("新建分析项目", [this] { newProject(); }, "primary", "plus");
    newProjBtn->setObjectName("sidebarNewProject");
    rail->addWidget(newProjBtn);
    rail->addSpacing(10);

    auto menuScroll = new QScrollArea;
    menuScroll->setFrameShape(QFrame::NoFrame);
    menuScroll->setWidgetResizable(true);
    menuScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    menuScroll->setStyleSheet(
        "QScrollArea {background:transparent;border:none;} QScrollBar:vertical{width:5px;} "
        "QScrollBar::handle:vertical{background:#cbd5e1;border-radius:2px;}");
    menuScroll->viewport()->setAutoFillBackground(false);
    auto menu = new QWidget;
    navigation = menu;
    auto list = column(menu, 0, 3);
    projectToggle = button("项目管理  ▾", [this] {
        projectDrawerOpen = !projectDrawerOpen;
        if (projectDrawer)
            projectDrawer->setVisible(projectDrawerOpen);
        updateSelector();
    }, "ghost");
    projectToggle->setObjectName("projectToggle");
    projectToggle->setStyleSheet(
        "QPushButton { text-align:left; padding:3px 8px; color:#64748b; font-size:12px; font-weight:700; "
        "border:none; background:transparent; } QPushButton:hover { color:#0f766e; background:#eef2f6; border-radius:6px; }");
    list->addWidget(projectToggle);

    projectDrawer = new QWidget;
    projectDrawer->setAutoFillBackground(false);
    auto drawerL = column(projectDrawer, 0, 5);
    projectSearch = line({}, "搜索项目名称或编号…");
    projectSearch->setObjectName("projectSearch");
    projectSearch->setStyleSheet(
        "QLineEdit { padding:4px 8px; min-height:18px; font-size:12px; border-radius:7px; "
        "background:#ffffff; border:1px solid #cbd5e1; } QLineEdit:focus { border-color:#0d9488; }");
    connect(projectSearch, &QLineEdit::textChanged, this, [this] { updateSelector(); });
    drawerL->addWidget(projectSearch);

    auto projScroll = new QScrollArea;
    projScroll->setFrameShape(QFrame::NoFrame);
    projScroll->setWidgetResizable(true);
    projScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    projScroll->setMaximumHeight(158);
    projScroll->setStyleSheet(
        "QScrollArea {background:#f8fafc;border:none;} QScrollArea > QWidget > QWidget {background:#f8fafc;} "
        "QScrollBar:vertical{width:4px;background:#f8fafc;} "
        "QScrollBar::handle:vertical{background:#cbd5e1;border-radius:2px;}");
    projScroll->viewport()->setStyleSheet("background:#f8fafc;");
    auto projWrap = new QWidget;
    projWrap->setStyleSheet("background:#f8fafc;");
    projectList = column(projWrap, 0, 2);
    projScroll->setWidget(projWrap);
    drawerL->addWidget(projScroll);
    list->addWidget(projectDrawer);

    list->addSpacing(8);
    auto sep = rule();
    sep->setObjectName("sideRule");
    list->addWidget(sep);
    list->addSpacing(8);
    list->addWidget(label("管理中心", "sideTitle"));
    list->addSpacing(3);

    auto photo = button("   图像快检", [this] { openSmartColor(); }, "tool");
    photo->setIcon(glyph("photo", "#64748b"));
    photo->setIconSize(QSize(18, 18));

    // Pre-create horizontal stepper bar for the right workspace (steps 0..7)
    auto stepperBar = new QFrame;
    stepper = stepperBar;
    stepperBar->setObjectName("stepperBar");
    auto stepScroll = new QScrollArea;
    stepScroll->setFrameShape(QFrame::NoFrame);
    stepScroll->setWidgetResizable(true);
    stepScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    stepScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    stepScroll->setFixedHeight(44);
    stepScroll->setStyleSheet(
        "QScrollArea {background:transparent;border:none;} QScrollBar:horizontal{height:4px;} "
        "QScrollBar::handle:horizontal{background:#cbd5e1;border-radius:2px;}");
    auto stepHost = new QWidget;
    stepHost->setStyleSheet("background:transparent;");
    auto stepRow = new QHBoxLayout(stepHost);
    stepRow->setContentsMargins(20, 6, 20, 6);
    stepRow->setSpacing(4);

    for (int i = 0; i < pages.size(); ++i) {
        if (i < 8) {
            auto btn = button(" " + pages[i], [this, i] { go(i); }, "nav");
            btn->setProperty("page", i);
            btn->setIconSize(QSize(20, 20));
            stepRow->addWidget(btn);
            nav << btn;
        } else {
            if (i == 11)
                list->addWidget(photo);
            auto btn = button("   " + pages[i], [this, i] { go(i); }, "tool");
            btn->setProperty("page", i);
            btn->setIconSize(QSize(18, 18));
            btn->setIcon(glyph(glyphs[i - 8], "#64748b"));
            if (i == 14)
                list->insertWidget(list->indexOf(nav[8]), btn);
            else if (i == 15)
                list->insertWidget(list->indexOf(nav[11]) + 1, btn);
            else
                list->addWidget(btn);
            nav << btn;
        }
    }
    stepRow->addStretch();
    stepScroll->setWidget(stepHost);
    auto stepBarLayout = new QVBoxLayout(stepperBar);
    stepBarLayout->setContentsMargins(0, 0, 0, 0);
    stepBarLayout->setSpacing(0);
    stepBarLayout->addWidget(stepScroll);

    list->addStretch();
    menuScroll->setWidget(menu);
    menu->setAutoFillBackground(false);
    rail->addWidget(menuScroll, 1);
    rail->addWidget(label("   本地工作区     /     研究版", "sideNote"));

    auto base = new QWidget;
    main->addWidget(base, 1);
    auto content = column(base, 0, 0);
    auto header = new QFrame;
    bar = header;
    header->setObjectName("bar");
    auto upper = new QHBoxLayout(header);
    upper->setContentsMargins(24, 10, 24, 10);
    upper->setSpacing(12);
    projectTitle = label("分析项目", "heading", false);
    upper->addWidget(projectTitle);
    selector = select({});
    selector->hide();
    connect(selector, &QComboBox::activated, this,
            [this](int i) { guard([this, i] { selectProject(selector->itemData(i).toString()); }); });
    upper->addWidget(button("复用方案", [this] { nextBatch(); }, "secondary", "file"));
    upper->addStretch();
    status = label("", "muted", false);
    upper->addWidget(status);
    upper->addWidget(badge("虚拟实验  ·  SIM", "neutral"));
    content->addWidget(header);
    content->addWidget(stepperBar);
    activity = new ActivityStrip([this] { guard([this] { go(11); }); });
    content->addWidget(activity);
    scroll = new QScrollArea;
    scroll->setObjectName("bodyScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    content->addWidget(scroll, 1);
    auto lower = new QFrame;
    footer = lower;
    lower->setObjectName("footer");
    auto buttons = new QHBoxLayout(lower);
    buttons->setContentsMargins(26, 13, 26, 13);
    buttons->setSpacing(12);
    backButton = button("上一步", [this] {
        if (page >= 8)
            go(p.value("step").toInt());
        else if (p.contains("basis") && page == 3)
            nextBatch();
        else if (p.contains("basis") && page == 6)
            go(3);
        else
            go(page - 1);
    });
    feedback = label("", "muted");
    feedback->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    buttons->addWidget(backButton);
    buttons->addWidget(feedback, 1);
    stopButton = button("停止", [this] { stop(); }, "danger");
    stopButton->hide();
    buttons->addWidget(stopButton);
    nextButton = button("", {}, "primary");
    buttons->addWidget(nextButton);
    content->addWidget(lower);
}
Obj Workspace::cfg() const {
    return p[p.contains("draft") ? "draft" : "config"].toObject();
}
void Workspace::updateSelector() {
    QSignalBlocker b(selector);
    selector->clear();
    const auto activeId = p.value("id").toString();
    if (projectList) {
        while (auto* item = projectList->takeAt(0)) {
            if (item->widget())
                item->widget()->deleteLater();
            delete item;
        }
    }
    const auto allProjects = db.projects();
    const QString q = projectSearch ? projectSearch->text().trimmed() : QString{};
    QString activeTitle = p.value("title").toString();
    int shown = 0;
    for (auto it : allProjects) {
        auto id = it.value("id").toString();
        auto title = it.value("title").toString();
        selector->addItem(title + "   ·   " + id.left(5), id);
        const bool isCurrent = (id == activeId);
        if (isCurrent)
            activeTitle = title + "  ·  " + id.left(5);
        if (!q.isEmpty() && !title.contains(q, Qt::CaseInsensitive) && !id.contains(q, Qt::CaseInsensitive))
            continue;
        if (projectList) {
            QString shortTitle = title.size() > 11 ? title.left(11) + "…" : title;
            auto btn = button(shortTitle + " · " + id.left(4),
                              [this, id] { guard([this, id] { selectProject(id); }); },
                              isCurrent ? "projItemOn" : "projItem");
            btn->setToolTip(title + " (" + id + ")");
            btn->setIcon(glyph("file", isCurrent ? "#0f766e" : "#64748b"));
            btn->setIconSize(QSize(14, 14));
            projectList->addWidget(btn);
            ++shown;
        }
    }
    if (projectList && shown == 0)
        projectList->addWidget(label("无匹配项目", "micro"));
    if (projectToggle)
        projectToggle->setText(QStringLiteral("项目管理 (%1)  %2")
                                   .arg(allProjects.size())
                                   .arg(projectDrawerOpen ? "▾" : "▸"));
    selector->setCurrentIndex(selector->findData(activeId));
    if (projectTitle)
        projectTitle->setText(activeTitle.isEmpty() ? "未命名分析项目" : activeTitle);
}
void Workspace::save() {
    db.save(p);
    autosave.stop();
    if (status)
        status->setText(QString("v%1   ·   ").arg(p.value("version").toInt()) +
                        (p.contains("draft") ? "草稿已存" : "本地已存"));
}
void Workspace::flush() {
    if (autosave.isActive())
        save();
}
void Workspace::selectProject(QString key) {
    if (saving || running || lab.busy() || activeReply)
        return;
    flush();
    p = db.project(key);
    selectedRun = 0;
    if (!testing)
        manualEditor = false;
    results = {};
    message.clear();
    errorText.clear();
    updateSelector();
    showBrief = false;
    expandedReview = false;
    pauseAtPilot = false;
    searchOnDesign = false;
    designSearchTerm.clear();
    render(p.contains("designerWork") ? 0 : qMin(p.value("step").toInt(), reached(p)));
}
void Workspace::newProject(QString title) {
    if (title.isEmpty())
        title = textInput(this, "新建研究项目", "项目名称");
    if (title.isEmpty())
        return;
    flush();
    Obj fresh = freshProject();
    auto c = fresh.value("config").toObject();
    c["name"] = title;
    c["sample"] = "S-" + fresh.value("id").toString().left(5).toUpper();
    fresh["config"] = c;
    db.save(fresh);
    selectProject(fresh.value("id").toString());
}
void Workspace::action(QString text, ui::Fn f, bool enabled, QString icon) {
    QObject::disconnect(nextButton, &QPushButton::clicked, nullptr, nullptr);
    nextButton->setText(text);
    nextButton->setIcon(glyph(icon, "white"));
    nextButton->setEnabled(enabled);
    nextButton->setVisible(!text.isEmpty());
    connect(nextButton, &QPushButton::clicked, this, [this, f] { guard(f); });
}
void Workspace::tip(QString s, bool error) {
    if (!feedback)
        return;
    if (error && activity)
        activity->notice("请检查当前操作", s);
    feedback->setText(s.size() > 90 ? s.left(87) + "…" : s);
    feedback->setToolTip(s.toHtmlEscaped());
    feedback->setObjectName(error ? "warnText" : "muted");
    feedback->style()->unpolish(feedback);
    feedback->style()->polish(feedback);
}
void Workspace::go(int step) {
    if (!running && !lab.busy() && !activeReply && pilotSelectionActive() && step >= 0 && step < 8) {
        if (step == 0 && page == 0)
            showBrief = true;
        render(0);
        return;
    }
    if (saving || running || lab.busy() || activeReply || step < 0)
        return;
    if (p.contains("basis") && step < 8 && step != 3 && step != 6 && step != 7) {
        tip("例行批次沿用已批准的方案。需要修改时请在方案库新建设计。");
        return;
    }
    if (step < 8 && p.contains("draft") && step > p.value("draftAt").toInt()) {
        tip("请先应用或撤销当前草稿。", true);
        return;
    }
    if (step < 8 && step > reached(p)) {
        tip("请先完成前面的步骤。", true);
        return;
    }
    flush();
    render(step);
}
void Workspace::render(int step) {
    flush();
    activity->clearNotice();
    if (step >= 0)
        page = step;
    if (page < 8 && p.value("step").toInt() != page) {
        p["step"] = page;
        save();
    }
    bool pilot = page == 0 && pilotSelectionActive();
    auto pilotStage =
        p.value("designerWork").toObject().value("state").toObject().value("stage").toString();
    const int visible = pilot ? (pilotStage == "pilot" ? 2 : pilotStage == "manualPrep" ? 3 : 4) : page;
    int latest = pilot ? visible : reached(p);
    if (!pilot && p.contains("draft"))
        latest = std::min(latest, p.value("draftAt").toInt());
    for (int i = 0; i < nav.size(); ++i) {
        auto btn = nav[i];
        btn->setObjectName((i < 8 ? QString("nav") : QString("tool")) + (visible == i ? "On" : ""));
        if (i < 8)
            btn->setIcon(number(i + 1, visible == i, i < latest || (i == 7 && p.contains("summary"))));
        const bool reused = p.contains("basis") && i < 8 && i != 3 && i != 6 && i != 7;
        btn->setEnabled(!reused && (i >= 8 || (pilot ? (i == 0 || i == visible) : i <= latest)));
        btn->setToolTip(reused ? "此步骤沿用已批准的方案，详情见方案复用。" : QString{});
        btn->style()->unpolish(btn);
        btn->style()->polish(btn);
    }
    if (stepper)
        stepper->setVisible(page < 8);
    if (auto old = scroll->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    sheet = new QWidget;
    sheet->setObjectName("sheet");
    body = column(sheet, 0, 12);
    body->setContentsMargins(24, 16, 24, 20);
    entryTable = nullptr;
    progress = nullptr;
    auto intro = new QWidget;
    auto introL = column(intro, 0, 3);
    auto section = page < 8 ? QString("工作流   /   %1  —  08").arg(visible + 1, 2, 10, QChar('0'))
                            : "实验室   /   工具";
    if (page < 8 && p.contains("basis"))
        section = "例行测定   /   方案 " + planId(p).left(12) + "   ·   已复用";
    if (page == 5 && p.value("designer").toObject().value("autonomous").toBool() && !p.contains("approval"))
        section = "自动设计   /   等待审核";
    introL->addWidget(label(section, "kicker", false));
    introL->addWidget(label(pilot ? (visible == 2   ? "候选方案与仿真结果"
                                     : visible == 3 ? "人工预实验 · 配液记录"
                                                    : "人工预实验与验证")
                                  : headings[page],
                            "title", false));
    if (page != 0 || pilot)
        introL->addWidget(label(
            pilot ? "方案设计与模拟已完成。确认预实验方式，核查通过后再形成测定方案。" : hints[page], "muted"));
    body->addWidget(intro);
    if (page < 8) {
        static const QStringList stepGuides = {
            "用一句话写下你想测什么，或直接点下方场景卡片。接着点「离线智能体验（免密钥）」或右下角「用 AI 自动设计」。",
            "系统已整理好候选分析方案与用量预检。确认没问题后，点右下角按钮继续进入虚拟仿真。",
            "系统已在虚拟仪器上预演了读数与误差。确认后点右下角按钮进入配液准备。",
            "已生成工作液配制清单并核对模拟库存。点右下角按钮执行配液（自动或人工记录）。",
            "将通过 3 次预实验与 3 档独立参考验证方法可靠性。点右下角按钮运行验证。",
            "关键人工把关：请先阅读下方白话结论与注意事项，勾选同意后点右下角「批准方案并一键自动运行出报告」。",
            "方案已批准，正在按规程执行重复测定。点右下角按钮开始或继续，完成后自动生成报告。",
            "测定已完成，汇总与 PDF 报告已自动归档。点击「打开 PDF」查看报告，或点右下角复用本方案测新样品。"};
        const QString guideText =
            pilot ? (visible == 2
                         ? "AI 与仿真已给出推荐方案。请选择「自动预实验」快速体验，或选「按人工 SOP 预实验」。"
                         : "请按下方表格填写本次人工预实验读数，填完后点右下角按钮继续。")
                  : stepGuides.value(page);
        if (!guideText.isEmpty())
            guideBanner(guideText, pilot ? "预实验指引" : QString("第 %1 步指引").arg(visible + 1));
    }
    if (!pilot && p.contains("draft") && page < 8 && p.contains("design")) {
        auto note = card(body, {}, {}, "warning");
        note->addWidget(row({label("待应用的修改会生成新版本，原始记录可在版本页追溯。", "warnText"),
                             button("撤销修改", [this] { discard(); }, "ghost")}));
    }
    backButton->setText(page >= 8                          ? "返回流程"
                        : p.contains("basis") && page == 3 ? "返回方案库"
                                                           : "上一步");
    backButton->setVisible(page != 0);
    stopButton->setVisible(running);
    status->setText(QString("v%1   ·   ").arg(p.value("version").toInt()) +
                    (p.contains("draft") ? "草稿已存" : "本地已存"));
    tip(page < 8 ? "数据仅用于方法研究与仿真" : "数据保存在此设备");
    action("", [] {});
    using Method = void (Workspace::*)();
    static const Method build[] = {
        &Workspace::taskPage,        &Workspace::designPage,     &Workspace::simulationPage,
        &Workspace::preparationPage, &Workspace::experimentPage, &Workspace::reviewPage,
        &Workspace::batchPage,       &Workspace::reportPage,     &Workspace::libraryPage,
        &Workspace::stockPage,       &Workspace::sourcePage,     &Workspace::aiPage,
        &Workspace::studyPage,       &Workspace::historyPage,    &Workspace::plansPage,
        &Workspace::devicePage};
    (this->*build[page])();
    body->addStretch();
    scroll->setWidget(sheet);
    scroll->verticalScrollBar()->setValue(0);
    if (!message.isEmpty()) {
        tip(message);
        message.clear();
    }
}
void Workspace::draft(QString key, QJsonValue value) {
    if (p.contains("basis")) {
        tip("例行批次的条件已锁定，请在方案库派生新设计。", true);
        return;
    }
    auto c = cfg();
    if (c.value(key) == value)
        return;
    c[key] = value;
    if (page == 0 && !manualEditor)
        activity->clearNotice();
    if (c == p.value("config").toObject()) {
        p.remove("draft");
        p.remove("draftAt");
    } else {
        p["draft"] = c;
        p["draftAt"] = std::min(p.value("draftAt").toInt(7), page < 8 ? page : 0);
        if (page == 0 && !manualEditor && p.contains("designerWork") && !p.contains("design"))
            action("按新需求设计", [this] { beginDesign(true); }, true, "ai");
        if (p.contains("design")) {
            tip("修改后需重新检查方案，旧版本将保留。", true);
            if (page == 0 && !manualEditor)
                action("用 AI 重新设计", [this] { beginDesign(true); }, true, "ai");
            if (page == 0 && manualEditor)
                nextButton->setText("更新分析策略");
            if (page == 1 || page == 3)
                action("应用并重新检查", [this] { makeDesign(); });
            if (page == 2)
                action("应用并仿真", [this] { makeDesign(2, [this] { simulate(); }); });
        }
    }
    status->setText("正在保存");
    autosave.start();
}
void Workspace::discard() {
    p.remove("draft");
    p.remove("draftAt");
    save();
    render();
}
void Workspace::revise(QString why, int keep) {
    if (p.contains("basis"))
        throw std::runtime_error("例行批次不允许更改原方案。");
    flush();
    auto next = revisedProject(p, why, keep);
    if (p.contains("design"))
        db.archiveAndSave(p, next, why);
    else
        db.save(next);
    p = next;
    selectedRun = 0;
}
void Workspace::remember(QString key, QJsonValue value, QString why) {
    Obj next = p;
    next[key] = value;
    logEvent(next, why);
    db.save(next);
    p = next;
}
void Workspace::busy(bool value) {
    const bool lock = value || running || saving;
    if (!lock)
        activity->finish();
    navigation->setEnabled(!lock);
    bar->setEnabled(!lock);
    sheet->setEnabled(!lock);
    backButton->setEnabled(!lock);
    stopButton->setVisible(lock && !saving);
    stopButton->setEnabled(true);
    stopButton->setText("停止");
    if (running) {
        nextButton->setVisible(true);
        nextButton->setEnabled(true);
    } else if (value)
        nextButton->setEnabled(false);
}
void Workspace::request(QString cmd, Obj extra, std::function<void(Obj)> done) {
    flush();
    extra["command"] = cmd;
    if (cmd != "batch_check") {
        if (!extra.contains("config"))
            extra["config"] = cfg();
        if (p.contains("design"))
            extra["engine"] = p.value("design").toObject()["engine"];
    }
    if (p.contains("prep") && (cmd == "batch" || cmd == "pre" || cmd == "verify"))
        extra["prep"] = p.value("prep");
    bool wasEnabled = nextButton->isEnabled();
    busy(true);
    localActivity(cmd, extra);
    if (!running)
        tip(cmd == "benchmark" ? "正在运行配对对照，可能需要数十秒…" : "正在处理本地任务…");
    const bool fromModel = cmd == "auto_design" && extra.contains("answer");
    lab.send(extra, [this, done, wasEnabled, fromModel](Obj out, QString err) {
        busy(false);
        nextButton->setEnabled(wasEnabled);
        if (!err.isEmpty()) {
            running = false;
            busy(false);
            if (page == 6)
                render();
            if (fromModel && !err.contains("已停止")) {
                guard([this, err] { designIssue(err); });
                return;
            }
            if (err.contains("已停止")) {
                tip(err);
                if (fromModel)
                    activity->notice("计算已停止", "已保留本步之前的设计记录。",
                                     "继续本步会重新请求模型。");
            } else
                warn(err);
            return;
        }
        try {
            done(out);
        } catch (const std::exception& e) {
            running = false;
            busy(false);
            warn(QString::fromUtf8(e.what()));
        }
    });
}
void Workspace::makeDesign(int jump, ui::Fn after) {
    if (p.value("scopeReview").toBool()) {
        warn("请在任务页确认未覆盖的目标和仿真范围。");
        return;
    }
    if (p.contains("design") && !p.contains("draft")) {
        if (after)
            after();
        else
            render(jump);
        return;
    }
    request("design", {}, [this, jump, after](Obj out) {
        revise("生成方案与分样计划");
        remember("design", out, out.value("ok").toBool() ? "设计约束通过" : "设计存在待处理约束");
        updateSelector();
        if (!out.value("ok").toBool())
            render(1);
        else if (after)
            after();
        else
            render(jump);
    });
}
void Workspace::simulate() {
    request("forecast", {}, [this](Obj out) {
        remember("forecast", out, "运行虚拟仪器并记录理论偏差");
        render(2);
        reveal("curve");
    });
}
void Workspace::stop() {
    if (activeReply) {
        if (activeReply->property("modelRequest").toBool() && !activeReply->property("confirmStop").toBool()) {
            activeReply->setProperty("confirmStop", true);
            stopButton->setText("确认断开");
            tip("模型仍在处理。再次点击确认断开，服务商可能仍计费。继续等待无需操作。");
            QTimer::singleShot(6000, activeReply.data(), [this, reply = activeReply] {
                if (reply && activeReply == reply) {
                    reply->setProperty("confirmStop", false);
                    stopButton->setText("停止");
                }
            });
            return;
        }
        activeReply->setProperty("userStop", true);
        activeReply->abort();
        return;
    }
    if (running) {
        running = false;
        paused = false;
        logEvent(p, "停止批次，保留已完成的读数");
        save();
    }
    if (lab.busy()) {
        stopButton->setEnabled(false);
        lab.cancel();
    } else {
        busy(false);
        render();
    }
}
void Workspace::closeEvent(QCloseEvent* event) {
    if (saving) {
        event->ignore();
        tip("报告正在归档，完成后即可关闭。");
        return;
    }
    if (running || lab.busy() || activeReply) {
        stop();
        event->ignore();
        if (!activeReply)
            tip("已请求停止。当前数据保存后可关闭。");
        return;
    }
    try {
        flush();
        event->accept();
    } catch (const std::exception& e) {
        event->ignore();
        warn(QString::fromUtf8(e.what()));
    }
}
void Workspace::reveal(QString id) {
    QTimer::singleShot(0, this, [this, id] {
        if (auto w = sheet->findChild<QWidget*>(id))
            scroll->ensureWidgetVisible(w, 5, 10);
    });
}
void Workspace::guideBanner(const QString& text, const QString& tag) {
    auto box = new QFrame;
    box->setObjectName("guide");
    auto l = new QHBoxLayout(box);
    l->setContentsMargins(12, 7, 12, 7);
    l->setSpacing(10);
    auto b = badge(tag, "good");
    b->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    l->addWidget(b, 0, Qt::AlignVCenter);
    l->addWidget(label(text, "body"), 1);
    body->addWidget(box);
}
void Workspace::applyStarter(const QString& title, const QString& taskText, const QString& matrixText,
                             const QString& sampleText) {
    if (p.contains("basis") || p.contains("approval")) {
        newProject(title);
    }
    draft("name", title);
    draft("task", taskText);
    draft("matrix", matrixText);
    draft("sample", sampleText);
    save();
    message = "已载入示例「" + title + "」：可直接点「离线智能体验（免密钥）」或右下角「用 AI 自动设计」。";
    render(0);
}
void Workspace::handoffColorimetry(Obj state, const QImage& image) {
    if (p.contains("approval") || p.contains("basis")) {
        newProject("手机比色转精密确认");
    }
    if (!image.isNull()) {
        try {
            transferPhoto(state, image);
        } catch (const std::exception&) {
        }
    }
    const double est = state.value("maxEstimate").toDouble(25.0);
    const double lim = state.value("threshold").toDouble(25.0);
    const int confirmCount = state.value("confirmCount").toInt(1);
    const QString summary = state.value("summary").toString();
    const QString taskText =
        QString("手机比色初筛发现 %1 个样品处于临界或高于阈值区（估测约 %2 mg/L，阈值 %3 "
                "mg/L），请设计精密定量确认方案并平行测定 3 次。%4")
            .arg(qMax(1, confirmCount))
            .arg(QString::number(est, 'g', 4))
            .arg(QString::number(lim, 'g', 4))
            .arg(summary.isEmpty() ? QString{} : "初筛摘要：" + summary);
    draft("name", "手机比色 · 精密确认");
    draft("task", taskText);
    draft("matrix", "水样（手机比色初筛转入）");
    draft("threshold", lim);
    if (state.contains("margin"))
        draft("guard", state.value("margin").toDouble(3.0));
    save();
    if (auto tool = qApp->activeModalWidget())
        tool->close();
    message = "已将手机比色临界/高侧结果转入主流程：点「离线智能体验（免密钥）」或「用 AI 自动设计」即可生成精密确认方案。";
    render(0);
}
void Workspace::openSmartColor() {
    auto c = cfg();
    auto profile = c.value("profile").toString();
    bool same = profile != "acid" && profile != "hardness";
    double limit = same ? c.value("threshold").toDouble(25.0) : 25.0;
    double guardVal = same ? c.value("guard").toDouble(3.0) : 3.0;
    const auto specArr = p.value("design").toObject().value("colorimetricSpec").toArray();
    Obj firstSpec;
    if (!specArr.isEmpty()) {
        firstSpec = specArr.first().toObject();
        if (firstSpec.value("threshold").toDouble() > 0)
            limit = firstSpec.value("threshold").toDouble();
        if (firstSpec.value("retestHalfWidth").toDouble() > 0)
            guardVal = firstSpec.value("retestHalfWidth").toDouble();
    }
    auto dlg = new QMainWindow(this);
    dlg->setWindowModality(Qt::WindowModal);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle("ChemPilot   /   手机比色快检（Smart Color）");
    dlg->setMinimumSize(1020, 700);
    dlg->resize(1180, 780);
    auto smart = new SmartColorWidget(dlg, limit, guardVal);
    if (!firstSpec.isEmpty())
        smart->configureFromSpec(firstSpec);
    smart->onAttachToProject = [this, dlg](Obj state, QImage img) {
        guard([this, state, img] { transferPhoto(state, img); });
        dlg->close();
    };
    smart->onRequestPrecisionConfirm = [this, dlg, smart](Obj handoff) {
        QImage img = smart->currentImage();
        guard([this, handoff, img] { handoffColorimetry(handoff, img); });
        dlg->close();
    };
    dlg->setCentralWidget(smart);
    dlg->show();
}
QLineEdit* Workspace::edit(QString key, QString hint) {
    auto w = line(cfg()[key].toString(), hint);
    w->setObjectName(key);
    connect(w, &QLineEdit::textChanged, w, [this, key](QString v) { draft(key, v); });
    return w;
}
QPlainTextEdit* Workspace::area(QString key, int height) {
    auto w = memo(cfg()[key].toString(), height);
    w->setObjectName(key);
    connect(w, &QPlainTextEdit::textChanged, w, [this, w, key] { draft(key, w->toPlainText()); });
    return w;
}
QTextEdit* Workspace::richArea(QString key, int height) {
    auto w = new QTextEdit;
    w->setAcceptRichText(true);
    w->setPlainText(cfg()[key].toString());
    w->setFixedHeight(height);
    w->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    w->setObjectName(key);
    connect(w, &QTextEdit::textChanged, w, [this, w, key] { draft(key, w->toPlainText()); });
    return w;
}
QDoubleSpinBox* Workspace::num(QString key, double low, double high, int decimals, QString unit) {
    auto w = numeric(cfg()[key].toDouble(), low, high, decimals, unit);
    w->setObjectName(key);
    connect(w, &QDoubleSpinBox::valueChanged, w, [this, key](double v) { draft(key, v); });
    return w;
}
QComboBox* Workspace::choice(QString key, QStringList names, QStringList keys) {
    auto w = select(names, keys.indexOf(cfg()[key].toString()));
    w->setObjectName(key);
    connect(w, &QComboBox::currentIndexChanged, w, [this, key, keys](int v) { draft(key, keys.value(v)); });
    return w;
}
