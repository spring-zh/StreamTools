#pragma once
#include "bitstreamtypes.h"
#include <QSet>
#include <algorithm>

namespace bitscope {
// Mapping for whole-file native decoding. POC is only ordered within a CVS;
// an ordinary CRA is NOT a new CVS and its leading pictures must stay sortable.
inline QVector<int> qualityElementaryOrder(const StreamPtr &stream,QString &error,
    QVector<qint64> *fullPocs=nullptr,QVector<int> *epochs=nullptr){
    error.clear();
    if(fullPocs)fullPocs->fill(0,stream->frames.size());
    if(epochs)epochs->fill(-1,stream->frames.size());
    int epoch=-1;
    struct Picture {int index;qint64 poc;};
    QVector<int> order;QVector<Picture> sequence;QSet<qint64> pocs;
    qint64 previousMsb=0;int previousLsb=0,previousBits=0;
    bool suppressRasl=false;
    auto fail=[&](int index,const QString &reason){error=QStringLiteral("F%1 显示顺序无法确认：%2").arg(index).arg(reason);return QVector<int>{};};
    auto flag=[](const SliceInfo &slice,const QString &name,bool fallback){for(const auto &f:slice.fields)if(f.name==name)return f.value=="true"||f.value=="1";return fallback;};
    auto flush=[&]{std::stable_sort(sequence.begin(),sequence.end(),[](const Picture &a,const Picture &b){return a.poc<b.poc;});for(const auto &p:sequence)order.append(p.index);sequence.clear();pocs.clear();};
    const bool avc=stream->codec==Codec::Avc;
    const bool avcReordered=avc&&std::any_of(stream->frames.begin(),stream->frames.end(),[](const FrameInfo &f){return f.type=="B"||f.type.contains("B");});
    for(int i=0;i<stream->frames.size();++i){
        const auto &frame=stream->frames[i];const NalUnit *picture=nullptr;bool eos=false;
        for(int ni:frame.nalIndices){if(ni<0||ni>=stream->nals.size())return fail(i,QStringLiteral("无效 NAL 索引"));const auto &n=stream->nals[ni];if(n.hasSlice)break;eos|=avc?(n.nalType==10||n.nalType==11):(n.nalType==36||n.nalType==37);}
        for(int ni:frame.sliceNalIndices){
            if(ni<0||ni>=stream->nals.size())return fail(i,QStringLiteral("无效 Slice 索引"));
            const auto &n=stream->nals[ni];if(n.slice.dependentSlice)continue;
            if(!picture)picture=&n;
            else if(n.nalType!=picture->nalType||n.slice.pocLsb!=picture->slice.pocLsb||n.slice.pocBits!=picture->slice.pocBits||n.slice.fieldPicture!=picture->slice.fieldPicture||n.slice.mmco5!=picture->slice.mmco5||n.slice.deltaPocBottom!=picture->slice.deltaPocBottom||n.slice.avcOrderHeaderValid!=picture->slice.avcOrderHeaderValid)
                return fail(i,QStringLiteral("同帧 Slice 的排序信息不一致"));
        }
        if(!picture||frame.truncatedStart)return fail(i,QStringLiteral("缺少完整的首个 Slice"));
        const auto &slice=picture->slice;const int type=picture->nalType;
        if(slice.fieldPicture||frame.structure.contains(QStringLiteral("场")))return fail(i,QStringLiteral("场图像的配对映射尚未支持"));
        const bool boundary=i==0||eos||(avc?type==5:(type>=16&&type<=20));
        if(boundary){
            if(i>0&&(avc?slice.noOutputPrior:flag(slice,"no_output_of_prior_pics_flag",false)))return fail(i,QStringLiteral("请求丢弃之前的待输出图像，不能只靠 POC 推断显示序号"));
            flush();++epoch;previousMsb=0;previousLsb=0;previousBits=0;suppressRasl=!avc&&(type>=16&&type<=21);
        }else if(!avc&&type>=16&&type<=21)suppressRasl=false;
        qint64 poc=frame.poc;
        if(avc){
            if(!avcReordered&&!slice.avcOrderHeaderValid){poc=i;}
            else {
                if(!slice.avcOrderHeaderValid||slice.pocBits<4||slice.pocBits>16||slice.pocLsb<0)return fail(i,QStringLiteral("H.264 需要完整 POC type 0 帧头；type 1/2 或缺失帧头暂不支持重排评估"));
                if(slice.mmco5)return fail(i,QStringLiteral("H.264 MMCO 5 重置需要额外的解码输出映射，暂不猜测帧序号"));
                if(previousBits&&previousBits!=slice.pocBits)return fail(i,QStringLiteral("序列内 POC 位宽发生变化"));
                previousBits=slice.pocBits;const int modulus=1<<slice.pocBits;
                qint64 msb=previousMsb;
                if(type==5)msb=0;
                else if(slice.pocLsb<previousLsb&&previousLsb-slice.pocLsb>=modulus/2)msb+=modulus;
                else if(slice.pocLsb>previousLsb&&slice.pocLsb-previousLsb>modulus/2)msb-=modulus;
                poc=msb+slice.pocLsb+std::min(0,slice.deltaPocBottom);
                if(picture->refIdc){previousMsb=msb;previousLsb=slice.pocLsb;}
            }
        }else{
            if(!frame.pocValid)return fail(i,QStringLiteral("完整 HEVC POC 尚未解析"));
            if(fullPocs)(*fullPocs)[i]=poc;
            if(epochs)(*epochs)[i]=epoch;
            if(!flag(slice,"pic_output_flag",true)||(suppressRasl&&(type==8||type==9)))continue;
        }
        if(pocs.contains(poc))return fail(i,QStringLiteral("同一解码序列中存在重复 POC %1").arg(poc));
        if(fullPocs)(*fullPocs)[i]=poc;
        if(epochs)(*epochs)[i]=avc&&!slice.avcOrderHeaderValid?-1:epoch;
        pocs.insert(poc);sequence.append({i,poc});
    }
    flush();return order;
}
}
