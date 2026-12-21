#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStringList>
#include <QVariant>

using Obj = QJsonObject;
using Arr = QJsonArray;
QString stamp();
QString uid();
QString showNumber(QJsonValue x,int precision=5);
QByteArray json(const Obj& obj);
QString hashOf(const Obj& obj);
Obj parse(const QByteArray& data);
QString asText(QJsonValue v);
void logEvent(Obj& project,const QString& text);
Obj freshProject();
int reached(const Obj& record);
QString methodHash(const Obj& record);
QString planId(const Obj& record);
QString provenance(const Obj& record);
Obj fixedConditions(Obj config);

class Store {
public:
    explicit Store(const QString& folder);
    ~Store();
    Store(const Store&)=delete;
    Store& operator=(const Store&)=delete;
    QString path;
    QVector<Obj> projects() const;
    Obj project(QString id) const;
    void save(Obj& p);
    void snapshot(const Obj& p,QString why);
    QVector<Obj> versions(QString id) const;
    Obj archived(QString id) const;

    void approve(Obj& p);
    QVector<Obj> plans() const;
    Obj plan(QString key,bool requireActive=true) const;
    QVector<Obj> planBatches(QString key) const;
    void startRoutine(Obj& p);
    void checkRoutine(const Obj& p) const;
    void finish(Obj& p);
    void retire(QString key, QString reason);
    QVector<Obj> methods(QString terms={}) const;
    void addMethod(const Obj& row);
    QVector<Obj> papers(QString terms={}) const;
    Obj reference(QString ref) const;
    QString addPaper(Obj paper);
    QVector<Obj> stock(bool demo) const;
    QVector<Obj> movements(bool demo) const;
    void receive(const Obj& item);
    void adjust(QString id,double qty,QString why);
    Arr requirements(const Obj& plan,bool demo) const;
    void applyPreparation(Obj& p,Obj prep);
    void archiveAndSave(const Obj& before,Obj& after,QString why);
private:
    QSqlDatabase db;
    QSqlQuery exec(const QString& sql,const QVariantList& args={}) const;
    QVector<Obj> rows(QString sql,const QVariantList& args={}) const;
    void seed();
};
