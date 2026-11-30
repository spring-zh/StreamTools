#include "framepsnr.h"
#include "piqe.h"
#include "qualityorder.h"
#include "psnrpanel.h"
#include "previewprovider.h"
#include "bitstreamparser.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <cmath>
#include <functional>
using namespace bitscope;
static void check(bool value,const char *message){if(!value)qFatal("Frame PSNR: %s",message);}
static bool waitFor(const std::function<bool()> &condition){QElapsedTimer timer;timer.start();while(!condition()&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}return condition();}
static void write(const QString &path,const QByteArray &bytes){QFile file(path);check(file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size(),"fixture write");}
static void appendPicture(const StreamPtr &s,int type,int poc,bool ref=true){
    FrameInfo f;f.index=s->frames.size();f.poc=poc;f.pocValid=true;f.type=(type==5||type>=16)?"I":ref?"P":"B";f.randomAccess=s->frames.isEmpty()||type==5||type>=16;
    NalUnit n;n.index=s->nals.size();n.nalType=type;n.refIdc=ref?1:0;n.hasSlice=true;n.slice.pocLsb=poc;n.slice.pocBits=4;n.slice.avcOrderHeaderValid=true;
    f.nalIndices={n.index};f.sliceNalIndices=f.nalIndices;s->nals.append(n);s->frames.append(f);
}
static void testElementaryOrder(){
    auto s=std::make_shared<StreamInfo>();s->codec=Codec::Hevc;QString error;
    for(int p:{0,4,2,1,3})appendPicture(s,p==0?19:1,p,p==0||p==4);
    appendPicture(s,19,0);appendPicture(s,1,4);appendPicture(s,0,2,false);
    check(qualityElementaryOrder(s,error)==QVector<int>({0,3,2,4,1,5,7,6})&&error.isEmpty(),"HEVC B order and IDR POC reset");
    check(psnrDisplayOrdinal(s,6,error)==7,"second CVS display offset");
    s->nals[5].nalType=21;s->frames[5].poc=8;s->nals[6].nalType=9;s->frames[6].poc=6;s->nals[7].nalType=8;s->frames[7].poc=7;
    check(qualityElementaryOrder(s,error)==QVector<int>({0,3,2,4,1,6,7,5}),"ordinary CRA does not split leading pictures from their CVS");
    s=std::make_shared<StreamInfo>();s->codec=Codec::Hevc;appendPicture(s,21,0);appendPicture(s,9,-2);appendPicture(s,8,-1);appendPicture(s,1,2);
    check(qualityElementaryOrder(s,error)==QVector<int>({0,3}),"CRA-start RASL suppressed, negative POC allowed");
    check(psnrDisplayOrdinal(s,1,error)<0&&error.contains(QStringLiteral("抑制")),"non-output picture reported explicitly");
    s->nals[3].slice.fields.append({"pic_output_flag","false",{}, {}});error.clear();check(qualityElementaryOrder(s,error)==QVector<int>({0}),"pic_output_flag honored");
    s=std::make_shared<StreamInfo>();s->codec=Codec::Avc;
    for(int p:{0,6,2,4,12,8,10,2,14,0}){int i=s->frames.size();appendPicture(s,i==0?5:1,p,i==0||i==1||i==4||i==7);}
    appendPicture(s,5,0);appendPicture(s,1,4);appendPicture(s,1,2,false);error.clear();
    check(qualityElementaryOrder(s,error)==QVector<int>({0,2,3,1,5,6,4,8,9,7,10,12,11})&&error.isEmpty(),"AVC full POC reconstructed across LSB wrap and IDR");
    s->nals[4].slice.mmco5=true;check(qualityElementaryOrder(s,error).isEmpty()&&error.contains("MMCO 5"),"unmapped MMCO reset rejected specifically");s->nals[4].slice.mmco5=false;
    s->nals[3].slice.fieldPicture=true;error.clear();check(qualityElementaryOrder(s,error).isEmpty()&&error.contains(QStringLiteral("场图像")),"field picture guarded");s->nals[3].slice.fieldPicture=false;
    s->nals[2].slice.pocLsb=4;error.clear();check(qualityElementaryOrder(s,error).isEmpty()&&error.contains(QStringLiteral("重复 POC")),"duplicate POC inside CVS guarded");
}
static void testElementaryPixels(const StreamPtr &mp4,const QString &ffmpeg,const QString &directory){
    if(mp4->codec!=Codec::Avc&&mp4->codec!=Codec::Hevc)return;
    const bool avc=mp4->codec==Codec::Avc;const QString path=directory+(avc?"/quality.h264":"/quality.h265");
    QProcess extract;extract.start(ffmpeg,{"-v","error","-i",mp4->filePath,"-map","0:v:0","-c:v","copy","-bsf:v",avc?"h264_mp4toannexb":"hevc_mp4toannexb","-f",avc?"h264":"hevc","-y",path});
    check(extract.waitForFinished(10000)&&extract.exitCode()==0,"extract Annex B without encoding");
    QFile input(path);check(input.open(QIODevice::ReadOnly),"read elementary fixture");const auto bytes=input.readAll();input.close();write(path,bytes+bytes);
    const auto raw=BitstreamParser::parseFile(path);check(raw->error.isEmpty()&&raw->frames.size()==2*mp4->frames.size(),"concatenated elementary CVS parsed");
    QString why;const auto format=psnrNativeFormat(raw,why);check(why.isEmpty()&&format.pixelFormat=="I420","native integration fixture format");
    QProcess reference;reference.start(ffmpeg,{"-v","error","-threads","1","-i",mp4->filePath,"-an","-c:v","rawvideo","-threads","1","-pix_fmt","+","-fps_mode","passthrough","-f","rawvideo","pipe:1"});
    check(reference.waitForFinished(10000)&&reference.exitCode()==0,"native reference decode");const auto pixels=reference.readAllStandardOutput();
    const qint64 frameBytes=rawLayout(format,-1).frameBytes;const auto refPath=directory+(avc?"/avc-reference.yuv":"/hevc-reference.yuv");write(refPath,pixels+pixels);
    bool bSeen=false;
    for(int i=0;i<raw->frames.size();++i){
        const int original=i%mp4->frames.size(),epoch=i/mp4->frames.size();const int expected=psnrDisplayOrdinal(mp4,original,why);
        const auto native=readNativeFrame(raw,i,ffmpeg,{});if(!native.error.isEmpty())qWarning().noquote()<<"Raw quality"<<avc<<i<<native.error;
        check(native.error.isEmpty()&&native.displayFrame==expected+epoch*mp4->frames.size(),"raw POC mapping equals independent MP4 PTS mapping");
        check(native.bytes==pixels.mid(expected*frameBytes,frameBytes),"selected raw B frame native pixels match original MP4 frame");
        if(raw->frames[i].type=="B"&&!bSeen){
            bSeen=true;const auto psnr=calculateFramePsnr(raw,i,refPath,format,0,ffmpeg,{});check(psnr.error.isEmpty()&&std::isinf(psnr.values.overall),"raw B PSNR uses correct reference ordinal");
            const auto piqe=calculateFramePiqe(raw,i,ffmpeg,{});check(piqe.error.isEmpty()&&!piqe.picture.isNull(),"raw B PIQE completes");
        }
    }
    check(bSeen,"fixture really contains B frames");
}
namespace bitscope {
struct FullResolutionTest {
    static void basic(){
        PreviewProvider p;p.setFullResolutionMode([]{return false;});
        auto s=std::make_shared<StreamInfo>();s->width=s->height=32;s->frames.resize(5);p.setStream(s);
        QImage image(32,32,QImage::Format_RGB888);image.fill(Qt::red);
        for(int i=0;i<4;++i)p.cacheFullFrame(i,image);
        check(p.m_fullCache.size()==3&&!p.m_fullCache.contains(0)&&p.m_fullBytes==image.sizeInBytes()*3,"full cache bounded to three frames");
        int ready=-1;QObject::connect(&p,&PreviewProvider::fullFrameReady,&p,[&](int frame,const QImage &){ready=frame;});
        p.requestFrame(1);check(ready==1&&p.isIdle(),"full cache hit emits immediately without decode");
        p.cacheFullFrame(4,image);check(!p.m_fullCache.contains(2)&&p.m_fullCache.contains(1),"full cache uses LRU");
        p.requestFrame(0);p.processQueue();check(!p.m_pending.isEmpty()&&p.m_process.state()==QProcess::NotRunning,"full preview waits for thumbnail idle");
        p.cancelRequests();check(p.isIdle(),"full preview cancellation clears debounce");
        p.setStream({});check(p.m_fullCache.isEmpty()&&p.m_fullBytes==0,"full cache cleared on new file");
    }
    static void real(const StreamPtr &stream,const QString &ffmpeg){
        QProcess reference;
        reference.start(ffmpeg,{"-hide_banner","-nostdin","-v","error","-threads","1","-i",stream->filePath,"-an","-filter_threads","1","-pix_fmt","rgb24","-c:v","rawvideo","-threads","1","-fps_mode","passthrough","-f","rawvideo","pipe:1"});
        check(reference.waitForFinished(15000)&&reference.exitCode()==0,"full preview reference decode");
        const auto pixels=reference.readAllStandardOutput();const qint64 bytes=qint64(stream->width)*stream->height*3;
        PreviewProvider p;bool idle=false;p.setFullResolutionMode([&]{return idle;});p.setStream(stream);
        int ready=-1,mbSignals=0;QString error;QImage image;
        QObject::connect(&p,&PreviewProvider::fullFrameReady,&p,[&](int frame,const QImage &decoded){ready=frame;image=decoded;});
        QObject::connect(&p,&PreviewProvider::previewFailed,&p,[&](int,const QString &why){error=why;});
        QObject::connect(&p,&PreviewProvider::decodedUnitsReady,&p,[&](int,const QVector<DecodedUnitInfo> &){++mbSignals;});
        p.requestFrame(0);p.requestFrame(1);check(p.m_pending.size()==1&&p.m_pending.contains(1),"rapid selection only queues latest full frame");
        p.cancelRequests();idle=true;
        for(int i=stream->frames.size()-1;i>=0;--i){
            ready=-1;error.clear();p.requestFrame(i);
            check(waitFor([&]{return ready==i||!error.isEmpty();}),"full preview completes");
            if(!error.isEmpty())qWarning().noquote()<<"Full-resolution:"<<int(stream->codec)<<i<<error;
            check(error.isEmpty()&&ready==i&&image.size()==QSize(stream->width,stream->height),"full-resolution size and selected identity");
            QString why;const int ordinal=psnrDisplayOrdinal(stream,i,why);
            check(why.isEmpty()&&pixels.size()>=(ordinal+1)*bytes,"full preview reference ordinal");
            const auto *start=reinterpret_cast<const uchar *>(pixels.constData()+ordinal*bytes);
            QImage expected(start,stream->width,stream->height,stream->width*3,QImage::Format_RGB888);
            check(image==expected,"full preview matches whole-file decoded pixels, including B frames");
            check(p.m_fullCache.size()<=3&&p.m_fullBytes<=96*1024*1024,"full preview cache remains bounded");
        }
        check(mbSignals==0,"full preview never requests macroblock debug data");
        p.setStream(stream);ready=-1;p.requestFrame(0);p.processQueue();p.cancelRequests();p.setStream({});
        QApplication::processEvents();check(ready==-1&&p.m_fullCache.isEmpty(),"canceled full decode cannot publish stale image");
    }
};
struct PsnrPanelTest {
    static void run(const QString &path,const RawVideoFormat &f){
        PsnrPanel panel;panel.setStream(openRawVideo(path,f));panel.m_reference=path;panel.m_format=f;panel.setFrame(0);
        check(!panel.m_busy&&!panel.m_pending&&panel.m_cache.isEmpty(),"no automatic work on selection");
        bool idle=false;panel.setPreviewIdleCheck([&]{return idle;});panel.request();
        QElapsedTimer t;t.start();while(t.elapsed()<250){QApplication::processEvents();QThread::msleep(1);}
        check(panel.m_pending&&!panel.m_busy,"PSNR waits for preview queue");
        idle=true;check(waitFor([&]{return !panel.m_pending&&!panel.m_busy;}),"async calculation finishes");
        check(panel.m_cache.size()==1&&panel.m_result->text().contains(QStringLiteral("∞")),"current frame result visible and cached");
        panel.request();check(!panel.m_pending&&!panel.m_busy,"cache hit starts no worker");
        panel.setFrame(1);check(panel.m_result->text().contains(QStringLiteral("尚未计算")),"new frame clears stale display without computing");
        panel.request();panel.setFrame(0);check(!panel.m_pending&&panel.m_result->text().contains(QStringLiteral("∞")),"selection cancels debounce and restores cache");
        panel.m_offset->setValue(1);check(!panel.m_result->text().contains(QStringLiteral("∞")),"alignment offset invalidates displayed result");
        panel.request();check(waitFor([&]{return !panel.m_pending&&!panel.m_busy;}),"offset calculation finishes");
        check(panel.m_result->text().contains(QStringLiteral("参考帧 1")),"explicit display-to-reference mapping");
        panel.setStream({});check(panel.m_cache.isEmpty()&&!panel.m_compute->isEnabled(),"stream reset clears cache and disables compute");
    }
};
}
void testFramePsnr(){
    testElementaryOrder();
    FullResolutionTest::basic();
    RawVideoFormat f;f.width=f.height=2;
    const auto a=QByteArray::fromHex("101010108080"),b=QByteArray::fromHex("111111118080");
    auto result=compareRawFrames(f,a,f,a);check(result.error.isEmpty()&&std::isinf(result.overall),"identical pixels infinite");
    result=compareRawFrames(f,a,f,b);
    check(std::abs(result.db[0]-20*std::log10(255.))<1e-9&&std::isinf(result.db[1]),"known unit luma error");
    check(std::abs(result.overall-10*std::log10(255.*255.*6/4))<1e-9,"overall is sample-weighted MSE not dB mean");
    auto p=f;p.pixelFormat="NV21";check(std::isinf(compareRawFrames(f,a,p,a).overall),"compatible layouts compare same sample values");
    p=f;p.width=4;check(!compareRawFrames(f,a,p,QByteArray(12,0)).error.isEmpty(),"resolution mismatch rejected");
    p=f;p.pixelFormat="P010";QByteArray ten(12,0),other(12,0);
    for(int i=0;i<6;++i){qToLittleEndian<quint16>(512<<6,reinterpret_cast<uchar *>(ten.data())+2*i);qToLittleEndian<quint16>(513<<6,reinterpret_cast<uchar *>(other.data())+2*i);}
    result=compareRawFrames(p,ten,p,other);check(std::abs(result.overall-20*std::log10(1023.))<1e-9,"P010 uses ten-bit peak and high-bit samples");
    p.pixelFormat="RGBA";auto rgb=QByteArray::fromHex("010203ff").repeated(4),alpha=QByteArray::fromHex("01020300").repeated(4);
    result=compareRawFrames(p,rgb,p,alpha);check(std::isinf(result.overall)&&result.db[3]==0,"alpha separate from RGB overall");
    auto stop=std::make_shared<std::atomic_bool>(true);check(!compareRawFrames(f,a,f,b,stop).error.isEmpty(),"calculation cancellation");
    QTemporaryDir dir;const auto path=dir.filePath("reference.i420");write(path,a+b);
    auto raw=openRawVideo(path,f);QString error;
    check(psnrDisplayOrdinal(raw,1,error)==1&&error.isEmpty(),"raw display order");
    auto compare=calculateFramePsnr(raw,0,path,f,1,QString(),{});check(compare.error.isEmpty()&&compare.referenceFrame==1&&std::isfinite(compare.values.overall),"reference offset applied");
    check(!calculateFramePsnr(raw,1,path,f,1,QString(),{}).error.isEmpty(),"reference out of range rejected");
    auto encoded=std::make_shared<StreamInfo>();encoded->codec=Codec::Avc;encoded->containerFile=true;
    for(int i=0;i<3;++i){FrameInfo frame;frame.index=i;frame.randomAccess=i==0;frame.pts=i==1?.08:i==2?.04:0.;encoded->frames<<frame;}
    error.clear();check(psnrDisplayOrdinal(encoded,1,error)==2&&psnrDisplayOrdinal(encoded,2,error)==1,"B frame display order follows PTS not decode index");
    encoded->frames[2].pts=.08;error.clear();check(psnrDisplayOrdinal(encoded,1,error)<0&&!error.isEmpty(),"ambiguous timestamps rejected");
    encoded->containerFile=false;encoded->frames[2].type="B";error.clear();check(psnrDisplayOrdinal(encoded,2,error)<0,"ambiguous reordered elementary stream rejected");
    PsnrPanelTest::run(path,f);
    // Optional integration test uses committed tiny fixtures; no encoding and
    // no package-script hook. Run locally with BITSCOPE_PSNR_FIXTURES set.
    const auto fixtures=qEnvironmentVariable("BITSCOPE_PSNR_FIXTURES");
    if(!fixtures.isEmpty()){
        QFile file(fixtures);check(file.open(QIODevice::ReadOnly),"open integration fixtures");
        const auto files=QJsonDocument::fromJson(file.readAll()).object()["files"].toObject();
        PreviewProvider locator;check(!locator.ffmpegPath().isEmpty(),"integration FFmpeg available");
        for(const auto &key:files.keys()){
            const auto record=files[key].toObject();const auto video=dir.filePath(key+".mp4");write(video,QByteArray::fromBase64(record["base64"].toString().toLatin1()));
            const auto s=BitstreamParser::parseFile(video);check(s->error.isEmpty(),"integration parse MP4");
            testElementaryPixels(s,locator.ffmpegPath(),dir.path());
            FullResolutionTest::real(s,locator.ffmpegPath());
            QString why;const auto format=psnrNativeFormat(s,why);check(why.isEmpty(),"integration native format");
            const auto quality=calculateFramePiqe(s,0,locator.ffmpegPath(),{});
            if(!quality.error.isEmpty())qWarning().noquote()<<key<<quality.error;
            check(quality.error.isEmpty()&&!quality.picture.isNull()&&quality.displayFrame==0,"real codec PIQE native pixel extraction");
            const auto layout=rawLayout(format,-1);const auto reference=dir.filePath(key+".yuv");write(reference,QByteArray(layout.frameBytes*s->frames.size(),0));
            for(int index=0;index<s->frames.size();++index){
                const auto r=calculateFramePsnr(s,index,reference,format,0,locator.ffmpegPath(),{});
                if(!r.error.isEmpty())qWarning().noquote()<<key<<index<<r.error;
                check(r.error.isEmpty()&&std::isfinite(r.values.overall),"real decoder frame selection and original pixels");
            }
        }
    }
    qInfo("PASS: frame PSNR values, weighting, native bit depth, alignment, lazy queue, cancel and cache");
}
