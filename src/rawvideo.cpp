#include "rawvideo.h"
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>

namespace bitscope {
ImportKind detectImportKind(const QString &path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return ImportKind::Unknown;
    const auto head = file.read(64);
    // Strong container signatures take precedence over a misleading extension.
    if (head.mid(4,4)=="ftyp" || (head.left(4)=="DKIF" && head.mid(8,4)=="AV01")) return ImportKind::Bitstream;
    if (QStringList{"yuv","raw","rgb","rgba","argb","i420","nv12","nv21","yuy2","yuyv","uyvy","p010"}.contains(ext)) return ImportKind::Raw;
    if (QStringList{"mp4","mov","h264","264","avc","h265","265","hevc","m4v","mp4v","obu","av1","ivf"}.contains(ext)) return ImportKind::Bitstream;
    // Raw pixels can contain start-code-like bytes. Unknown extensions require a choice.
    return ImportKind::Unknown;
}

RawLayout rawLayout(const RawVideoFormat &f, qint64 fileSize) {
    RawLayout l;
    auto fail=[&](const QString &s){l.error=s;return l;};
    if (!RawVideoFormat::formats().contains(f.pixelFormat)) return fail(QStringLiteral("不支持的像素格式"));
    if (f.width<1 || f.height<1 || f.width>16384 || f.height>16384 || qint64(f.width)*f.height>64*1024*1024)
        return fail(QStringLiteral("分辨率需在 1–16384 范围内，且总像素不超过 64M"));
    if (!std::isfinite(f.fps) || f.fps<=0 || f.fps>240) return fail(QStringLiteral("帧率需大于 0 且不超过 240"));
    const bool planar=f.pixelFormat=="I420", p010=f.pixelFormat=="P010";
    const bool packed=f.pixelFormat=="YUY2"||f.pixelFormat=="UYVY";
    if (!f.rgb() && (f.width%2 || (!packed && f.height%2)))
        return fail(QStringLiteral("YUV 宽度必须为偶数；4:2:0 格式的高度也必须为偶数"));
    if (!QStringList{"BT.601","BT.709","BT.2020"}.contains(f.matrix)) return fail(QStringLiteral("未知色彩矩阵"));
    const int min0=f.width*(f.rgb()?4:packed||p010?2:1);
    const int min1=planar?f.width/2:p010?f.width*2:f.width;
    l.strides[0]=f.stride0?f.stride0:min0;
    l.strides[1]=f.stride1?f.stride1:min1;
    l.strides[2]=f.stride2?f.stride2:f.width/2;
    if (l.strides[0]<min0||l.strides[0]>1024*1024
        || (!packed&&!f.rgb()&&(l.strides[1]<min1||l.strides[1]>1024*1024))
        || (planar&&(l.strides[2]<f.width/2||l.strides[2]>1024*1024))
        || (p010&&(l.strides[0]%2||l.strides[1]%2))) return fail(QStringLiteral("行跨度小于有效行宽、过大或不满足 P010 的 2 字节对齐"));
    l.frameBytes=qint64(l.strides[0])*f.height;
    if (!packed&&!f.rgb()) {
        l.offsets[1]=l.frameBytes;l.frameBytes+=qint64(l.strides[1])*(f.height/2);
        if(planar){l.offsets[2]=l.frameBytes;l.frameBytes+=qint64(l.strides[2])*(f.height/2);}
    }
    if (l.frameBytes>256*1024*1024) return fail(QStringLiteral("单帧存储超过 256 MiB，请检查尺寸和跨度"));
    if (fileSize<0) return l; // Layout only (used with an already validated buffer).
    if (f.headerBytes<0||f.headerBytes>=fileSize) return fail(QStringLiteral("文件头偏移超出文件范围，或文件为空"));
    const qint64 available=fileSize-f.headerBytes;
    l.frameCount=available/l.frameBytes;l.trailingBytes=available%l.frameBytes;
    if (!l.frameCount) return fail(QStringLiteral("文件不足一帧，请检查格式、分辨率和行跨度"));
    if (l.frameCount>200000) return fail(QStringLiteral("计算帧数超过 200000，请检查参数或拆分文件后加载"));
    if (l.trailingBytes&&!f.ignoreTrailing) return fail(QStringLiteral("文件尾部剩余 %1 字节，不足一帧；请调整参数或勾选忽略尾帧").arg(l.trailingBytes));
    return l;
}

StreamPtr openRawVideo(const QString &path,const RawVideoFormat &format) {
    auto s=std::make_shared<StreamInfo>();s->codec=Codec::Raw;s->rawFormat=format;
    s->filePath=QFileInfo(path).absoluteFilePath();s->fileName=QFileInfo(path).fileName();
    QFile file(path);if(!file.open(QIODevice::ReadOnly)){s->error=file.errorString();return s;}
    const auto l=rawLayout(format,file.size());s->error=l.error;if(!s->error.isEmpty())return s;
    s->format=format.pixelFormat;s->width=format.width;s->height=format.height;s->fps=format.fps;
    s->bitDepth=format.depth();s->rawFrameBytes=l.frameBytes;s->rawTrailingBytes=l.trailingBytes;
    s->chroma=format.rgb()?3:(format.pixelFormat=="YUY2"||format.pixelFormat=="UYVY"?2:1);
    s->duration=l.frameCount/format.fps;s->bitrate=l.frameBytes*8.*format.fps;
    s->frames.reserve(int(l.frameCount));
    for(int i=0;i<l.frameCount;++i){
        FrameInfo f;f.index=i;f.offset=format.headerBytes+i*l.frameBytes;f.size=l.frameBytes;
        f.pts=i/format.fps;f.type=f.displayType=format.pixelFormat;f.structure=QStringLiteral("原始图像");
        f.unitSize=1;f.unitColumns=format.width;f.unitRows=format.height;
        s->frames.push_back(std::move(f));
    }
    return s;
}

namespace {
struct Samples { int y=0,u=0,v=0,r=0,g=0,b=0,a=255; };
Samples sample(int format, const RawLayout &l,const uchar *p,int x,int y) {
    Samples s;const auto row=p+qint64(y)*l.strides[0];
    if(format>=6){const auto q=row+x*4;if(format==6){s.r=q[0];s.g=q[1];s.b=q[2];s.a=q[3];}else{s.a=q[0];s.r=q[1];s.g=q[2];s.b=q[3];}return s;}
    if(format==3||format==4){const auto q=row+(x/2)*4;if(format==3){s.y=q[(x%2)*2];s.u=q[1];s.v=q[3];}else{s.y=q[1+(x%2)*2];s.u=q[0];s.v=q[2];}return s;}
    const auto chroma=p+l.offsets[1]+qint64(y/2)*l.strides[1];
    if(format==5){s.y=qFromLittleEndian<quint16>(row+x*2)>>6;s.u=qFromLittleEndian<quint16>(chroma+(x/2)*4)>>6;s.v=qFromLittleEndian<quint16>(chroma+(x/2)*4+2)>>6;}
    else {s.y=row[x];if(format==0){s.u=chroma[x/2];s.v=p[l.offsets[2]+qint64(y/2)*l.strides[2]+x/2];}
        else{s.u=chroma[(x/2)*2+(format==2?1:0)];s.v=chroma[(x/2)*2+(format==2?0:1)];}}
    return s;
}
}
QImage renderRawFrame(const RawVideoFormat &f,const QByteArray &bytes,bool fullSize,const std::shared_ptr<std::atomic_bool> &stop,int plane) {
    const auto l=rawLayout(f,-1);if(!l.error.isEmpty()||bytes.size()!=l.frameBytes)return {};
    const int format=RawVideoFormat::formats().indexOf(f.pixelFormat);
    QSize size(f.width,f.height);if(!fullSize&&(f.width>320||f.height>180))size.scale(320,180,Qt::KeepAspectRatio);
    QImage image(size,QImage::Format_ARGB32);if(image.isNull())return {};
    const auto *p=reinterpret_cast<const uchar *>(bytes.constData());
    const double kr=f.matrix=="BT.601"?.299:f.matrix=="BT.2020"?.2627:.2126;
    const double kb=f.matrix=="BT.601"?.114:f.matrix=="BT.2020"?.0593:.0722,kg=1-kr-kb;
    const int max=f.depth()==10?1023:255,scale=f.depth()==10?4:1;
    const double yScale=255./(f.fullRange?max:219*scale),cScale=255./(f.fullRange?max:224*scale);
    auto clamp=[](double v){return std::clamp(qRound(v),0,255);};
    for(int y=0;y<size.height();++y){
        if(stop&&stop->load())return {};
        auto *out=reinterpret_cast<QRgb *>(image.scanLine(y));
        for(int x=0;x<size.width();++x){
            const auto s=sample(format,l,p,qint64(x)*f.width/size.width(),qint64(y)*f.height/size.height());
            if(plane){const int v=f.rgb()?(plane==1?s.r:plane==2?s.g:plane==3?s.b:s.a):(plane==1?s.y:plane==2?s.u:s.v);const int gray=qRound(v*255./(f.rgb()?255:max));out[x]=qRgb(gray,gray,gray);}
            else if(f.rgb())out[x]=qRgba(s.r,s.g,s.b,s.a);
            else{const double yy=(s.y-(f.fullRange?0:16*scale))*yScale,u=(s.u-128*scale)*cScale,v=(s.v-128*scale)*cScale;
                out[x]=qRgb(clamp(yy+2*(1-kr)*v),clamp(yy-2*kb*(1-kb)/kg*u-2*kr*(1-kr)/kg*v),clamp(yy+2*(1-kb)*u));}
        }
    }
    return image;
}
RawFrameResult readRawFrame(const StreamPtr &s,int index,bool fullSize,const std::shared_ptr<std::atomic_bool> &stop,int plane) {
    RawFrameResult r;r.index=index;
    if(!s||s->codec!=Codec::Raw||index<0||index>=s->frames.size()){r.error=QStringLiteral("原始帧索引无效");return r;}
    QFile file(s->filePath);
    if(!file.open(QIODevice::ReadOnly)||!file.seek(s->frames[index].offset)){r.error=QStringLiteral("读取失败：%1").arg(file.errorString());return r;}
    if(stop&&stop->load())return r;
    r.bytes=file.read(s->rawFrameBytes);
    if(r.bytes.size()!=s->rawFrameBytes){r.error=QStringLiteral("F%1 数据不足：偏移 %2，需要 %3 字节，读到 %4 字节（文件可能被修改）").arg(index).arg(s->frames[index].offset).arg(s->rawFrameBytes).arg(r.bytes.size());r.bytes.clear();return r;}
    r.image=renderRawFrame(s->rawFormat,r.bytes,fullSize,stop,plane);
    r.thumbnail=fullSize?renderRawFrame(s->rawFormat,r.bytes,false,stop):r.image;
    if(r.image.isNull()&&!(stop&&stop->load()))r.error=QStringLiteral("原始图像转换失败或内存不足");
    if(!fullSize)r.bytes.clear();return r;
}
QString rawPixelDescription(const RawVideoFormat &f,const QByteArray &bytes,int x,int y) {
    const auto l=rawLayout(f,-1);if(!l.error.isEmpty()||bytes.size()!=l.frameBytes||x<0||y<0||x>=f.width||y>=f.height)return QStringLiteral("原始像素正在加载…");
    const auto s=sample(RawVideoFormat::formats().indexOf(f.pixelFormat),l,reinterpret_cast<const uchar *>(bytes.constData()),x,y);
    QString text=QStringLiteral("像素 (%1, %2) · %3<br>").arg(x).arg(y).arg(f.pixelFormat);
    if(f.rgb())return text+QStringLiteral("R %1 · G %2 · B %3 · A %4<br>按文件字节顺序读取，非预乘 Alpha").arg(s.r).arg(s.g).arg(s.b).arg(s.a);
    const int cy=(f.pixelFormat=="YUY2"||f.pixelFormat=="UYVY")?y:y/2;
    return text+QStringLiteral("Y %1 · U %2 · V %3（%4-bit 原始值）<br>色度采样坐标 (%5, %6) · %7 · %8")
        .arg(s.y).arg(s.u).arg(s.v).arg(f.depth()).arg(x/2).arg(cy).arg(f.matrix,f.fullRange?QStringLiteral("全范围"):QStringLiteral("有限范围"))
        +(f.depth()==10?QStringLiteral("<br>P010 小端、高 10 位；预览为 8-bit，不作 HDR 色调映射"):QString());
}

QVector<float> rawLumaSamples(const RawVideoFormat &f,const QByteArray &bytes,const std::shared_ptr<std::atomic_bool> &stop,QString &error){
    const auto layout=rawLayout(f,-1);
    if(!layout.error.isEmpty()||bytes.size()!=layout.frameBytes){error=QStringLiteral("亮度提取失败：原始帧参数或长度无效");return {};}
    QVector<float> gray(qint64(f.width)*f.height);
    const int format=RawVideoFormat::formats().indexOf(f.pixelFormat);const bool rgb=f.rgb();
    const auto *p=reinterpret_cast<const uchar *>(bytes.constData());
    for(int y=0;y<f.height;++y){
        if(stop&&stop->load()){error=QStringLiteral("已取消");return {};}
        for(int x=0;x<f.width;++x){const auto v=sample(format,layout,p,x,y);gray[y*f.width+x]=rgb?float(.299*v.r+.587*v.g+.114*v.b):float(v.y);}
    }
    return gray;
}

PsnrValues compareRawFrames(const RawVideoFormat &a,const QByteArray &ab,const RawVideoFormat &b,const QByteArray &bb,const std::shared_ptr<std::atomic_bool> &stop) {
    PsnrValues result;
    const auto la=rawLayout(a,-1),lb=rawLayout(b,-1);
    auto packed=[](const RawVideoFormat &f){return f.pixelFormat=="YUY2"||f.pixelFormat=="UYVY";};
    if(!la.error.isEmpty()||!lb.error.isEmpty()||ab.size()!=la.frameBytes||bb.size()!=lb.frameBytes){result.error=QStringLiteral("原始帧长度或参数无效");return result;}
    if(a.width!=b.width||a.height!=b.height||a.depth()!=b.depth()||a.rgb()!=b.rgb()||packed(a)!=packed(b)){
        result.error=QStringLiteral("尺寸、位深和色度采样必须一致；PSNR 不自动缩放、降位深或转换色彩空间");return result;
    }
    result.components=a.rgb()?QStringList{"R","G","B","A"}:QStringList{"Y","U","V"};
    quint64 sse[4]={},count[4]={};
    const bool rgb=a.rgb(),chroma422=packed(a);
    const auto *pa=reinterpret_cast<const uchar *>(ab.constData()),*pb=reinterpret_cast<const uchar *>(bb.constData());
    const int fa=RawVideoFormat::formats().indexOf(a.pixelFormat),fb=RawVideoFormat::formats().indexOf(b.pixelFormat);
    auto add=[&](int plane,int x,int y){const qint64 d=x-y;sse[plane]+=quint64(d*d);++count[plane];};
    for(int y=0;y<a.height;++y){
        if(stop&&stop->load()){result.error=QStringLiteral("已取消");return result;}
        for(int x=0;x<a.width;++x){
            const auto va=sample(fa,la,pa,x,y),vb=sample(fb,lb,pb,x,y);
            if(rgb){add(0,va.r,vb.r);add(1,va.g,vb.g);add(2,va.b,vb.b);add(3,va.a,vb.a);}
            else{add(0,va.y,vb.y);if(x%2==0&&(chroma422||y%2==0)){add(1,va.u,vb.u);add(2,va.v,vb.v);}}
        }
    }
    const double peak=(1<<a.depth())-1;
    auto psnr=[&](quint64 sum,quint64 n){return sum?10*std::log10(peak*peak*double(n)/double(sum)):std::numeric_limits<double>::infinity();};
    for(int i=0;i<result.components.size();++i)result.db.append(psnr(sse[i],count[i]));
    // Alpha is reported separately, never included in the RGB aggregate.
    result.overall=psnr(sse[0]+sse[1]+sse[2],count[0]+count[1]+count[2]);
    return result;
}
}
