#include "report.h"
#include "domain/routine.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QSaveFile>
#include <QRegularExpression>
#include <cmath>
#include <stdexcept>

namespace report {
namespace {
const QColor ink("#122f48"),sub("#486178"),green("#07756a"),light("#eaf3f5"),amber("#a04e21");
void require(bool ok,QString what){if(!ok)throw std::runtime_error(what.toStdString());}
void put(QString path,const QByteArray& raw){
    QSaveFile out(path);require(out.open(QIODevice::WriteOnly)&&out.write(raw)==raw.size()&&out.commit(),"无法保存 "+path);
}
QString num(QJsonValue x){return showNumber(x,7);}
QString csvLine(QStringList values){
    for(auto &s:values){
        s.replace('"',"\"\"");
        // Keep imported text inert in spreadsheet applications.
        if(QRegularExpression("^[=+@]").match(s.trimmed()).hasMatch()||
           (s.trimmed().startsWith('-')&&!QRegularExpression("^-?[.0-9]+([eE][+-]?[0-9]+)?$").match(s).hasMatch()))s.prepend('\'');
        s="\""+s+"\"";
    }
    return values.join(",")+"\r\n";
}
QStringList textList(Arr a){QStringList l;for(auto v:a)l<<asText(v);return l;}
QStringList fieldList(const Obj& o,QStringList keys){QStringList list;for(auto k:keys)list<<asText(o[k]);return list;}
QStringList refCodes(const Obj& p){
    auto ids=textList(p.value("design").toObject()["refs"].toArray());
    ids<< "S12"<<"S13"<<"P26"<<"P29"<<"P30"<<"P31"<<"P32";
    ids+=textList(p.value("sources").toArray());ids.removeDuplicates();ids.sort();return ids;
}
class Paper{
    QPdfWriter writer;
    QPainter painter;
    int page=0,x=80,y=0,w=0,h=0;
    QString shortId,origin;
    void font(int size,bool bold=false){
        auto f=qApp->font();f.setPixelSize(size);f.setWeight(bold?QFont::DemiBold:QFont::Normal);painter.setFont(f);
    }
    void line(int yPos){painter.setPen(QPen(QColor("#ccdde7"),1));painter.drawLine(x,yPos,x+w,yPos);}
public:
    Paper(QIODevice* target,const Obj& p,QString title):writer(target),shortId(p.value("id").toString().left(8)){
        origin=provenance(p)=="SIMULATED"?"模拟研究记录  /  SIMULATED":"含人工录入  /  MIXED · UNVERIFIED";
        writer.setPageSize(QPageSize(QPageSize::A4));writer.setResolution(144);
        writer.setPageMargins(QMarginsF(0,0,0,0));writer.setCreator("ChemPilot · Analytical Workbench");writer.setTitle(title);
        require(painter.begin(&writer),"无法开始 PDF 排版。");painter.setRenderHint(QPainter::Antialiasing);
        w=writer.width()-2*x;h=writer.height()-120;newPage();
    }
    void newPage(){
        if(page)require(writer.newPage(),"PDF 分页失败。");++page;
        painter.fillRect(QRect(0,0,writer.width(),10),green);
        painter.setPen(ink);font(29,true);painter.drawText(x,68,"ChemPilot");
        font(18);painter.setPen(sub);painter.drawText(x+180,67,"分析化学工作台    /    "+shortId);
        painter.setPen(green);font(17,true);painter.drawText(QRect(x,28,w,55),Qt::AlignVCenter|Qt::AlignRight,origin);
        line(92);line(h+30);font(17);painter.setPen(sub);
        painter.drawText(x,h+71,"研究草稿    ·    含模拟或人工录入数据，未经实样验证，不能作为检测证明");
        painter.drawText(QRect(x,h+39,w,50),Qt::AlignRight|Qt::AlignVCenter,QString("%1").arg(page,2,10,QChar('0')));
        y=124;
    }
    void space(int height){if(y+height>h)newPage();}
    void para(QString s,int size=21,QColor color=ink,bool strong=false,int gap=12){
        if(s.isEmpty())return;
        for(auto block:s.split('\n')){
            font(size,strong);
            QFontMetrics fm(painter.font());
            auto flags=Qt::TextWordWrap|Qt::TextWrapAnywhere|Qt::AlignLeft|Qt::AlignTop;
            // Break long free text into page-sized blocks without clipping.
            while(!block.isEmpty()){
                int chars=std::min(400,int(block.size()));
                while(chars<block.size()&&chars>1&&block.at(chars).isLowSurrogate())--chars;
                QString part=block.left(chars);
                int height=fm.boundingRect(QRect(0,0,w,100000),flags,part).height()+6;
                space(height);font(size,strong);painter.setPen(color);
                painter.drawText(QRect(x,y,w,height),flags,part);y+=height;block.remove(0,chars);
            }
        }
        y+=gap;
    }
    void heading(QString s){
        space(132);y+=12;paintBar();font(26,true);painter.setPen(ink);
        painter.drawText(QRect(x+18,y,w-18,39),Qt::AlignVCenter,s);y+=55;
    }
    void paintBar(){painter.fillRect(x,y+4,6,31,green);}
    void table(QStringList keys,QList<QStringList> rows,QList<int> widths){
        int total=0;for(auto t:widths)total+=t;
        auto heights=[&](const QStringList& list){
            font(18);QFontMetrics m(painter.font());int size=40;
            for(int i=0;i<keys.size();++i)size=std::max(size,m.boundingRect(QRect(0,0,w*widths[i]/total-16,9999),
                Qt::TextWrapAnywhere|Qt::AlignLeft,list.value(i)).height()+17);
            return size;
        };
        auto render=[&](const QStringList &items,int hh,bool head,int index){
            painter.fillRect(x,y,w,hh,head?ink:index%2?QColor("#f2f7fb"):QColor("#fbfcfd"));
            painter.setPen(head?Qt::white:ink);font(18,head);int pos=x;
            for(int j=0;j<items.size()&&j<widths.size();++j){
                int ww=w*widths.at(j)/total;
                painter.drawText(QRect(pos+8,y+2,ww-16,hh-4),Qt::TextWrapAnywhere|Qt::AlignLeft|Qt::AlignVCenter,items.at(j));pos+=ww;
            }
            y+=hh;
        };
        int th=heights(keys)+4;int k=0;
        for(auto line:rows){
            int hh=heights(line);
            if(k==0||y+hh>h){space(hh+th);render(keys,th,true,0);}
            render(line,hh,false,k++);
        }
        y+=16;
    }
    void chart(const QString& text,const Arr& pts,QString xaxis,QString yaxis){
        if(pts.size()<2)return;
        space(358);para(text,21,ink,true,6);QRectF axes(x+96,y+18,w-158,203);
        double low=1e100,high=-low,bottom=low,top=-low;
        for(auto p:pts){auto a=p.toArray();double xx=a.at(0).toDouble(),v=a.at(1).toDouble();
            low=std::min(low,xx);high=std::max(high,xx);top=std::max(top,v);bottom=std::min(bottom,v);}
        if(high<=low||top<=bottom)return;
        auto map=[&](double u,double v){return QPointF(axes.x()+(u-low)*axes.width()/(high-low),axes.bottom()-(v-bottom)*axes.height()/(top-bottom));};
        font(16);
        for(int i=0;i<5;++i){
            auto d=bottom+i*(top-bottom)/4;auto c=low+i*(high-low)/4;
            painter.setPen(QColor("#d9e7ed"));painter.drawLine(map(low,d),map(high,d));painter.setPen(sub);
            painter.drawText(QRectF(x-2,map(low,d).y()-13,90,30),Qt::AlignRight,QString::number(d,'g',4));
            painter.drawText(QRectF(map(c,bottom).x()-44,axes.bottom()+10,88,30),Qt::AlignHCenter,QString::number(c,'g',4));
        }
        QPainterPath series;bool first=true;
        for(auto p:pts){auto a=p.toArray();auto q=map(a.at(0).toDouble(),a.at(1).toDouble());if(first)series.moveTo(q);else series.lineTo(q);first=false;}
        painter.setPen(QPen(green,3));painter.drawPath(series);
        painter.setPen(sub);painter.drawText(QRectF(x,y+270,w,32),Qt::AlignCenter,yaxis+"    /    "+xaxis);
        y+=312;
    }
    void finish(){require(painter.end(),"PDF 文件生成失败。");}
};

void procedure(Paper& out,const Obj& p){
    auto c=p.value("config").toObject();
    out.heading("工作液与物料");
    out.para("按 C₁V₁ = C₂V₂ 独立稀释。体积均为 mL，各行标定值和母液同单位。模拟预案仅用于研究。",19,sub);
    QList<QStringList> mixes;
    for(auto v:p.value("prep").toObject()["rows"].toArray()){
        auto r=v.toObject();
        mixes<<fieldList(r,{"label","strength","transfer","actual","volume","target","use","unit"});
    }
    out.table({"工作液","母液","计划移取","实际移取","定容","目标","使用值","单位"},mixes,{19,10,12,13,11,9,14,12});
    out.para("备料编号    "+p.value("prep").toObject()["ticket"].toString(),18,sub);
    QStringList lots;
    for(auto a:p.value("prep").toObject()["lots"].toArray()){
        Obj r=a.toObject();lots<<asText(r.value("sku"))+" / "+asText(r.value("lot"))+" / "+num(r.value("amount"))+" "+asText(r.value("unit"));
    }
    out.para(lots.join("      "),18,sub);
    out.heading("分样与操作规程");
    int index=0;for(auto s:steps(p))out.para(QString("%1    ").arg(++index,2,10,QChar('0'))+s,20);
    out.heading("方法边界与复核");
    for(auto n:p.value("design").toObject()["notes"].toArray())out.para(n.toString(),19,sub);
    if(p.contains("sopNote"))out.para("人工意见   "+p.value("sopNote").toString(),19,sub);
    out.para("模拟通过不构成真实方法验证。固体配制、储存、废液相容性及真机控制均需按经审核的实验室操作规程另行核实。",19,amber);
    out.para("依据   "+refCodes(p).join("  "),17,sub);
}
QString title(const Obj& p){return p.value("config").toObject()["name"].toString();}
void describe(Paper& out,const Obj& p){
    auto c=p.value("config").toObject();
    out.para(title(p),33,ink,true);
    out.para("样品 "+asText(c.value("sample"))+"      版本 v"+asText(p.value("version"))+"      操作人 "+asText(c.value("operator"))+"      基质 "+asText(c.value("matrix")),20,sub);
    out.para("配液 "+QString(c.value("prepMode")=="manual"?"人工录入":"自动模拟")+"    滴定 "+(p.value("design").toObject()["manual"].toArray().isEmpty()?"不适用":c.value("titMode")=="manual"?"人工录入":"自动模拟")+
             "    误差档 "+asText(c.value("scenario"))+"    随机种子 "+asText(c.value("seed")),19,sub);
    out.para(p.contains("basis")?"本批执行 SHA-256    "+methodHash(p):"最终方案 SHA-256    "+methodHash(p),17,sub);
    if(p.contains("basis"))out.para("复用方案 SHA-256    "+planId(p),17,sub);
    if(p.contains("approval"))out.para("模拟授权    "+asText(p.value("approval").toObject()["at"])+"    "+
           asText(p.value("approval").toObject()["operator"]),18,sub);
    else out.para("未批准的 SOP 草案",20,amber,true);
}
void summaryTable(Paper& out,const Obj& summary){
    QList<QStringList> records;
    for(auto v:summary.value("stats").toArray()){
        auto r=v.toObject();
        records<<QStringList{asText(r.value("name")),num(r.value("mean")),asText(r.value("unit")),num(r.value("sd")),num(r.value("rsd")),
            num(r.value("u")),asText(r.value("qual")),asText(r.value("band")),asText(r.value("decision"))};
    }
    out.table({"目标","均值","单位","SD","RSD %","u*","定性","分档","阈值"},records,{13,12,10,11,11,11,10,12,10});
}
void results(Paper& out,const Obj& p){
    auto s=p.value("summary").toObject(), c=p.value("config").toObject();auto runs=p.value("runs").toArray();
    bool ok=s.value("ok").toBool()&&runs.size()==c.value("n").toInt();
    out.para("批次    "+p.value("batchId").toString()+"    /    "+asText(p.value("frozenAt")),18,sub);
    out.heading(ok?"01    模拟测定汇总":"01    质控异常，冻结全部结论");
    out.para(QString("计划 %1 次，保存 %2 次。").arg(c.value("n").toInt()).arg(runs.size())+
        (ok?"判据通过仅指本模拟任务。":"以下为异常审计数据，不予放行。"),20,ok?green:amber,true);
    if(!ok)out.para(textList(s.value("failures").toArray()).join("   /   ")+"   "+p.value("diagnosis").toObject()["label"].toString(),18,amber);
    summaryTable(out,s);
    out.para("定性仅指特定假设下的分析响应，未验证检测限或特异性。分档区间与目标行同单位。首行高侧起点 "+
             num(c.value("threshold"))+"，复核半宽至少 "+num(c.value("guard"))+"，并与两倍 u* 取较大值。",18,sub);
    out.para("SD 用 n − 1 作分母。u* = √[SD²/n + (均值 × 共用相对分量)²]，理想、高精度、压力档取 0、0.1%、0.5%。仅展示共用分量与重复性，单次不估计 SD。",18,sub);
    if(s.value("covariance").isDouble())out.para("镁用成对摩尔差量计算，保留总量与钙的相关性。样本协方差 "+
        num(s.value("covariance"))+" (mmol/L)²。",18,sub);
    out.heading("02    逐次读数");
    QStringList keys={"重复","质控"};QList<int> sizes={10,13};
    auto columns=runs.first().toObject()["observations"].toArray();
    for(auto v:columns){auto r=v.toObject();keys<<asText(r.value("name"))+" "+asText(r.value("unit"));sizes<<17;}
    QList<QStringList> values;
    for(auto v:runs){
        auto run=v.toObject();QStringList row{QString::number(run.value("index").toInt()+1),run.value("ok").toBool()?"通过":"复核"};
        for(auto o:run.value("observations").toArray())row<<num(o.toObject()["value"]);values<<row;
    }
    out.table(keys,values,sizes);
    if(p.contains("photo")){
        Obj photo=p.value("photo").toObject();out.para("图像快检 · "+asText(photo.value("source"))+"    "+asText(photo.value("result"))+
                    "。单独记录，未并入模拟均值。",18,sub);
    }
    if(p.contains("basis")){
        auto b=p.value("basis").toObject(), d=p.value("design").toObject();
        out.heading("03    已批准方法与本批核查");
        out.para(asText(b.value("name"))+"    v"+asText(b.value("version"))+"    "+asText(b.value("approvedBy"))+
                 "    "+asText(b.value("approvedAt")),18,sub);
        out.para("原方案保留方法开发与独立验证记录，本批单独配液、校准与质控。与同样重复数的完整开发流程相比，省去 3 组预实验和 3 组验证，预计少用 "+num(d.value("avoidedSampleMl"))+" mL 原样。",19,sub);
        for(auto item:d.value("constraints").toArray()){
            auto r=item.toObject();out.para(asText(r.value("name"))+"    "+asText(r.value("detail")),18,sub);
        }
    }else{
    out.heading("03    预实验与验证");
    summaryTable(out,p.value("pre").toObject()["summary"].toObject());
    QList<QStringList> validation;
    for(auto v:p.value("verify").toObject()["runs"].toArray()){
        auto r=v.toObject();for(auto o:r.value("observations").toArray()){
            auto item=o.toObject();validation<<QStringList{QString::number(r.value("index").toInt()+1),asText(item.value("name")),
               num(item.value("assigned")),num(item.value("value")),asText(item.value("unit")),num(item.value("errorPct"))};
        }
    }
    out.table({"水平","目标","指派值","反算值","单位","偏差 %"},validation,{8,20,17,17,20,18});
    }
    out.heading("04    首次测定的仪器记录");
    auto raw=runs.first().toObject()["raw"].toObject();
    for(auto k:raw.keys()){
        auto r=raw[k].toObject();
        if(r.contains("scan")){
            out.chart(k.toUpper()+"    λ = "+num(r.value("wave"))+" nm      R² = "+num(r.value("r2"))+"      k = "+num(r.value("slope"))+"      b = "+num(r.value("intercept")),r.value("scan").toArray(),"波长 nm","吸光度");
            out.para("标准残差    "+textList(r.value("residuals").toArray()).join("   "),17,sub);
        }else{
            auto reading=r.value("raw").toArray().at(0).toObject();
            out.chart(k.toUpper()+"     "+asText(reading.value("origin")),reading.value("trace").toArray(),"体积 mL",k=="acid"?"pH":"pM");
            out.para(k+"   初读 "+num(reading.value("initial"))+" mL    终读 "+num(reading.value("final"))+" mL    空白 "+num(reading.value("blank"))+" mL    净耗 "+num(reading.value("net"))+" mL",18,sub);
        }
        out.para("独立核查 "+num(r.value("refPct"))+" %    加标回收 "+num(r.value("recPct"))+" %",18,sub);
    }
    out.para("完整读数、设备轨迹和质控检查分别保存在 observations.csv、curves.csv、quality.csv 和 raw.json。",18,sub);
}
}
QStringList steps(const Obj& p){
    auto c=p.value("config").toObject();
    auto list=routine::procedure(p);
    list.prepend("登记样品 "+asText(c.value("sample"))+"，核对基质与处理前提。"+asText(c.value("matrix")));
    if(!p.value("design").toObject()["manual"].toArray().isEmpty())
        list.append("滴定策略 "+asText(c.value("controller"))+"，最大步长 "+num(c.value("step"))+" mL，等待 "+num(c.value("mixSec"))+" s。每个循环上限 20 mL。");
    return list;
}
bool sop(const Obj& p,const QString& file){
    QSaveFile dev(file);if(!dev.open(QIODevice::WriteOnly))return false;
    {Paper out(&dev,p,"ChemPilot 实验操作规程");out.para("操作规程   /   SOP",19,green,true);describe(out,p);procedure(out,p);out.finish();}
    return dev.commit();
}
QString exportBundle(const Store& db,const Obj& p,QString dir){
    require(p.value("approval").toObject()["hash"].toString()==methodHash(p),"方案与审批不一致。");
    require(!p.value("runs").toArray().isEmpty(),"尚无批次数据。");
    QDir path(dir);require(path.mkpath("."),"无法建立报告目录。");
    Obj raw=p;raw.remove("file");raw.remove("entries");raw.remove("draft");
    Arr evidence;for(auto k:refCodes(p)){auto r=db.reference(k);if(!r.isEmpty())evidence.append(r);}
    raw["bibliography"]=evidence;
    put(path.filePath("raw.json"),QJsonDocument(raw).toJson());
    QString obs=csvLine({"origin","stage","run","id","value","unit","assigned","error_pct","qc_ok"});
    QString quality=csvLine({"origin","stage","run","branch","test","value","rule","pass"});
    QString curves=csvLine({"origin","stage","run","branch","type","field_1","field_2","field_3","field_4","field_5","field_6","field_7"});
    QString agg=csvLine({"origin","metric","mean","unit","n","sd","rsd_pct","u_scenario","response","band","threshold","batch_ok"});
    auto summary=p.value("summary").toObject();
    for(auto v:summary.value("stats").toArray()){
        auto r=v.toObject();agg+=csvLine(QStringList{provenance(p)}+fieldList(r,{"id","mean","unit","n","sd","rsd","u","qual","band","decision"})+QStringList{asText(summary.value("ok"))});
    }
    for(auto stage:{"forecast","pre","verify","batch"}){
        auto runs=QString(stage)=="batch"?p.value("runs").toArray():p[stage].toObject()["runs"].toArray();
        for(auto v:runs){
            auto r=v.toObject();QStringList prefix{asText(r.value("origin")),stage,QString::number(r.value("index").toInt()+1)};
            for(auto e:r.value("observations").toArray())obs+=csvLine(prefix+fieldList(e.toObject(),{"id","value","unit","assigned","errorPct"})+QStringList{asText(r.value("ok"))});
            for(auto e:r.value("qc").toArray())quality+=csvLine(prefix+fieldList(e.toObject(),{"branch","name","value","criterion","ok"}));
            auto data=r.value("raw").toObject();
            for(auto k:data.keys()){
                auto part=data[k].toObject();
                auto series=[&](QString role,Arr samples){
                    for(auto pt:samples){
                        QStringList vals=prefix+QStringList{k,role}+textList(pt.toArray());
                        while(vals.size()<12)vals<<"";curves+=csvLine(vals);
                    }
                };
                for(auto name:{"scan","points","standards"})series(name,part[name].toArray());
                for(auto item:part.value("raw").toArray()){
                    auto a=item.toObject();series(a.value("role").toString(),a.value("trace").toArray());
                    series(a.value("role").toString()+"_readings",Arr{Arr{a.value("initial"),a.value("final"),a.value("blank"),a.value("net")}});
                }
            }
        }
    }
    QByteArray bom=QByteArray::fromHex("efbbbf");
    put(path.filePath("observations.csv"),bom+obs.toUtf8());put(path.filePath("quality.csv"),bom+quality.toUtf8());
    put(path.filePath("curves.csv"),bom+curves.toUtf8());put(path.filePath("summary.csv"),bom+agg.toUtf8());
    require(sop(p,path.filePath("SOP.pdf")),"操作规程写入失败。");
    auto file=path.filePath("ChemPilot.pdf");QSaveFile dev(file);require(dev.open(QIODevice::WriteOnly),"PDF 文件被占用或无法写入。");
    {
        Paper out(&dev,p,"ChemPilot · "+title(p));describe(out,p);results(out,p);out.newPage();procedure(out,p);
        out.heading("研究依据与引用回查");
        out.para("以下来源用于方案原理、软件设计或比较框架。模拟噪声、响应峰形、判据及故障机制为情景假设，不代表这些文献报告的实验性能。",19,sub);
        for(auto v:evidence){
            auto r=v.toObject();out.space(110);
            out.para("["+asText(r.value("id"))+"]   "+asText(r.value("title")),18,ink,true,2);
            auto doi=r.value("doi").toString();out.para((doi.isEmpty()?r.value("url").toString():"DOI  "+doi)+"    "+r.value("level").toString(),16,sub,12);
        }
        out.finish();
    }
    require(dev.commit(),"PDF 写入失败。");
    QByteArray manifest;
    for(auto name:{"raw.json","ChemPilot.pdf","SOP.pdf","observations.csv","quality.csv","curves.csv","summary.csv"}){
        QFile f(path.filePath(name));require(f.open(QIODevice::ReadOnly),"无法复核输出文件。");
        QCryptographicHash h(QCryptographicHash::Sha256);require(h.addData(&f),"文件校验失败。");
        manifest+=h.result().toHex()+"  "+QByteArray(name)+"\n";
    }
    put(path.filePath("SHA256SUMS"),manifest);
    return file;
}
}
