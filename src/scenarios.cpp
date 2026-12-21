#include "domain/routine.h"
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
            require(pump([&] { return !lab.busy() && !running && activeReply.isNull(); }),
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
        nextButton->click();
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
        require(pump([this] { return !lab.busy() && !running && activeReply.isNull(); }), "design timeout");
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
    click("offlineDesign");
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
        example.installDesign(state);
        example.remember("methodStudies", studies, "载入独立仿真评价示例");
        example.remember("sopNote", "软件自测样例，由测试程序模拟批准，未经人工审核或实样验证。",
                         "演示自测");
        example.sign();
        example.batch();
        require(pump([&example] { return !example.lab.busy() && !example.running; }),
                "example batch timeout");
        require(example.p.contains("file") && example.p.value("summary").toObject().value("ok").toBool(),
                "example report failed");
        require(reached(p) == 5 && !p.contains("approval"), "example mutated review project");
        return true;
    }
    approve->click();
    nextButton->click();
    idle();
    require(reached(p) == 6, "approval");
    auto id = planId(p);
    const auto original = db.plan(id);
    require(methodHash(original) == methodHash(p), "approval snapshot differs from reviewed design");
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
    nextButton->click();
    idle();
    require(page == 3 && cfg().value("prepMode") == "manual" && cfg().value("titMode") == "manual" &&
                entryTable && !p.contains("designer"),
            "manual reuse");
    require(db.plan(id) == original && planId(p) == id, "frozen design changed");
    db.checkRoutine(p);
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
    nextButton->click();
    require(pump([this] { return !lab.busy() && activeReply.isNull(); }, 36000), "designer timeout");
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
    auto study = sheet->findChild<QPushButton*>("runStudy");
    require(study, "method experiment missing");
    study->click();
    require(pump([this] { return !lab.busy(); }), "study timeout");
    require(p.value("methodStudies").toArray().size() == 1 && reached(p) == 5, "study recording");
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
    nextButton->click();
    require(reached(p) == 6 && db.plan(planId(p)).contains("designer"), "design not approved");
    endpoint = local + "/fail";
    modelChat(Arr{Obj{{"role", "user"}, {"content", "fail"}}}, [](QString) {});
    idle();
    require(errorText.contains("401") && !feedback->text().contains(token), "redacted 401");
    return true;
}
