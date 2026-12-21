#pragma once

#include "domain/project.h"

namespace routine {
// Only lot-specific quantities are allowed to change. Decisions, channels,
// matrix and instrument settings stay bound to the approved snapshot.
Obj configure(const Obj& source, const Obj& sample);
Obj create(const Obj& source, const Obj& config, const Obj& check);
Obj authorize(const Obj& current);
Obj derive(const Obj& source);
QStringList violations(const Obj& check);
Obj executionDesign(const Obj& source, const Obj& config);
Arr batchProcedure(const Obj& frozen, const QString& sequence);
QStringList procedure(const Obj& record);
} // namespace routine
