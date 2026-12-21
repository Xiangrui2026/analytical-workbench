#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

// The record format is shared with the isolated simulation worker.
// All project lifecycle transitions are defined here or in routine.h.
using Obj = QJsonObject;
using Arr = QJsonArray;
QString stamp();
QString uid();
QString showNumber(QJsonValue x, int precision = 5);
QByteArray json(const Obj& obj);
QString hashOf(const Obj& obj);
Obj parse(const QByteArray& data);
QString asText(QJsonValue v);
void logEvent(Obj& project, const QString& text);
Obj freshProject();
bool reconcileDesign(Obj& project);
int reached(const Obj& record);
QString methodHash(const Obj& record);
QString planId(const Obj& record);
QString provenance(const Obj& record);
Obj fixedConditions(Obj config);

QByteArray readResource(QString name);
Obj revisedProject(const Obj& previous, const QString& reason, int preserve);
