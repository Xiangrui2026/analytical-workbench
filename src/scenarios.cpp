#include "domain/routine.h"
#include "plots.h"
#include "report.h"
#include "workspace.h"

#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QScrollBar>
#include <QThread>
#include <QUrl>
#include <cmath>
#include <stdexcept>

namespace {
void require(bool cond, const QString& message) {
    if (!cond)
        throw std::runtime_error(message.toStdString());
}
bool pump(std::function<bool()> done, int timeout = 40000) {
    QElapsedTimer meter;
    meter.start();
    while (!done() && meter.elapsed() < timeout) {
        QApplication::processEvents(QEventLoop::AllEvents, 40);
        QThread::msleep(4);
    }
    QApplication::processEvents();
    return done();
}
} // namespace
bool Workspace::workflowTest(const QString& output, bool capture) {
    testing = true;
    manualEditor = true;
    render(0);
    try {
        auto idle = [&] {
            require(pump([&] { return !lab.busy() && !running && !saving && activeReply.isNull(); }),
                    "operation timed out");
            require(errorText.isEmpty(), errorText);
        };
        auto shot = [&](QString key) {
            if (!capture)
                return;
            QApplication::processEvents();
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QApplication::processEvents();
            require(grab().save(output + "/" + key + ".png"), "screenshot write failed");
            qInfo().noquote() << key << size() << "horizontal overflow"
                              << scroll->horizontalScrollBar()->maximum();
        };
        auto advance = [&](int expected) {
            require(nextButton->isEnabled() && !nextButton->isHidden(),
                    QString("blocked on page %1 : %2").arg(page).arg(nextButton->text()));
            singleRepairLimit = true;
    nextButton->click();
            idle();
            require(
                page == expected,
                QString("expected %1 got page %2 : %3").arg(expected).arg(page).arg(nextButton->text()));
        };
        resize(1370, 900);
        shot("01-task");
        resize(1070, 700);
        shot("01-compact");
        resize(1370, 900);
        require(db.methods().size() >= 20 && db.papers().size() > 60, "catalog");
        require(db.stock(false).isEmpty() && !db.stock(true).isEmpty(), "stock scopes");
        const auto art = p.value("id").toString();
        advance(1);
        shot("02-design");
        compareConditions();
        idle();
        require(p.value("comparison").toObject()["records"].toArray().size() >= 4, "condition comparison");
        shot("02-conditions");
        advance(2);
        advance(2);
        require(p.value("forecast").toObject()["runs"].toArray().size() == 1, "forecast");
        shot("03-forecast");
        advance(3);
        shot("04-prep");
        int events = db.movements(true).size();
        advance(3);
        require(p.value("prep").toObject()["ok"].toBool() && db.movements(true).size() > events,
                "reservation");
        auto before = db.movements(true).size();
        bool threw = false;
        try {
            db.applyPreparation(p, p.value("prep").toObject());
        } catch (...) {
            threw = true;
        }
        require(threw && db.movements(true).size() == before, "duplicate reservation");
        advance(4);
        advance(4);
        advance(4);
        shot("05-pretest");
        require(reached(p) == 5, "pilot control");
        advance(5);
        shot("06-sop");
        auto approve = sheet->findChild<QCheckBox*>("approve");
        require(approve && !nextButton->isEnabled(), "approval gate");
        approve->click();
        advance(6);
        const auto bound = methodHash(p);
        auto tampered = p;
        auto alt = cfg();
        alt["n"] = 1;
        tampered["config"] = alt;
        require(methodHash(tampered) != bound && reached(tampered) == 5, "approval invalidation");
        singleRepairLimit = true;
    nextButton->click();
        singleRepairLimit = true;
    nextButton->click();
        idle();
        require(p.value("runs").toArray().size() == 1, "pause not honored");
        require(db.project(art)["runs"].toArray().size() == 1, "persistence");
        selectProject(art);
        shot("07-paused");
        advance(7);
        shot("08-report");
        require(p.value("runs").toArray().size() == cfg()["n"].toInt(), "repeats");
        require(p.value("summary").toObject()["ok"].toBool(), "summary");
        require(QFileInfo(p.value("file").toString()).size() > 4000, "PDF output");
        require(methodHash(p) == bound && db.movements(true).size() == before, "immutable record");
        require(db.stock(false).isEmpty(), "no physical debit");
        if (capture) {
            resize(1070, 710);
            shot("08-compact");
            resize(1370, 900);
            for (int i = 8; i <= 13; i++) {
                inventoryDemo = true;
                render(i);
                shot(QString("tool-%1").arg(i));
            }
            render(7);
        }
        qInfo() << "BATCH OK" << p.value("file").toString();
        const auto original = p;
        require(db.plans().size() == 1 && db.plan(bound).value("approval") == p.value("approval"),
                "approved method snapshot");
        advance(14);
        shot("09-reuse");
        auto scope = sheet->findChild<QCheckBox*>("scopeCheck");
        require(scope && !nextButton->isEnabled(), "scope confirmation gate");
        auto sample = sheet->findChild<QLineEdit*>("newSample");
        sample->setText("EXAMPLE-002");
        sheet->findChild<QDoubleSpinBox*>("input_fe")->setValue(24);
        sheet->findChild<QDoubleSpinBox*>("repeats")->setValue(3);
        scope->click();
        advance(3);
        shot("10-reuse-prep");
        require(p.contains("basis") && !p.contains("forecast") && !p.contains("pre") &&
                    !p.contains("verify") && !p.contains("runs") && !p.contains("prep") &&
                    !p.contains("photo") && planId(p) == bound,
                "no stale samples");
        require(p.value("design").toObject()["volume"].toDouble() == 312, "routine material computation");
        const auto firstUse = p.value("id").toString();
        require(db.movements(true).size() == before, "no debit before preparation");
        {
            Store reopened(db.path);
            require(reopened.planBatches(bound).size() == 1, "persistent plan/lot link");
            auto changed = reopened.project(firstUse);
            auto x = changed.value("config").toObject();
            x["wlFe"] = 481;
            changed["config"] = x;
            bool refused = false;
            try {
                reopened.checkRoutine(changed);
            } catch (...) {
                refused = true;
            }
            require(refused, "condition tampering");
        }
        advance(6);
        advance(7);
        shot("11-reuse-report");
        require(p.value("summary").toObject()["ok"].toBool() && p.value("runs").toArray().size() == 3,
                "routine repeat count");
        require(p.value("batchId") != original.value("batchId") &&
                    p.value("file") != original.value("file") &&
                    p.value("prep").toObject()["ticket"] != original.value("prep").toObject()["ticket"],
                "batch separation");
        auto firstSeed = cfg().value("seed");
        advance(14);
        sheet->findChild<QLineEdit*>("newSample")->setText("EXAMPLE-003");
        sheet->findChild<QDoubleSpinBox*>("repeats")->setValue(2);
        sheet->findChild<QCheckBox*>("scopeCheck")->click();
        sheet->findChild<QCheckBox*>("runNow")->click();
        advance(7);
        require(cfg().value("seed") != firstSeed &&
                    cfg().value("seed") != original.value("config").toObject()["seed"],
                "independent seeds");
        require(db.planBatches(bound).size() == 2 && p.value("runs").toArray().size() == 2,
                "multiple routine batches");
        require(db.project(art) == original && db.project(firstUse).value("runs").toArray().size() == 3,
                "older records immutable");
        auto plan = p.value("design").toObject();
        require(plan.value("sop").toArray().at(plan.value("sequenceIndex").toInt()) ==
                        plan.value("sequence") &&
                    plan.value("sequence").toString().contains("2 次"),
                "batch-specific SOP sequence");
        qInfo() << "REUSE OK";
        if (capture)
            return true;
        selectProject(art);
        go(0);
        draft("profile", "acid");
        draft("titMode", "manual");
        draft("prepMode", "manual");
        draft("n", 2);
        advance(1);
        require(!p.contains("approval") && !p.contains("runs") && !db.versions(art).isEmpty(), "revision");
        advance(2);
        advance(2);
        advance(3);
        require(entryTable && entryTable->rowCount() == 1, "manual prep");
        try {
            manualRows(1);
            return false;
        } catch (const std::exception&) {
        }
        auto spec = p.value("design").toObject()["rows"].toArray().at(0).toObject();
        for (int j = 0; j < 3; ++j)
            entryTable->item(0, j + 2)->setText(
                asText(spec[QStringList{"transfer", "final", "target"}.at(j)]));
        advance(3);
        advance(4);
        auto input = [this](QList<double> target) {
            require(entryTable && entryTable->rowCount() == target.size() * 3, "manual titration");
            int i = 0;
            for (double net : target) {
                for (double reading : {net, 8., net + 2}) {
                    entryTable->item(i, 2)->setText("0.25");
                    entryTable->item(i, 3)->setText(QString::number(.25 + reading + .01));
                    entryTable->item(i, 4)->setText(".01");
                    ++i;
                }
            }
        };
        input({10., 10., 10.});
        advance(4);
        input({3.5, 7.1, 12.8});
        advance(4);
        advance(5);
        sheet->findChild<QCheckBox*>("approve")->click();
        advance(6);
        input({10.});
        advance(6);
        input({10.01});
        advance(7);
        auto mean = p.value("summary").toObject()["stats"].toArray().at(0).toObject()["mean"].toDouble();
        require(std::abs(mean - 40.02) < 1e-7, "manual calculation");
        require(provenance(p) == "MIXED_UNVERIFIED" && p.value("origin") == "MIXED_UNVERIFIED",
                "manual provenance");
        qInfo() << "MANUAL OK";
        selectedPlan = bound;
        render(14);
        sheet->findChild<QCheckBox*>("scopeCheck")->click();
        advance(3);
        db.retire(bound, "test withdrawal");
        bool refused = false;
        try {
            db.checkRoutine(p);
        } catch (...) {
            refused = true;
        }
        require(refused && db.plan(bound, false).value("id") == art, "withdrawn plan after revision");
        qInfo() << "WITHDRAWAL OK";
        manualEditor = true;
        newProject("Failure case");
        draft("fault", "stock");
        advance(1);
        advance(2);
        advance(2);
        advance(3);
        advance(3);
        advance(4);
        advance(4);
        require(reached(p) == 4 && p.value("pre").toObject()["diagnosis"].toObject()["action"] == "stock",
                "failed pilot lock");
        changeControl("stock");
        idle();
        require(page == 2, "revision path");
        advance(2);
        advance(3);
        advance(3);
        advance(4);
        advance(4);
        advance(4);
        require(reached(p) == 5, "reinspection after intervention");
        qInfo() << "RECOVERY OK";
        manualEditor = true;
        newProject("Comparison recovery");
        draft("profile", "iron");
        draft("wlFe", 610);
        advance(1);
        require(reached(p) == 1, "bad wavelength accepted");
        compareConditions();
        idle();
        auto candidates = p.value("comparison").toObject();
        auto preferred = candidates.value("preferred").toInt(-1);
        require(preferred > 0, "no valid recovery candidate");
        applyComparison(candidates, preferred);
        idle();
        require(p.contains("selection") && cfg()["wlFe"] == 450 && reached(p) == 2, "candidate acceptance");
        manualEditor = true;
        newProject("Insufficient materials");
        advance(1);
        advance(2);
        advance(2);
        advance(3);
        for (auto row : db.stock(true))
            if (row.value("sku") == "water")
                db.adjust(asText(row.value("id")), -row.value("amount").toDouble(), "shortage test");
        auto records = db.movements(true).size();
        auto copy = p;
        bool failed = false;
        try {
            db.applyPreparation(copy, Obj{{"ok", true}});
        } catch (...) {
            failed = true;
        }
        require(failed && records == db.movements(true).size() &&
                    !db.project(p.value("id").toString()).contains("prep"),
                "atomic rollback");
        qInfo() << "ROLLBACK OK";
        return true;
    } catch (const std::exception& e) {
        qCritical() << "WORKFLOW FAILED" << e.what() << page << errorText << feedback->text();
        return false;
    }
}
bool Workspace::designerTest(const QString& folder, bool capture) {
    testing = true;
    auto idle = [this] {
        require(pump([this] { return !lab.busy() && !running && !saving && activeReply.isNull(); }),
                "design timeout");
        require(errorText.isEmpty(), errorText);
    };
    auto image = [&](QString key) {
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "designer page horizontally clipped");
        if (capture)
            require(grab().save(folder + "/" + key + ".png"), "designer screenshot");
    };
    auto click = [this, &idle](QString id) {
        auto button = sheet->findChild<QPushButton*>(id);
        require(button && button->isEnabled(), id);
        button->click();
        idle();
    };
    resize(1280, 850);
    draft("task", "水样中铜约 1.6 mg/L，比较光度法和滴定法，保留现场快检，平行测定 3 次。");
    draft("sample", "CU-001");
    render(0);
    image("01-brief");
    sheet->findChild<QCheckBox*>("pauseAtPilot")->setChecked(true);
    click("offlineDesign");
    require(pilotSelectionActive() && !p.contains("prep") && !p.contains("pre"),
            "pre-experiment started without a choice");
    image("01-simulation");
    if (capture) {
        const auto path = folder + "/pending";
        {
            Store preview(path);
            auto proposal = p;
            proposal["id"] = uid();
            proposal["serial"] = 0;
            preview.save(proposal);
        }
        Workspace reopened(path);
        require(reopened.pilotSelectionActive() && reopened.sheet->findChild<QPushButton*>("manualPilot") &&
                    reopened.sheet->findChild<QPushButton*>("autoPilot"),
                "reopen simulated proposal");
    }
    click("autoPilot");
    require(page == 5 && reached(p) == 5 && !p.contains("approval"), "machine did not stop at review");
    auto state = p.value("designer").toObject();
    auto overview = json(Obj{{"rows", state.value("overview")}});
    require(overview.contains("M02") && overview.contains("M23"), "copper pair missing");
    require(state.value("events").toArray().size() == 3, "decision trail");
    image("02-review");
    resize(1060, 710);
    image("02-compact");
    resize(1280, 850);
    click("runStudy");
    QApplication::processEvents();
    if (auto w = sheet->findChild<QWidget*>("methodEvaluation"))
        scroll->verticalScrollBar()->setValue(w->mapTo(sheet, QPoint(0, 0)).y() - 50);
    image("03-comparison");
    auto studies = p.value("methodStudies").toArray();
    require(studies.size() == 1 && studies.first().toObject().value("rows").toArray().size() >= 2,
            "method study");
    render(5);
    auto approve = sheet->findChild<QCheckBox*>("approve");
    require(approve && !nextButton->isEnabled(), "human approval missing");
    if (capture) {
        require(report::sop(p, folder + "/SOP-preview.pdf"), "SOP preview");
        // Produce the example report only in a separate, explicitly labelled test workspace.
        Workspace example(folder + "/verified");
        auto trial = example.p;
        trial["draft"] = p.value("config");
        trial["id"] = example.p.value("id");
        auto state = p.value("designer").toObject();
        Obj content;
        for (auto key : {"design", "config", "forecast", "prep", "pre", "verify"})
            content[key] = p.value(key);
        state["trial"] = content;
        example.p = trial;
        example.testing = true;
        state["inputHash"] = hashOf(example.cfg());
        example.installDesign(state);
        example.remember("methodStudies", studies, "载入独立仿真评价示例");
        example.remember("sopNote", "软件自测样例，由测试程序模拟批准，未经人工审核或实样验证。",
                         "演示自测");
        example.sign();
        example.batch();
        require(pump([&example] { return !example.lab.busy() && !example.running && !example.saving; }),
                "example batch timeout");
        require(example.p.contains("file") && example.p.value("summary").toObject().value("ok").toBool(),
                "example report failed");
        require(reached(p) == 5 && !p.contains("approval"), "example mutated review project");
        return true;
    }
    approve->click();
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(reached(p) == 6, "approval");
    auto id = planId(p);
    const auto original = db.plan(id);
    require(methodHash(original) == methodHash(p), "approval snapshot differs from reviewed design");
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(p.value("summary").toObject().value("ok").toBool() &&
                QFileInfo(p.value("file").toString()).size() > 5000,
            "automatic run");
    go(14);
    auto mode = sheet->findChild<QComboBox*>("executionMode");
    require(mode, "manual variant missing");
    mode->setCurrentIndex(1);
    sheet->findChild<QCheckBox*>("scopeCheck")->click();
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(page == 3 && cfg().value("prepMode") == "manual" && cfg().value("titMode") == "manual" &&
                entryTable && !p.contains("designer"),
            "manual reuse");
    require(db.plan(id) == original && planId(p) == id, "frozen design changed");
    db.checkRoutine(p);
    auto fillPrep = [this](const Obj& design) {
        const auto rows = design.value("rows").toArray();
        require(entryTable && entryTable->rowCount() == rows.size(), "wrong preparation table");
        for (int r = 0; r < rows.size(); r++) {
            auto row = rows.at(r).toObject();
            int col = 2;
            for (auto k : {"transfer", "final", "target"})
                entryTable->item(r, col++)->setText(asText(row.value(k)));
        }
    };
    auto advancePilot = [this, &idle] {
        require(nextButton->isEnabled(), "pilot button disabled");
        singleRepairLimit = true;
    nextButton->click();
        idle();
    };
    fillPrep(p.value("design").toObject());
    advancePilot();
    require(page == 6 && entryTable && entryTable->rowCount() == 4, "manual batch optical entry");
    const QList<QList<double>> cu{{0, .1, .25}, {.5, .75, 1}, {.3, .45, .45}, {0, 560, 0}};
    for (int rep = 0; rep < 3; ++rep) {
        for (int r = 0; r < 4; ++r)
            for (int j = 0; j < 3; ++j)
                entryTable->item(r, 2 + j)->setText(QString::number(cu[r][j]));
        advancePilot();
    }
    require(page == 7 && p.value("origin") == "MIXED_UNVERIFIED" &&
                p.value("summary").toObject().value("ok").toBool(),
            "manual optical result");
    require(p.value("runs")
                .toArray()
                .first()
                .toObject()
                .value("raw")
                .toObject()
                .value("cu")
                .toObject()
                .value("scan")
                .toArray()
                .isEmpty(),
            "invented spectrum");
    newProject("手动预实验转全自动");
    draft("task", "测定水样一元强酸 40 mmol/L，平行测定 2 次。");
    render(0);
    sheet->findChild<QCheckBox*>("pauseAtPilot")->setChecked(true);
    click("offlineDesign");
    click("manualPilot");
    auto pilot = [this] { return p.value("designerWork").toObject().value("state").toObject(); };
    auto current = pilot().value("trial").toObject();
    fillPrep(current.value("design").toObject());
    auto first = entryTable->item(0, 2)->text();
    flush();
    selectProject(p.value("id").toString());
    require(entryTable && !first.isEmpty() && entryTable->item(0, 2)->text() == first,
            "manual pilot resume");
    auto forecast = current.value("forecast");
    click("reselectPilot");
    require(pilot().value("stage") == "pilot" &&
                pilot().value("trial").toObject().value("forecast") == forecast,
            "reselection lost forecast");
    click("manualPilot");
    require(entryTable && entryTable->item(0, 2)->text() == first, "lost preparation draft");
    advancePilot();
    auto titrate = [&](QList<double> values) {
        require(entryTable && entryTable->rowCount() == values.size() * 3, "manual trial input");
        int row = 0;
        for (auto value : values)
            for (auto net : {value, 8., value + 2}) {
                entryTable->item(row, 2)->setText("0.10");
                entryTable->item(row, 3)->setText(QString::number(net + .11));
                entryTable->item(row++, 4)->setText("0.01");
            }
        advancePilot();
    };
    auto config = current.value("config").toObject();
    double vol = 40 * config.value("aliquot").toDouble() / config.value("titrant").toDouble();
    titrate({vol, vol, vol});
    titrate({3.5, 7.1, 12.8});
    require(reached(p) == 5 && p.value("designer").toObject().value("pilotMode") == "manual",
            "manual judgment");
    sheet->findChild<QCheckBox*>("approve")->click();
    advancePilot();
    auto manualPlan = planId(p);
    const auto acidId = p.value("id").toString();
    click("measureAuto");
    require(page == 7 && planId(p) == manualPlan && p.value("origin") == "SIMULATED" &&
                p.value("summary").toObject().value("ok").toBool(),
            "manual to automatic route");
    require(!p.contains("pre") && !p.contains("verify") && !p.contains("designer"),
            "unexpected repeated design");
    selectProject(acidId);
    require(page == 6 && planId(p) == manualPlan && !p.contains("basis"), "reopen approved manual method");
    click("measureManual");
    titrate({vol});
    titrate({vol});
    require(page == 7 && p.value("origin") == "MIXED_UNVERIFIED" &&
                p.value("summary").toObject().value("ok").toBool(),
            "manual to manual route");
    qInfo() << "AUTOMATIC DESIGN OK";
    return true;
}

