#include "store.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlRecord>
#include <QUuid>
#include <cmath>
#include <stdexcept>

namespace {
[[noreturn]] void fail(const QString& message){throw std::runtime_error(message.toStdString());}
QByteArray readResource(QString name){
    QFile f(":/"+name);
    if(!f.open(QIODevice::ReadOnly))fail("缺少资源 "+name);
    return f.readAll();
}
QVector<Obj> tsv(QString name){
    auto lines=QString::fromUtf8(readResource(name)).remove('\r').split('\n',Qt::SkipEmptyParts);
    auto keys=lines.takeFirst().split('\t');
    QVector<Obj> data;
    for(const auto& line:lines){
        auto cells=line.split('\t');Obj o;
        for(int i=0;i<keys.size();++i)o[keys[i]]=cells.value(i);
        data<<o;
    }
    return data;
}
struct Transaction {
    QSqlDatabase& db;
    bool closed=false;
    explicit Transaction(QSqlDatabase& d):db(d){if(!db.transaction())fail(db.lastError().text());}
    ~Transaction(){if(!closed)db.rollback();}
    void commit(){if(!db.commit())fail(db.lastError().text());closed=true;}
};
}

QString stamp(){return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);}
QString uid(){return QUuid::createUuid().toString(QUuid::WithoutBraces);}
QString showNumber(QJsonValue v,int precision){
    if(!v.isDouble()||!std::isfinite(v.toDouble()))return "—";
    return QString::number(v.toDouble(),'g',precision);
}
QByteArray json(const Obj& o){return QJsonDocument(o).toJson(QJsonDocument::Compact);}
QString hashOf(const Obj& o){return QCryptographicHash::hash(json(o),QCryptographicHash::Sha256).toHex();}
Obj parse(const QByteArray& data){
    auto d=QJsonDocument::fromJson(data);if(!d.isObject())fail("记录格式不正确。");return d.object();
}
QString asText(QJsonValue v){
    if(v.isDouble())return showNumber(v,8);
    if(v.isBool())return v.toBool()?"是":"否";
    return v.toString("—");
}
void logEvent(Obj& p,const QString& text){
    auto e=p.value("events").toArray();
    e.append(Obj{{"at",stamp()},{"text",text},{"operator",p.value("config").toObject()["operator"]},
                 {"revision",p.value("version")}});
    p["events"]=e;
}
Obj freshProject(){
    Obj p{{"id",uid()},{"time",stamp()},{"version",1},{"step",0},{"serial",0},
          {"config",parse(readResource("lab/profile.json"))},{"origin","SIMULATED"}};
    logEvent(p,"创建本地研究项目");return p;
}
int reached(const Obj& p){
    if(!p.value("design").isObject())return 0;
    if(!p.value("design").toObject()["ok"].toBool())return 1;
    if(p.contains("basis")){
        if(!p.value("prep").toObject()["ok"].toBool())return 3;
        if(p.value("approval").toObject()["hash"].toString()!=methodHash(p))return 3;
        return p.contains("summary")?7:6;
    }
    if(!p.value("forecast").isObject())return 2;
    if(!p.value("prep").toObject()["ok"].toBool())return 3;
    if(!p.value("pre").toObject()["summary"].toObject()["ok"].toBool()||
       !p.value("verify").toObject()["summary"].toObject()["ok"].toBool())return 4;
    if(p.value("approval").toObject()["hash"].toString()!=methodHash(p))return 5;
    if(!p.value("summary").isObject())return 6;
    return 7;
}
QString methodHash(const Obj& p){
    Obj frozen;
    for(auto k:{"id","version","config","design","forecast","prep","pre","verify","sources","document","photo","sopNote","aiReview","basis","methodNote","selection"})
        if(p.contains(k))frozen[k]=p[k];
    return hashOf(frozen);
}

QString planId(const Obj& p){
    return p.contains("basis")?p.value("basis").toObject()["hash"].toString():p.value("approval").toObject()["hash"].toString();
}
QString provenance(const Obj& p){
    const auto c=p.value("config").toObject();
    bool recorded=c.value("prepMode")=="manual" ||
        (c.value("titMode")=="manual"&&!p.value("design").toObject()["manual"].toArray().isEmpty());
    return recorded?"MIXED_UNVERIFIED":"SIMULATED";
}
Obj fixedConditions(Obj c){
    for(auto key:{"sample","name","operator","seed","sampleMl","n","fe","cu","ca","mg","acid","routine"})c.remove(key);
    return c;
}

