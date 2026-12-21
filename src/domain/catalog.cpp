#include "domain/catalog.h"

#include <QSet>
#include <stdexcept>

namespace catalog {
namespace {
QList<Profile> read() {
    const auto data = parse(readResource("lab/catalog.json"));
    const auto analytes = data.value("analytes").toObject();
    QList<Profile> list;
    QSet<QString> seen;
    if (data.value("schema") != 1)
        throw std::runtime_error("不支持的模板库版本。");
    for (auto record : data.value("profiles").toArray()) {
        const auto r = record.toObject();
        Profile m;
        m.id = r.value("id").toString();
        m.name = r.value("name").toString();
        m.instruments = r.value("instruments").toString();
        m.scope = r.value("scope").toString();
        m.threshold = r.value("threshold").toDouble();
        m.guard = r.value("guard").toDouble();
        m.task = r.value("task").toString();
        for (auto v : r.value("channels").toArray()) {
            if (!analytes.contains(v.toString()))
                throw std::runtime_error("分析通道未知。");
            m.channels << v.toString();
        }
        for (auto v : r.value("inputs").toArray()) {
            auto key = v.toString();
            const auto a = analytes.value(key).toObject();
            auto limits = a.value("limits").toArray();
            if (limits.size() != 2 || limits.at(0).toDouble() >= limits.at(1).toDouble())
                throw std::runtime_error("模板浓度范围不合理。");
            m.inputs.append({key, asText(a.value("label")), asText(a.value("unit")),
                             limits.at(0).toDouble(), limits.at(1).toDouble()});
        }
        if (m.id.isEmpty() || seen.contains(m.id) || m.inputs.isEmpty() || m.channels.isEmpty())
            throw std::runtime_error("模板编号或输入无效。");
        const auto first = analytes.value(m.channels.first()).toObject();
        m.primary = first.value("label").toString();
        m.unit = first.value("unit").toString();
        seen.insert(m.id);
        list << m;
    }
    return list;
}
} // namespace
bool Profile::hasOptics() const {
    return channels.contains("fe") || channels.contains("cu");
}
bool Profile::hasTitration() const {
    return channels.contains("titration") || channels.contains("total") || channels.contains("acid") ||
           channels.contains("cu_tit");
}
const QList<Profile>& all() {
    static const auto list = read();
    return list;
}
int index(const QString& key) {
    int result = 0;
    for (const auto& m : all()) {
        if (m.id == key)
            return result;
        ++result;
    }
    return -1;
}
const Profile& get(const QString& key) {
    auto i = index(key);
    if (i < 0)
        throw std::runtime_error("找不到此仿真模板，请选择已支持的体系。");
    return all().at(i);
}
Profile resolve(const Obj& c) {
    if (c.value("profile") != "composed")
        return get(c.value("profile").toString());
    Profile m{};
    m.id = "composed";
    m.scope = c.value("matrix").toString();
    m.task = c.value("task").toString();
    QStringList names, methods;
    for (auto val : c.value("assays").toArray()) {
        const auto row = val.toObject();
        const auto name = row.value("name").toString();
        const auto key = "x" + QString::number(names.size() + 1);
        m.inputs.append({key, name, row.value("unit").toString(), 0.000001, 10000000});
        m.channels << row.value("kind").toString();
        names << name;
        methods << (row.value("kind") == "titration"              ? "电位滴定"
                    : row.value("components").toArray().isEmpty() ? "外标定量"
                                                                  : "分离与分项定量");
    }
    if (m.inputs.isEmpty())
        throw std::runtime_error("本项目缺少测定目标，请重新设计。");
    methods.removeDuplicates();
    m.name = names.join("、");
    m.instruments = methods.join(" + ");
    m.primary = names.first();
    m.unit = m.inputs.first().unit;
    return m;
}
QStringList names() {
    QStringList choices;
    for (const auto& item : all())
        choices << item.name;
    return choices;
}
QStringList keys() {
    QStringList choices;
    for (const auto& item : all())
        choices << item.id;
    return choices;
}
} // namespace catalog
