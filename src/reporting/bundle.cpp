#include "reporting/bundle.h"

#include "report.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <stdexcept>

namespace report {
namespace {
void require(bool ok, QString what) {
    if (!ok)
        throw std::runtime_error(what.toStdString());
}
void put(QString path, const QByteArray& raw) {
    QSaveFile out(path);
    require(out.open(QIODevice::WriteOnly) && out.write(raw) == raw.size() && out.commit(),
            "无法保存 " + path);
}
QString csvLine(QStringList values) {
    for (auto& s : values) {
        s.replace('"', "\"\"");
        // Keep imported text inert in spreadsheet applications.
        if (QRegularExpression("^[=+@]").match(s.trimmed()).hasMatch() ||
            (s.trimmed().startsWith('-') &&
             !QRegularExpression("^-?[.0-9]+([eE][+-]?[0-9]+)?$").match(s).hasMatch()))
            s.prepend('\'');
        s = "\"" + s + "\"";
    }
    return values.join(",") + "\r\n";
}
QByteArray ris(const Arr& records) {
    QByteArray lines;
    for (const auto& item : records) {
        const auto r = item.toObject();
        auto field = [&](QString name, QString value) {
            if (!value.trimmed().isEmpty())
                lines += name.toLatin1() + "  - " + value.simplified().toUtf8() + "\r\n";
        };
        field("TY", r.value("doi").toString().isEmpty() ? "ELEC" : "GEN");
        field("ID", r.value("id").toString());
        field("TI", r.value("title").toString());
        field("PY", asText(r.value("year")) == "—" ? QString() : asText(r.value("year")));
        field("DO", r.value("doi").toString());
        field("UR", r.value("url").toString());
        field("N1", r.value("use").toString());
        lines += "ER  - \r\n\r\n";
    }
    return lines;
}
} // namespace
Arr referencesFor(const Store& db, const Obj& p) {
    Arr evidence;
    QSet<QString> seen;
    for (auto k : refCodes(p)) {
        auto r = db.reference(k);
        auto doi = r.value("doi").toString().toLower();
        if (r.isEmpty() || (!doi.isEmpty() && seen.contains(doi)))
            continue;
        seen.insert(doi);
        evidence.append(r);
    }
    return evidence;
}
QString exportBundle(const Obj& p, const Arr& evidence, const QFont& font, QString dir) {
    require(p.value("approval").toObject()["hash"].toString() == methodHash(p), "方案与审批不一致。");
    require(!p.value("runs").toArray().isEmpty(), "尚无批次数据。");
    const QString parent = QFileInfo(dir).absolutePath();
    require(QDir().mkpath(parent), "无法建立报告目录。");
    if (QFileInfo::exists(dir))
        dir += "-" + uid().left(8);
    QTemporaryDir staging(parent + "/.writing-XXXXXX");
    require(staging.isValid(), "无法建立临时归档目录。");
    QDir path(staging.path());
    Obj raw = p;
    raw.remove("file");
    raw.remove("entries");
    raw.remove("draft");
    raw.remove("designerWork");
    raw.remove("pilotEntries");
    raw["bibliography"] = evidence;
    raw["software"] = Obj{{"name", "ChemPilot"},
                          {"version", QCoreApplication::applicationVersion()},
                          {"qt", qVersion()},
                          {"export", "cp-record/3"}};
    put(path.filePath("references.ris"), ris(evidence));
    put(path.filePath("raw.json"), QJsonDocument(raw).toJson());
    QString obs =
        csvLine({"origin", "stage", "run", "id", "value", "unit", "assigned", "error_pct", "qc_ok"});
    QString quality = csvLine({"origin", "stage", "run", "branch", "test", "value", "rule", "pass"});
    QString curves = csvLine({"origin", "stage", "run", "branch", "type", "field_1", "field_2", "field_3",
                              "field_4", "field_5", "field_6", "field_7"});
    QString agg = csvLine({"origin", "metric", "mean", "unit", "n", "sd", "rsd_pct", "u_scenario",
                           "response", "band", "threshold", "batch_ok"});
    auto summary = p.value("summary").toObject();
    for (auto v : summary.value("stats").toArray()) {
        auto r = v.toObject();
        agg += csvLine(
            QStringList{provenance(p)} +
            fieldList(r, {"id", "mean", "unit", "n", "sd", "rsd", "u", "qual", "band", "decision"}) +
            QStringList{asText(summary.value("ok"))});
    }
    for (auto stage : {"forecast", "pre", "verify", "batch"}) {
        auto runs =
            QString(stage) == "batch" ? p.value("runs").toArray() : p[stage].toObject()["runs"].toArray();
        for (auto v : runs) {
            auto r = v.toObject();
            QStringList prefix{asText(r.value("origin")), stage,
                               QString::number(r.value("index").toInt() + 1)};
            for (auto e : r.value("observations").toArray())
                obs += csvLine(prefix +
                               fieldList(e.toObject(), {"id", "value", "unit", "assigned", "errorPct"}) +
                               QStringList{asText(r.value("ok"))});
            for (auto e : r.value("qc").toArray())
                quality += csvLine(prefix +
                                   fieldList(e.toObject(), {"branch", "name", "value", "criterion", "ok"}));
            auto data = r.value("raw").toObject();
            for (auto k : data.keys()) {
                auto part = data[k].toObject();
                auto series = [&](QString role, Arr samples) {
                    for (auto pt : samples) {
                        QStringList vals = prefix + QStringList{k, role} + textList(pt.toArray());
                        while (vals.size() < 12)
                            vals << "";
                        curves += csvLine(vals);
                    }
                };
                for (auto item : part["components"].toArray()) {
                    auto component = item.toObject();
                    auto label = component["name"].toString();
                    series(label + " / calibration", component["points"].toArray());
                    auto values = component["signals"].toObject();
                    for (const auto& role : values.keys())
                        if (!role.startsWith("s") || role == "sample" || role == "spike")
                            series(label + " / " + role, Arr{Arr{values[role]}});
                    series(label + " / value", Arr{Arr{component["value"], part["unit"]}});
                }
                for (auto name : {"scan", "points", "standards"})
                    series(name, part[name].toArray());
                for (auto role : {"sample", "ref", "spike", "end"}) {
                    if (part.value(role).isArray())
                        series(QString("uv_") + role, Arr{part.value(role)});
                }
                for (auto item : part.value("raw").toArray()) {
                    auto a = item.toObject();
                    series(a.value("role").toString(), a.value("trace").toArray());
                    series(
                        a.value("role").toString() + "_readings",
                        Arr{Arr{a.value("initial"), a.value("final"), a.value("blank"), a.value("net")}});
                }
            }
        }
    }
    for (auto stage : {"forecast", "pre", "verify", "batch"}) {
        const auto group = QString(stage) == "batch" ? summary : p[stage].toObject()["summary"].toObject();
        for (auto item : group.value("qc").toArray()) {
            QStringList prefix{QString(stage) == "forecast" ? "SIMULATED" : provenance(p), stage,
                               "aggregate"};
            quality += csvLine(prefix +
                               fieldList(item.toObject(), {"branch", "name", "value", "criterion", "ok"}));
        }
    }
    QByteArray bom = QByteArray::fromHex("efbbbf");
    put(path.filePath("observations.csv"), bom + obs.toUtf8());
    put(path.filePath("quality.csv"), bom + quality.toUtf8());
    put(path.filePath("curves.csv"), bom + curves.toUtf8());
    put(path.filePath("summary.csv"), bom + agg.toUtf8());
    writeDocuments(p, evidence, path, font);
    QByteArray manifest;
    for (auto name : {"raw.json", "references.ris", "ChemPilot.pdf", "SOP.pdf", "observations.csv",
                      "quality.csv", "curves.csv", "summary.csv"}) {
        QFile f(path.filePath(name));
        require(f.open(QIODevice::ReadOnly), "无法复核输出文件。");
        QCryptographicHash h(QCryptographicHash::Sha256);
        require(h.addData(&f), "文件校验失败。");
        manifest += h.result().toHex() + "  " + QByteArray(name) + "\n";
    }
    put(path.filePath("SHA256SUMS"), manifest);
    require(QDir().rename(staging.path(), dir), "无法提交报告目录。");
    staging.setAutoRemove(false);
    return QDir(dir).filePath("ChemPilot.pdf");
}
} // namespace report
