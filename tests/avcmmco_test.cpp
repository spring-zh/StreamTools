#include "bitstreamparser.h"
#include "bitreader.h"
#include <QFile>
#include <QTemporaryDir>
#include <QDebug>

using namespace bitscope;
namespace {
void check(bool ok,const char *message){if(!ok)qFatal("AVC MMCO: %s",message);}
struct Bits {
    QByteArray data;int count=0;
    void put(quint32 v,int n){for(int i=n-1;i>=0;--i){if(count%8==0)data.append(char(0));data[count/8]=char(quint8(data.at(count/8))|(((v>>i)&1)<<(7-count%8)));++count;}}
    void ue(quint32 v){quint32 code=v+1;int n=0;for(auto x=code;x;x>>=1)++n;put(0,n-1);put(code,n);}
    void se(int v){ue(v>0?2*v-1:-2*v);}
    QByteArray nal(int header){
        put(1,1);while(count%8)put(0,1);
        QByteArray out("\0\0\0\1",4);out.append(char(header));int zeros=0;
        for(char c:data){if(zeros>=2&&quint8(c)<=3){out.append(char(3));zeros=0;}out.append(c);zeros=c==0?zeros+1:0;}return out;
    }
};
struct Config {int pocType=0;bool zeroDelta=false,field=false,weighted=false,colour=false;};
QByteArray sps(Config c){
    Bits b;b.put(c.colour?244:100,8);b.put(0,8);b.put(31,8);b.ue(0);
    b.ue(c.colour?3:1);if(c.colour)b.put(1,1);b.ue(0);b.ue(0);b.put(0,1);b.put(0,1);
    b.ue(0);b.ue(c.pocType);if(c.pocType==0)b.ue(0);
    if(c.pocType==1){b.put(c.zeroDelta,1);b.se(0);b.se(0);b.ue(0);}
    b.ue(4);b.put(0,1);b.ue(3);b.ue(3);b.put(!c.field,1);if(c.field)b.put(0,1);
    b.put(1,1);b.put(0,1);b.put(0,1);return b.nal(0x67);
}
QByteArray pps(Config c){
    Bits b;b.ue(0);b.ue(0);b.put(1,1);b.put(1,1);b.ue(0);b.ue(0);b.ue(0);
    b.put(c.weighted,1);b.put(c.weighted?1:0,2);b.se(0);b.se(0);b.se(0);
    b.put(1,1);b.put(0,1);b.put(1,1);return b.nal(0x68);
}
QByteArray slice(Config c,int kind=0,int ref=3,bool idr=false,int mode=1,int first=0){
    Bits b;b.ue(first);b.ue(kind);b.ue(0);if(c.colour)b.put(2,2);b.put(1,4);
    if(c.field){b.put(1,1);b.put(1,1);}if(idr)b.ue(0);
    if(c.pocType==0){b.put(2,4);if(!c.field)b.se(-1);}
    if(c.pocType==1&&!c.zeroDelta){b.se(-2);if(!c.field)b.se(3);}
    b.ue(0); // redundant_pic_cnt
    if(kind==1)b.put(1,1);
    const int lists=kind==1?2:(kind==0||kind==3?1:0);
    if(lists){b.put(1,1);b.ue(1);if(lists==2)b.ue(0);}
    for(int l=0;l<lists;++l){b.put(1,1);b.ue(0);b.ue(2);b.ue(2);b.ue(1);b.ue(3);}
    if(c.weighted&&lists){
        b.ue(1);if(!c.colour)b.ue(2);
        for(int l=0;l<lists;++l)for(int i=0;i<(l?1:2);++i){b.put(1,1);b.se(-2);b.se(4);if(!c.colour){b.put(1,1);for(int j=0;j<2;++j){b.se(3);b.se(-1);}}}
    }
    if(ref){
        if(idr){b.put(1,1);b.put(mode!=0,1);}
        else{
            b.put(mode!=0,1);
            if(mode==1){
                b.ue(1);b.ue(2);
                b.ue(2);b.ue(7);
                b.ue(3);b.ue(4);b.ue(1);
                b.ue(4);b.ue(0);
                b.ue(5);
                b.ue(6);b.ue(2);
                b.ue(0);
            }else if(mode==2)b.ue(7); // invalid opcode
            else if(mode==3){b.ue(3);b.put(0,32);} // truncated operand
            else if(mode==4){for(int i=0;i<64;++i)b.ue(5);} // missing terminator
            else if(mode==5)b.ue(0); // explicit empty adaptive list
        }
    }
    return b.nal((ref<<5)|(idr?5:1));
}
StreamPtr parse(QByteArray bytes){
    QTemporaryDir dir;QFile f(dir.filePath("mmco.h264"));check(f.open(QIODevice::WriteOnly),"create fixture");
    check(f.write(bytes)==bytes.size(),"write fixture");f.close();auto stream=BitstreamParser::parseFile(f.fileName());
    check(stream->error.isEmpty(),qPrintable(stream->error));return stream;
}
const SliceInfo &last(const StreamPtr &s){return s->nals.last().slice;}
QString value(const SliceInfo &s,const QString &name){for(const auto &f:s.referenceMarkingFields)if(f.name==name)return f.value;return {};}
}

