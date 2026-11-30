#include "framepsnr.h"
#include "piqe.h"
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
namespace bitscope {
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
