#include "domain/project.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QUuid>
#include <cmath>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString& message) {
    throw std::runtime_error(message.toStdString());
}
} // namespace
QByteArray readResource(QString name) {
    QFile f(":/" + name);
    if (!f.open(QIODevice::ReadOnly))
        fail("缺少资源 " + name);
    return f.readAll();
}
QString stamp() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}
QString uid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QString showNumber(QJsonValue v, int precision) {
    if (!v.isDouble() || !std::isfinite(v.toDouble()))
        return "—";
    return QString::number(v.toDouble(), 'g', precision);
}
QByteArray json(const Obj& o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}
QString hashOf(const Obj& o) {
    return QCryptographicHash::hash(json(o), QCryptographicHash::Sha256).toHex();
}
Obj parse(const QByteArray& data) {
    auto d = QJsonDocument::fromJson(data);
    if (!d.isObject())
        fail("记录格式不正确。");
    return d.object();
}
QString asText(QJsonValue v) {
    if (v.isDouble())
        return showNumber(v, 8);
    if (v.isBool())
        return v.toBool() ? "是" : "否";
    return v.toString("—");
}
void logEvent(Obj& p, const QString& text) {
    auto e = p.value("events").toArray();
    e.append(Obj{{"at", stamp()},
                 {"text", text},
                 {"operator", p.value("config").toObject()["operator"]},
                 {"revision", p.value("version")}});
    p["events"] = e;
}
Obj freshProject() {
    Obj p{{"id", uid()},          {"time", stamp()},
          {"version", 1},         {"step", 0},
          {"serial", 0},          {"config", parse(readResource("lab/profile.json"))},
          {"origin", "SIMULATED"}};
    logEvent(p, "创建本地研究项目");
    return p;
}
int reached(const Obj& p) {
    if (!p.value("design").isObject())
        return 0;
    if (!p.value("design").toObject()["ok"].toBool())
        return 1;
    if (p.contains("basis")) {
        if (!p.value("prep").toObject()["ok"].toBool())
            return 3;
        if (p.value("approval").toObject()["hash"].toString() != methodHash(p))
            return 3;
        return p.contains("summary") ? 7 : 6;
    }
    if (!p.value("forecast").isObject())
        return 2;
    if (!p.value("prep").toObject()["ok"].toBool())
        return 3;
    if (!p.value("pre").toObject()["summary"].toObject()["ok"].toBool() ||
        !p.value("verify").toObject()["summary"].toObject()["ok"].toBool())
        return 4;
    if (p.value("approval").toObject()["hash"].toString() != methodHash(p))
        return 5;
    if (!p.value("summary").isObject())
        return 6;
    return 7;
}
QString methodHash(const Obj& p) {
    Obj frozen;
    for (auto k :
         {"id", "version", "config", "design", "forecast", "prep", "pre", "verify", "sources", "document",
          "photo", "sopNote", "aiReview", "basis", "methodNote", "selection", "designer", "methodStudies"})
        if (p.contains(k))
            frozen[k] = p[k];
    return hashOf(frozen);
}

QString planId(const Obj& p) {
    return p.contains("basis") ? p.value("basis").toObject()["hash"].toString()
                               : p.value("approval").toObject()["hash"].toString();
}
QString provenance(const Obj& p) {
    const auto c = p.value("config").toObject();
    bool recorded =
        c.value("prepMode") == "manual" ||
        (c.value("titMode") == "manual" && !p.value("design").toObject()["manual"].toArray().isEmpty());
    return recorded ? "MIXED_UNVERIFIED" : "SIMULATED";
}
Obj fixedConditions(Obj c) {
    if (c.value("profile") == "composed")
        for (int i = 1; i <= c.value("assays").toArray().size(); ++i)
            c.remove("x" + QString::number(i));
    for (auto key :
         {"sample", "name", "operator", "seed", "sampleMl", "n", "fe", "cu", "ca", "mg", "acid", "routine"})
        c.remove(key);
    return c;
}

Obj revisedProject(const Obj& p, const QString& why, int keep) {
    if (p.contains("basis"))
        fail("例行批次不可直接修订。");
    if (keep < 0 || keep > 2)
        fail("无效的修订起点。");
    Obj next = p;
    next.remove("designerWork");
    next.remove("pilotEntries");
    next.remove("designer");
    next.remove("methodStudies");
    next["config"] = p.value(p.contains("draft") ? "draft" : "config");
    next.remove("draft");
    next.remove("draftAt");
    const auto photo = next.value("photo").toObject();
    const auto config = next.value("config").toObject();
    if (!photo.isEmpty() &&
        (photo.value("sample") != config.value("sample") ||
         photo.value("profile").toString(p.value("config").toObject().value("profile").toString()) !=
             config.value("profile").toString())) {
        next.remove("photo");
        logEvent(next, "样品或方法改变，快检记录仅保留在原版本");
    }
    if (p.contains("design"))
        next["version"] = p.value("version").toInt() + 1;
    const QStringList keys = {"design",  "forecast", "prep",       "pre",     "verify",  "approval",
                              "runs",    "summary",  "diagnosis",  "file",    "batchId", "entries",
                              "stopped", "sopNote",  "approvedAt", "frozenAt"};
    for (int i = keep; i < keys.size(); i++)
        next.remove(keys[i]);
    next["step"] = std::min(keep, next.value("step").toInt());
    if (keep < 1)
        next.remove("aiReview");
    logEvent(next, why);
    if (keep < 1) {
        next.remove("selection");
        next.remove("comparison");
    }
    return next;
}
