#pragma once
#include "store.h"
namespace report {
QString exportBundle(const Store& db, const Obj& p, QString directory);
bool sop(const Obj& p, const QString& file);
QStringList steps(const Obj& p);
} // namespace report
