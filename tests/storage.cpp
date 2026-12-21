#include "domain/catalog.h"
#include "store.h"

#include <QCoreApplication>
#include <QDate>
#include <QDebug>
#include <QSqlError>
#include <QTemporaryDir>
#include <stdexcept>

namespace {
void check(bool condition, const QString& reason) {
    if (!condition)
        throw std::runtime_error(reason.toStdString());
}
template <typename F> void reject(F attempt, const QString& message) {
    try {
        attempt();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message.toStdString());
}
void setVersion(const QString& path, int version, bool legacy = false) {
    const auto name = uid();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path + "/pilot.sqlite");
        check(db.open(), db.lastError().text());
        QSqlQuery q(db);
        if (legacy) {
            check(q.exec("CREATE TABLE projects(id TEXT PRIMARY KEY,title TEXT,updated TEXT,serial "
                         "INTEGER,body BLOB NOT NULL)"),
                  "legacy projects");
            auto old = freshProject();
            old["id"] = "old";
            old["serial"] = 1;
            q.prepare("INSERT INTO projects VALUES('old','legacy','2020',1,?)");
            q.addBindValue(json(old));
            check(q.exec(), q.lastError().text());
        }
        if (version == 2) {
            // Simulate a user who saved a paper before it entered the bundled library.
            q.prepare("UPDATE sources SET id='Uprior',body=? WHERE id='P33'");
            q.addBindValue(
                json({{"id", "Uprior"}, {"doi", "10.3390/foods15040706"}, {"use", "prior notes"}}));
            check(q.exec() && q.numRowsAffected() == 1, "earlier DOI fixture");
        }
        check(q.exec(QString("PRAGMA user_version=%1").arg(version)), "schema fixture");
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}
Obj lot(QString number, QString concentration, int days) {
    return {{"name", "Iron stock"},
            {"demo", false},
            {"sku", "fe"},
            {"unit", "mL"},
            {"strength", concentration},
            {"amount", 100.},
            {"lot", number},
            {"expiry", QDate::currentDate().addDays(days).toString(Qt::ISODate)}};
}

void stockChecks(Store& db) {
    const Obj request{{"rows", Arr{Obj{{"sku", "fe"}, {"strength", 400}, {"unit", "mg/L"}}}},
                      {"required", Arr{Obj{{"sku", "fe"}, {"qty", 80}, {"unit", "mL"}}}}};
    auto usable = [&](bool demo) {
        return db.requirements(request, demo).first().toObject().value("available").toDouble();
    };
    const double initial = usable(true);
    check(initial > 0 && usable(false) == 0, "isolated inventories");
    db.receive(lot("A", "40 mg/L", 80));
    db.receive(lot("B", "400 mg/L", -2));
    db.receive(lot("C", "", 50));
    check(usable(false) == 0, "expired and wrong strength excluded");
    db.receive(lot("D", "400mg/L", 10));
    check(usable(true) == initial && usable(false) == 100, "strength and expiry check");
    reject([&] { db.receive(lot("D", "400mg/L", 10)); }, "duplicate lot");
    check(db.movements(false).size() == 4, "duplicate movement");
}
void versionChecks(const QString& path) {
    Store first(path);
    Store second(path);
    auto old = first.project("old");
    check(old.value("serial") == 1 && catalog::all().size() >= 7, "legacy record survived");
    auto stale = second.project("old");
    first.save(old);
    reject([&] { second.save(stale); }, "stale save was accepted");
    check(first.project("old").value("serial") == 2, "optimistic version");
    const auto src = first.addPaper({{"title", "Fixture"}, {"doi", "10.0000/ABC"}});
    check(first.addPaper({{"doi", "10.0000/abc"}}) == src, "case insensitive DOI");
    stockChecks(first);
    check(first.plans().isEmpty(), "draft in plan registry");
    reject([&] { first.approve(old); }, "draft accepted");
    auto invalid = old;
    invalid["basis"] = Obj{{"hash", "invalid"}};
    reject([&] { first.checkRoutine(invalid); }, "unregistered parent");
    reject([&] { revisedProject(invalid, "fail", 2); }, "in-place change of scope");
}
void invalidationChecks() {
    auto p = freshProject();
    p["design"] = Obj{{"ok", true}};
    p["forecast"] = Obj{};
    p["prep"] = Obj{{"ok", true}};
    p["pre"] = Obj{{"summary", Obj{{"ok", true}}}};
    p["verify"] = p.value("pre");
    p["approval"] = Obj{{"hash", methodHash(p)}};
    p["runs"] = Arr{Obj{{"index", 0}}};
    p["summary"] = Obj{{"ok", true}};
    check(reached(p) == 7, "fixture approval");
    for (auto k : {"config", "design", "forecast", "prep", "pre", "verify", "sources", "photo", "sopNote",
                   "aiReview", "selection"}) {
        auto changed = p;
        changed[k] = "tampered";
        check(reached(changed) < 6, "modified inputs remained approved");
    }
    auto r = revisedProject(p, "new prep", 2);
    auto fields = p.value("config").toObject();
    p["photo"] = Obj{{"sample", fields.value("sample")}, {"profile", fields.value("profile")}};
    check(revisedProject(p, "retain photo", 0).contains("photo"), "lost matching photo");
    fields["sample"] = "different";
    p["draft"] = fields;
    check(!revisedProject(p, "switch sample", 0).contains("photo") && p.contains("photo"),
          "photo crossed sample boundary");
    check(r.value("version") == 2 && r.contains("forecast") && !r.contains("runs") &&
              !r.contains("approval") && reached(r) == 3,
          "revoking downstream evidence");
}
} // namespace
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir temp;
        check(temp.isValid(), "temp");
        setVersion(temp.path(), 0, true);
        versionChecks(temp.path());
        invalidationChecks();
        setVersion(temp.path(), 2);
        {
            Store reloaded(temp.path());
            check(reloaded.reference("Uprior")["use"] == "prior notes" &&
                      reloaded.reference("P33")["doi"] == "10.3390/foods15040706" &&
                      reloaded.addPaper({{"doi", "10.3390/FOODS15040706"}}) == "Uprior" &&
                      reloaded.papers("foods15040706").size() == 1,
                  "preserve user citation on catalog update");
            check(reloaded.stock(false).size() == 4, "inventory after reopen");
            check(reloaded.project("old").value("serial") == 2, "legacy data after reopen");
        }
        auto before = QSqlDatabase::connectionNames();
        setVersion(temp.path(), 999);
        reject([&] { Store future(temp.path()); }, "newer database accepted");
        check(before == QSqlDatabase::connectionNames(), "leaked failed connection");
        qInfo() << "Migration, isolation, rollback and version checks passed";
        return 0;
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 1;
    }
}
