#include "domain/routine.h"
#include <QRandomGenerator>
#include <stdexcept>

namespace routine {
namespace {
void require(bool valid, const QString& message) {
    if (!valid) throw std::runtime_error(message.toStdString());
}
int newSeed(int original) {
    auto seed = original;
    while(seed == original) seed=QRandomGenerator::global()->bounded(1,2000000001);
    return seed;
}
}

QList<SampleField> fields(const QString& profile) {
    QList<SampleField> values;
    if(profile=="panel"||profile=="iron"||profile=="metals")
        values.append({"fe","Fe(III)","mg/L",0,2000});
    if(profile=="panel"||profile=="copper"||profile=="metals")
        values.append({"cu","可显色铜","mg/L",0,200});
    if(profile=="panel"||profile=="hardness"){
        values.append({"ca","钙","mg/L",0,400});
        values.append({"mg","镁","mg/L",0,200});
    }
    if(profile=="acid")values.append({"acid","强酸当量","mmol/L",.01,400});
    require(!values.isEmpty(),"仿真模型不可用。");
    return values;
}

Obj configure(const Obj& source,const Obj& sample) {
    require(!source.contains("basis") && reached(source)>=6 && planId(source)==methodHash(source),
            "请先批准原方案。");
    auto c=source.value("config").toObject();
    for(auto key:{"sample","operator","sampleMl","n"}) c[key]=sample.value(key);
    for(const auto& field:fields(c.value("profile").toString())) c[field.key]=sample.value(field.key);
    const QString name=c.value("sample").toString().trimmed();
    require(!name.isEmpty() && !c.value("operator").toString().trimmed().isEmpty(),"请填写样品号和操作人。");
    c["name"]=source.value("config").toObject()["name"].toString()+" · "+name;
    c["seed"]=newSeed(c.value("seed").toInt());
    c["routine"]=true;
    return c;
}

QStringList violations(const Obj& check) {
    QStringList result;
    for(auto v:check.value("constraints").toArray()){
        auto r=v.toObject();
        if(!r.value("ok").toBool())result<<asText(r.value("name"))+"    "+asText(r.value("detail"));
    }
    if(!check.value("ok").toBool()&&result.isEmpty())result<<"未取得适用性核查结果。";
    return result;
}

Obj create(const Obj& source,const Obj& c,const Obj& check){
    const auto failures=violations(check);
    require(failures.isEmpty(),failures.join("\n"));
    require(fixedConditions(c)==fixedConditions(source.value("config").toObject()),"复用方法的锁定参数发生变化。");
    auto design=source.value("design").toObject();
    for(auto key:{"constraints","required","volume","rows","avoided","avoidedSampleMl","sequence"})
        design[key]=check.value(key);
    // Never carry old raw runs, approvals, calibrations, documents, sample photos,
    // LLM prompts, or instrument data into a new analytical batch.
    Obj next{{"id",uid()},{"serial",0},{"time",stamp()},{"version",1},{"step",3},
             {"config",c},{"design",design}};
    for(auto key:{"sources","sopNote","methodNote"})if(source.contains(key))next[key]=source.value(key);
    next["origin"]=provenance(next);
    const auto approved=source.value("approval").toObject();
    next["basis"]=Obj{{"hash",planId(source)},{"project",source.value("id")},
                      {"version",source.value("version")},{"name",source.value("config").toObject()["name"]},
                      {"approvedAt",approved.value("at")},{"approvedBy",approved.value("operator")},
                      {"origin",approved.value("origin")},{"scopeConfirmedAt",stamp()},
                      {"scopeHash",hashOf(Obj{{"config",c},{"design",design}})}};
    logEvent(next,"确认同一基质及适用范围，沿用已批准方案 "+planId(source).left(12));
    return next;
}

Obj authorize(const Obj& current) {
    require(current.contains("basis") && current.value("prep").toObject()["ok"].toBool() &&
            !current.value("prep").toObject()["ticket"].toString().isEmpty(),"本批尚未完成配液和标定核查。");
    if(current.contains("approval")){
        require(current.value("approval").toObject()["hash"].toString()==methodHash(current),"批次与原记录不符。");
        return current;
    }
    auto next=current;
    next["approval"]=Obj{{"hash",methodHash(current)},{"at",stamp()},
        {"operator",current.value("config").toObject()["operator"]},{"origin",provenance(current)},
        {"type","routine"},{"plan",planId(current)}};
    logEvent(next,"依据原批准版本和本批核查绑定执行参数");
    return next;
}

Obj derive(const Obj& source) {
    Obj copy=freshProject();auto c=source.value("config").toObject();
    c.remove("routine");c["seed"]=newSeed(c.value("seed").toInt());
    c["name"]=c.value("name").toString()+" · 修订";c["sample"]="S-"+copy.value("id").toString().left(6).toUpper();
    copy["config"]=c;copy.remove("events");copy["derivedFrom"]=planId(source);
    for(auto k:{"sources","methodNote"})if(source.contains(k))copy[k]=source.value(k);
    logEvent(copy,"复制方法条件，重新开展设计与验证 · "+planId(source).left(12));
    return copy;
}

QStringList procedure(const Obj& record) {
    const auto d=record.value("design").toObject();
    QStringList steps;
    for(auto entry:d.value("sop").toArray()){
        auto instruction=entry.toString();
        if(record.contains("basis")&&instruction.startsWith("试验顺序　"))
            instruction=d.value("sequence").toString();
        steps<<instruction;
    }
    return steps;
}
}
