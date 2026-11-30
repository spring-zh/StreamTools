#include "mainwindow.h"
#include "previewprovider.h"
#include "frametablemodel.h"
#include "hevccuprovider.h"
#include "av1blockprovider.h"
#include "platformwindow.h"
#include "avclearning.h"
#include "macroblockview.h"
#include "avcmotionprovider.h"
#include "psnrpanel.h"
#include "piqepanel.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QTabWidget>
#include <QElapsedTimer>
#include <QThread>
#include <QMouseEvent>
#include <QPainter>
#include <QLayout>
#include <QScreen>
#include <QComboBox>
#include <QSpinBox>
#include <QTableView>
#include <QTemporaryDir>
#include <QtConcurrent>

void testRawVideo();
void testFramePsnr();
void testPiqe();
bitscope::StreamPtr testAvcMmco();
void testIntraPrediction();

static void require(bool condition, const char *message)
{
    if (!condition) qFatal("Preview diagnostics: %s", message);
}

namespace bitscope {
struct HevcMotionTest {
    static void run() {
        HevcCuProvider provider;
        auto stream = std::make_shared<StreamInfo>();
        stream->codec = Codec::Hevc; stream->width = stream->height = 64;
        stream->primarySpsId = 0; stream->sps[0].ctbSize = 64;
        provider.setStream(stream);
        provider.m_activeDirectory = provider.m_temp.path();
        const auto write = [&](const char *name, const QByteArray &bytes) {
            QFile f(provider.m_temp.filePath(QString::fromLatin1(name)));
            require(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "HEVC fixture write");
        };
        write("decoder_cupu.txt", "<7,0> 4\n");
        write("decoder_pred.txt", "<7,0> 1 1\n");
        write("decoder_mv.txt", "<7,0> 1 6 -3 8 2 9 12 -4\n");
        auto result = provider.parseOutput(nullptr);
        require(result.frames.size() == 1 && result.frames[0].size() == 1, "HEVC CU fixture parsed");
        const auto &cu = result.frames[0][0];
        require(cu.motionVectorsReady && cu.motionVectors.size() == 2, "HEVC per-PU directions parsed");
        require(cu.motionVectors[0].height == 16 && cu.motionVectors[1].height == 48
            && cu.motionVectors[1].centerY == 40 && cu.motionVectors[1].list == 1
            && cu.motionVectors[0].referencePoc == 6 && cu.motionVectors[0].dx() == -.75,
            "asymmetric PU geometry, reference POC, list and quarter-pixel precision");
        write("decoder_cupu.txt", "<7,0> 0\n");
        write("decoder_mv.txt", "<7,0> 3 6 0 0 9 1 -1\n");
        result = provider.parseOutput(nullptr);
        require(result.frames[0][0].motionVectors.size() == 2 && result.frames[0][0].motionVectors[1].dy() == -.25,
            "bidirectional HEVC PU preserves zero and fractional vectors");
        write("decoder_mv.txt", "<8,0> 3 6 0 0 9 1 -1\n");
        result = provider.parseOutput(nullptr);
        require(!result.frames[0][0].motionVectorsReady, "wrong POC motion rejected");
        write("decoder_mv.txt", "<7,0> 3 6 0 0 9 1\n");
        result = provider.parseOutput(nullptr);
        require(!result.frames[0][0].motionVectorsReady && result.frames[0][0].motionVectors.isEmpty(), "truncated motion does not leak partial vectors");
        write("decoder_mv.txt", "<7,0> bad 0\n");
        result = provider.parseOutput(nullptr);
        require(!result.frames[0][0].motionVectorsReady, "malformed motion rejected");
        for (int mode = 0; mode < 8; ++mode) {
            const int count = mode == 0 ? 1 : mode == 3 ? 4 : 2;
            write("decoder_cupu.txt", "<7,0> " + QByteArray::number(mode) + "\n");
            write("decoder_mv.txt", "<7,0> " + QByteArray("1 6 0 0 ").repeated(count) + "\n");
            result = provider.parseOutput(nullptr);
            const auto &vectors = result.frames[0][0].motionVectors;
            require(result.frames[0][0].motionVectorsReady && vectors.size() == count, "every HEVC partition parsed");
            int area = 0;
            for (const auto &v : vectors) area += v.width * v.height;
            require(area == 64 * 64, "PU regions cover coded CU");
        }
        write("decoder_cupu.txt","<7,0> 3\n");write("decoder_pred.txt","<7,0> 2 2 2 2\n");
        write("decoder_intra.txt","<7,0> 26 36 10 36 0 36 1 36\n");
        result=provider.parseOutput(nullptr);
        const auto blocks=result.frames[0][0].intraPredictions;
        require(result.frames[0][0].intraPredictionsReady&&blocks.size()==4&&blocks[1].x==32&&blocks[2].y==32
            &&blocks[0].mode==26&&blocks[0].chromaMode==36,"HEVC intra per-PU modes and Z-order geometry");
        write("decoder_intra.txt","<8,0> 26 36 10 36 0 36 1 36\n");result=provider.parseOutput(nullptr);
        require(!result.frames[0][0].intraPredictionsReady&&result.frames[0][0].intraPredictions.isEmpty(),"wrong POC intra rejected");
        write("decoder_intra.txt","<7,0> 26 36 10\n");result=provider.parseOutput(nullptr);
        require(!result.frames[0][0].intraPredictionsReady&&result.frames[0][0].intraPredictions.isEmpty(),"partial intra does not leak");
        write("decoder_cupu.txt","<7,0> 0\n");write("decoder_pred.txt","<7,0> 2\n");write("decoder_intra.txt","<7,0> -2 -2\n");result=provider.parseOutput(nullptr);
        require(result.frames[0][0].intraPredictionsReady&&result.frames[0][0].intraPredictions[0].mode==-2,"PCM has explicit non-prediction marker");
    }
};
// Offscreen Qt does not provide NSView/HWND handles. Native title-bar behavior
// has its own window-chrome test; this test exercises the real status UI only.
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
void configurePlatformWindow(QWidget *) {}
#endif
#ifdef Q_OS_WIN
bool handlePlatformWindowEvent(QWidget *, void *, qintptr *) { return false; }
#endif

struct PreviewProviderDiagnosticsTest {
    static void run()
    {
        PreviewProvider provider;
        provider.m_activeStart = 10;
        provider.m_activeEnd = 12;
        provider.m_activeRequested = {12};
        provider.m_activeOutputOrder = {10, 11, 12};
        provider.m_activeInput = provider.m_temp.filePath("input with spaces.h265");
        provider.m_activePrefix = provider.m_temp.filePath("preview_");
        provider.m_process.setProgram("/tools with spaces/ffmpeg");
        provider.m_process.setArguments({"-i", provider.m_activeInput});
        const QString debug = QStringLiteral("FFmpeg banner\n")
            + QStringLiteral("macroblock row\n").repeated(2000)
            + QStringLiteral("Error opening output: Permission denied\n0 decoding errors\n"
                             "Input stream #0:0: 25 packets read; 23 frames decoded; 0 decode errors;\n"
                             "muxing overhead: unknown\n");
        const QString reason = provider.failureReason(QStringLiteral("退出码 1"), debug);
        require(reason.section('\n', 0, 0).contains("Permission denied"), "key error precedes debug log");
        require(reason.contains("F10–F12") && reason.contains("/tools with spaces/ffmpeg"), "decode context retained");
        require(reason.size() < 3000 && !reason.contains("FFmpeg banner"), "macroblock logs bounded");

        QString failure;
        int failures = 0, idle = 0;
        QObject::connect(&provider, &PreviewProvider::previewFailed, &provider, [&](int frame, const QString &error) {
            require(frame == 12, "failure frame mapping");
            failure = error;
            ++failures;
        });
        QObject::connect(&provider, &PreviewProvider::queueIdle, &provider, [&] { ++idle; });
        provider.processFinished(0, QProcess::NormalExit);
        require(failures == 1 && failure.contains(QStringLiteral("未生成 F12"))
                && failure.contains("00002.jpg") && failure.contains(QStringLiteral("无 stderr")), "missing JPEG with successful exit");
        require(idle == 1 && provider.m_failed.contains(12), "missing JPEG completes queue");

        provider.m_activePrefix = provider.m_temp.filePath("corrupt_");
        QFile corrupt(provider.m_activePrefix + "00002.jpg");
        require(corrupt.open(QIODevice::WriteOnly), "create corrupt image fixture");
        corrupt.write("not a JPEG");
        corrupt.close();
        provider.processFinished(0, QProcess::NormalExit);
        require(failure.contains(QStringLiteral("图片读取失败")) && failure.contains(QStringLiteral("10 字节")), "corrupt JPEG differs from missing file");
        provider.m_activeOutputOrder.clear();
        provider.processFinished(0, QProcess::NormalExit);
        require(failure.contains(QStringLiteral("不在当前解码段的输出映射")), "suppressed output mapping diagnosed");
        provider.processFinished(9, QProcess::CrashExit);
        require(failure.contains(QStringLiteral("异常终止")) && failure.contains(QStringLiteral("退出码 9")), "process crash diagnosed");
        provider.processError(QProcess::FailedToStart);
        require(failure.contains(QStringLiteral("无法启动")) && idle == 5, "launch failure finishes queue");
        const int previousFailures = failures;
        provider.m_cancelled = true;
        provider.processFinished(9, QProcess::CrashExit);
        require(failures == previousFailures, "user cancellation is not an error");
        provider.m_stream = std::make_shared<StreamInfo>();
        provider.m_stream->codec = Codec::Mpeg4Visual;
        provider.m_processIoError.clear();
        provider.m_activeOutputOrder = {12};
        provider.m_activePrefix = provider.m_temp.filePath("missing_mpeg4_");
        provider.processFinished(0, QProcess::NormalExit);
        require(failure.contains(QStringLiteral("输出帧数不匹配")), "unexpected MPEG-4 drops fail instead of misbinding frames");
    }
};

struct MainWindowStatusTest {
    static void sliceOverlayColors(){
        for(Codec codec:{Codec::Avc,Codec::Hevc}){
            auto stream=std::make_shared<StreamInfo>();stream->codec=codec;stream->width=stream->height=32;
            FrameInfo f;f.index=0;f.unitSize=16;f.unitColumns=f.unitRows=2;f.motionVectorsReady=true;
            f.regions={{0,0,2,"P",-1},{1,2,4,"P",-1}};stream->frames={f};
            MacroblockView view;view.resize(640,640);view.setStream(stream);view.setFrame(0);view.setGridVisible(false);
            QImage image(32,32,QImage::Format_RGB32);image.fill(QColor("#404040"));view.setFrameImage(0,image);
            const auto render=[&]{QImage result(view.size(),QImage::Format_RGB32);result.fill(Qt::black);view.render(&result);return result;};
            const auto picture=view.pictureRect();
            const QPoint a=(picture.topLeft()+QPointF(picture.width()*.25,picture.height()*.25)).toPoint();
            const QPoint b=(picture.topLeft()+QPointF(picture.width()*.25,picture.height()*.75)).toPoint();
            const auto colored=render();require(colored.pixelColor(a)!=colored.pixelColor(b),"same P type different slices have different overlay colors");
            require(render()==colored,"slice colors stable across repaints");
            for(const QString &type:{QStringLiteral("I"),QStringLiteral("P"),QStringLiteral("B")})
                require(view.regionColor(type,0)!=view.regionColor(type,1),"all prediction types support per-slice colors");
            view.setSliceOverlayVisible(false);const auto disabled=render();
            stream->frames[0].regions.clear();require(render()==disabled,"disabled slice overlay hides both tint and boundary lines");
            stream->frames[0].regions={{0,0,4,"P",-1}};view.setSliceOverlayVisible(true);
            const auto single=render();require(single.pixelColor(a)==single.pixelColor(b),"single slice retains uniform type tint");
            require(view.regionColor("P")==QColor(88,166,255,72),"single slice P color unchanged");
        }
    }
    static void predictionGrid(){
        auto stream=std::make_shared<StreamInfo>();stream->codec=Codec::Avc;stream->width=stream->height=32;
        FrameInfo f;f.index=0;f.unitSize=16;f.unitColumns=f.unitRows=2;f.motionVectorsReady=true;
        for(int y=0;y<16;y+=4)for(int x=0;x<16;x+=4){
            f.intraByMacroblock[0].append(f.intraPredictions.size());
            f.intraPredictions.append({x,y,4,4,2,0});
        }
        f.intraPredictions.append({0,16,8,8,0,0});
        MotionVectorInfo v;v.width=v.height=4;v.centerX=18;v.centerY=2;
        f.motionVectors={v,v};f.motionByMacroblock[1]={0,1};
        stream->frames={f,FrameInfo{}};
        MacroblockView view;view.resize(640,640);view.setStream(stream);view.setFrame(0);
        QImage image(32,32,QImage::Format_RGB32);image.fill(Qt::black);view.setFrameImage(0,image);
        require(!view.m_avcIntraGrid.contains(4)&&view.m_avcIntraGrid.contains(8),"only larger intra grids cached globally");
        require(view.m_avcIntraGrid[16].elementCount()==5,"intra 4x4 siblings collapse to one 16x16 outline");
        require(view.m_avcIntraGrid[8].elementCount()==25,"four deduplicated 8x8 groups plus actual intra 8x8 block");
        require(!view.m_avcInterGrid.contains(4)&&view.m_avcInterGrid[8].elementCount()==5,"inter 4x4 and duplicate L0/L1 retain one parent 8x8 outline");
        const auto render=[&]{
            QImage result(320,320,QImage::Format_RGB32);result.fill(Qt::black);
            QPainter painter(&result);view.paintPredictionGrid(painter,QRectF(0,0,320,320));
            view.paintIntraOverlay(painter,QRectF(0,0,320,320));return result;
        };
        const auto idle=render();
        require(idle.pixelColor(40,20)==QColor(Qt::black)&&idle.pixelColor(200,20)==QColor(Qt::black),"fine intra/inter edges hidden without hover");
        require(idle.pixelColor(160,100)!=QColor(Qt::black),"intra 4x4 parent 16x16 outline visible without hover");
        require(idle.pixelColor(80,20)!=QColor(Qt::black)&&idle.pixelColor(20,80)!=QColor(Qt::black),
            "intra 4x4 regions retain both 8x8 grouping lines without hover");
        require(idle.pixelColor(240,20)!=QColor(Qt::black),"inter 4x4 parent 8x8 outline visible without hover");
        require(idle.pixelColor(80,180)!=QColor(Qt::black),"8x8 grid visible without hover");
        view.m_hover={0,0};view.m_hoverPosition={-1,-1};const auto intra=render();
        require(intra.pixelColor(40,20)!=QColor(Qt::black)&&intra.pixelColor(200,20)==QColor(Qt::black),"hover reveals only local intra 4x4 grid");
        view.m_hover={1,0};const auto inter=render();
        require(inter.pixelColor(40,20)==QColor(Qt::black)&&inter.pixelColor(200,20)!=QColor(Qt::black),"hover switches local 4x4 grid to inter MB");
        view.m_hover={-1,-1};require(render()==idle,"leaving restores coarse grid");
        view.setFrame(1);require(view.m_avcIntraGrid.isEmpty()&&view.m_avcInterGrid.isEmpty(),"frame switch clears cached grid");
        int requests=0;QObject::connect(&view,&MacroblockView::motionRequested,[&](int){++requests;});
        view.show();QApplication::processEvents();require(requests==0,"no grid decode before preview");
        view.setGridVisible(false);view.setFrameImage(1,image);require(requests==0,"disabled grid does not request decode");
        view.setGridVisible(true);require(requests==1,"visible preview requests debounced grid data");
        view.hide();view.setFrameImage(1,image);require(requests==1,"hidden preview does not request decode");
    }
    static void intraHover(){
        auto stream=std::make_shared<StreamInfo>();stream->codec=Codec::Avc;stream->width=stream->height=32;
        FrameInfo f;f.index=0;f.unitSize=16;f.unitColumns=f.unitRows=2;f.decodedUnitsReady=f.motionVectorsReady=true;
        f.decodedUnits.resize(4);for(auto &u:f.decodedUnits){u.decoderType="i";u.qp=24;}
        f.intraPredictions={{0,0,8,8,0,0},{8,0,8,8,1,0},{0,8,8,8,2,0},{8,8,8,8,3,0}};f.intraByMacroblock[0]={0,1,2,3};stream->frames={f};
        MacroblockView view;view.resize(900,640);view.setStream(stream);view.setFrame(0);
        QImage image(32,32,QImage::Format_RGB32);image.fill(QColor("#334458"));view.setFrameImage(0,image);view.show();QApplication::processEvents();
        auto hover=[&](int x,int y){const auto rect=view.pictureRect();const QPointF p(rect.x()+rect.width()*x/32.,rect.y()+rect.height()*y/32.);
            QMouseEvent e(QEvent::MouseMove,p,view.mapToGlobal(p.toPoint()),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&view,&e);QApplication::processEvents();};
        hover(3,3);require(view.m_hoverBubble->text().contains("Vertical")&&view.m_hoverBubble->text().contains("8×8"),"hover reads actual intra subblock");
        hover(11,3);require(view.m_hoverBubble->text().contains("Horizontal"),"same macroblock switches intra direction per subblock");
        hover(3,11);require(view.m_hoverBubble->text().contains("DC"),"non-directional DC explicitly named");
        hover(11,11);
        const auto capture=qEnvironmentVariable("BITSCOPE_INTRA_SCREENSHOT");if(!capture.isEmpty()){view.grab().save(capture);view.m_hoverBubble->grab().save(capture+".bubble.png");}
        hover(20,20);require(view.hoveredIntraBlocks().isEmpty(),"moving away does not retain old intra overlay");
        view.close();
    }
    static void mmcoUi(const StreamPtr &stream) {
        MainWindow window;
        window.m_stream=stream;
        window.showFrame(0);
        require(window.m_referenceMarking->topLevelItemCount()==1,"MMCO group per slice");
        auto *root=window.m_referenceMarking->topLevelItem(0);
        require(root->text(3).contains("MMCO 5"),"MMCO reset summary visible");
        require(root->childCount()==9,"nal_ref_idc, mode and seven operations visible");
        require(root->child(4)->childCount()==2,"MMCO 3 contains both operands");
        if(!qEnvironmentVariableIsEmpty("BITSCOPE_MMCO_SCREENSHOT")){
            window.resize(1500,900);window.m_model->setStream(stream);
            window.m_tabs->setCurrentWidget(window.m_slicePage);window.show();QApplication::processEvents();
            require(window.grab().save(qEnvironmentVariable("BITSCOPE_MMCO_SCREENSHOT")),"MMCO screenshot");
        }
        window.showNal(stream->frames.first().sliceNalIndices.first());
        require(window.m_referenceMarking->topLevelItemCount()==1,"NAL mode contains marking details");
        window.clearDetails("test");
        require(window.m_referenceMarking->topLevelItemCount()==0,"clear stale marking tree");
    }
    static void fullPreviewUi(){
        MainWindow window;window.m_currentFrame=0;window.m_macroView->setFrame(0);
        auto *pictureLayout=window.m_macroView->parentWidget()->layout();
        require(pictureLayout->indexOf(window.m_previewQuality)==pictureLayout->indexOf(window.m_macroView)+1,
            "preview quality is directly below picture");
        require(pictureLayout->itemAt(pictureLayout->count()-1)->widget()==window.m_previewQuality,
            "quality replaces old bottom hover hint");
        require(!window.m_previewQuality->wordWrap(),"preview footer stays on one line");
        require(window.m_table->columnWidth(2)==133,"frame type column narrowed by 30 percent");
        QImage small(320,180,QImage::Format_RGB32),large(1920,1080,QImage::Format_RGB32);small.fill(Qt::blue);large.fill(Qt::green);
        window.m_previews->thumbnailReady(0,small);require(window.m_macroView->m_image.size()==small.size(),"thumbnail shown immediately");
        window.m_fullPreviews->fullFrameReady(0,large);require(window.m_macroView->m_image.size()==large.size(),"selected full frame replaces thumbnail");
        const QString quality=window.m_previewQuality->text();
        window.m_macroView->unitHovered(QStringLiteral("test block"));window.m_macroView->unitHovered({});
        require(window.m_previewQuality->text()==quality,"hover cannot replace resolution footer");
        window.m_previews->thumbnailReady(0,small);require(window.m_macroView->m_image.size()==large.size(),"late thumbnail cannot downgrade full image");
        require(window.m_model->thumbnail(0).size()==small.size(),"list still holds small thumbnail");
        window.m_fullPreviews->fullFrameReady(1,small);require(window.m_macroView->m_image.size()==large.size(),"stale frame cannot replace current image");
        window.m_fullPreviews->previewFailed(0,QStringLiteral("test detail"));require(window.m_macroView->m_image.size()==large.size()&&window.m_previewQuality->toolTip()=="test detail","full failure preserves existing image with reason");
        window.m_macroView->setFrame(1);window.m_previews->thumbnailReady(1,small);require(window.m_macroView->m_image.size()==small.size(),"new selection resets quality guard");
        const QString media=qEnvironmentVariable("BITSCOPE_FULL_UI_MEDIA");
        if(!media.isEmpty()){
            window.resize(1280,850);window.show();window.openFile(media);
            QElapsedTimer timer;timer.start();
            while(!window.m_macroView->m_fullResolution&&timer.elapsed()<20000){QApplication::processEvents();QThread::msleep(1);}
            require(window.m_macroView->m_fullResolution,"actual window upgrades selected frame to native resolution");
            require(window.m_model->thumbnail(window.m_currentFrame).width()==320,"actual list remains thumbnail-sized");
            QApplication::processEvents();
            const auto path=qEnvironmentVariable("BITSCOPE_FULL_UI_SCREENSHOT");if(!path.isEmpty())require(window.grab().save(path),"full resolution window screenshot");
            window.m_tabs->setCurrentWidget(window.m_summary);window.m_tabs->setCurrentIndex(0);
            require(window.m_macroView->m_fullResolution,"tab return restores full cached image");
            window.close();
        }
    }
    static void qualityUi(){
        QTemporaryDir dir;QFile file(dir.filePath("quality.i420"));QByteArray bytes;
        for(int y=0;y<32;++y)for(int x=0;x<32;++x)bytes.append(char((x*37+y*71+x*y*13)%256));
        bytes+=QByteArray(512,char(128));require(file.open(QIODevice::WriteOnly),"quality fixture");file.write(bytes);file.close();
        RawVideoFormat format;format.width=format.height=32;const auto stream=openRawVideo(file.fileName(),format);
        MainWindow window;window.resize(1280,850);window.show();window.m_watcher.setFuture(QtConcurrent::run([stream]{return stream;}));
        QElapsedTimer timer;timer.start();while((window.m_stream!=stream||!window.m_previews->isIdle())&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}
        require(window.m_stream==stream,"quality file loaded");
        auto *tabs=window.findChild<QTabWidget *>("qualityAssessmentTabs");window.m_tabs->setCurrentWidget(tabs);tabs->setCurrentIndex(1);QApplication::processEvents();
        auto *result=window.m_piqe->findChild<QLabel *>("piqeResult");
        require(result->text().contains(QStringLiteral("尚未评估")),"quality tab activation does not decode");
        window.m_piqe->findChild<QPushButton *>("piqeCompute")->click();timer.restart();
        while(!result->text().contains("96.81")&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}
        require(result->text().contains("96.81")&&result->text().contains(QStringLiteral("活动块 4 / 4")),"quality page end-to-end result");
        QApplication::processEvents();
        if(!qEnvironmentVariableIsEmpty("BITSCOPE_QUALITY_SCREENSHOT"))window.grab().save(qEnvironmentVariable("BITSCOPE_QUALITY_SCREENSHOT"));
        tabs->setCurrentIndex(0);tabs->setCurrentIndex(1);require(result->text().contains("96.81"),"return to quality tab retains cached result");
        window.close();
    }
    static void qualityRawUi(){
        const auto media=qEnvironmentVariable("BITSCOPE_QUALITY_UI_MEDIA");if(media.isEmpty())return;
        MainWindow window;window.resize(1400,900);window.show();window.openFile(media);
        QElapsedTimer timer;timer.start();while(!window.m_stream&&timer.elapsed()<15000){QApplication::processEvents();QThread::msleep(1);}
        require(window.m_stream&&!window.m_stream->containerFile&&window.m_stream->frames.size()>2,"raw quality UI media loaded");
        window.selectFrame(2);auto *tabs=window.findChild<QTabWidget *>("qualityAssessmentTabs");window.m_tabs->setCurrentWidget(tabs);tabs->setCurrentIndex(1);QApplication::processEvents();
        require(window.m_stream->frames[2].type=="B","raw quality UI selects a real B frame");
        auto *label=window.m_piqe->findChild<QLabel *>("piqeResult");window.m_piqe->findChild<QPushButton *>("piqeCompute")->click();timer.restart();
        while(!label->text().contains(QStringLiteral("已缓存"))&&!label->text().contains(QStringLiteral("评估未完成"))&&timer.elapsed()<20000){QApplication::processEvents();QThread::msleep(1);}
        if(!label->text().contains(QStringLiteral("已缓存")))qWarning().noquote()<<label->text();
        require(label->text().contains(QStringLiteral("已缓存")),"raw B PIQE UI computes instead of rejecting");
        QApplication::processEvents();const auto path=qEnvironmentVariable("BITSCOPE_QUALITY_UI_SCREENSHOT");if(!path.isEmpty())require(window.grab().save(path),"raw B quality screenshot");window.close();
    }
    static void rawImport() {
        QTemporaryDir dir;QFile file(dir.filePath("test.i420"));
        require(file.open(QIODevice::WriteOnly),"raw UI fixture");file.write(QByteArray::fromHex("10eb51818080").repeated(4));file.close();
        MainWindow window;window.resize(1280,850);window.show();
        const auto previous=window.m_stream;
        QTimer::singleShot(0,[&]{auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());require(d&&d->objectName()=="rawImportDialog","raw settings before import");d->reject();});
        window.openFile(file.fileName());require(window.m_stream==previous&&window.m_lastPath.isEmpty(),"cancel preserves document");
        QTimer::singleShot(0,[&]{auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());require(d!=nullptr,"raw dialog");d->findChild<QSpinBox *>("rawWidth")->setValue(2);d->findChild<QSpinBox *>("rawHeight")->setValue(2);if(!qEnvironmentVariableIsEmpty("BITSCOPE_RAW_SCREENSHOT"))d->grab().save(qEnvironmentVariable("BITSCOPE_RAW_SCREENSHOT")+"-dialog.png");d->accept();});
        window.openFile(file.fileName());
        QElapsedTimer timer;timer.start();
        while((!window.m_stream||window.m_macroView->m_rawBytes.isEmpty())&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}
        require(window.m_stream&&window.m_stream->codec==Codec::Raw&&window.m_stream->frames.size()==4,"raw accepted import");
        auto *quality=window.findChild<QTabWidget *>("qualityAssessmentTabs");
        require(quality&&quality->count()==2&&quality->widget(0)->isAncestorOf(window.m_psnr)&&quality->widget(1)->isAncestorOf(window.m_piqe),"quality tab contains both assessment modes");
        require(window.m_tabs->tabText(window.m_tabs->indexOf(quality))==QStringLiteral("画质评估")&&!window.m_summary->isAncestorOf(window.m_psnr),"PSNR moved out of summary");
        require(window.m_macroView->m_rawBytes.size()==6&&!window.m_macroView->m_image.isNull(),"raw selected full image");
        require(!window.m_tabs->isTabVisible(window.m_tabs->indexOf(window.m_slicePage))&&!window.m_tabs->isTabVisible(window.m_tabs->indexOf(window.m_cuTree)),"raw hides encoded-only panels");
        require(window.m_table->isColumnHidden(4)&&window.m_rawPlane->count()==4,"raw hides POC and exposes planes");
        require(window.m_macroView->blockDetails(0).contains("Y 16"),"pixel tooltip uses original sample");
        const auto original=window.m_stream;
        QTimer::singleShot(0,[&]{qobject_cast<QDialog *>(QApplication::activeModalWidget())->reject();});window.openFile(file.fileName());require(window.m_stream==original,"reconfigure cancel retains raw image");
        if(!qEnvironmentVariableIsEmpty("BITSCOPE_RAW_SCREENSHOT"))window.grab().save(qEnvironmentVariable("BITSCOPE_RAW_SCREENSHOT"));
        if(!qEnvironmentVariableIsEmpty("BITSCOPE_PSNR_SCREENSHOT")){
            window.m_tabs->setCurrentIndex(window.m_tabs->count()-1);
            QApplication::processEvents();window.grab().save(qEnvironmentVariable("BITSCOPE_PSNR_SCREENSHOT"));
        }
        window.m_mode->setCurrentIndex(1);require(window.m_mode->currentIndex()==0&&window.m_model->mode()==FrameTableModel::Mode::Frames,"raw cannot enter NAL view via shortcut");
        // Exercise the normal completion path when returning to an encoded file.
        auto encoded=std::make_shared<StreamInfo>();encoded->codec=Codec::Hevc;
        window.m_currentFrame=-1;
        window.m_watcher.setFuture(QtConcurrent::run([encoded]{return encoded;}));
        timer.restart();while(window.m_stream!=encoded&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}
        require(window.m_stream==encoded&&window.m_mode->isEnabled()&&window.m_rawPlane->isHidden(),"encoded controls restored after raw import");
        require(!window.m_table->isColumnHidden(4)&&window.m_tabs->isTabVisible(window.m_tabs->indexOf(window.m_cuTree))&&window.m_tabs->isTabVisible(window.m_tabs->indexOf(window.m_slicePage)),"encoded columns and tabs restored");
        window.close();
    }
    static void hoverDetails()
    {
        QString motionError;
        auto vectors = AvcMotionProvider::parseOutput("BSMV1 7 32 32 2\n-1 8 8 16 16 -3 8 4\n1 8 8 16 16 0 0 4\n", 7, motionError);
        require(motionError.isEmpty() && vectors.size() == 2 && vectors[0].dx() == -.75
            && vectors[0].dy() == 2 && vectors[1].list == 1, "motion precision and L0/L1 preserved");
        AvcMotionProvider::parseOutput("BSMV1 6 32 32 0\n", 7, motionError);
        require(!motionError.isEmpty(), "wrong reordered frame identity rejected");
        AvcMotionProvider::parseOutput("BSMV1 7 32 32 1\n-1 8 8 16 16 1 2 0\n", 7, motionError);
        require(!motionError.isEmpty(), "invalid vector scale rejected");
        AvcMotionProvider::parseOutput("BSMV1 7 32 32 0\n", 7, motionError);
        require(motionError.isEmpty(), "valid zero-vector-count frame accepted");
        require(avcPredictionName("P").contains("PCM"), "P debug flag is PCM, not a P frame");
        require(avcPredictionName("i").contains(QStringLiteral("未区分")), "generic intra flag does not invent transform size");
        require(avcPredictionName("d").contains("Skip"), "direct skip is explained");
        require(avcPartitionName("X+").startsWith("8×8")
            && avcPartitionName(">|=") == QStringLiteral("8×16"), "debug partitions and interlacement");
        require(avcPartitionName("") == QStringLiteral("未获取"), "missing partition is not 16x16");

        MainWindow window;
        auto stream = std::make_shared<StreamInfo>();
        stream->fileName = QStringLiteral("learning <sample>.h264");
        stream->width = 320;
        stream->height = 240;
        FrameInfo frame;
        frame.index = 0;
        frame.type = "P";
        frame.displayType = "P";
        frame.unitColumns = 20;
        frame.unitRows = 15;
        frame.decodedUnitsReady = true;
        frame.decodedUnits.resize(300);
        for (int i = 0; i < 300; ++i) {
            auto &unit = frame.decodedUnits[i];
            unit.address = i;
            unit.column = i % 20;
            unit.row = i / 20;
            unit.qp = i == 0 ? -1 : 24;
            unit.decoderType = i == 0 ? QString() : (i == 1 ? QStringLiteral("d") : QStringLiteral(">|"));
        }
        stream->frames.push_back(frame);
        window.m_stream = stream;
        window.m_currentFrame = 0;
        window.updateCuTree(0);
        require(window.m_cuTree->topLevelItemCount() == 0, "preview does not materialize macroblock tree");
        window.m_macroView->setStream(stream);
        window.m_macroView->setFrame(0);
        window.show();
        QApplication::processEvents();
        auto *view = window.m_macroView;
        const auto captureBubble = [view](const QString &suffix) {
            const QString path = qEnvironmentVariable("BITSCOPE_LEARNING_SCREENSHOT");
            if (!path.isEmpty()) require(view->m_hoverBubble->grab().save(path + suffix), "codec bubble visual capture");
            require(view->m_hoverBubble->screen()->availableGeometry().contains(view->m_hoverBubble->geometry()), "codec bubble fits screen");
        };
        const auto hover = [view](int x, int y) {
            const QRectF picture = view->pictureRect();
            const QPointF position(picture.left() + (x + .5) * picture.width() / view->m_stream->width,
                                   picture.top() + (y + .5) * picture.height() / view->m_stream->height);
            QMouseEvent move(QEvent::MouseMove, position, view->mapToGlobal(position.toPoint()),
                             Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &move);
        };
        hover(1, 1);
        auto *bubble = view->m_hoverBubble;
        require(bubble->isVisible() && bubble->text().contains(QStringLiteral("宏块 #0")), "hover displays current macroblock bubble");
        require(bubble->text().contains(QStringLiteral("实际 QP：未获取")), "missing QP not fabricated");
        require(bubble->testAttribute(Qt::WA_TransparentForMouseEvents)
            && bubble->testAttribute(Qt::WA_TranslucentBackground), "bubble is translucent and does not intercept pointer");
        hover(17, 1);
        require(bubble->text().contains("B Skip / Direct")
            && bubble->text().contains(QStringLiteral("正在按需提取")), "skip is not a fabricated motion vector");
        stream->frames[0].decodedUnits[1].qp = 31;
        view->refreshFrameData();
        require(bubble->text().contains(QStringLiteral("实际 QP：31")), "stationary hover refreshes on decoded data arrival");
        stream->frames[0].decodedUnits[1].qp = 24;
        hover(319, 239);
        require(bubble->text().contains(QStringLiteral("宏块 #299")), "last macroblock hit test");
        require(bubble->screen()->availableGeometry().contains(bubble->geometry()), "bubble clamped inside screen");
        view->setZoom(2);
        require(!bubble->isVisible(), "zoom hides stale bubble");
        view->resetView();
        hover(1, 1);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(view, &leave);
        require(!bubble->isVisible(), "leaving preview hides bubble");
        const auto clickAt = [view](QPointF point) {
            QMouseEvent press(QEvent::MouseButtonPress, point, view->mapToGlobal(point.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view, &press);
            QMouseEvent release(QEvent::MouseButtonRelease, point, view->mapToGlobal(point.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &release);
        };
        const QPointF selection = view->pictureRect().center();
        clickAt(selection);
        require(!view->findChild<QTextBrowser *>(QStringLiteral("motionSelectionCard")), "click does not create a locked detail card");
        hover(17, 1);
        require(bubble->isVisible() && bubble->text().contains(QStringLiteral("宏块 #1")), "hover still follows pointer after click");
        QApplication::sendEvent(view, &leave);
        require(!bubble->isVisible(), "click does not pin hover details");
        view->setZoom(2);
        QMouseEvent press(QEvent::MouseButtonPress, selection, view->mapToGlobal(selection.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view, &press);
        const QPointF dragged = selection + QPointF(50, 30);
        QMouseEvent move(QEvent::MouseMove, dragged, view->mapToGlobal(dragged.toPoint()), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, dragged, view->mapToGlobal(dragged.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view, &release);
        require(!view->m_pan.isNull() && !view->m_pressed && !view->m_panning, "drag still pans and releases normally");
        view->resetView();

        window.updateFrameStatistics(0);
        for (int i = 0; i < window.m_tabs->count(); ++i)
            require(!window.m_tabs->tabText(i).contains(QStringLiteral("学习")), "learning tab removed");
        require(window.m_frameStats->toPlainText().contains("24.00"), "frame QP statistics retained");
        require(stream->entropyCodingName() == QStringLiteral("未获取"), "missing PPS does not invent CAVLC");
        NalUnit n; n.hasSlice = true; n.slice.entropyCoding = 0;
        stream->nals = {n};
        require(stream->entropyCodingName() == "CAVLC", "CAVLC identified");
        n.slice.entropyCoding = 1; stream->nals.append(n);
        require(stream->entropyCodingName().contains(QStringLiteral("混合")), "changed PPS modes retained per slice");
        window.updateMetrics();
        require(window.m_codecMetric->text().contains("CABAC / CAVLC"), "entropy visible in codec card");

        stream->codec = Codec::Mpeg4Visual;
        stream->frames[0].decodedUnits[1].category = QStringLiteral("双向预测");
        hover(17, 1);
        require(bubble->text().contains("MPEG-4") && bubble->text().contains("VOP")
            && bubble->text().contains(QStringLiteral("实际 QP：24")) && !bubble->text().contains("H.264"), "MPEG4 gets its own macroblock bubble");
        require(stream->entropyCodingName() == "VLC", "MPEG4 entropy category");
        captureBubble(".mpeg4.png");
        stream->codec = Codec::Hevc;
        auto &detail = stream->frames[0];
        detail.unitSize = 64; detail.unitColumns = 5; detail.unitRows = 4;
        hover(17, 1);
        require(bubble->text().contains(QStringLiteral("详细块信息加载中")), "HEVC loading root is not a fake leaf CU");
        HevcCodingUnitInfo cu; cu.ctuAddress = 0; cu.x = 16; cu.y = 0; cu.width = cu.height = cu.codedSize = 16;
        cu.depth = 2; cu.qp = 27; cu.partitionName = "2NxN"; cu.prediction = QStringLiteral("帧间预测"); cu.approximateBytes = 19;
        MotionVectorInfo hevcMv; hevcMv.list = 1; hevcMv.predictionUnit = 0; hevcMv.referencePoc = 9;
        hevcMv.centerX = 24; hevcMv.centerY = 4; hevcMv.width = 16; hevcMv.height = 8;
        hevcMv.motionX = -3; hevcMv.motionY = 8; hevcMv.scale = 4;
        cu.motionVectors = {hevcMv}; cu.motionVectorsReady = true;
        detail.hevcCodingUnits = {cu}; detail.hevcCodingUnitsReady = true;
        view->refreshFrameData();
        require(view->m_hoverCu == 0 && bubble->text().contains("H.265 CU")
            && bubble->text().contains("2NxN") && bubble->text().contains(QStringLiteral("实际 QP：27"))
            && bubble->text().contains(QStringLiteral("CABAC 近似值")), "stationary hover resolves newly arrived exact CU");
        require(bubble->text().contains("参考 POC 9") && bubble->text().contains("Δ(-0.75,2.00)"), "HEVC bubble has reference and pixel displacement");
        require(stream->entropyCodingName() == "CABAC", "HEVC entropy category");
        captureBubble(".hevc.png");
        hover(100, 100);
        require(bubble->text().contains(QStringLiteral("没有已导出的叶子块")), "uncovered CU does not keep previous details");
        detail.hevcCodingUnitsReady = false; detail.hevcCodingUnitsError = "decoder <failed>";
        view->refreshFrameData();
        require(bubble->text().contains("decoder &lt;failed&gt;"), "decoder failure escaped in bubble");

        stream->codec = Codec::Av1;
        Av1CodingBlockInfo block; block.superblockAddress = 0; block.x = 16; block.y = 0;
        block.width = block.codedWidth = 16; block.height = block.codedHeight = 8;
        block.qIndex = 123; block.segmentId = 2; block.predictionMode = "NEWMV"; block.uvPredictionMode = "UV DC PRED";
        block.transformSize = "8X8"; block.transformType = "DCT DCT"; block.referenceFrames = "LAST FRAME + ALTREF FRAME";
        detail.av1CodingBlocks = {block}; detail.av1CodingBlocksReady = true;
        hover(17, 1);
        require(bubble->text().contains("AV1 Coding Block") && bubble->text().contains("16×8")
            && bubble->text().contains("QIndex：123") && bubble->text().contains(QStringLiteral("不是零矢量")), "AV1 block shape and missing MV are accurate");
        detail.av1CodingBlocks[0].motionVectorsAvailable = true;
        detail.av1CodingBlocks[0].motionVector0X = -8;
        view->refreshFrameData();
        require(bubble->text().contains("MV0：(-8, 0)") && bubble->text().contains(QStringLiteral("左"))
            && bubble->text().contains("MV1：(0, 0)"), "AV1 actual vectors and zero vector distinguished");
        require(bubble->text().contains("Δ(-1.000, 0.000)") && bubble->text().contains("参考：LAST FRAME"), "AV1 eighth-pixel precision and reference association");
        require(stream->entropyCodingName() == QStringLiteral("多符号算术编码"), "AV1 entropy category");
        captureBubble(".av1.png");
        QApplication::sendEvent(view, &leave);
        require(!bubble->isVisible(), "all-codec tooltip dismisses on leave");
        stream->codec = Codec::Avc;
        stream->frames[0] = frame;
        const QString capture = qEnvironmentVariable("BITSCOPE_LEARNING_SCREENSHOT");
        if (!capture.isEmpty()) require(window.grab().save(capture), "save optional UI verification image");
        // Optional local visual check only; no media/decoder work in normal CI.
        const QString media = qEnvironmentVariable("BITSCOPE_LEARNING_MEDIA");
        if (!media.isEmpty() && !capture.isEmpty()) {
            window.openFile(media);
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < 20000) {
                QApplication::processEvents();
                if (!window.m_watcher.isRunning() && window.m_currentFrame >= 0
                    && window.m_stream && !window.m_stream->frames.isEmpty()
                    && window.m_stream->frames.first().decodedUnitsReady) break;
                QThread::msleep(10);
            }
            require(window.m_stream && !window.m_stream->frames.isEmpty()
                && window.m_stream->frames.first().decodedUnitsReady, "real H264 data arrived");
            require(window.grab().save(capture + ".real.png"), "real codec card capture");
            if (window.m_stream->codec == Codec::Avc)
                require(!window.m_tabs->isTabVisible(window.m_tabs->indexOf(window.m_cuTree)), "H264 macroblock tab removed");
            window.m_tabs->setCurrentIndex(0);
            QApplication::processEvents();
            hover(1, 1);
            require(bubble->isVisible(), "real macroblock bubble visible");
            require(bubble->grab().save(capture + ".bubble.png"), "real macroblock bubble capture");
            require(window.grab().save(capture + ".preview.png"), "real preview capture");
            int target = -1;
            for (const auto &f : window.m_stream->frames) if (f.type == "B") { target = f.index; break; }
            if (qEnvironmentVariableIsSet("BITSCOPE_MOTION_FRAME")) target = qEnvironmentVariableIntValue("BITSCOPE_MOTION_FRAME");
            require(target >= 0 && target < window.m_stream->frames.size(), "motion fixture contains requested frame");
            window.showFrame(target);
            window.m_motionProvider->requestFrame(target);
            timer.restart();
            while (timer.elapsed() < 20000) {
                QApplication::processEvents();
                const auto &f = window.m_stream->frames.at(target);
                if (f.motionVectorsReady || !f.motionVectorsError.isEmpty()) break;
                QThread::msleep(10);
            }
            const auto &actual = window.m_stream->frames.at(target);
            if (!actual.motionVectorsReady) qWarning() << actual.motionVectorsError;
            require(actual.motionVectorsReady && !actual.motionVectors.isEmpty(), "real B-frame motion extracted and bound");
            int address = -1;
            bool l0 = false, l1 = false;
            for (const auto &mv : actual.motionVectors) {
                l0 |= mv.list == 0; l1 |= mv.list == 1;
                if (mv.motionX || mv.motionY) address = mv.centerY / 16 * actual.unitColumns + mv.centerX / 16;
            }
            qInfo() << "Motion frame" << target << actual.type << "vectors" << actual.motionVectors.size()
                    << "L0" << l0 << "L1" << l1 << "nonzero address" << address;
            require((l0 || l1) && address >= 0, "motion frame contains valid lists and nonzero vectors");
            hover(address % actual.unitColumns * 16 + 8, address / actual.unitColumns * 16 + 8);
            require(bubble->isVisible() && bubble->text().contains(QStringLiteral("实际 MV")), "actual motion remains available on hover");
            require(bubble->grab().save(capture + ".motion.png"), "real motion bubble capture");
        }
        window.close();
    }
    static void run()
    {
        MainWindow window;
        window.m_currentFrame = 12;
        window.m_lastPath = QStringLiteral("/test/sample.mp4");
        const QString reason = QStringLiteral("未生成图片 · Permission denied\nFFmpeg：/tools/ffmpeg\n")
            + QStringLiteral("诊断日志\n").repeated(120);
        window.m_previews->previewFailed(12, reason);
        require(window.m_status->text().contains("F12") && window.m_status->text().contains("Permission denied"), "selected frame error visible");
        require(!window.m_statusDetails->isHidden(), "details button shown");
        window.m_previews->statusChanged(QStringLiteral("预览加载完成"));
        window.m_hevcCuProvider->statusChanged(QStringLiteral("HEVC CU 已加载"));
        window.m_av1BlockProvider->statusChanged(QStringLiteral("AV1 Blocks 已加载"));
        require(window.m_status->text().contains("Permission denied"), "background success cannot overwrite error");
        window.m_previews->previewFailed(13, QStringLiteral("other frame error"));
        require(!window.m_status->text().contains("other frame error"), "background failure does not replace selected error");
        require(window.m_model->thumbnailError(12) == reason, "details not truncated");

        QTimer::singleShot(0, &window, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            require(dialog != nullptr, "error details dialog opened");
            auto *text = dialog->findChild<QPlainTextEdit *>();
            require(text && text->toPlainText().contains(reason), "complete captured diagnostics in dialog");
            bool copied = false;
            for (auto *button : dialog->findChildren<QPushButton *>()) {
                if (button->text() == QStringLiteral("复制全部")) {
                    button->click();
                    copied = true;
                }
            }
            require(copied && QApplication::clipboard()->text().contains(reason), "copy complete diagnostics");
            dialog->accept();
        });
        window.showPreviewErrorDetails();

        window.m_currentFrame = 14;
        window.refreshStatus();
        require(window.m_statusDetails->isHidden() && !window.m_status->text().contains("Permission denied"), "selection changes clear unrelated error");
        window.m_currentFrame = 12;
        window.refreshStatus();
        require(window.m_status->text().contains("Permission denied"), "reselect restores frame error");
        QImage image(16, 16, QImage::Format_RGB32);
        image.fill(Qt::black);
        window.m_previews->thumbnailReady(12, image);
        require(window.m_model->thumbnailError(12).isEmpty() && window.m_statusDetails->isHidden(), "successful retry clears error");
        window.m_previews->previewFailed(12, reason);
        window.m_model->setStream({});
        window.clearDetails(QStringLiteral("正在分析新文件"));
        require(window.m_statusDetails->isHidden(), "new file clears old error");
    }
};
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    testRawVideo();
    testFramePsnr();
    testPiqe();
    bitscope::MainWindowStatusTest::mmcoUi(testAvcMmco());
    testIntraPrediction();
    bitscope::MainWindowStatusTest::sliceOverlayColors();
    bitscope::MainWindowStatusTest::predictionGrid();
    bitscope::MainWindowStatusTest::intraHover();
    bitscope::MainWindowStatusTest::rawImport();
    bitscope::MainWindowStatusTest::qualityUi();
    bitscope::MainWindowStatusTest::qualityRawUi();
    bitscope::MainWindowStatusTest::fullPreviewUi();
    bitscope::PreviewProviderDiagnosticsTest::run();
    bitscope::MainWindowStatusTest::run();
    bitscope::MainWindowStatusTest::hoverDetails();
    bitscope::HevcMotionTest::run();
    qInfo("PASS: preview failure diagnostics, sticky status, details/copy, selection, retry and reset");
    return 0;
}
