#include "storage/transaction.h"
#include "store.h"

#include <QDateTime>
#include <QJsonDocument>
#include <cmath>

using storage::fail;
using storage::Transaction;

namespace {
const QJsonArray& builtInPapers() {
    static const auto papers = QJsonDocument::fromJson(readResource("data/papers.json")).array();
    return papers;
}
QVector<Obj> tsv(QString name) {
    auto lines = QString::fromUtf8(readResource(name)).remove('\r').split('\n', Qt::SkipEmptyParts);
    auto keys = lines.takeFirst().split('\t');
    QVector<Obj> data;
    for (const auto& line : lines) {
        auto cells = line.split('\t');
        Obj o;
        for (int i = 0; i < keys.size(); ++i)
            o[keys[i]] = cells.value(i);
        data << o;
    }
    return data;
}
} // namespace
void Store::seed() {
    for (const auto& m : tsv("data/methods.tsv")) {
        auto body = json(m);
        exec("INSERT OR REPLACE INTO methods VALUES(?,?,?)",
             {m.value("id").toString(), QString::fromUtf8(body), body});
    }
    auto refs = tsv("data/technical.tsv");
    for (auto p : builtInPapers())
        refs << p.toObject();
    for (const auto& r : refs) {
        // An earlier release may already have the new reference under a user's
        // ID. Preserve both that ID and its notes, and keep only one DOI row.
        const auto doi = r.value("doi").toString();
        if (!doi.isEmpty() &&
            exec("SELECT id FROM sources WHERE doi=? COLLATE NOCASE AND id<>?", {doi, r["id"].toString()})
                .next())
            continue;
        auto body = json(r);
        exec("INSERT INTO sources VALUES(?,?,?,?) ON CONFLICT(id) DO UPDATE SET "
             "terms=excluded.terms,doi=excluded.doi,body=excluded.body",
             {r.value("id").toString(), QString::fromUtf8(body), r.value("doi").toString(), body});
    }
    for (auto item : QJsonDocument::fromJson(readResource("data/stock.json")).array()) {
        auto row = item.toObject();
        QString code = row.value("sku").toString();
        auto q = exec("SELECT id FROM lots WHERE demo=1 AND sku=? AND lot='DEMO-01'", {code});
        if (q.next())
            continue;
        QString id = uid();
        exec("INSERT INTO lots VALUES(?,1,?,?,'DEMO-01',?,?,'2099-12-31','虚拟试剂柜',?,?)",
             {id, code, row.value("name").toString(), row.value("qty").toDouble(),
              row.value("unit").toString(), row.value("strength").toString(), row.value("cas").toString()});
        exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",
             {uid(), id, stamp(), row.value("qty").toDouble(), "模拟初始库存", uid()});
    }
}

QVector<Obj> Store::methods(QString term) const {
    return rows("SELECT body FROM methods WHERE terms LIKE ? ORDER BY id", {"%" + term.trimmed() + "%"});
}
void Store::addMethod(const Obj& m) {
    auto buf = json(m);
    exec("INSERT INTO methods VALUES(?,?,?)", {m.value("id").toString(), QString::fromUtf8(buf), buf});
}
QVector<Obj> Store::papers(QString term) const {
    return rows("SELECT body FROM sources WHERE terms LIKE ? ORDER BY id", {"%" + term.trimmed() + "%"});
}
Obj Store::reference(QString ref) const {
    auto q = exec("SELECT body FROM sources WHERE id=?", {ref});
    if (q.next())
        return parse(q.value(0).toByteArray());
    for (auto paper : builtInPapers()) {
        auto record = paper.toObject();
        if (record.value("id") == ref)
            return record;
    }
    return {};
}
QString Store::addPaper(Obj p) {
    auto doi = p.value("doi").toString().trimmed().toLower();
    if (!doi.isEmpty()) {
        auto q = exec("SELECT id FROM sources WHERE doi=? COLLATE NOCASE", {doi});
        if (q.next())
            return q.value(0).toString();
    }
    auto id = "U" + uid().left(8);
    p["id"] = id;
    p["doi"] = doi;
    p["saved"] = stamp();
    auto buf = json(p);
    exec("INSERT INTO sources VALUES(?,?,?,?)", {id, QString::fromUtf8(buf), doi, buf});
    return id;
}
