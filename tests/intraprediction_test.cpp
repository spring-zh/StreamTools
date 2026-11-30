#include "intraprediction.h"
#include "avcmotionprovider.h"
#include "hevccuprovider.h"
#include "av1blockprovider.h"
#include "bitstreamparser.h"
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QDebug>
using namespace bitscope;
static void check(bool ok,const char *message){if(!ok)qFatal("Intra prediction: %s",message);}

void testIntraPrediction(){
    check(avcIntraVisual(4,0).direction==QPointF(0,1),"AVC vertical points from top into block");
    check(avcIntraVisual(8,3).direction.x()<0&&avcIntraVisual(8,3).top,"AVC down-left uses top");
    check(avcIntraVisual(16,2).direction.isNull()&&avcIntraVisual(16,3).direction.isNull(),"DC and plane have no single arrow");
    check(avcIntraVisual(16,2,true).direction==QPointF(0,1),"chroma syntax numbering differs from luma");
    check(hevcIntraVisual(26).direction==QPointF(0,32)&&hevcIntraVisual(10).direction==QPointF(32,0),"HEVC vertical/horizontal");
    check(hevcIntraVisual(18).direction==QPointF(32,32)&&hevcIntraVisual(34).direction==QPointF(-32,32),"HEVC angular sign");
    check(hevcIntraVisual(36).direction.isNull()&&hevcIntraVisual(-2).direction.isNull(),"DM/PCM not fabricated directions");
    Av1CodingBlockInfo a;a.predictionMode="D45 PRED";
    check(av1IntraVisual(a).direction.isNull(),"old AV1 helper cannot claim exact angle");
    a.intraAngleDelta=2;a.filterIntraMode=-1;a.paletteSize=0;
    check(av1IntraVisual(a).name.contains("51°")&&av1IntraVisual(a).direction.x()<0,"AV1 angle delta applied");
    a.filterIntraMode=1;check(av1IntraVisual(a).direction.isNull(),"filter intra is not directional");
    a.paletteSize=3;check(av1IntraVisual(a).name.contains("Palette"),"palette override");
    QString error,intraError;QVector<IntraPredictionInfo> intra;
    AvcMotionProvider::parseOutput("BSMV1 3 32 32 0\n",3,error,&intra,&intraError);
    check(error.isEmpty()&&!intraError.isEmpty(),"legacy helper keeps MV and reports missing intra");
    const QByteArray header="BSMV1 3 32 32 0\nBSINTRA1 ";
    AvcMotionProvider::parseOutput(header+"2\n0 0 8 8 3 2\n8 0 8 8 7 2\n",3,error,&intra,&intraError);
    check(error.isEmpty()&&intraError.isEmpty()&&intra.size()==2&&intra[1].mode==7,"subblock records preserved");
    for(const auto &bad:{QByteArray("2\n0 0 16 16 0 0\n0 0 4 4 1 0\n"),QByteArray("1\n0 0 8 8 9 0\n"),QByteArray("1\n0 0 4 4 0\n"),QByteArray("1\n40 0 4 4 0 0\n")}){
        AvcMotionProvider::parseOutput(header+bad,3,error,&intra,&intraError);check(!error.isEmpty()&&intra.isEmpty(),"invalid/overlap/truncated intra rejected atomically");
    }
    // Real codecs are opt-in; never encode video during packaging or unit tests.
    const QString fixtures=qEnvironmentVariable("BITSCOPE_INTRA_FIXTURES");if(fixtures.isEmpty())return;
    QFile json(fixtures);check(json.open(QIODevice::ReadOnly),"open codec fixture JSON");
    const auto files=QJsonDocument::fromJson(json.readAll()).object()["files"].toObject();
    QTemporaryDir dir;
    for(const QString codec:{QString("h264"),QString("hevc"),QString("av1")}){
        QFile f(dir.filePath(codec+".mp4"));check(f.open(QIODevice::WriteOnly),"create codec fixture");f.write(QByteArray::fromBase64(files[codec].toObject()["base64"].toString().toLatin1()));f.close();
        auto stream=BitstreamParser::parseFile(f.fileName());check(stream->error.isEmpty()&&!stream->frames.isEmpty(),"parse codec fixture");
        for(int target:{0,int(stream->frames.size()-1)}){
            QEventLoop loop;QTimer timer;timer.setSingleShot(true);QObject::connect(&timer,&QTimer::timeout,&loop,&QEventLoop::quit);
            bool done=false;QString failure;
            AvcMotionProvider avc;HevcCuProvider hevc;Av1BlockProvider av1;
            if(codec=="h264"){
                avc.setStream(stream);
                QObject::connect(&avc,&AvcMotionProvider::intraReady,&loop,[&](int i,const QVector<IntraPredictionInfo> &b,const QString &e){
                    check(i==target,"AVC target identity across reordering");failure=e;
                    if(target==0){qint64 area=0;for(const auto &block:b)area+=block.width*block.height;check(area==stream->width*stream->height,"IDR intra blocks cover picture exactly");}
                    qInfo()<<"AVC intra target"<<i<<"subblocks"<<b.size();
                });
                QObject::connect(&avc,&AvcMotionProvider::ready,&loop,[&]{done=true;loop.quit();});
                QObject::connect(&avc,&AvcMotionProvider::unavailable,&loop,[&](int,const QString &e){failure=e;loop.quit();});
                avc.requestFrame(target);
            }else if(codec=="hevc"){
                hevc.setStream(stream);
                QObject::connect(&hevc,&HevcCuProvider::codingUnitsReady,&loop,[&](int i,const QVector<HevcCodingUnitInfo> &units){
                    if(i!=target)return;int count=0;
                    for(const auto &u:units){check(u.intraPredictionsReady,qPrintable(u.intraPredictionsError));count+=u.intraPredictions.size();}
                    if(target==0)check(count>0,"HEVC IDR has intra PU modes");
                    qInfo()<<"HEVC intra target"<<i<<"PUs"<<count;done=true;loop.quit();
                });
                QObject::connect(&hevc,&HevcCuProvider::codingUnitsUnavailable,&loop,[&](int,const QString &e){failure=e;loop.quit();});
                hevc.requestFrame(target);
            }else{
                av1.setStream(stream);
                QObject::connect(&av1,&Av1BlockProvider::codingBlocksReady,&loop,[&](int i,const QVector<Av1CodingBlockInfo> &blocks){
                    if(i!=target)return;
                    for(const auto &b:blocks)if(b.referenceFrames.contains("INTRA FRAME"))check(b.intraAngleDelta!=99&&b.filterIntraMode!=-2&&b.paletteSize>=0,"AV1 actual angle/filter/palette available");
                    qInfo()<<"AV1 intra target"<<i<<"blocks"<<blocks.size();done=true;loop.quit();
                });
                QObject::connect(&av1,&Av1BlockProvider::codingBlocksUnavailable,&loop,[&](int,const QString &e){failure=e;loop.quit();});
                av1.requestFrame(target);
            }
            timer.start(30000);loop.exec();
            check(done&&failure.isEmpty(),qPrintable(codec+": "+failure+(!done?" (no result)":"")));
        }
    }
}