bool Workspace::networkTest(const QString& local) {
    testing = true;
    require(QUrl(local).host() == "127.0.0.1", "loopback tests only");
    auto idle = [&] { require(pump([this] { return activeReply.isNull(); }, 12000), "network timeout"); };
    render(11);
    for (auto name : {"OpenAI", "DeepSeek", "兼容服务"}) {
        provider = name;
        model = "pilot-test";
        token = "synthetic-canary-299";
        QString check = "check " + QString(name), answer;
        endpoint = local + "/v1";
        modelChat(Arr{Obj{{"role", "user"}, {"content", check}}},
                  [&answer](QString text) { answer = text; });
        idle();
        require(answer == check, "chat response");
        require(!json(p).contains(token.toUtf8()), "key leak");
    }
    for (QString route : {"split", "stop-only", "cut", "limit", "empty", "stream-error", "bad", "redirect", "drop"}) {
        endpoint = local + "/" + route;
        QString answer;
        errorText.clear();
        modelChat(Arr{Obj{{"role", "user"}, {"content", "probe"}}},
                  [&answer](QString text) { answer = text; }, route == "drop");
        idle();
        if (route == "split" || route == "stop-only")
            require(answer == "铜", "streaming response missing");
        else
            require(answer.isEmpty() && !errorText.isEmpty() && !errorText.contains(token),
                    "unsafe or incomplete reply accepted");
        if (route == "redirect")
            require(errorText.contains("跨站"), "unsafe redirect");
    }
    errorText.clear();
    endpoint = local + "/v1";
    query = "water 滴定";
    render(10);
    for (auto source : {"Crossref", "OpenAlex"}) {
        engine = source;
        lookup(local + "/" + source);
        idle();
        require(results.size() == 1 && results.first().toObject()["doi"] == "10.0000/test",
                "search response");
        linkPaper(results.first().toObject());
    }
    require(p.value("sources").toArray().size() == 1, "DOI deduplication");
    render(0);
    draft("task", "测量水样中的铜约 1.6 mg/L，平行测定 3 次，保留快速比色。");
    draft("operator", "private-operator");
    draft("sample", "private-sample-id");
    render(0);
    require(nextButton->text().contains("AI"), "task does not start AI design");
    singleRepairLimit = true;
    nextButton->click();
    require(pump([this] { return !lab.busy() && activeReply.isNull(); }, 36000), "designer timeout");
    require(!pilotSelectionActive(), "automatic mode paused for pilot");
    if (!errorText.isEmpty())
        qCritical() << errorText;
    require(reached(p) == 5 && page == 5 && !p.contains("approval"), "AI did not reach independent review");
    require(cfg().value("profile") == "copper" && cfg().value("n") == 3 && cfg().value("path") == 11.5,
            "model decision did not change experiment");
    auto state = p.value("designer").toObject();
    require(state.value("requests").toArray().size() == 3 && !p.contains("designerWork") &&
                !json(p).contains(token.toUtf8()),
            "AI trace or redaction");
    require(p.value("design").toObject().value("method") == "M02", "method identifier");
    require(p.value("methodStudies").toArray().size() == 1 && !nextButton->isEnabled(),
            "missing automated study or approval gate");
    auto details = sheet->findChild<QPushButton*>("reviewData");
    require(details, "missing review summary");
    details->click();
    auto study = sheet->findChild<QPushButton*>("runStudy");
    require(study, "method experiment missing");
    study->click();
    require(pump([this] { return !lab.busy(); }), "study timeout");
    require(p.value("methodStudies").toArray().size() == 2 && reached(p) == 5, "study recording");
    auto judge = sheet->findChild<QPushButton*>("judgeStudy");
    require(judge, "method judgment missing");
    judge->click();
    idle();
    require(p.value("methodStudies").toArray().last().toObject().value("judgment").toObject().value("id") ==
                "current",
            "study not judged");
    auto approve = sheet->findChild<QCheckBox*>("approve");
    require(approve && !nextButton->isEnabled(), "human gate bypassed");
    approve->click();
    singleRepairLimit = true;
    nextButton->click();
    require(pump([this] { return !lab.busy() && !running && !saving; }, 40000),
            "approval simulator timeout");
    require(reached(p) == 7 && db.plan(planId(p)).contains("designer") &&
                p.value("runs").toArray().size() == 3 &&
                QFileInfo(p.value("file").toString()).size() > 5000,
            "approval should run simulator and report");
    newProject("panel-recovery");
    render(0);
    auto pending = Obj{
        {"messages", Arr{Obj{{"role", "system"}}, Obj{{"role", "user"}, {"content", "{}"}}}},
        {"state", Obj{{"stage", "propose"}, {"version", "cp-designer/1"}, {"inputHash", hashOf(cfg())}}}};
    remember("designerWork", pending, "legacy 0.4 proposal");
    render(0);
    auto drive = [this] {
        singleRepairLimit = true;
    nextButton->click();
        require(pump([this] { return !lab.busy() && activeReply.isNull(); }, 36000),
                "pending proposal timeout");
    };
    drive();
    require(p.value("designer").toObject().value("repairs").toArray().size() == 1,
            "legacy panel should self-correct once");
    require(reached(p) == 5 && cfg().value("profile") == "panel" && !p.contains("designerWork"),
            "failed to reach review");
    auto design = p.value("design").toObject();
    require(design.value("textAudit").toArray().size() == 2, "conflict checks not applied");
    require(!json(design.value("strategy").toObject()).contains("pH 7") && !p.value("designer")
                                                                                .toObject()["selection"]
                                                                                .toObject()["reason"]
                                                                                .toString()
                                                                                .contains("1.87 mg/L"),
            "incorrect endpoint or statistics in review");
    require(json(p.value("designer").toObject()).contains("pH 7") &&
                json(p.value("designer").toObject()).contains("1.87 mg/L"),
            "original reply not preserved");
    require(!reconcileDesign(p), "text reconciliation must be idempotent");
    auto consent = sheet->findChild<QCheckBox*>("approve");
    require(consent && !nextButton->isEnabled(), "autonomous review gate");
    consent->click();
    singleRepairLimit = true;
    nextButton->click();
    require(pump([this] { return !lab.busy() && !running && !saving; }, 45000), "panel simulator timeout");
    require(reached(p) == 7 && p.value("summary").toObject()["ok"].toBool(), "approved panel batch");
    for (bool found : {true, false}) {
        newProject("组合方法测试");
        draft("task", "准确测定一瓶酱油中的氨基酸含量和总酸含量");
        draft("sample", "private-sample-id");
        draft("matrix", "酱油");
        auto old = pending;
        old["state"] =
            Obj{{"stage", "propose"}, {"version", "cp-designer/3"}, {"inputHash", hashOf(cfg())}};
        old["issue"] = "请仅返回一个 JSON 对象。";
        remember("designerWork", old, "旧版提案");
        render(0);
        require(nextButton->text().contains("新版"), "use the new contract for 0.6");
        testSearchUrl = local + (found ? "/DesignWorks" : "/Unreachable");
        auto search = sheet->findChild<QCheckBox*>("searchOnDesign");
        require(search && !search->isChecked(), "search opt-in");
        search->click();
        require(designSearchTerm.contains("soy sauce") && !designSearchTerm.contains("water"),
                "missing terms");
        auto matrix = sheet->findChild<QLineEdit*>("matrix");
        matrix->setText("酱油，测定铜");
        require(designSearchTerm.contains("copper"), "matrix search refresh");
        matrix->setText("酱油");
        require(!designSearchTerm.contains("copper"), "stale search terms");
        render(0);
        require(nextButton->text().contains("新版"), "legacy restart lost");
        drive();
        auto designer = p.value("designer").toObject();
        auto searchRecord = designer["retrieval"].toObject();
        require(reached(p) == 5 && !nextButton->isEnabled() && !p.contains("approval") &&
                    cfg().value("profile") == "composed",
                "legacy recipe stopped: " + p.value("designerWork").toObject()["issue"].toString() +
                    errorText);
        require(designer["requests"].toArray().size() == 3 && !json(p).contains(token.toUtf8()),
                "composed design requests");
        require(searchRecord["items"].toArray().size() == int(found) &&
                    p.value("sources").toArray().size() == int(found),
                "literature fallback");
        require(found || searchRecord["note"].toString().contains("直接设计"), "no fallback disclosure");
        require(cfg()["dilution"] == 16 && cfg()["aliquot"] == 3, "AI must control both assays");
    }
    // A real wait, HTTP failure and two unusable replies at selection. The
    // calculation must survive all three and the proposal must run only once.
    resize(1024, 660);
    newProject("进度与恢复演练");
    draft("task", "准确测定一瓶酱油中的氨基酸含量和总酸含量");
    draft("matrix", "酱油");
    render(0);
    endpoint = local + "/interrupted";
    auto capture = [this](const QString& name) {
        const auto dir = qEnvironmentVariable("CHEMPILOT_TEST_PREVIEWS");
        if (!dir.isEmpty()) {
            QApplication::processEvents();
            auto path = dir + "/" + name + ".png";
            require(!QFileInfo::exists(path) && grab().save(path), "cannot save progress preview");
        }
    };
    singleRepairLimit = true;
    nextButton->click();
    auto currentStep = [this] {
        return p.value("designerWork").toObject()["state"].toObject()["stage"].toString();
    };
    require(pump([&] { return activeReply && currentStep() == "select"; }, 12000), "selection missing");
    auto track = activity->findChild<QProgressBar*>("stageTrack");
    auto elapsed = activity->findChild<QLabel*>("activityClock");
    require(activity->isVisible() && activity->active() && track && track->value() == 2 &&
                track->maximum() == 5 && elapsed && stopButton->isVisible() && stopButton->isEnabled() &&
                !nextButton->isEnabled(),
            "active stage and stop control");
    auto time = elapsed->text();
    auto anchor = activity->geometry().top();
    scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
    require(pump([&] { return elapsed->text() != time; }, 1350) && activity->geometry().top() == anchor,
            "elapsed timer or pinned progress");
    capture("progress");
    idle();
    auto warning = [this] { return activity->findChild<QLabel*>("activityDetail")->text(); };
    require(currentStep() == "select" && !activity->active() && activity->isVisible() &&
                warning().contains("503") && !warning().contains(token) && nextButton->isEnabled() &&
                !stopButton->isVisible() && !json(p).contains(token.toUtf8()),
            "recoverable network error");
    go(11);
    go(0);
    require(activity->isVisible() && warning().contains("503"), "lost retry on return");
    capture("service-error");
    drive();
    auto work = p.value("designerWork").toObject();
    require(currentStep() == "select" && work.contains("issue") && !work.contains("serviceIssue") &&
                warning().contains("JSON") && activity->isVisible() && nextButton->text().contains("重试"),
            "invalid response guidance");
    capture("format-error");
    drive();
    require(page == 5 && !activity->isVisible() && !p.contains("approval") && !p.contains("designerWork"),
            "recovered without replaying completed work");
    newProject("取消演练");
    endpoint = local + "/cancel";
    singleRepairLimit = true;
    nextButton->click();
    require(pump([&] { return !activeReply.isNull(); }, 12000), "no cancel request");
    stopButton->click();
    require(activeReply && stopButton->text() == "确认断开", "one click must not abort a paid request");
    stopButton->click();
    idle();
    require(!activity->active() && warning().contains("取消") && nextButton->isEnabled() &&
                p.value("designerWork").toObject()["cancelled"].toBool() && !p.contains("designer"),
            "stop must preserve the checkpoint");
    endpoint = local + "/fail";
    modelChat(Arr{Obj{{"role", "user"}, {"content", "fail"}}}, [](QString) {});
    idle();
    require(errorText.contains("401") && !feedback->text().contains(token), "redacted 401");
    return true;
}

