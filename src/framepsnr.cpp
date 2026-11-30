#include "framepsnr.h"
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cmath>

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

int psnrDisplayOrdinal(const StreamPtr &s,int target,QString &error){
    if(!s||target<0||target>=s->frames.size()){error=QStringLiteral("请选择当前帧");return -1;}
    if(s->codec==Codec::Raw)return target;
    if(s->frames.first().truncatedStart||!s->frames.first().randomAccess){error=QStringLiteral("码流不是从完整随机访问帧开始，无法保证解码输出与参考帧对齐；请使用从完整随机访问点开始的文件");return -1;}
    QVector<int> order;
    for(int i=0;i<s->frames.size();++i){
        if(s->codec==Codec::Av1){
            int shown=0;
            for(int ni:s->frames[i].sliceNalIndices){const auto &n=s->nals[ni];if(n.slice.showFrame||n.slice.showExistingFrame)++shown;}
            if(shown>1){error=QStringLiteral("一个分析帧包含多个 AV1 显示画面，无法唯一定位评估图像");return -1;}
            if(shown==0)continue;
        }
        order.append(i);
    }
    if(s->containerFile){
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){return s->frames[a].pts<s->frames[b].pts;});
        for(int i=1;i<order.size();++i)if(std::abs(s->frames[order[i]].pts-s->frames[order[i-1]].pts)<1e-9){error=QStringLiteral("存在重复显示时间戳，无法唯一确定当前帧；不返回可能错位的评估结果");return -1;}
    }else if(s->codec==Codec::Mpeg4Visual){
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){return s->frames[a].poc<s->frames[b].poc;});
    }else if(s->codec!=Codec::Av1){
        // POC resets and field pictures need more than a frame-index heuristic.
        // Conservatively reject elementary streams with reordering until a
        // decoder-side per-picture identity is available. MP4 uses checked PTS.
        for(const auto &f:s->frames)if(f.type=="B"||f.structure.contains(QStringLiteral("场"))){error=QStringLiteral("含 B 帧或场编码的 H.264/H.265 裸流暂不进行画质评估；请封装为带 PTS 的 MP4 后评估，避免显示顺序错配");return -1;}
    }
    const int ordinal=order.indexOf(target);
    if(ordinal<0)error=QStringLiteral("当前 AV1 单元不输出显示画面，不能与参考图像逐帧比较");
    return ordinal;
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
                              const std::shared_ptr<std::atomic_bool> &stop,QString &error){
    if(ffmpeg.isEmpty()){error=QStringLiteral("未找到 FFmpeg；原始 YUV/RGB 文件的画质评估不需要 FFmpeg");return {};}
    const QString pix=format.pixelFormat=="P010"?"yuv420p10le":format.pixelFormat=="YUY2"?"yuv422p":"yuv420p";
    const auto layout=rawLayout(format,-1);if(!layout.error.isEmpty()){error=layout.error;return {};}
    QStringList args{"-hide_banner","-nostdin","-nostats","-v","info","-xerror","-copyts","-threads","1","-noautorotate","-i",s->filePath,
        "-map","0:v:0","-an","-sn","-dn","-filter_threads","1","-vf",QStringLiteral("select=eq(n\\,%1),showinfo").arg(ordinal),
        "-frames:v","1","-fps_mode","passthrough","-c:v","rawvideo","-threads","1","-pix_fmt","+","-f","rawvideo","pipe:1"};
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
    bool ptsValid=false;const double pts=match.captured(1).toDouble(&ptsValid);
    if(s->containerFile&&(!ptsValid||std::abs(pts-s->frames[frame].pts)>.002)){error=QStringLiteral("解码输出 PTS %1 与当前帧 PTS %2 不一致，停止比较以避免帧错位").arg(match.captured(1)).arg(s->frames[frame].pts,0,'f',6);return {};}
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
    result.displayFrame=psnrDisplayOrdinal(s,frame,result.error);if(!result.error.isEmpty())return result;
    result.format=psnrNativeFormat(s,result.error);if(!result.error.isEmpty())return result;
    if(stop&&stop->load()){result.error=QStringLiteral("已取消");return result;}
    result.bytes=s->codec==Codec::Raw?readPixels(s->filePath,result.format,frame,result.error):decodePixels(s,result.displayFrame,frame,result.format,ffmpeg,stop,result.error);
    return result;
}

FramePsnrResult calculateFramePsnr(const StreamPtr &s,int frame,const QString &reference,const RawVideoFormat &rf,int offset,const QString &ffmpeg,const std::shared_ptr<std::atomic_bool> &stop){
    FramePsnrResult r;r.frame=frame;QElapsedTimer timer;timer.start();
    r.displayFrame=psnrDisplayOrdinal(s,frame,r.error);if(!r.error.isEmpty())return r;
    r.referenceFrame=r.displayFrame+offset;
    const auto format=psnrNativeFormat(s,r.error);if(!r.error.isEmpty())return r;
    auto sampling=[](const RawVideoFormat &f){return f.rgb()?444:(f.pixelFormat=="YUY2"||f.pixelFormat=="UYVY"?422:420);};
    if(format.width!=rf.width||format.height!=rf.height||format.depth()!=rf.depth()||format.rgb()!=rf.rgb()||sampling(format)!=sampling(rf)){
        r.error=QStringLiteral("参考图像与当前帧的分辨率、位深、RGB/YUV 或色度采样不一致；请修改参考参数");return r;
    }
    auto ref=readPixels(reference,rf,r.referenceFrame,r.error);if(!r.error.isEmpty())return r;
    if(stop&&stop->load()){r.error=QStringLiteral("已取消");return r;}
    auto pixels=s->codec==Codec::Raw?readPixels(s->filePath,format,frame,r.error):decodePixels(s,r.displayFrame,frame,format,ffmpeg,stop,r.error);
    if(!r.error.isEmpty())return r;
    r.values=compareRawFrames(format,pixels,rf,ref,stop);r.error=r.values.error;r.elapsedMs=timer.elapsed();return r;
}
}
