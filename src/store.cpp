#include "store.h"

#include "storage/transaction.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSqlRecord>

using storage::fail;
using storage::Transaction;

QSqlQuery Store::exec(const QString& statement, const QVariantList& args) const {
    QSqlQuery q(db);
    if (!q.prepare(statement))
        fail(q.lastError().text());
    for (auto v : args)
        q.addBindValue(v);
    if (!q.exec())
        fail(q.lastError().text());
    return q;
}
QVector<Obj> Store::rows(QString sql, const QVariantList& args) const {
    auto q = exec(sql, args);
    QVector<Obj> result;
    while (q.next()) {
        Obj row;
        for (int i = 0; i < q.record().count(); ++i) {
            auto k = q.record().fieldName(i);
            if (k == "body")
                row = parse(q.value(i).toByteArray());
            else
                row[k] = q.isNull(i) ? QJsonValue(QJsonValue::Null) : QJsonValue::fromVariant(q.value(i));
        }
        result << row;
    }
    return result;
}
Store::Store(const QString& folder)
    : path(folder), db(QSqlDatabase::addDatabase("QSQLITE", "cp-" + uid())) {
    try {
        if (!QDir().mkpath(path + "/reports"))
            fail("无法创建本地项目数据目录。");
        db.setDatabaseName(path + "/pilot.sqlite");
        if (!db.open())
            fail(db.lastError().text());
        exec("PRAGMA foreign_keys=ON");
        exec("PRAGMA busy_timeout=3000");
        exec("PRAGMA journal_mode=WAL");
        Transaction tx(db);
        migrate();
        seed();
        tx.commit();
    } catch (...) {
        close();
        throw;
    }
}
Store::~Store() {
    close();
}
void Store::close() {
    auto name = db.connectionName();
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}
QVector<Obj> Store::projects() const {
    return rows("SELECT id,title,updated,serial FROM projects ORDER BY updated DESC");
}
Obj Store::project(QString id) const {
    auto q = exec("SELECT body FROM projects WHERE id=?", {id});
    if (!q.next())
        fail("项目不存在。");
    return parse(q.value(0).toByteArray());
}
void Store::save(Obj& p) {
    Obj after = p;
    QString now = stamp();
    int n = p.value("serial").toInt();
    QString name = p.value("config").toObject()["name"].toString(), id = p.value("id").toString();
    after["serial"] = n + 1;
    after["time"] = now;
    if (!n)
        exec("INSERT INTO projects VALUES(?,?,?,1,?)", {id, name, now, json(after)});
    else if (exec("UPDATE projects SET title=?,updated=?,serial=?,body=? WHERE id=? AND serial=?",
                  {name, now, n + 1, json(after), id, n})
                 .numRowsAffected() != 1)
        fail("该项目已在另一窗口中更新，请重新载入。");
    p = after;
}
void Store::snapshot(const Obj& p, QString why) {
    exec("INSERT INTO history VALUES(?,?,?,?,?,?)",
         {uid(), p.value("id").toString(), p.value("version").toInt(), stamp(), why, json(p)});
}
void Store::archiveAndSave(const Obj& before, Obj& after, QString why) {
    Transaction tx(db);
    snapshot(before, why);
    auto copy = after;
    save(copy);
    tx.commit();
    after = copy;
}
QVector<Obj> Store::versions(QString id) const {
    return rows("SELECT id,version,stamp,note FROM history WHERE project=? ORDER BY stamp DESC", {id});
}
Obj Store::archived(QString id) const {
    auto q = exec("SELECT body FROM history WHERE id=?", {id});
    if (!q.next())
        fail("版本不存在。");
    return parse(q.value(0).toByteArray());
}

void Store::migrate() {
    constexpr int currentSchema = 2;
    auto query = exec("PRAGMA user_version");
    if (!query.next())
        fail("无法读取数据库版本。");
    const int version = query.value(0).toInt();
    query.finish();
    if (version > currentSchema)
        fail("数据库由更高版本的 ChemPilot 创建，请先更新程序。");
    if (version < 1) {
        exec("CREATE TABLE IF NOT EXISTS projects(id TEXT PRIMARY KEY,title TEXT,updated TEXT, serial "
             "INTEGER, body BLOB NOT NULL)");
        exec("CREATE TABLE IF NOT EXISTS history(id TEXT PRIMARY KEY,project TEXT,version INTEGER,stamp "
             "TEXT,note TEXT,body BLOB)");
        exec("CREATE TABLE IF NOT EXISTS methods(id TEXT PRIMARY KEY,terms TEXT,body BLOB)");
        exec("CREATE TABLE IF NOT EXISTS sources(id TEXT PRIMARY KEY,terms TEXT,doi TEXT,body BLOB)");
        exec("CREATE UNIQUE INDEX IF NOT EXISTS source_doi ON sources(doi COLLATE NOCASE) WHERE doi<>''");
        exec("CREATE TABLE IF NOT EXISTS lots(id TEXT PRIMARY KEY, demo INTEGER,sku TEXT,name TEXT,lot "
             "TEXT,amount REAL NOT NULL CHECK(amount>=0),unit TEXT,expiry TEXT,location TEXT,strength "
             "TEXT,cas TEXT,UNIQUE(demo,sku,lot))");
        exec("CREATE TABLE IF NOT EXISTS movements(id TEXT PRIMARY KEY,lotId TEXT REFERENCES "
             "lots(id),stamp TEXT,delta REAL,reason TEXT,ticket TEXT)");
        exec("CREATE INDEX IF NOT EXISTS movement_stamps ON movements(stamp)");
        exec("PRAGMA user_version=1");
    }
    if (version < 2) {
        exec("CREATE TABLE IF NOT EXISTS approved(id TEXT PRIMARY KEY,project TEXT NOT NULL REFERENCES "
             "projects(id),name TEXT,revision INTEGER,approved TEXT,body BLOB NOT NULL,retired TEXT,reason "
             "TEXT)");
        exec("CREATE TABLE IF NOT EXISTS routine(project TEXT PRIMARY KEY REFERENCES projects(id),plan "
             "TEXT REFERENCES approved(id),sample TEXT,seed INTEGER,created TEXT, UNIQUE(plan,seed))");
        exec("CREATE INDEX IF NOT EXISTS by_plan ON routine(plan,created)");
        exec("PRAGMA user_version=2");
    }
}
