#pragma once
#include "domain/project.h"

namespace catalog {
struct SampleField {
    QString key, name, unit;
    double minimum, maximum;
};
struct Profile {
    QString id, name, instruments, scope, task;
    QString primary, unit;
    QStringList channels;
    QList<SampleField> inputs;
    double threshold, guard;
    bool hasOptics() const;
    bool hasTitration() const;
};
const QList<Profile>& all();
const Profile& get(const QString& key);
Profile resolve(const Obj& config);
int index(const QString& key);
QStringList names();
QStringList keys();
} // namespace catalog