bool Workspace::reviewExample(const QString& folder, QString key) {
    testing = true;
    token = key;
    const bool external = !key.isEmpty();
    require(provider == "DeepSeek" && endpoint == "https://api.deepseek.com",
            "trial must use official provider");
    draft("name", external ? "多组分水样 · DeepSeek 审核示例" : "多组分水样 · 本地演练");
    draft("task", "模拟水样中的 Fe(III) 约 30 mg/L、可显色铜 1.6 mg/L、钙 48.1 mg/L、镁 12.2 "
                  "mg/L。设计定性、现场快检和定量方案，说明各组分预处理和干扰控制，平行测定 3 次。");
    draft("sample", "SIM-006");
    resize(1280, 850);
    render(0);
    QApplication::processEvents();
    require(grab().save(folder + "/01-brief.png"), "brief preview");
    beginDesign(external);
    require(pump([this] { return !lab.busy() && activeReply.isNull() && !running && !saving; }, 420000),
            "design timeout");
    token.clear();
    auto checkpoint = p.value("designerWork").toObject();
    auto state = checkpoint.value("state").toObject();
    if (reached(p) != 5 || page != 5) {
        qWarning().noquote() << "Stopped at" << state.value("stage").toString() << errorText.left(120)
                             << checkpoint.value("issue").toString().left(160)
                             << state.value("reason").toString().left(140);
        return false;
    }
    require(!p.contains("approval") && !nextButton->isEnabled() && !p.contains("runs"),
            "must await human review");
    require(!external || !json(p).contains(key.toUtf8()), "unexpected credential");
    return reviewPreview(folder);
}

