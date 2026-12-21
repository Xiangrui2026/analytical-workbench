#include "domain/routine.h"
#include "storage/transaction.h"
#include "store.h"

#include <QDateTime>
#include <QJsonDocument>
#include <cmath>

using storage::fail;
using storage::Transaction;

void Store::approve(Obj& p) {
    if (p.contains("draft") || p.contains("basis") || reached(p) != 5)
        fail("请先完成预实验和独立验证。");
    Obj copy = p;
    auto key = methodHash(p);
    auto c = p.value("config").toObject();
    auto now = stamp();
    copy["origin"] = provenance(p);
    copy["approval"] =
        Obj{{"at", now}, {"hash", key}, {"operator", c.value("operator")}, {"origin", provenance(p)}};
    logEvent(copy, "批准模拟测定方案并保存至方案库 " + key.left(12));
    Transaction tx(db);
    save(copy);
    exec("INSERT INTO approved(id,project,name,revision,approved,body) VALUES(?,?,?,?,?,?)",
         {key, p.value("id").toString(), c.value("name").toString(), p.value("version").toInt(), now,
          json(copy)});
    tx.commit();
    p = copy;
}
QVector<Obj> Store::plans() const {
    return rows(
        "SELECT a.id,a.project,a.name,a.revision,a.approved,a.retired,a.reason,count(r.project) uses "
        "FROM approved a LEFT JOIN routine r ON r.plan=a.id GROUP BY a.id ORDER BY a.retired IS NOT "
        "NULL,a.approved DESC");
}
Obj Store::plan(QString key, bool requireActive) const {
    auto q = exec("SELECT body,retired,reason FROM approved WHERE id=?", {key});
    if (!q.next())
        fail("未找到已批准的方案，请先完成一次设计和验证。");
    if (requireActive && !q.value(1).isNull())
        fail("该方案已停用，请复查或另建修订。" + q.value(2).toString());
    auto result = parse(q.value(0).toByteArray());
    if (result.contains("basis") || result.contains("draft") ||
        !result.value("design").toObject()["ok"].toBool() || reached(result) != 6 ||
        methodHash(result) != key || planId(result) != key)
        fail("方案快照与批准记录不符，已停止复用。");
    return result;
}
QVector<Obj> Store::planBatches(QString key) const {
    return rows("SELECT r.project,r.created,r.sample,p.updated,p.title FROM routine r JOIN projects p ON "
                "p.id=r.project "
                "WHERE r.plan=? ORDER BY r.created DESC",
                {key});
}
void Store::checkRoutine(const Obj& p) const {
    if (!p.contains("basis"))
        return;
    const auto source = plan(planId(p));
    const auto original = source.value("config").toObject(), c = p.value("config").toObject();
    const auto frozen = routine::executionDesign(source, c), current = p.value("design").toObject();
    if (!c.value("routine").toBool() || !current.value("ok").toBool() ||
        c.value("seed") == original.value("seed") || frozen.value("version") != "cp-protocol/3" ||
        frozen.value("version") != current.value("version") || p.contains("draft") || p.contains("pre") ||
        p.contains("verify"))
        fail("复用条件和批准方案不一致，请基于原方案建立新设计。");
    for (auto key : {"routes", "notes", "refs", "manual", "edges", "impact", "manualVariant", "strategy",
                     "method", "executionOptions", "autoVariant", "samplePath", "textAudit"})
        if (current.value(key) != frozen.value(key))
            fail("方法步骤或来源发生变化，禁止直接复用。");
    if (current.value("sequenceIndex") != frozen.value("sequenceIndex") ||
        current.value("sop") != routine::batchProcedure(frozen, current.value("sequence").toString()) ||
        p.value("sources") != source.value("sources") || p.value("sopNote") != source.value("sopNote"))
        fail("操作规程或研究依据已改变。");
    if (p.value("basis").toObject()["scopeHash"].toString() !=
        hashOf(Obj{{"config", c}, {"design", current}}))
        fail("例行样品或备料条件已改变，请重新建立该批次。");
}
void Store::startRoutine(Obj& p) {
    Transaction tx(db);
    checkRoutine(p);
    if (!p.contains("basis") || p.contains("approval") || p.contains("runs") || p.contains("prep") ||
        p.value("serial").toInt() != 0)
        fail("请新建独立的例行批次。");
    auto copy = p;
    save(copy);
    const auto c = p.value("config").toObject();
    exec("INSERT INTO routine VALUES(?,?,?,?,?)",
         {p.value("id").toString(), planId(p), c.value("sample").toString(), c.value("seed").toInt(),
          stamp()});
    tx.commit();
    p = copy;
}
void Store::retire(QString key, QString reason) {
    if (reason.trimmed().isEmpty())
        fail("请填写停用原因。");
    exec("UPDATE approved SET retired=?,reason=? WHERE id=? AND retired IS NULL", {stamp(), reason, key});
}
void Store::finish(Obj& p) {
    Transaction tx(db);
    auto copy = p;
    if (!copy.value("summary").toObject()["ok"].toBool()) {
        retire(planId(copy),
               "批次 " + copy.value("batchId").toString().left(8) + " 失控，请建立新修订并验证。");
        logEvent(copy, "质控异常，冻结本批并停用对应方案");
    }
    save(copy);
    tx.commit();
    p = copy;
}
