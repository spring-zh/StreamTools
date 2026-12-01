// PIQE local C++ implementation, adapted from Michael Rutherford's MIT-licensed
// pypiqe algorithm. See third_party/piqe/NOTICE.md and LICENSE for attribution,
// implementation differences and reproducibility details.
#include "piqe.h"
#include <QElapsedTimer>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace bitscope {
namespace {
double variance(const double *v,int count){
    double sum=0;for(int i=0;i<count;++i)sum+=v[i];const double mean=sum/count;
    double squared=0;for(int i=0;i<count;++i){const double d=v[i]-mean;squared+=d*d;}
    return squared/(count-1);
}
bool canceled(const std::shared_ptr<std::atomic_bool> &stop){return stop&&stop->load();}
}
PiqeResult evaluatePiqe(const QVector<float> &luma,int width,int height,const std::shared_ptr<std::atomic_bool> &stop){
    PiqeResult r;r.width=width;r.height=height;QElapsedTimer timer;timer.start();
    // Full-resolution scoring: refuse unsupported sizes rather than silently
    // downscaling away the very distortions being measured.
    if(width<16||height<16||qint64(width)*height>16*1024*1024||luma.size()!=qint64(width)*height){r.error=QStringLiteral("PIQE 需要至少 16×16 像素，当前限制为 16M 像素（支持 4K）；不自动缩放后评分");return r;}
    double maximum=0;
    for(qsizetype i=0;i<luma.size();++i){if(i%width==0&&canceled(stop)){r.error=QStringLiteral("已取消");return r;}
        if(!std::isfinite(luma[i])||luma[i]<0){r.error=QStringLiteral("亮度数据包含无效数值");return r;}maximum=std::max(maximum,double(luma[i]));}
    const int columns=(width+15)/16,rows=(height+15)/16,paddedWidth=columns*16,paddedHeight=rows*16;
    r.totalBlocks=columns*rows;r.blockFlags=QByteArray(r.totalBlocks,0);
    // Symmetric extension to 16-aligned dimensions, then replicate boundaries
    // for the 7x7 Gaussian. Match the reference's peak normalization (not HDR).
    auto pixel=[&](int x,int y){x=std::clamp(x,0,paddedWidth-1);y=std::clamp(y,0,paddedHeight-1);
        if(x>=width)x=2*width-1-x;if(y>=height)y=2*height-1-y;
        return maximum>0?std::nearbyint(double(luma[y*width+x])*255/maximum):0.;};
    double kernel[7],weight=0;for(int i=0;i<7;++i){kernel[i]=std::exp(-double((i-3)*(i-3))/(2*(7./6)*(7./6)));weight+=kernel[i];}for(double &k:kernel)k/=weight;
    double distortion=0;
    for(int by=0;by<rows;++by)for(int bx=0;bx<columns;++bx){
        if(canceled(stop)){r.error=QStringLiteral("已取消");return r;}
        double horizontal[22][16],square[22][16],block[256];
        for(int y=0;y<22;++y)for(int x=0;x<16;++x){double mean=0,second=0;
            for(int k=0;k<7;++k){const double v=pixel(bx*16+x+k-3,by*16+y-3);mean+=kernel[k]*v;second+=kernel[k]*v*v;}
            horizontal[y][x]=mean;square[y][x]=second;}
        for(int y=0;y<16;++y)for(int x=0;x<16;++x){double mean=0,second=0;for(int k=0;k<7;++k){mean+=kernel[k]*horizontal[y+k][x];second+=kernel[k]*square[y+k][x];}
            block[y*16+x]=(pixel(bx*16+x,by*16+y)-mean)/(std::sqrt(std::abs(second-mean*mean))+1);}
        const double var=variance(block,256);if(var<=.1)continue;
        ++r.activeBlocks;int flags=1;
        bool artifact=false;double edge[6];
        for(int side=0;side<4&&!artifact;++side)for(int start=0;start<=10;++start){
            for(int j=0;j<6;++j){const int t=start+j;edge[j]=block[side==0?t:side==1?15*16+t:side==2?t*16:t*16+15];}
            if(std::sqrt(variance(edge,6))<.1){artifact=true;break;}
        }
        double center[32],surround[224];int ci=0,si=0;
        for(int y=0;y<16;++y)for(int x=0;x<16;++x){if(x==7||x==8)center[ci++]=block[y*16+x];else surround[si++]=block[y*16+x];}
        const double cs=std::sqrt(variance(center,32)),ss=std::sqrt(variance(surround,224)),sigma=std::sqrt(var);
        const double ratio=ss>0?cs/ss:(cs>0?std::numeric_limits<double>::infinity():0.);
        const double beta=std::isinf(ratio)?1.:std::abs(sigma-ratio)/std::max(sigma,ratio);
        const bool noise=sigma>2*beta;
        if(artifact){++r.artifactBlocks;flags|=2;distortion+=1-var;}
        if(noise){++r.noiseBlocks;flags|=4;distortion+=var;}
        r.blockFlags[by*columns+bx]=char(flags);
    }
    if(r.activeBlocks)r.score=std::clamp(100*(distortion+1)/(r.activeBlocks+1),0.,100.);
    else r.notice=QStringLiteral("纹理/空间活动不足，PIQE 分数不适用；不能据此将纯色、黑场或平滑画面判为差画质");
    QSize size(width,height);if(width>640||height>360)size.scale(640,360,Qt::KeepAspectRatio);
    r.picture=QImage(size,QImage::Format_RGB32);
    for(int y=0;y<size.height();++y){if(canceled(stop)){r.error=QStringLiteral("已取消");return r;}auto *out=reinterpret_cast<QRgb *>(r.picture.scanLine(y));
        for(int x=0;x<size.width();++x){const int v=int(pixel(qint64(x)*width/size.width(),qint64(y)*height/size.height()));out[x]=qRgb(v,v,v);}}
    r.overlay=r.picture.copy();QPainter painter(&r.overlay);painter.setPen(Qt::NoPen);
    for(int by=0;by<rows;++by){if(canceled(stop)){r.error=QStringLiteral("已取消");return r;}
        for(int bx=0;bx<columns;++bx){const int flags=uchar(r.blockFlags[by*columns+bx]);if(!(flags&6))continue;
            painter.setBrush((flags&6)==6?QColor(255,80,80,115):(flags&2)?QColor(255,170,40,115):QColor(160,100,255,115));
            const int x=bx*16,y=by*16;const double sx=double(size.width())/width,sy=double(size.height())/height;
            painter.drawRect(QRectF(x*sx,y*sy,std::min(16,width-x)*sx,std::min(16,height-y)*sy));}}
    painter.end();r.elapsedMs=timer.elapsed();return r;
}
PiqeResult calculateFramePiqe(const StreamPtr &stream,int frame,const QString &ffmpeg,const std::shared_ptr<std::atomic_bool> &stop){
    QElapsedTimer timer;timer.start();PiqeResult result;result.frame=frame;
    if(!stream||stream->width<16||stream->height<16||qint64(stream->width)*stream->height>16*1024*1024){result.error=QStringLiteral("当前帧尺寸不适合 PIQE：需至少 16×16，最多 16M 像素");return result;}
    const auto native=readNativeFrame(stream,frame,ffmpeg,stop);
    if(!native.error.isEmpty()){result.error=QStringLiteral("无参考评估无法读取当前帧：%1").arg(native.error);return result;}
    QString error;const auto gray=rawLumaSamples(native.format,native.bytes,stop,error);
    if(!error.isEmpty()){result.error=error;return result;}
    result=evaluatePiqe(gray,native.format.width,native.format.height,stop);result.frame=frame;result.displayFrame=native.displayFrame;result.elapsedMs=timer.elapsed();
    if(!native.notice.isEmpty())result.notice+=QStringLiteral(" ")+native.notice;
    if(native.format.depth()>8)result.notice+=QStringLiteral(" 10-bit 亮度按当前帧峰值归一化至 8-bit 标度；不进行 HDR 评价。");
    if(native.format.rgb())result.notice+=QStringLiteral(" RGB 按 0.299R+0.587G+0.114B 转亮度，Alpha 不参与评价。");
    return result;
}
}
