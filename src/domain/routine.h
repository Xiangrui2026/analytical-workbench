#pragma once

#include "store.h"

namespace routine {
// Only lot-specific quantities are allowed to change. Decisions, channels,
// matrix and instrument settings stay bound to the approved snapshot.
struct SampleField {
    QString key;
    QString name;
    QString unit;
    double minimum;
    double maximum;
};
QList<SampleField> fields(const QString& profile);
Obj configure(const Obj& source, const Obj& sample);
Obj create(const Obj& source, const Obj& config, const Obj& check);
Obj authorize(const Obj& current);
Obj derive(const Obj& source);
QStringList violations(const Obj& check);
QStringList procedure(const Obj& record);
}
