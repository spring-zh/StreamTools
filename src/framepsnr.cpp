#include "framepsnr.h"
#include "qualityorder.h"
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <limits>

namespace bitscope {
RawVideoFormat psnrNativeFormat(const StreamPtr &s,QString &error){
    if(s->codec==Codec::Raw)return s->rawFormat;
    RawVideoFormat f;f.width=s->width;f.height=s->height;f.fps=s->fps;
    if(s->chroma==1&&s->bitDepth==8)f.pixelFormat="I420";
    else if(s->chroma==1&&s->bitDepth==10)f.pixelFormat="P010";
    else if(s->chroma==2&&s->bitDepth==8)f.pixelFormat="YUY2";
    else error=QStringLiteral("当前编码像素格式尚不支持原始像素评估；支持 8-bit 4:2:0 / 4:2:2 和 10-bit 4:2:0，不做有损格式转换");
    return f;
}

QualityFrameMapping qualityFrameMapping(const StreamPtr &s,int target,int pocStep){
    QualityFrameMapping result;
    auto &error=result.error;
    if(!s||target<0||target>=s->frames.size()){error=QStringLiteral("请选择当前帧");return result;}
    if(pocStep<0){error=QStringLiteral("POC 步长不能为负数");return result;}
    if(s->codec==Codec::Raw){result.outputOrdinal=result.displayFrame=target;return result;}
    if(s->frames.first().truncatedStart||!s->frames.first().randomAccess){error=QStringLiteral("码流不是从完整随机访问帧开始，无法保证解码输出与参考帧对齐；请使用从完整随机访问点开始的文件");return result;}
    QVector<int> order;
    QVector<qint64> pocs;QVector<int> epochs;
    const bool pocCodec=s->codec==Codec::Avc||s->codec==Codec::Hevc;
    if(pocCodec){
        order=qualityElementaryOrder(s,error,&pocs,&epochs);
        if(!error.isEmpty())return result; // Never hide an ambiguous POC mapping with PTS sorting.
    }else{
    for(int i=0;i<s->frames.size();++i){
        if(s->codec==Codec::Av1){
            int shown=0;
            for(int ni:s->frames[i].sliceNalIndices){const auto &n=s->nals[ni];if(n.slice.showFrame||n.slice.showExistingFrame)++shown;}
            if(shown>1){error=QStringLiteral("一个分析帧包含多个 AV1 显示画面，无法唯一定位评估图像");return result;}
            if(shown==0)continue;
        }
        order.append(i);
    }
    if(s->containerFile){
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){return s->frames[a].pts<s->frames[b].pts;});
        for(int i=1;i<order.size();++i)if(std::abs(s->frames[order[i]].pts-s->frames[order[i-1]].pts)<1e-9){error=QStringLiteral("存在重复显示时间戳，当前编码尚无可靠 POC 映射，无法唯一确定当前帧");return result;}
    }else if(s->codec==Codec::Mpeg4Visual){
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){return s->frames[a].poc<s->frames[b].poc;});
    }
    }
    const int ordinal=order.indexOf(target);
    if(ordinal<0)error=QStringLiteral("当前单元没有显示输出，或在当前随机访问起点被抑制，不能进行逐帧画质评估");
    if(!error.isEmpty())return result;
    result.outputOrdinal=result.displayFrame=ordinal;
    if(!pocCodec)return result;
    if(std::any_of(order.begin(),order.end(),[&](int i){return epochs[i]<0;})){
        result.notice=QStringLiteral("提示：当前 H.264 无完整 POC 映射，使用无 B 帧的解码顺序；无法推断缺失帧空位。");
        return result;
    }
    // Infer cadence within each sequence; resets may change the cadence.
    // A user override is necessary if losses make this cadence ambiguous.
    qint64 inferred=0;
    for(int i=1;i<order.size();++i)if(epochs[order[i]]==epochs[order[i-1]])
        inferred=std::gcd(inferred,pocs[order[i]]-pocs[order[i-1]]);
    QSet<int> shown(order.begin(),order.end());QMap<int,QSet<qint64>> hiddenByEpoch;
    for(int j=0;j<epochs.size();++j)if(epochs[j]>=0&&!shown.contains(j))hiddenByEpoch[epochs[j]].insert(pocs[j]);
    qint64 base=0,missing=0;QStringList usedSteps;
    for(int begin=0;begin<order.size();){
        int end=begin+1;while(end<order.size()&&epochs[order[end]]==epochs[order[begin]])++end;
        const auto first=pocs[order[begin]];
        qint64 cadence=0;for(int j=begin+1;j<end;++j)cadence=std::gcd(cadence,pocs[order[j]]-pocs[order[j-1]]);
        const qint64 step=pocStep>0?pocStep:(s->codec==Codec::Hevc?1:(cadence>0?cadence:(inferred>0?inferred:1)));
        const QString stepText=QString::number(step);if(!usedSteps.contains(stepText))usedSteps.append(stepText);
        // Deliberately non-output pictures are not missing reference frames.
        QSet<qint64> hidden;
        for(qint64 poc:hiddenByEpoch.value(epochs[order[begin]]))
            if(poc>=first&&poc<=pocs[order[end-1]]&&(poc-first)%step==0)hidden.insert(poc);
        QVector<qint64> hiddenSorted(hidden.begin(),hidden.end());std::sort(hiddenSorted.begin(),hiddenSorted.end());
        qint64 last=base;
        for(int j=begin;j<end;++j){
            const qint64 delta=pocs[order[j]]-first;
            if(delta%step){error=QStringLiteral("POC 间隔 %1 不能按步长 %2 对齐，请调整 POC 步长").arg(delta).arg(step);return result;}
            const qint64 skipped=std::lower_bound(hiddenSorted.begin(),hiddenSorted.end(),pocs[order[j]])-hiddenSorted.begin();
            last=base+delta/step-skipped;
            if(last>std::numeric_limits<int>::max()-200000){error=QStringLiteral("POC 推导帧号超出支持范围");return result;}
            if(order[j]==target)result.displayFrame=int(last);
        }
        missing+=last-base+1-(end-begin);base=last+1;begin=end;
        if(ordinal<end)break;
    }
    result.notice=QStringLiteral("按 POC 生成参考帧号；%1步长 %2，当前序列段及之前保留 %3 个间隔空位。空位不生成替代图像。")
        .arg(pocStep?QStringLiteral("指定"):s->codec==Codec::Hevc?QStringLiteral("H.265 默认"):QStringLiteral("分段推断")).arg(usedSteps.join('/')).arg(missing);
    if(!pocStep&&s->codec==Codec::Avc)result.notice+=QStringLiteral(" 步长由现存 POC 推断；若有规律性丢帧请手动指定。");
    result.notice+=QStringLiteral(" POC 重置前后的未知缺帧无法自动恢复。");
    if(s->containerFile)result.notice+=QStringLiteral(" 按编码序列评估，忽略 MP4 编辑列表裁剪。");
    return result;
}