QSqlQuery Store::exec(const QString& statement,const QVariantList& args) const{
    QSqlQuery q(db);
    if(!q.prepare(statement))fail(q.lastError().text());
    for(auto v:args)q.addBindValue(v);
    if(!q.exec())fail(q.lastError().text());
    return q;
}
QVector<Obj> Store::rows(QString sql,const QVariantList& args) const{
    auto q=exec(sql,args);QVector<Obj> result;
    while(q.next()){
        Obj row;
        for(int i=0;i<q.record().count();++i){
            auto k=q.record().fieldName(i);
            if(k=="body")row=parse(q.value(i).toByteArray());
            else row[k]=q.isNull(i)?QJsonValue(QJsonValue::Null):QJsonValue::fromVariant(q.value(i));
        }
        result<<row;
    }
    return result;
}
Store::Store(const QString& folder):path(folder),db(QSqlDatabase::addDatabase("QSQLITE","cp-"+uid())){
    if(!QDir().mkpath(path+"/reports"))fail("无法创建本地项目数据目录。");
    db.setDatabaseName(path+"/pilot.sqlite");
    if(!db.open())fail(db.lastError().text());
    exec("PRAGMA foreign_keys=ON");exec("PRAGMA busy_timeout=3000");
    exec("PRAGMA journal_mode=WAL");
    Transaction tx(db);
    exec("CREATE TABLE IF NOT EXISTS projects(id TEXT PRIMARY KEY,title TEXT,updated TEXT, serial INTEGER, body BLOB NOT NULL)");
    exec("CREATE TABLE IF NOT EXISTS history(id TEXT PRIMARY KEY,project TEXT,version INTEGER,stamp TEXT,note TEXT,body BLOB)");
    exec("CREATE TABLE IF NOT EXISTS approved(id TEXT PRIMARY KEY,project TEXT NOT NULL REFERENCES projects(id),name TEXT,revision INTEGER,approved TEXT,body BLOB NOT NULL,retired TEXT,reason TEXT)");
    exec("CREATE TABLE IF NOT EXISTS routine(project TEXT PRIMARY KEY REFERENCES projects(id),plan TEXT REFERENCES approved(id),sample TEXT,seed INTEGER,created TEXT, UNIQUE(plan,seed))");
    exec("CREATE INDEX IF NOT EXISTS by_plan ON routine(plan,created)");
    exec("CREATE TABLE IF NOT EXISTS methods(id TEXT PRIMARY KEY,terms TEXT,body BLOB)");
    exec("CREATE TABLE IF NOT EXISTS sources(id TEXT PRIMARY KEY,terms TEXT,doi TEXT,body BLOB)");
    exec("CREATE UNIQUE INDEX IF NOT EXISTS source_doi ON sources(doi COLLATE NOCASE) WHERE doi<>''");
    exec("CREATE TABLE IF NOT EXISTS lots(id TEXT PRIMARY KEY, demo INTEGER,sku TEXT,name TEXT,lot TEXT,amount REAL NOT NULL CHECK(amount>=0),unit TEXT,expiry TEXT,location TEXT,strength TEXT,cas TEXT,UNIQUE(demo,sku,lot))");
    exec("CREATE TABLE IF NOT EXISTS movements(id TEXT PRIMARY KEY,lotId TEXT REFERENCES lots(id),stamp TEXT,delta REAL,reason TEXT,ticket TEXT)");
    exec("CREATE INDEX IF NOT EXISTS movement_stamps ON movements(stamp)");
    seed();tx.commit();
}
Store::~Store(){
    auto name=db.connectionName();db.close();db=QSqlDatabase();QSqlDatabase::removeDatabase(name);
}
void Store::seed(){
    for(const auto& m:tsv("data/methods.tsv")){
        auto body=json(m);exec("INSERT OR REPLACE INTO methods VALUES(?,?,?)",{m.value("id").toString(),QString::fromUtf8(body),body});
    }
    auto refs=tsv("data/technical.tsv");
    for(auto p:QJsonDocument::fromJson(readResource("data/papers.json")).array())refs<<p.toObject();
    for(const auto& r:refs){
        auto body=json(r);exec("INSERT OR REPLACE INTO sources VALUES(?,?,?,?)",{r.value("id").toString(),QString::fromUtf8(body),r.value("doi").toString(),body});
    }
    for(auto item:QJsonDocument::fromJson(readResource("data/stock.json")).array()){
        auto row=item.toObject();QString code=row.value("sku").toString();
        auto q=exec("SELECT id FROM lots WHERE demo=1 AND sku=? AND lot='DEMO-01'",{code});
        if(q.next())continue;
        QString id=uid();
        exec("INSERT INTO lots VALUES(?,1,?,?,'DEMO-01',?,?,'2099-12-31','虚拟试剂柜',?,?)",
             {id,code,row.value("name").toString(),row.value("qty").toDouble(),row.value("unit").toString(),row.value("strength").toString(),row.value("cas").toString()});
        exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",{uid(),id,stamp(),row.value("qty").toDouble(),"模拟初始库存",uid()});
    }
}

