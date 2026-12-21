#include "storage/transaction.h"
#include "store.h"

#include <QDateTime>
#include <QMap>
#include <cmath>

using storage::fail;
using storage::Transaction;

QVector<Obj> Store::stock(bool demo) const {
    return rows("SELECT * FROM lots WHERE demo=? ORDER BY expiry,sku,lot", {int(demo)});
}
QVector<Obj> Store::movements(bool demo) const {
    return rows("SELECT m.stamp,l.name,l.lot,m.delta,l.unit,m.reason,m.ticket FROM movements m JOIN lots l "
                "ON l.id=m.lotId WHERE l.demo=? ORDER BY m.stamp DESC LIMIT 300",
                {int(demo)});
}
void Store::receive(const Obj& item) {
    QString id = uid();
    Transaction tx(db);
    const double qty = item.value("amount").toDouble();
    for (auto key : {"name", "sku", "lot", "unit"})
        if (item[key].toString().trimmed().isEmpty())
            fail("请填写名称、编码、批号和单位。");
    if (!(qty > 0) || !std::isfinite(qty) ||
        !QDate::fromString(item.value("expiry").toString(), Qt::ISODate).isValid())
        fail("请核对数量和有效期。");
    exec("INSERT INTO lots VALUES(?,?,?,?,?,?,?,?,?,?,?)",
         {id, int(item.value("demo").toBool()), item.value("sku").toString(), item.value("name").toString(),
          item.value("lot").toString(), qty, item.value("unit").toString(), item.value("expiry").toString(),
          item.value("location").toString(), item.value("strength").toString(),
          item.value("cas").toString()});
    exec("INSERT INTO movements VALUES(?,?,?,?,?,?)", {uid(), id, stamp(), qty, "登记入库", uid()});
    tx.commit();
}
void Store::adjust(QString id, double qty, QString why) {
    if (!std::isfinite(qty) || qty == 0 || why.trimmed().isEmpty())
        fail("请填写非零变动量和原因。");
    Transaction tx(db);
    if (exec("UPDATE lots SET amount=amount+? WHERE id=? AND amount+?>=0", {qty, id, qty})
            .numRowsAffected() != 1)
        fail("批次不存在或可用量不足。");
    exec("INSERT INTO movements VALUES(?,?,?,?,?,?)", {uid(), id, stamp(), qty, why, uid()});
    tx.commit();
}
QVector<Obj> Store::availableLots(const Obj& required, bool demo) const {
    // Match concentration and unit conservatively. No silent unit conversion.
    const auto spec = required.value("strength").toString().simplified().remove(' ');
    return rows("SELECT id,lot,amount,expiry,strength FROM lots WHERE demo=? AND sku=? AND unit=? "
                "AND amount>0 AND expiry>=? AND (?='' OR replace(strength,' ','')=?) ORDER BY expiry,lot",
                {int(demo), required.value("sku").toString(), required.value("unit").toString(),
                 QDate::currentDate().toString(Qt::ISODate), spec.isEmpty() ? QString("") : spec, spec});
}

Arr Store::requirements(const Obj& plan, bool demo) const {
    Arr result;
    QMap<QString, QString> strengths;
    for (const auto& value : plan.value("rows").toArray()) {
        const auto row = value.toObject();
        strengths.insert(row.value("sku").toString(),
                         asText(row.value("strength")) + " " + asText(row.value("unit")));
    }
    for (auto v : plan.value("required").toArray()) {
        Obj r = v.toObject();
        r["strength"] = strengths.value(r.value("sku").toString());
        double available = 0;
        for (const auto& lot : availableLots(r, demo))
            available += lot.value("amount").toDouble();
        r["available"] = available;
        r["ok"] = available >= r.value("qty").toDouble();
        result.append(r);
    }
    return result;
}
void Store::applyPreparation(Obj& p, Obj prep, const Obj& archive) {
    // Reserve exactly once, after all rows passed. Manual mode is a rehearsal
    // too. Real stock can only be changed by an explicit receipt/adjustment.
    if (p.contains("prep"))
        fail("当前版本已有配液记录。如需重做，请新建修订。");
    Obj copy = p;
    if (prep.value("ok").toBool()) {
        Transaction tx(db);
        checkRoutine(p);
        if (!archive.isEmpty())
            snapshot(archive, "自动设计前的原方案与历史记录");
        QString ticket = uid();
        Arr lots;
        for (auto v : requirements(p.value("design").toObject(), true)) {
            Obj r = v.toObject();
            double left = r.value("qty").toDouble();
            for (auto mix : prep.value("rows").toArray()) {
                auto m = mix.toObject();
                if (m.value("sku") == r.value("sku"))
                    left += m.value("actual").toDouble() - m.value("transfer").toDouble();
                if (r.value("sku") == "water")
                    left += m.value("volume").toDouble() - m.value("final").toDouble() -
                            m.value("actual").toDouble() + m.value("transfer").toDouble();
            }
            auto pool = availableLots(r, true);
            for (auto lot : pool) {
                if (left <= 1e-8)
                    break;
                double part = std::min(left, lot.value("amount").toDouble());
                QString key = lot.value("id").toString();
                if (exec("UPDATE lots SET amount=amount-? WHERE id=? AND demo=1 AND amount>=?",
                         {part, key, part})
                        .numRowsAffected() != 1)
                    fail("库存变动冲突，请刷新。");
                exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",
                     {uid(), key, stamp(), -part, "模拟整批备料 · " + p.value("id").toString().left(8),
                      ticket});
                lots.append(Obj{{"name", r.value("name")},
                                {"sku", r.value("sku")},
                                {"unit", r.value("unit")},
                                {"lot", lot.value("lot")},
                                {"amount", part},
                                {"expiry", lot.value("expiry")},
                                {"strength", lot.value("strength")}});
                left -= part;
            }
            if (left > 1e-8)
                fail(r.value("name").toString() + " 模拟库存不足，未扣减任何物料。");
        }
        prep["ticket"] = ticket;
        prep["lots"] = lots;
        prep["time"] = stamp();
        copy["prep"] = prep;
        copy["origin"] = provenance(copy);
        logEvent(copy, "整批备料并核对配液 · " + ticket.left(8));
        save(copy);
        tx.commit();
    } else {
        copy["prep"] = prep;
        logEvent(copy, "配液检查失败，未扣减库存");
        save(copy);
    }
    p = copy;
}