StreamPtr testAvcMmco(){
    Config c;auto stream=parse(sps(c)+pps(c)+slice(c));const auto &s=last(stream);
    check(s.referenceMarkingParsed&&s.mmco5&&s.avcOrderHeaderValid,"full adaptive marking and quality snapshot");
    check(s.referenceMarkingFields.size()==14,"all operations and operands retained");
    const QStringList names{"difference_of_pic_nums_minus1[0]","long_term_pic_num[1]","difference_of_pic_nums_minus1[2]","long_term_frame_idx[2]","max_long_term_frame_idx_plus1[3]","long_term_frame_idx[5]","memory_management_control_operation[6]"};
    const QStringList values{"2","7","4","1","0","2","0"};
    for(int i=0;i<names.size();++i)check(value(s,names[i])==values[i],qPrintable(names[i]));
    check(s.fields.size()>s.referenceMarkingFields.size(),"syntax tree also retains marking fields");
    for(int kind:{0,1,2,3,4})for(int poc:{0,1,2}){
        Config cfg;cfg.pocType=poc;cfg.weighted=true;
        auto data=parse(sps(cfg)+pps(cfg)+slice(cfg,kind));
        check(last(data).referenceMarkingParsed&&last(data).mmco5,"skip weighted prediction / reordering / POC before MMCO");
        check(last(data).avcOrderHeaderValid==(poc==0),"do not claim type 1/2 quality mapping support");
    }
    for(int variant=0;variant<3;++variant){
        Config cfg;cfg.field=variant==0;cfg.colour=variant==1;cfg.weighted=true;
        if(variant==2){cfg.pocType=1;cfg.zeroDelta=true;}
        auto data=parse(sps(cfg)+pps(cfg)+slice(cfg,1));
        check(last(data).referenceMarkingParsed&&last(data).mmco5&&!last(data).avcOrderHeaderValid,"fields, separate colour planes, zero POC delta");
    }
    for(int mode:{0,1}){
        auto idr=parse(sps(c)+pps(c)+slice(c,2,3,true,mode));
        check(last(idr).referenceMarkingParsed&&last(idr).noOutputPrior&&!last(idr).mmco5,"IDR parsed without MMCO list");
        check(value(last(idr),"long_term_reference_flag")== (mode?"true":"false"),"IDR long-term flag");
    }
    auto sliding=parse(sps(c)+pps(c)+slice(c,0,3,false,0));
    check(last(sliding).referenceMarkingParsed&&last(sliding).referenceMarkingFields.size()==1&&!last(sliding).mmco5,"sliding window distinct from explicit MMCO");
    auto nonref=parse(sps(c)+pps(c)+slice(c,1,0));
    check(last(nonref).referenceMarkingParsed&&last(nonref).referenceMarkingFields.isEmpty(),"nonreference syntax absent");
    auto empty=parse(sps(c)+pps(c)+slice(c,0,3,false,5));
    check(last(empty).referenceMarkingParsed&&value(last(empty),"memory_management_control_operation[0]")=="0","empty adaptive list");
    for(int mode:{2,3,4}){
        auto bad=parse(sps(c)+pps(c)+slice(c,0,3,false,mode));
        check(!last(bad).referenceMarkingParsed&&!last(bad).avcOrderHeaderValid&&last(bad).type=="P","bad MMCO keeps earlier slice fields, rejects quality mapping");
        check(last(bad).referenceMarkingStatus.contains(QStringLiteral("解析不完整")),"explicit failure status");
    }
    auto missing=parse(slice(c));check(!last(missing).referenceMarkingParsed,"missing parameter set");
    auto multi=parse(sps(c)+pps(c)+slice(c)+slice(c,0,3,false,1,4));
    check(multi->frames.first().sliceNalIndices.size()==2&&last(multi).referenceMarkingParsed,"per-slice MMCO snapshot");
    bool exhausted=false;try{BitReader br({});br.ue();}catch(const std::exception &){exhausted=true;}
    check(exhausted,"empty Exp-Golomb is not an MMCO terminator");
    qInfo()<<"PASS: AVC marking syntax, MMCO 0–6, header variants and malformed data";
    return stream;
}