int psnrDisplayOrdinal(const StreamPtr &s,int target,QString &error){
    const auto mapping=qualityFrameMapping(s,target);error=mapping.error;return error.isEmpty()?mapping.outputOrdinal:-1;
}

QString qualityPtsNotice(bool container,const QString &decodedPts,double expectedPts){
    if(!container)return {};
    bool valid=false;const double pts=decodedPts.toDouble(&valid);
    if(!valid||!std::isfinite(pts)||!std::isfinite(expectedPts)||std::abs(pts-expectedPts)>.002)
        return QStringLiteral("提示：解码输出 PTS %1 与当前帧 PTS %2 不一致；按帧序映射继续评估，未用时间戳差阻止计算。")
            .arg(decodedPts).arg(expectedPts,0,'f',6);
    return {};
}

static QByteArray readPixels(const QString &path,const RawVideoFormat &format,int frame,QString &error){
    QFile file(path);if(!file.open(QIODevice::ReadOnly)){error=file.errorString();return {};}
    const auto layout=rawLayout(format,file.size());
    if(!layout.error.isEmpty()){error=layout.error;return {};}
    if(frame<0||frame>=layout.frameCount){error=QStringLiteral("参考/原始帧 %1 超出范围 0–%2，请调整帧偏移").arg(frame).arg(layout.frameCount-1);return {};}
    if(!file.seek(format.headerBytes+qint64(frame)*layout.frameBytes)){error=file.errorString();return {};}
    auto bytes=file.read(layout.frameBytes);if(bytes.size()!=layout.frameBytes)error=QStringLiteral("文件读取不足一帧，可能已被修改");return bytes;
}

