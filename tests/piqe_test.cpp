#include "piqe.h"
#include "piqepanel.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <cmath>
#include <functional>
using namespace bitscope;
static void check(bool value,const char *message){if(!value)qFatal("PIQE: %s",message);}
static bool waitFor(const std::function<bool()> &done){QElapsedTimer timer;timer.start();while(!done()&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}return done();}
static QVector<float> pattern(int w,int h){QVector<float> values(w*h);for(int y=0;y<h;++y)for(int x=0;x<w;++x)values[y*w+x]=(x*37+y*71+x*y*13)%256;return values;}
namespace bitscope {
struct PiqePanelTest {
    static void run(const StreamPtr &stream){
        PiqePanel panel;panel.resize(900,540);panel.show();panel.setStream(stream);panel.setFrame(0);
        check(!panel.m_busy&&!panel.m_pending&&panel.m_cache.isEmpty(),"no automatic assessment");
        bool idle=false;panel.setPreviewIdleCheck([&]{return idle;});panel.request();panel.start();
        check(panel.m_pending&&!panel.m_busy,"waits for preview idle");
        panel.setFrame(1);check(!panel.m_pending,"selection cancels pending task");
        panel.setFrame(0);panel.request();idle=true;
        check(waitFor([&]{return !panel.m_pending&&!panel.m_busy;}),"async assessment finishes");
        check(panel.m_cache.size()==1&&panel.m_result->text().contains("96.81"),"result is cached and shown");
        panel.request();check(!panel.m_pending&&!panel.m_busy,"cache avoids repeated work");
        if(!qEnvironmentVariableIsEmpty("BITSCOPE_PIQE_SCREENSHOT"))panel.grab().save(qEnvironmentVariable("BITSCOPE_PIQE_SCREENSHOT"));
        panel.setFrame(1);idle=false;panel.request();panel.hide();check(!panel.m_pending,"leaving tab cancels waiting task");
        panel.show();idle=true;panel.request();panel.start();check(panel.m_busy,"worker launched");
        panel.setStream({});check(waitFor([&]{return !panel.m_busy;}),"active worker cancellation completes");
        check(panel.m_cache.isEmpty()&&!panel.m_compute->isEnabled()&&!panel.m_result->text().contains("96.81"),"old result cannot enter new stream");
        panel.setStream(stream);panel.setFrame(1);panel.request();
        check(waitFor([&]{return !panel.m_pending&&!panel.m_busy;}),"new assessment after cancellation");
        check(panel.m_result->text().contains(QStringLiteral("不适用")),"flat frame is not labeled poor quality");
    }
};
}
void testPiqe(){
    // Golden values independently calculated using full 2D 7x7 convolution,
    // Python statistics.variance and the documented center/surround correction.
    auto r=evaluatePiqe(pattern(32,32),32,32);
    check(r.error.isEmpty()&&std::abs(r.score-96.81384312744854)<1e-7,"32x32 independent numeric golden");
    check(r.blockFlags==QByteArray::fromHex("07050707")&&r.activeBlocks==4&&r.artifactBlocks==3&&r.noiseBlocks==4,"activity/artifact/noise masks");
    check(!r.overlay.isNull()&&r.overlay!=r.picture,"region overlay generated");
    r=evaluatePiqe(pattern(33,35),33,35);
    check(r.error.isEmpty()&&std::abs(r.score-93.18578821196698)<1e-7&&r.blockFlags==QByteArray::fromHex("070505070707070505"),"symmetric odd-size padding golden");
    for(float v:{0.f,128.f,1023.f}){r=evaluatePiqe(QVector<float>(1024,v),32,32);check(r.error.isEmpty()&&std::isnan(r.score)&&r.activeBlocks==0&&!r.notice.isEmpty(),"flat samples are not applicable");}
    auto ten=pattern(32,32);for(float &v:ten)v*=4;
    check(std::abs(evaluatePiqe(ten,32,32).score-96.81384312744854)<1e-7,"high-bit-depth peak normalization");
    auto stop=std::make_shared<std::atomic_bool>(true);
    check(!evaluatePiqe(ten,32,32,stop).error.isEmpty(),"cancel during scoring");
    check(!evaluatePiqe({},8,8).error.isEmpty()&&!evaluatePiqe({},8192,8192).error.isEmpty(),"size guard");
    ten[0]=std::numeric_limits<float>::quiet_NaN();check(!evaluatePiqe(ten,32,32).error.isEmpty(),"invalid sample guard");
    RawVideoFormat f;f.width=f.height=32;QString error;
    QByteArray bytes;for(float v:pattern(32,32))bytes.append(char(int(v)));bytes+=QByteArray(512,char(128));
    check(rawLumaSamples(f,bytes,{},error)==pattern(32,32)&&error.isEmpty(),"native Y without preview conversion");
    QTemporaryDir dir;QFile file(dir.filePath("pattern.i420"));check(file.open(QIODevice::WriteOnly),"fixture open");file.write(bytes+QByteArray(1536,char(128)));file.close();
    const auto stream=openRawVideo(file.fileName(),f);
    const auto native=calculateFramePiqe(stream,0,{},{});
    check(native.error.isEmpty()&&native.frame==0&&native.displayFrame==0&&std::abs(native.score-96.81384312744854)<1e-7,"native pipeline preserves samples");
    check(!calculateFramePiqe(stream,9,{},{}).error.isEmpty(),"invalid frame rejected");
    PiqePanelTest::run(stream);
    if(qEnvironmentVariableIsSet("BITSCOPE_PIQE_BENCHMARK")){
        const auto large=evaluatePiqe(pattern(3840,2160),3840,2160);
        check(large.error.isEmpty()&&large.totalBlocks==32400&&large.picture.width()<=640&&large.picture.height()<=360,"4K full-resolution scoring with bounded diagnostic image");
        qInfo("PIQE 3840x2160 full-resolution scoring: %lld ms",static_cast<long long>(large.elapsedMs));
    }
    qInfo("PASS: PIQE numerical goldens, masks, native pixels, applicability, cancellation and lazy cache");
}