bool Workspace::reviewPreview(const QString& folder) {
    testing = true;
    require(page == 5 && reached(p) == 5 && !p.contains("approval") && !p.contains("runs") &&
                p.value("designer").toObject().value("autonomous").toBool() &&
                cfg().value("sample") == "SIM-006",
            "expected the unapproved synthetic review example");
    auto next = p;
    if (reconcileDesign(next)) {
        db.archiveAndSave(p, next, "保留初次模型说明，核对示例规程");
        p = next;
    }
    resize(1280, 850);
    render(5);
    QApplication::processEvents();
    require(grab().save(folder + "/02-review.png"), "review preview");
    require(report::sop(p, folder + "/SOP-review.pdf"), "SOP preview");
    require(scroll->horizontalScrollBar()->maximum() == 0, "horizontal overflow");
    resize(1050, 700);
    QApplication::processEvents();
    require(scroll->horizontalScrollBar()->maximum() == 0, "compact overflow");
    auto design = p.value("designer").toObject();
    qInfo() << "REVIEW OK" << design.value("requests").toArray().size() << "accepted requests,"
            << design.value("repairs").toArray().size() << "repairs," << design.value("round").toInt()
            << "rounds";
    return true;
}

bool Workspace::assayExample(const QString& folder, bool runTest) {
    testing = true;
    newProject("酱油 · 分路测定模拟");
    draft("task", "准确测定一瓶酱油中的氨基酸含量和总酸含量");
    draft("matrix", "酱油");
    draft("sample", "SIM-007");
    resize(1280, 850);
    auto idle = [this] {
        require(pump([this] { return !lab.busy() && activeReply.isNull() && !running && !saving; }),
                "assay timeout");
        require(errorText.isEmpty(), errorText);
    };
    auto capture = [&](QString name) {
        QApplication::processEvents();
        require(grab().save(folder + "/" + name + ".png"), "capture assay");
        require(scroll->horizontalScrollBar()->maximum() == 0, "horizontal overflow " + name);
    };
    render(0);
    capture("01-brief");
    sheet->findChild<QPushButton*>("offlineDesign")->click();
    idle();
    require(page == 5 && reached(p) == 5 && !nextButton->isEnabled() && !p.contains("approval") &&
                !p.contains("runs"),
            "assay review gate");
    require(p.value("designer").toObject()["requests"].toArray().isEmpty(), "offline must not request API");
    capture("02-review");
    require(report::sop(p, folder + "/SOP-review.pdf"), "assay SOP");
    resize(1050, 700);
    capture("03-compact");
    if (!runTest)
        return true;
    resize(1280, 850);
    for (int i : {1, 2, 3, 4, 5}) {
        render(i);
        QApplication::processEvents();
    }
    sheet->findChild<QCheckBox*>("approve")->click();
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(page == 7 && p.value("summary").toObject()["ok"].toBool(), "assay batch");
    capture("04-report");
    const auto id = planId(p);
    go(14);
    auto n = sheet->findChild<QDoubleSpinBox*>("repeats");
    auto conc = sheet->findChild<QDoubleSpinBox*>("input_x1");
    require(n && conc, "missing custom measurand");
    n->setValue(2);
    conc->setValue(35);
    sheet->findChild<QCheckBox*>("scopeCheck")->click();
    sheet->findChild<QCheckBox*>("runNow")->click();
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(planId(p) == id && !p.contains("designer") && page == 7 &&
                p.value("summary").toObject()["ok"].toBool() && p["runs"].toArray().size() == 2,
            "assay reuse");
    db.checkRoutine(p);
    go(14);
    sheet->findChild<QComboBox*>("executionMode")->setCurrentIndex(1);
    sheet->findChild<QDoubleSpinBox*>("repeats")->setValue(2);
    sheet->findChild<QCheckBox*>("scopeCheck")->click();
    singleRepairLimit = true;
    nextButton->click();
    idle();
    require(entryTable && page == 3 && planId(p) == id && cfg()["prepMode"] == "manual",
            "assay manual preparation");
    auto rows = p["design"].toObject()["rows"].toArray();
    for (int i = 0; i < rows.size(); ++i) {
        auto r = rows.at(i).toObject();
        int col = 2;
        for (auto k : {"transfer", "final", "target"})
            entryTable->item(i, col++)->setText(asText(r[k]));
    }
    singleRepairLimit = true;
    nextButton->click();
    idle();
    if (page == 3) {
        singleRepairLimit = true;
    nextButton->click();
        idle();
    }
    for (int i = 0; i < 2; ++i) {
        require(page == 6 && entryTable && entryTable->rowCount() == 71, "assay manual form");
        double net = 15. * cfg()["aliquot"].toDouble() / 9.;
        double sample = 8. / cfg()["dilution"].toDouble();
        const QList<QList<double>> values = {
            {0, .1, .25}, {.5, .75, 1}, {sample, .45, sample + .15}, {0, 0}};
        for (int row = 0; row < 71; ++row) {
            const auto v = row < 68 ? values[row % 4]
                                    : QList<double>{0.,
                                                    (row == 68   ? net
                                                     : row == 69 ? 8.
                                                                 : net + 2) +
                                                        .01,
                                                    .01};
            for (int col = 0; col < v.size(); ++col)
                entryTable->item(row, col + 2)->setText(QString::number(v[col], 'g', 12));
        }
        singleRepairLimit = true;
    nextButton->click();
        idle();
    }
    require(page == 7 && p["origin"] == "MIXED_UNVERIFIED" && p["summary"].toObject()["ok"].toBool(),
            "complete manual run");
    auto savedFile = p["file"].toString();
    // An existing regular file cannot act as the parent of an export directory.
    finishReport(folder + "/SOP-review.pdf/invalid");
    require(saving && activity->active() && !stopButton->isVisible() && !nextButton->isEnabled(),
            "export must keep the UI active, without allowing a partial archive");
    require(pump([this] { return !saving; }) && !activity->active() && activity->isVisible() &&
                errorText.contains("报告写入失败") && p["file"] == savedFile &&
                QFileInfo::exists(savedFile),
            "failed save-as must preserve the previous archive");
    return true;
}

