#pragma once
#include "domain/project.h"

#include <QDir>
#include <QFont>
namespace report {
void writeDocuments(const Obj& p, const Arr& evidence, const QDir& path, const QFont& font);
inline QStringList textList(Arr a) {
    QStringList l;
    for (auto v : a)
        l << asText(v);
    return l;
}
inline QStringList fieldList(const Obj& o, QStringList keys) {
    QStringList list;
    for (auto k : keys)
        list << asText(o[k]);
    return list;
}
inline QStringList refCodes(const Obj& p) {
    auto ids = textList(p.value("design").toObject()["refs"].toArray());
    const auto profile = p.value("config").toObject().value("profile");
    if (profile != "composed")
        ids << "S13";
    if ((profile == "copper" || profile == "copper_tit") &&
        (p.contains("designer") || p.contains("methodStudies")))
        ids << "S04" << "S07" << "S15";
    if (profile != "composed" && p.contains("methodStudies"))
        ids << "P14" << "P21" << "P22";
    if (p.contains("diagnosis") || !p.value("config").toObject()["actions"].toArray().isEmpty())
        ids << "P26" << "P29" << "P32";
    if (p.contains("benchmark"))
        ids << "S12" << "P30" << "P31";
    ids += textList(p.value("sources").toArray());
    ids.removeDuplicates();
    ids.sort();
    return ids;
}
} // namespace report