static QByteArray decodePixels(const StreamPtr &s,int ordinal,int frame,const RawVideoFormat &format,const QString &ffmpeg,
                              const std::shared_ptr<std::atomic_bool> &stop,QString &error,QString &notice){
    if(ffmpeg.isEmpty()){error=QStringLiteral("未找到 FFmpeg；原始 YUV/RGB 文件的画质评估不需要 FFmpeg");return {};}
    const QString pix=format.pixelFormat=="P010"?"yuv420p10le":format.pixelFormat=="YUY2"?"yuv422p":"yuv420p";
    const auto layout=rawLayout(format,-1);if(!layout.error.isEmpty()){error=layout.error;return {};}
    QStringList args{"-hide_banner","-nostdin","-nostats","-v","info","-xerror","-copyts","-threads","1","-noautorotate","-i",s->filePath,
        "-map","0:v:0","-an","-sn","-dn","-filter_threads","1","-vf",QStringLiteral("select=eq(n\\,%1),showinfo").arg(ordinal),
        "-frames:v","1","-fps_mode","passthrough","-c:v","rawvideo","-threads","1","-pix_fmt","+","-f","rawvideo","pipe:1"};
    if(s->containerFile&&(s->codec==Codec::Avc||s->codec==Codec::Hevc)){
        const int input=args.indexOf("-i");args.insert(input,"-ignore_editlist");args.insert(input+1,"1");
    }
    QProcess process;process.setProgram(ffmpeg);process.setArguments(args);process.start();
    if(!process.waitForStarted(3000)){error=QStringLiteral("画质评估解码器启动失败：%1").arg(process.errorString());return {};}
    QByteArray output,log;QElapsedTimer timer;timer.start();
    while(process.state()!=QProcess::NotRunning){
        process.waitForFinished(40);output+=process.readAllStandardOutput();log+=process.readAllStandardError();
        if(log.size()>65536)log=log.right(65536);
        if((stop&&stop->load())||timer.elapsed()>120000||output.size()>layout.frameBytes){
            error=stop&&stop->load()?QStringLiteral("已取消"):timer.elapsed()>120000?QStringLiteral("当前帧独立解码超过 120 秒，已停止；预览不受影响"):QStringLiteral("解码帧尺寸超出预期，拒绝比较");
            process.kill();process.waitForFinished(1000);return {};
        }
    }
    output+=process.readAllStandardOutput();log+=process.readAllStandardError();
    if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0||output.size()!=layout.frameBytes){
        error=QStringLiteral("原始像素提取失败（退出码 %1，期望 %2 / 实际 %3 字节）。\n需支持 rawvideo 编码/封装及 select、showinfo 过滤器的 FFmpeg。\n%4")
            .arg(process.exitCode()).arg(layout.frameBytes).arg(output.size()).arg(QString::fromUtf8(log.right(3000)));return {};
    }
    const auto match=QRegularExpression("pts_time:([^\\s]+).*?fmt:([^\\s]+).*?s:([0-9]+)x([0-9]+)").match(QString::fromUtf8(log));
    const QString actual=match.captured(2);
    const bool sameLayout=actual==pix||(pix=="yuv420p"&&actual=="yuvj420p")||(pix=="yuv422p"&&actual=="yuvj422p");
    if(!match.hasMatch()||!sameLayout||match.captured(3).toInt()!=s->width||match.captured(4).toInt()!=s->height){error=QStringLiteral("无法确认解码帧的原始像素格式和尺寸，未进行画质评估");return {};}
    const auto ptsNotice=qualityPtsNotice(s->containerFile,match.captured(1),s->frames[frame].pts);
    if(!ptsNotice.isEmpty())notice+=QStringLiteral("\n")+ptsNotice;
    // Repack without changing any sample values. No colorspace, range, scale,
    // dither or bit-depth conversion is permitted in the decoder filter graph.
    if(format.pixelFormat=="I420")return output;
    QByteArray packed(output.size(),0);const qint64 pixels=qint64(format.width)*format.height;
    const auto *src=reinterpret_cast<const uchar *>(output.constData());auto *dst=reinterpret_cast<uchar *>(packed.data());
    if(format.pixelFormat=="P010"){
        for(qint64 i=0;i<pixels;++i){if(i%format.width==0&&stop&&stop->load()){error=QStringLiteral("已取消");return {};}
            qToLittleEndian<quint16>(qFromLittleEndian<quint16>(src+2*i)<<6,dst+2*i);}
        for(qint64 i=0;i<pixels/4;++i){qToLittleEndian<quint16>(qFromLittleEndian<quint16>(src+2*pixels+2*i)<<6,dst+2*pixels+4*i);qToLittleEndian<quint16>(qFromLittleEndian<quint16>(src+2*pixels+pixels/2+2*i)<<6,dst+2*pixels+4*i+2);}
    }else for(qint64 i=0;i<pixels/2;++i){dst[4*i]=src[2*i];dst[4*i+1]=src[pixels+i];dst[4*i+2]=src[2*i+1];dst[4*i+3]=src[pixels+pixels/2+i];}
    return packed;
}

