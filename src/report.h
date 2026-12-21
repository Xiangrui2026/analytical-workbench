#pragma once
#include "store.h"

#include <QFont>
namespace report {
Arr referencesFor(const Store& db, const Obj& p);
QString exportBundle(const Obj& p, const Arr& evidence, const QFont& font, QString directory);
bool sop(const Obj& p, const QString& file);
QStringList steps(const Obj& p);
} // namespace report