QVector<Obj> Store::projects() const{return rows("SELECT id,title,updated,serial FROM projects ORDER BY updated DESC");}
Obj Store::project(QString id) const{
    auto q=exec("SELECT body FROM projects WHERE id=?",{id});if(!q.next())fail("项目不存在。");
    return parse(q.value(0).toByteArray());
}
void Store::save(Obj& p){
    Obj after=p;QString now=stamp();int n=p.value("serial").toInt();
    QString name=p.value("config").toObject()["name"].toString(),id=p.value("id").toString();
    after["serial"]=n+1;after["time"]=now;
    if(!n)exec("INSERT INTO projects VALUES(?,?,?,1,?)",{id,name,now,json(after)});
    else if(exec("UPDATE projects SET title=?,updated=?,serial=?,body=? WHERE id=? AND serial=?",
                 {name,now,n+1,json(after),id,n}).numRowsAffected()!=1)
        fail("该项目已在另一窗口中更新，请重新载入。");
    p=after;
}
void Store::snapshot(const Obj& p,QString why){
    exec("INSERT INTO history VALUES(?,?,?,?,?,?)",{uid(),p.value("id").toString(),p.value("version").toInt(),stamp(),why,json(p)});
}
void Store::archiveAndSave(const Obj& before,Obj& after,QString why){
    Transaction tx(db);snapshot(before,why);auto copy=after;save(copy);tx.commit();after=copy;
}
QVector<Obj> Store::versions(QString id) const{
    return rows("SELECT id,version,stamp,note FROM history WHERE project=? ORDER BY stamp DESC",{id});
}
Obj Store::archived(QString id) const{
    auto q=exec("SELECT body FROM history WHERE id=?",{id});if(!q.next())fail("版本不存在。");
    return parse(q.value(0).toByteArray());
}
void Store::approve(Obj& p){
    if(p.contains("draft")||p.contains("basis")||reached(p)!=5)fail("请先完成预实验和独立验证。");
    Obj copy=p;auto key=methodHash(p);auto c=p.value("config").toObject();
    auto now=stamp();
    copy["origin"]=provenance(p);
    copy["approval"]=Obj{{"at",now},{"hash",key},{"operator",c.value("operator")},{"origin",provenance(p)}};
    logEvent(copy,"批准模拟测定方案并保存至方案库 "+key.left(12));
    Transaction tx(db);save(copy);
    exec("INSERT INTO approved(id,project,name,revision,approved,body) VALUES(?,?,?,?,?,?)",
         {key,p.value("id").toString(),c.value("name").toString(),p.value("version").toInt(),now,json(copy)});
    tx.commit();p=copy;
}
QVector<Obj> Store::plans() const{
    return rows("SELECT a.id,a.project,a.name,a.revision,a.approved,a.retired,a.reason,count(r.project) uses "
                "FROM approved a LEFT JOIN routine r ON r.plan=a.id GROUP BY a.id ORDER BY a.retired IS NOT NULL,a.approved DESC");
}
Obj Store::plan(QString key,bool requireActive) const{
    auto q=exec("SELECT body,retired,reason FROM approved WHERE id=?",{key});
    if(!q.next())fail("未找到已批准的方案，请先完成一次设计和验证。");
    if(requireActive&&!q.value(1).isNull())fail("该方案已停用，请复查或另建修订。"+q.value(2).toString());
    auto result=parse(q.value(0).toByteArray());
    if(result.contains("basis")||result.contains("draft")||!result.value("design").toObject()["ok"].toBool()||
        reached(result)!=6||methodHash(result)!=key||planId(result)!=key)
        fail("方案快照与批准记录不符，已停止复用。");
    return result;
}
QVector<Obj> Store::planBatches(QString key) const{
    return rows("SELECT r.project,r.created,r.sample,p.updated,p.title FROM routine r JOIN projects p ON p.id=r.project "
                "WHERE r.plan=? ORDER BY r.created DESC",{key});
}
void Store::checkRoutine(const Obj& p) const{
    if(!p.contains("basis"))return;
    const auto source=plan(planId(p));
    const auto original=source.value("config").toObject(), c=p.value("config").toObject();
    const auto frozen=source.value("design").toObject(), current=p.value("design").toObject();
    if(!c.value("routine").toBool()||fixedConditions(original)!=fixedConditions(c)||!current.value("ok").toBool()||
        c.value("seed")==original.value("seed")||frozen.value("version")!="cp-protocol/3"||
        frozen.value("version")!=current.value("version")||p.contains("draft")||p.contains("pre")||p.contains("verify"))
        fail("复用条件和批准方案不一致，请基于原方案建立新设计。");
    for(auto key:{"routes","notes","refs","manual","edges","impact"})
        if(current.value(key)!=frozen.value(key))fail("方法步骤或来源发生变化，禁止直接复用。");
    if(current.value("sop")!=frozen.value("sop")||p.value("sources")!=source.value("sources")||
       p.value("sopNote")!=source.value("sopNote"))fail("操作规程或研究依据已改变。");
    if(p.value("basis").toObject()["scopeHash"].toString()!=hashOf(Obj{{"config",c},{"design",current}}))
        fail("例行样品或备料条件已改变，请重新建立该批次。");
}
void Store::startRoutine(Obj& p){
    Transaction tx(db);checkRoutine(p);
    if(!p.contains("basis")||p.contains("approval")||p.contains("runs")||p.contains("prep")||p.value("serial").toInt()!=0)
        fail("请新建独立的例行批次。");
    auto copy=p;save(copy);const auto c=p.value("config").toObject();
    exec("INSERT INTO routine VALUES(?,?,?,?,?)",{p.value("id").toString(),planId(p),
          c.value("sample").toString(),c.value("seed").toInt(),stamp()});
    tx.commit();p=copy;
}
void Store::retire(QString key,QString reason){
    if(reason.trimmed().isEmpty())fail("请填写停用原因。");
    exec("UPDATE approved SET retired=?,reason=? WHERE id=? AND retired IS NULL",{stamp(),reason,key});
}
void Store::finish(Obj& p){
    Transaction tx(db);auto copy=p;
    if(!copy.value("summary").toObject()["ok"].toBool()){
        retire(planId(copy),"批次 "+copy.value("batchId").toString().left(8)+" 失控，请建立新修订并验证。");
        logEvent(copy,"质控异常，冻结本批并停用对应方案");
    }
    save(copy);tx.commit();p=copy;
}
QVector<Obj> Store::methods(QString term) const{
    return rows("SELECT body FROM methods WHERE terms LIKE ? ORDER BY id",{"%"+term.trimmed()+"%"});
}
void Store::addMethod(const Obj& m){
    auto buf=json(m);exec("INSERT INTO methods VALUES(?,?,?)",{m.value("id").toString(),QString::fromUtf8(buf),buf});
}
QVector<Obj> Store::papers(QString term) const{
    return rows("SELECT body FROM sources WHERE terms LIKE ? ORDER BY id",{"%"+term.trimmed()+"%"});
}
Obj Store::reference(QString ref) const{
    auto q=exec("SELECT body FROM sources WHERE id=?",{ref});return q.next()?parse(q.value(0).toByteArray()):Obj{};
}
QString Store::addPaper(Obj p){
    auto doi=p.value("doi").toString().trimmed().toLower();
    if(!doi.isEmpty()){
        auto q=exec("SELECT id FROM sources WHERE doi=? COLLATE NOCASE",{doi});if(q.next())return q.value(0).toString();
    }
    auto id="U"+uid().left(8);
    p["id"]=id;p["doi"]=doi;p["saved"]=stamp();auto buf=json(p);
    exec("INSERT INTO sources VALUES(?,?,?,?)",{id,QString::fromUtf8(buf),doi,buf});return id;
}