bool Workspace::uxPreviewTest(const QString& folder) {
    testing = true;
    auto idle = [this] {
        require(pump([this] { return !lab.busy() && activeReply.isNull() && !running && !saving; }),
                "ux preview timeout");
        require(errorText.isEmpty(), errorText);
    };
    auto capture = [&](QWidget* widget, const QString& name) {
        QApplication::processEvents();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QApplication::processEvents();
        if (!folder.isEmpty())
            require(widget->grab().save(folder + "/" + name + ".png"), "capture failed: " + name);
    };
    try {
        // 1. Quick-Start Home: rich-text editor, starter cards, zero-friction offline & AI setup, zero horizontal overflow
        resize(1280, 850);
        render(0);
        auto taskEditor = sheet->findChild<QTextEdit*>("task");
        auto richBold = sheet->findChild<QPushButton*>("richBold");
        auto richItalic = sheet->findChild<QPushButton*>("richItalic");
        auto richList = sheet->findChild<QPushButton*>("richList");
        auto richClear = sheet->findChild<QPushButton*>("richClear");
        auto richExpand = sheet->findChild<QPushButton*>("richExpand");
        require(taskEditor != nullptr, "task QTextEdit not found");
        require(taskEditor->acceptRichText(), "task QTextEdit acceptRichText false");
        require(taskEditor->minimumHeight() >= 170,
                QString("task QTextEdit minHeight too small: %1").arg(taskEditor->minimumHeight()));
        require(richBold && richItalic && richList && richClear && richExpand, "missing rich toolbar");
        richExpand->click();
        require(taskEditor->minimumHeight() > 220, "rich editor expand failed");
        richExpand->click();
        require(taskEditor->minimumHeight() <= 200, "rich editor collapse failed");
        auto ironBtn = sheet->findChild<QPushButton*>("starterIron");
        auto soyBtn = sheet->findChild<QPushButton*>("starterSoy");
        auto solidBtn = sheet->findChild<QPushButton*>("starterSolid");
        auto colorBtn = sheet->findChild<QPushButton*>("starterColor");
        auto offlineBtn = sheet->findChild<QPushButton*>("offlineDesign");
        auto setupBtn = sheet->findChild<QPushButton*>("setupAi");
        require(ironBtn && soyBtn && solidBtn && colorBtn && offlineBtn && setupBtn,
                "missing quick-start controls");
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "quickstart horizontal overflow 1280");
        capture(this, "01-quickstart");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "quickstart horizontal overflow 1024");
        resize(1280, 850);

        // Click starter card to verify 1-click task population
        soyBtn->click();
        QApplication::processEvents();
        require(cfg().value("matrix").toString().contains("酱油") &&
                    cfg().value("task").toString().contains("氨基酸"),
                "starter card did not populate task");

        // 2. Smart Color Guided View: demo photo, auto-ROI, QC, auto-model selection, and handoff
        SmartColorWidget smart(nullptr, 25.0, 3.0);
        smart.resize(1180, 760);
        smart.show();
        smart.loadDemoPhoto("fe_screening");
        QApplication::processEvents();
        require(smart.lastAnalysis().ok && smart.lastAnalysis().model.ok, "smart color demo analysis failed");
        require(smart.lastAnalysis().confirmCount >= 1, "smart color demo should flag confirm sample");
        capture(&smart, "02-smartcolor");
        const auto handoff = smart.buildPrecisionHandoff();
        handoffColorimetry(handoff, smart.currentImage());
        QApplication::processEvents();
        require(cfg().value("task").toString().contains("手机比色") && p.contains("photo"),
                "smart color handoff failed");

        // 3. Decoupled Pilot Mode Selectors: pause at pilot -> verify decoupled prep/titration selectors & zero overflow
        newProject("解耦模式演练");
        render(0);
        sheet->findChild<QPushButton*>("starterSoy")->click();
        QApplication::processEvents();
        sheet->findChild<QCheckBox*>("pauseAtPilot")->setChecked(true);
        sheet->findChild<QPushButton*>("offlineDesign")->click();
        idle();
        require(pilotSelectionActive(), "expected pilot selection page");
        auto pilotPrep = sheet->findChild<QComboBox*>("pilotPrepMode");
        auto pilotTit = sheet->findChild<QComboBox*>("pilotTitMode");
        auto startPilot = sheet->findChild<QPushButton*>("startPilotWithModes");
        require(pilotPrep && pilotTit && startPilot, "missing decoupled pilot selectors");
        require(scroll->horizontalScrollBar()->maximum() == 0, "pilot horizontal overflow 1280");
        capture(this, "04-pilot-modes");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "pilot horizontal overflow 1024");
        resize(1280, 850);
        // Test user candidate switching (if multiple eligible candidates exist)
        QPushButton* altPick = nullptr;
        for (int ci = 0; ci < 5 && !altPick; ++ci)
            altPick = sheet->findChild<QPushButton*>("pickCandidate_" + QString::number(ci));
        if (altPick) {
            altPick->click();
            idle();
            require(pilotSelectionActive() &&
                        p.value("designerWork").toObject().value("state").toObject().value("selection").toObject().value("by") ==
                            "user",
                    "user candidate switch did not record selection.by=user");
            pilotPrep = sheet->findChild<QComboBox*>("pilotPrepMode");
            startPilot = sheet->findChild<QPushButton*>("startPilotWithModes");
            require(pilotPrep && startPilot, "missing pilot controls after candidate switch");
        }
        // Test manual prep + standardization card & auto-standardize backfill
        pilotPrep->setCurrentIndex(1);
        startPilot->click();
        idle();
        require(pilotSelectionActive() && entryTable != nullptr, "expected manualPrep with entryTable");
        auto stdMode = sheet->findChild<QComboBox*>("stdMode_naoh");
        auto stdAuto = sheet->findChild<QPushButton*>("stdAuto_naoh");
        auto stdCalc = sheet->findChild<QPushButton*>("stdCalc_naoh");
        require(stdMode && stdAuto && stdCalc, "missing standardization controls on manualPrep");
        stdMode->setCurrentIndex(0);
        QApplication::processEvents();
        stdAuto->click();
        idle();
        require(!p.value("stdResults").toObject().value("naoh").toObject().isEmpty(),
                "auto standardization did not persist result");
        require(scroll->horizontalScrollBar()->maximum() == 0, "standardization horizontal overflow 1280");
        capture(this, "05-standardization");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "standardization horizontal overflow 1024");
        resize(1280, 850);
        // Reselect back to pilot and test pilotAll -> review -> approve -> reuse page verifiedMethods & recommend_routine
        auto reselectBtn = sheet->findChild<QPushButton*>("reselectPilot");
        require(reselectBtn != nullptr, "missing reselectPilot");
        reselectBtn->click();
        idle();
        auto pilotAllBtn = sheet->findChild<QPushButton*>("pilotAllBtn");
        require(pilotAllBtn != nullptr, "missing pilotAllBtn");
        pilotAllBtn->click();
        idle();
        require(page == 5 && reached(p) == 5 && !p.contains("approval") && !nextButton->isEnabled(),
                "pilotAll review gate bypassed");
        auto vms = p.value("design").toObject().value("verifiedMethods").toArray();
        if (vms.isEmpty())
            vms = p.value("designer").toObject().value("verifiedMethods").toArray();
        require(vms.size() >= 2, "pilotAll did not populate verifiedMethods");
        auto approveAll = sheet->findChild<QCheckBox*>("approve");
        require(approveAll != nullptr, "missing approve on pilotAll review");
        approveAll->click();
        sign();
        go(14);
        auto mCard = sheet->findChild<QObject*>("routineMethodsCard");
        auto noteInput = sheet->findChild<QLineEdit*>("routineSampleNote");
        auto recBtn = sheet->findChild<QPushButton*>("recommendRoutineBtn");
        require(mCard && noteInput && recBtn, "missing reuse verifiedMethods/recommend controls");
        noteInput->setText("样液略浑浊，要求高精度");
        recBtn->click();
        idle();
        auto recReason = sheet->findChild<QLabel*>("recommendReason");
        require(recReason && recReason->isVisible() && !recReason->text().isEmpty(),
                "recommend_routine did not show reason");
        require(scroll->horizontalScrollBar()->maximum() == 0, "reuse horizontal overflow 1280");
        capture(this, "06-reuse-methods");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "reuse horizontal overflow 1024");
        resize(1280, 850);

        // 4. Simplified Human Review: autonomous offline design -> plain-language summary -> human approval gate
        newProject("新手审核演示");
        render(0);
        sheet->findChild<QPushButton*>("starterSoy")->click();
        QApplication::processEvents();
        sheet->findChild<QPushButton*>("offlineDesign")->click();
        idle();
        require(page == 5 && reached(p) == 5 && !p.contains("approval") && !nextButton->isEnabled(),
                "human review gate bypassed");
        require(sheet->findChild<QCheckBox*>("approve") && sheet->findChild<QPushButton*>("reviewData"),
                "missing review controls");
        require(scroll->horizontalScrollBar()->maximum() == 0, "review horizontal overflow 1280");
        capture(this, "03-review");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "review horizontal overflow 1024");
        resize(1280, 850);

        // 5. ChemPilot 0.9: Closed-loop method iteration -> iteration_lessons vector DB -> dual-partition vector library page
        auto iterIssue = sheet->findChild<QLineEdit*>("iterateIssue");
        auto iterNote = sheet->findChild<QLineEdit*>("iterateNote");
        auto iterBtn = sheet->findChild<QPushButton*>("iterateMethodBtn");
        require(iterIssue && iterNote && iterBtn, "missing closed-loop iteration card");
        iterIssue->setText("高盐体系滴定终点略拖尾");
        iterNote->setText("高盐基质需先稀释并采用 Davies 活度修正");
        iterBtn->click();
        idle();
        require(pilotSelectionActive() && p.value("methodNote").toString().contains("Davies"),
                "closed-loop iterate_method did not evolve into pilot");

        // Navigate to Dual-Partition Vector Literature & User Standards page
        go(10);
        auto vQuery = sheet->findChild<QLineEdit*>("vectorQuery");
        auto vScope = sheet->findChild<QComboBox*>("vectorScope");
        auto vBtn = sheet->findChild<QPushButton*>("vectorSearchBtn");
        auto upBtn = sheet->findChild<QPushButton*>("uploadStandardPdfBtn");
        require(vQuery && vScope && vBtn && upBtn, "missing dual-partition vector library controls");
        vQuery->setText("高盐体系 终点拖尾");
        vScope->setCurrentIndex(3); // iteration_lessons
        vBtn->click();
        idle();
        require(!vectorHits.isEmpty(), "vector_search did not recall saved iteration lesson");
        require(scroll->horizontalScrollBar()->maximum() == 0, "vector library horizontal overflow 1280");
        capture(this, "07-vector-library");
        resize(1024, 680);
        QApplication::processEvents();
        require(scroll->horizontalScrollBar()->maximum() == 0, "vector library horizontal overflow 1024");
        resize(1280, 850);
        return true;
    } catch (const std::exception& e) {
        qCritical() << "UX PREVIEW FAILED" << e.what() << page << errorText;
        return false;
    }
}
