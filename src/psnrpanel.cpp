#include "psnrpanel.h"
#include "previewprovider.h"
#include "rawimportdialog.h"
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <cmath>

namespace bitscope {
PsnrPanel::PsnrPanel(QWidget *parent):QWidget(parent){
    setObjectName("framePsnrPanel");
    auto *layout=new QVBoxLayout(this);layout->setContentsMargins(10,8,10,8);
    auto *title=new QLabel(QStringLiteral("当前帧 PSNR · 原始像素比较"));layout->addWidget(title);
    auto *row=new QHBoxLayout;
    auto *choose=new QPushButton(QStringLiteral("设置参考原始文件…"));choose->setObjectName("psnrReference");row->addWidget(choose);
    m_compute=new QPushButton(QStringLiteral("计算当前帧"));m_compute->setObjectName("psnrCompute");row->addWidget(m_compute);
    m_cancel=new QPushButton(QStringLiteral("取消"));row->addWidget(m_cancel);row->addStretch();layout->addLayout(row);
    m_referenceLabel=new QLabel(QStringLiteral("尚未设置参考文件（原始 YUV / RGB）"));m_referenceLabel->setTextFormat(Qt::PlainText);m_referenceLabel->setWordWrap(true);layout->addWidget(m_referenceLabel);
    auto *offsetRow=new QHBoxLayout;offsetRow->addWidget(new QLabel(QStringLiteral("参考帧 = POC 帧号 / 显示序号 + 偏移")));
    m_offset=new QSpinBox;m_offset->setObjectName("psnrOffset");m_offset->setRange(-200000,200000);offsetRow->addWidget(m_offset);
    offsetRow->addWidget(new QLabel(QStringLiteral("每帧 POC 步长")));
    m_pocStep=new QSpinBox;m_pocStep->setObjectName("psnrPocStep");m_pocStep->setRange(0,65536);m_pocStep->setSpecialValueText(QStringLiteral("自动推断"));
    m_pocStep->setToolTip(QStringLiteral("仅用于 H.264/H.265 的 YUV 参考帧编号。H.265 默认步长 1；H.264 自动根据现存 POC 间隔推断，若有规律性缺帧需指定实际步长。可手动覆盖默认值。空位保留，不改变解码取图序号。"));
    offsetRow->addWidget(m_pocStep);offsetRow->addStretch();layout->addLayout(offsetRow);
    m_result=new QLabel;m_result->setObjectName("psnrResult");m_result->setTextFormat(Qt::RichText);m_result->setWordWrap(true);m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(m_result);
    auto *hint=new QLabel(QStringLiteral("仅点击后计算，预览空闲时启动；切帧/离开此页即取消，结果缓存。\n按原始码值比较，不自动缩放或转换色彩/范围；请确保参考帧内容和色彩范围一致。RGB 整体值不含 Alpha。"));hint->setWordWrap(true);layout->addWidget(hint);
    layout->addStretch();
    m_pool.setMaxThreadCount(1);m_pool.setThreadPriority(QThread::LowPriority);
    m_delay.setSingleShot(true);m_delay.setInterval(200);
    connect(choose,&QPushButton::clicked,this,&PsnrPanel::chooseReference);
    connect(m_compute,&QPushButton::clicked,this,&PsnrPanel::request);
    connect(m_cancel,&QPushButton::clicked,this,[this]{cancel();refresh();});
    connect(m_offset,qOverload<int>(&QSpinBox::valueChanged),this,[this]{cancel();refresh();});
    connect(m_pocStep,qOverload<int>(&QSpinBox::valueChanged),this,[this]{cancel();refresh();});
    connect(&m_delay,&QTimer::timeout,this,&PsnrPanel::start);
    connect(&m_watcher,&QFutureWatcher<FramePsnrResult>::finished,this,[this]{
        m_busy=false;const auto result=m_watcher.result();
        if(m_stop&&!m_stop->load()){
            if(result.error.isEmpty()){
                if(m_cache.size()>=128)m_cache.erase(m_cache.begin());
                m_cache.insert(m_activeKey,result);refresh();
            }else{refresh();m_result->setText(QStringLiteral("F%1 PSNR 未计算：%2").arg(result.frame).arg(result.error.toHtmlEscaped()));}
        }else if(!m_pending)refresh();
        if(m_pending)m_delay.start();
    });
    refresh();
}
PsnrPanel::~PsnrPanel(){cancel();m_watcher.waitForFinished();}
void PsnrPanel::cancel(){m_pending=false;m_delay.stop();if(m_stop)m_stop->store(true);m_cancel->setEnabled(false);}
void PsnrPanel::setStream(StreamPtr stream){cancel();m_stream=std::move(stream);m_frame=-1;m_cache.clear();
    {const QSignalBlocker blocker(m_pocStep);m_pocStep->setValue(0);}refresh();}
void PsnrPanel::setFrame(int frame){if(m_frame==frame)return;cancel();m_frame=frame;refresh();}
void PsnrPanel::hideEvent(QHideEvent *event){cancel();refresh();QWidget::hideEvent(event);}
QString PsnrPanel::cacheKey() const {
    const QFileInfo source(m_stream?m_stream->filePath:QString()),reference(m_reference);
    return QStringLiteral("%1/%2/%3/%4/%5/%6/%7").arg(m_frame).arg(m_offset->value()).arg(source.size()).arg(source.lastModified().toMSecsSinceEpoch()).arg(reference.size()).arg(reference.lastModified().toMSecsSinceEpoch()).arg(m_pocStep->value());
}
void PsnrPanel::refresh(){
    const bool available=m_stream&&m_frame>=0&&m_frame<m_stream->frames.size()&&!m_reference.isEmpty();
    m_compute->setEnabled(available&&!m_pending&&!m_busy);m_cancel->setEnabled(m_pending||m_busy);
    m_pocStep->setEnabled(m_stream&&(m_stream->codec==Codec::Avc||m_stream->codec==Codec::Hevc));
    m_pocStep->setSpecialValueText(m_stream&&m_stream->codec==Codec::Hevc?QStringLiteral("默认 1"):QStringLiteral("自动推断"));
    const auto key=available?cacheKey():QString();
    if(available&&m_cache.contains(key)){
        const auto &r=m_cache[key];auto db=[](double value){return std::isinf(value)?QStringLiteral("∞（无误差）"):QStringLiteral("%1 dB").arg(value,0,'f',3);};
        QStringList parts;for(int i=0;i<r.values.components.size();++i)parts<<r.values.components[i]+" "+db(r.values.db[i]);
        m_result->setText(QStringLiteral("<b>F%1 · 整体 %2</b><br>%3<br>参考基准帧号 %4 ↔ YUV/RGB 参考帧 %5（从 0 起） · 首次耗时 %6 ms · 已缓存<br>实际解码输出序号 %7%8")
            .arg(r.frame).arg(db(r.values.overall),parts.join(QStringLiteral(" · "))).arg(r.displayFrame).arg(r.referenceFrame).arg(r.elapsedMs).arg(r.outputOrdinal)
            .arg(r.notice.isEmpty()?QString():QStringLiteral("<br><span style='color:#e9b96e'>%1</span>").arg(r.notice.toHtmlEscaped())));
    }else m_result->setText(available?QStringLiteral("F%1 · 尚未计算，点击“计算当前帧”开始").arg(m_frame):QStringLiteral("请选择当前帧及参考原始文件后计算 PSNR"));
}
void PsnrPanel::chooseReference(){
    const QString path=QFileDialog::getOpenFileName(this,QStringLiteral("选择 PSNR 参考原始文件"),m_reference,QStringLiteral("原始 YUV / RGB (*.yuv *.raw *.i420 *.nv12 *.nv21 *.yuy2 *.uyvy *.p010 *.rgb *.rgba *.argb);;所有文件 (*)"));
    if(path.isEmpty())return;
    if(detectImportKind(path)==ImportKind::Bitstream){m_result->setText(QStringLiteral("参考文件请使用编码前的原始 YUV / RGB，而不是另一个编码文件"));return;}
    std::optional<RawVideoFormat> initial;
    if(path==m_reference)initial=m_format;
    else if(m_stream){QString error;auto format=psnrNativeFormat(m_stream,error);if(error.isEmpty()){format.headerBytes=0;format.stride0=format.stride1=format.stride2=0;format.ignoreTrailing=false;initial=format;}}
    const auto format=configureRawVideo(this,path,initial);if(!format)return;
    cancel();m_reference=path;m_format=*format;m_cache.clear();
    m_referenceLabel->setText(QStringLiteral("参考：%1 · %2 · %3 × %4 · %5-bit").arg(QFileInfo(path).fileName(),m_format.pixelFormat).arg(m_format.width).arg(m_format.height).arg(m_format.depth()));m_referenceLabel->setToolTip(path);refresh();
}
void PsnrPanel::request(){
    if(!m_stream||m_reference.isEmpty()||m_frame<0)return;
    if(m_cache.contains(cacheKey())){refresh();return;}
    cancel();m_pending=true;m_compute->setEnabled(false);m_cancel->setEnabled(true);m_result->setText(QStringLiteral("F%1 · 等待预览空闲后计算…").arg(m_frame));m_delay.start();
}
void PsnrPanel::start(){
    if(!m_pending)return;
    if(m_busy||(m_previewIdle&&!m_previewIdle())){m_delay.start();return;}
    m_pending=false;m_busy=true;m_activeKey=cacheKey();m_stop=std::make_shared<std::atomic_bool>(false);
    m_result->setText(QStringLiteral("F%1 · 正在独立后台计算… 编码文件需重新提取原始像素，远端帧可能较慢；可随时取消").arg(m_frame));
    PreviewProvider locator;const auto ffmpeg=locator.ffmpegPath();
    m_watcher.setFuture(QtConcurrent::run(&m_pool,[stream=m_stream,frame=m_frame,reference=m_reference,format=m_format,offset=m_offset->value(),step=m_pocStep->value(),ffmpeg,stop=m_stop]{return calculateFramePsnr(stream,frame,reference,format,offset,ffmpeg,stop,step);}));
}
}
