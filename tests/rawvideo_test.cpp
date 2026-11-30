#include "rawvideo.h"
#include "previewprovider.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <functional>
#include <limits>

using namespace bitscope;
static void check(bool value,const char *message){if(!value)qFatal("Raw video: %s",message);}
static bool waitFor(const std::function<bool()> &condition){QElapsedTimer t;t.start();while(!condition()&&t.elapsed()<5000){QCoreApplication::processEvents();QThread::msleep(1);}return condition();}
void testRawVideo(){
    RawVideoFormat f;f.width=2;f.height=2;
    const QByteArray yuv=QByteArray::fromHex("10eb51818080");
    for(const auto &name:RawVideoFormat::formats()){
        f.pixelFormat=name;QByteArray bytes;
        if(name=="I420"||name=="NV12"||name=="NV21")bytes=yuv;
        else if(name=="YUY2")bytes=QByteArray::fromHex("1080eb8051808180");
        else if(name=="UYVY")bytes=QByteArray::fromHex("801080eb80518081");
        else if(name=="P010") {bytes.resize(12);for(int i=0;i<6;++i)qToLittleEndian<quint16>(quint16(uchar(yuv[i]))<<8,reinterpret_cast<uchar *>(bytes.data())+i*2);}
        else if(name=="RGBA")bytes=QByteArray::fromHex("ff0000ff00ff00ff0000ffffff000080");
        else bytes=QByteArray::fromHex("ffff0000ff00ff00ff0000ff80ff0000");
        const auto l=rawLayout(f,bytes.size()*3);check(l.error.isEmpty()&&l.frameCount==3&&l.frameBytes==bytes.size(),"eight format frame sizes");
        const auto image=renderRawFrame(f,bytes,true);check(image.size()==QSize(2,2),"eight formats render");
        if(f.rgb()){check(image.pixel(0,0)==qRgba(255,0,0,255)&&image.pixel(1,0)==qRgba(0,255,0,255)&&qAlpha(image.pixel(1,1))==128,"literal RGBA/ARGB byte order and alpha");}
        else{check(qRed(image.pixel(0,0))==0&&qRed(image.pixel(1,0))==255,"limited black and white");}
        check(!rawPixelDescription(f,bytes,0,0).contains(QStringLiteral("正在加载")),"original sample tooltip");
    }
    f.pixelFormat="NV12";const auto uv=renderRawFrame(f,QByteArray::fromHex("80808080f010"),true);
    f.pixelFormat="NV21";const auto vu=renderRawFrame(f,QByteArray::fromHex("8080808010f0"),true);
    check(uv==vu&&qBlue(uv.pixel(0,0))>qRed(uv.pixel(0,0)),"NV12/NV21 chroma order");
    f.pixelFormat="I420";check(renderRawFrame(f,QByteArray::fromHex("80808080f010"),true)==uv,"I420 planar chroma order");
    f.pixelFormat="YUY2";const auto packed=renderRawFrame(f,QByteArray::fromHex("80f0801080f08010"),true);
    f.pixelFormat="UYVY";check(renderRawFrame(f,QByteArray::fromHex("f0801080f0801080"),true)==packed&&packed==uv,"packed 422 component order");
    f.pixelFormat="P010";QByteArray ten(12,0);
    for(int i=0;i<6;++i)qToLittleEndian<quint16>((i<4?513:i==4?700:300)<<6,reinterpret_cast<uchar *>(ten.data())+i*2);
    check(rawPixelDescription(f,ten,0,0).contains("Y 513 · U 700 · V 300"),"P010 preserves all ten bits");
    auto plane=renderRawFrame(f,ten,true,{},2);check(qRed(plane.pixel(0,0))==qRound(700*255./1023),"P010 U plane visualized");
    f.pixelFormat="NV12";f.fullRange=true;check(qRed(renderRawFrame(f,QByteArray::fromHex("00ff80808080"),true).pixel(1,0))==255,"full-range YUV");f.fullRange=false;
    auto canceled=std::make_shared<std::atomic_bool>(true);check(renderRawFrame(f,yuv,true,canceled).isNull(),"row-wise conversion cancellation");
    f.pixelFormat="I420";f.stride0=4;f.stride1=2;f.stride2=3;
    const QByteArray padded=QByteArray::fromHex("10ebffff5181ffff80ff80ffff");
    check(renderRawFrame(f,padded,true)==renderRawFrame(RawVideoFormat{"I420",2,2},yuv,true),"independent padded plane strides");
    f.stride0=f.stride1=f.stride2=0;
    check(!rawLayout(f,7).error.isEmpty(),"incomplete trailing frame rejected");f.ignoreTrailing=true;
    check(rawLayout(f,7).trailingBytes==1,"explicit trailing bytes allowed");
    f.width=3;check(!rawLayout(f,60).error.isEmpty(),"odd 420 width rejected");f.width=2;
    f.fps=std::numeric_limits<double>::quiet_NaN();check(!rawLayout(f,60).error.isEmpty(),"NaN fps rejected");f.fps=25;
    f.pixelFormat="P010";f.stride0=5;check(!rawLayout(f,60).error.isEmpty(),"odd P010 stride rejected");f.stride0=0;f.pixelFormat="I420";
    QTemporaryDir dir;check(dir.isValid(),"temporary fixture directory");const auto path=dir.filePath("fixture.yuv");
    QFile file(path);check(file.open(QIODevice::WriteOnly),"fixture open");file.write("HEAD");file.write(yuv.repeated(8));file.write("x");file.close();
    f.headerBytes=4;auto stream=openRawVideo(path,f);check(stream->error.isEmpty()&&stream->bytes.isEmpty()&&stream->frames.size()==8,"metadata index without whole-file load");
    check(stream->frames[7].offset==46&&stream->frames[7].pts==7./25,"random access offset and synthesized time");
    auto stop=std::make_shared<std::atomic_bool>(false);
    check(readRawFrame(stream,7,true,stop).bytes==yuv,"last frame direct seek");
    check(readRawFrame(stream,7,false,stop).bytes.isEmpty(),"thumbnail releases raw frame buffer");
    stop->store(true);check(readRawFrame(stream,7,true,stop).image.isNull(),"canceled read");
    check(detectImportKind(path)==ImportKind::Raw,"raw extension recognized");
    QFile container(dir.filePath("container.yuv"));check(container.open(QIODevice::WriteOnly),"container fixture");container.write(QByteArray::fromHex("0000001866747970"));container.close();check(detectImportKind(container.fileName())==ImportKind::Bitstream,"container signature overrides extension");
    QFile unknown(dir.filePath("data.bin"));check(unknown.open(QIODevice::WriteOnly),"unknown fixture");unknown.write(yuv);unknown.close();check(detectImportKind(unknown.fileName())==ImportKind::Unknown,"unknown requires explicit choice");
    PreviewProvider provider;provider.setStream(stream);int full=-1;int thumbs=0;
    QObject::connect(&provider,&PreviewProvider::rawFrameReady,&provider,[&](int index,const QImage &image,const QByteArray &bytes){full=index;check(image.size()==QSize(2,2)&&bytes==yuv,"async full frame payload");});
    QObject::connect(&provider,&PreviewProvider::thumbnailReady,&provider,[&](int,const QImage &){++thumbs;});
    provider.requestRange(0,7);provider.requestFrame(7);check(waitFor([&]{return full==7;}),"selected raw frame prioritized without FFmpeg");
    provider.requestRange(0,6);check(waitFor([&]{return provider.isIdle();})&&thumbs==8,"visible range async thumbnail queue");
    provider.setRawPlane(1);full=-1;provider.requestFrame(7);check(waitFor([&]{return full==7;}),"cached thumbnail does not suppress full/plane reload");
    provider.requestFrame(0);provider.setStream({});full=-1;
    check(waitFor([&]{return provider.isIdle();})&&full==-1,"reset discards stale work");
    check(file.open(QIODevice::WriteOnly|QIODevice::Truncate),"truncate fixture");file.write("HEAD");file.close();
    check(readRawFrame(stream,7,true,{}).error.contains(QStringLiteral("数据不足")),"changed file yields actionable error");
    qInfo("PASS: eight raw formats, layout, strides, chroma order, alpha, random access, cancellation and lazy preview queue");
}