NativeFramePixels readNativeFrame(const StreamPtr &s,int frame,const QString &ffmpeg,const std::shared_ptr<std::atomic_bool> &stop){
    NativeFramePixels result;
    const auto mapping=qualityFrameMapping(s,frame);
    result.displayFrame=mapping.displayFrame;result.outputOrdinal=mapping.outputOrdinal;
    result.error=mapping.error;result.notice=mapping.notice;if(!result.error.isEmpty())return result;
    result.format=psnrNativeFormat(s,result.error);if(!result.error.isEmpty())return result;
    if(stop&&stop->load()){result.error=QStringLiteral("已取消");return result;}
    result.bytes=s->codec==Codec::Raw?readPixels(s->filePath,result.format,frame,result.error):decodePixels(s,result.outputOrdinal,frame,result.format,ffmpeg,stop,result.error,result.notice);
    return result;
}

FramePsnrResult calculateFramePsnr(const StreamPtr &s,int frame,const QString &reference,const RawVideoFormat &rf,int offset,const QString &ffmpeg,const std::shared_ptr<std::atomic_bool> &stop,int pocStep){
    FramePsnrResult r;r.frame=frame;QElapsedTimer timer;timer.start();
    const auto mapping=qualityFrameMapping(s,frame,pocStep);
    r.displayFrame=mapping.displayFrame;r.outputOrdinal=mapping.outputOrdinal;r.error=mapping.error;r.notice=mapping.notice;if(!r.error.isEmpty())return r;
    r.referenceFrame=r.displayFrame+offset;
    const auto format=psnrNativeFormat(s,r.error);if(!r.error.isEmpty())return r;
    auto sampling=[](const RawVideoFormat &f){return f.rgb()?444:(f.pixelFormat=="YUY2"||f.pixelFormat=="UYVY"?422:420);};
    if(format.width!=rf.width||format.height!=rf.height||format.depth()!=rf.depth()||format.rgb()!=rf.rgb()||sampling(format)!=sampling(rf)){
        r.error=QStringLiteral("参考图像与当前帧的分辨率、位深、RGB/YUV 或色度采样不一致；请修改参考参数");return r;
    }
    auto ref=readPixels(reference,rf,r.referenceFrame,r.error);if(!r.error.isEmpty())return r;
    if(stop&&stop->load()){r.error=QStringLiteral("已取消");return r;}
    auto pixels=s->codec==Codec::Raw?readPixels(s->filePath,format,frame,r.error):decodePixels(s,r.outputOrdinal,frame,format,ffmpeg,stop,r.error,r.notice);
    if(!r.error.isEmpty())return r;
    r.values=compareRawFrames(format,pixels,rf,ref,stop);r.error=r.values.error;r.elapsedMs=timer.elapsed();return r;
}
}
