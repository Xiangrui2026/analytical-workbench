#pragma once
#include "domain/project.h"

#include <QDir>
namespace report {
void writeDocuments(const Obj& p, const Arr& evidence, const QDir& path);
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
    ids << "S13";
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