QVector<Obj> Store::stock(bool demo) const{
    return rows("SELECT * FROM lots WHERE demo=? ORDER BY expiry,sku,lot",{int(demo)});
}
QVector<Obj> Store::movements(bool demo) const{
    return rows("SELECT m.stamp,l.name,l.lot,m.delta,l.unit,m.reason,m.ticket FROM movements m JOIN lots l ON l.id=m.lotId WHERE l.demo=? ORDER BY m.stamp DESC LIMIT 300",{int(demo)});
}
void Store::receive(const Obj& item){
    QString id=uid();Transaction tx(db);const double qty=item.value("amount").toDouble();
    for(auto key:{"name","sku","lot","unit"})if(item[key].toString().trimmed().isEmpty())fail("请填写名称、编码、批号和单位。");
    if(!(qty>0)||!std::isfinite(qty)||!QDate::fromString(item.value("expiry").toString(),Qt::ISODate).isValid())fail("请核对数量和有效期。");
    exec("INSERT INTO lots VALUES(?,?,?,?,?,?,?,?,?,?,?)",
         {id,int(item.value("demo").toBool()),item.value("sku").toString(),item.value("name").toString(),item.value("lot").toString(),qty,
          item.value("unit").toString(),item.value("expiry").toString(),item.value("location").toString(),item.value("strength").toString(),item.value("cas").toString()});
    exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",{uid(),id,stamp(),qty,"登记入库",uid()});tx.commit();
}
void Store::adjust(QString id,double qty,QString why){
    if(!std::isfinite(qty)||qty==0||why.trimmed().isEmpty())fail("请填写非零变动量和原因。");
    Transaction tx(db);
    if(exec("UPDATE lots SET amount=amount+? WHERE id=? AND amount+?>=0",{qty,id,qty}).numRowsAffected()!=1)
        fail("批次不存在或可用量不足。");
    exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",{uid(),id,stamp(),qty,why,uid()});tx.commit();
}
Arr Store::requirements(const Obj& plan,bool demo) const{
    Arr result;
    for(auto v:plan.value("required").toArray()){
        Obj r=v.toObject();
        auto q=exec("SELECT COALESCE(SUM(amount),0) FROM lots WHERE sku=? AND demo=? AND unit=? AND expiry>=?",
                    {r.value("sku").toString(),int(demo),r.value("unit").toString(),QDate::currentDate().toString(Qt::ISODate)});
        q.next();double available=q.value(0).toDouble();r["available"]=available;
        r["ok"]=available>=r.value("qty").toDouble();result.append(r);
    }
    return result;
}
void Store::applyPreparation(Obj& p,Obj prep){
    // Reserve exactly once, after all rows passed. Manual mode is a rehearsal
    // too. Real stock can only be changed by an explicit receipt/adjustment.
    if(p.contains("prep"))fail("当前版本已有配液记录。如需重做，请新建修订。");
    Obj copy=p;
    if(prep.value("ok").toBool()){
        Transaction tx(db);checkRoutine(p);QString ticket=uid();Arr lots;
        for(auto v:requirements(p.value("design").toObject(),true)){
            Obj r=v.toObject();double left=r.value("qty").toDouble();
            for(auto mix:prep.value("rows").toArray()){
                auto m=mix.toObject();
                if(m.value("sku")==r.value("sku"))left+=m.value("actual").toDouble()-m.value("transfer").toDouble();
                if(r.value("sku")=="water")left+=m.value("volume").toDouble()-m.value("final").toDouble()
                                             -m.value("actual").toDouble()+m.value("transfer").toDouble();
            }
            auto pool=rows("SELECT id,lot,amount,expiry FROM lots WHERE demo=1 AND sku=? AND unit=? AND amount>0 AND expiry>=? ORDER BY expiry,lot",
                           {r.value("sku").toString(),r.value("unit").toString(),QDate::currentDate().toString(Qt::ISODate)});
            for(auto lot:pool){
                if(left<=1e-8)break;
                double part=std::min(left,lot.value("amount").toDouble());QString key=lot.value("id").toString();
                if(exec("UPDATE lots SET amount=amount-? WHERE id=? AND demo=1 AND amount>=?",{part,key,part}).numRowsAffected()!=1)
                    fail("库存变动冲突，请刷新。");
                exec("INSERT INTO movements VALUES(?,?,?,?,?,?)",{uid(),key,stamp(),-part,"模拟整批备料 · "+p.value("id").toString().left(8),ticket});
                lots.append(Obj{{"name",r.value("name")},{"sku",r.value("sku")},{"unit",r.value("unit")},{"lot",lot.value("lot")},
                                {"amount",part},{"expiry",lot.value("expiry")}});
                left-=part;
            }
            if(left>1e-8)fail(r.value("name").toString()+" 模拟库存不足，未扣减任何物料。");
        }
        prep["ticket"]=ticket;prep["lots"]=lots;prep["time"]=stamp();
        copy["prep"]=prep;copy["origin"]=provenance(copy);
        logEvent(copy,"整批备料并核对配液 · "+ticket.left(8));save(copy);
        tx.commit();
    }else{
        copy["prep"]=prep;logEvent(copy,"配液检查失败，未扣减库存");save(copy);
    }
    p=copy;
}
