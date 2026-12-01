#include "piqepanel.h"
#include "previewprovider.h"
#include <QCheckBox>
#include <QDateTime>
#include <QFileInfo>
#include <QHideEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <cmath>

namespace bitscope {
class QualityMap final : public QWidget {
public:
    using QWidget::QWidget;
    QImage plain,marked;
    bool showMask=true;
    QSize sizeHint() const override {return {640,220};}
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.fillRect(rect(),QColor("#080d16"));
        const auto &img=showMask?marked:plain;
        if(img.isNull()){p.setPen(QColor("#8495aa"));p.drawText(rect(),Qt::AlignCenter,QStringLiteral("计算后显示亮度图与疑似失真区域"));return;}
        QSize size=img.size();size.scale(this->size(),Qt::KeepAspectRatio);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(QRect(QPoint((width()-size.width())/2,(height()-size.height())/2),size),img);
    }
};
PiqePanel::PiqePanel(QWidget *parent):QWidget(parent){
    setObjectName("framePiqePanel");
    auto *layout=new QVBoxLayout(this);layout->setContentsMargins(10,8,10,8);
    layout->addWidget(new QLabel(QStringLiteral("当前帧 PIQE · 无需参考图像 · 本地实现")));
    auto *row=new QHBoxLayout;
    m_compute=new QPushButton(QStringLiteral("评估当前帧"));m_compute->setObjectName("piqeCompute");row->addWidget(m_compute);
    m_cancel=new QPushButton(QStringLiteral("取消"));row->addWidget(m_cancel);row->addStretch();
    auto *mask=new QCheckBox(QStringLiteral("疑似失真区域"));mask->setChecked(true);row->addWidget(mask);layout->addLayout(row);
    m_result=new QLabel;m_result->setObjectName("piqeResult");m_result->setTextFormat(Qt::RichText);m_result->setWordWrap(true);m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(m_result);
    auto *legend=new QLabel(QStringLiteral("橙色：疑似块状失真　紫色：疑似噪声　红色：两者重叠（16×16 评估块，不是编码宏块）"));legend->setWordWrap(true);layout->addWidget(legend);
    m_map=new QualityMap;m_map->setMinimumHeight(90);layout->addWidget(m_map,1);
    auto *hint=new QLabel(QStringLiteral("0–100，越低通常越好；不是画质百分比，也不能与 PSNR 数值比较。\n对自然图像更有参考意义；动画、文字、纯色、特殊纹理可能误判，不评价运动、卡顿或闪烁。\n使用全分辨率亮度，不使用预览缩略图。仅手动启动；切帧/离开此页取消，结果缓存。"));hint->setWordWrap(true);layout->addWidget(hint);
    m_pool.setMaxThreadCount(1);m_pool.setThreadPriority(QThread::LowPriority);m_delay.setSingleShot(true);m_delay.setInterval(200);
    connect(mask,&QCheckBox::toggled,this,[this](bool checked){m_map->showMask=checked;m_map->update();});
    connect(m_compute,&QPushButton::clicked,this,&PiqePanel::request);
    connect(m_cancel,&QPushButton::clicked,this,[this]{cancel();refresh();});
    connect(&m_delay,&QTimer::timeout,this,&PiqePanel::start);
    connect(&m_watcher,&QFutureWatcher<PiqeResult>::finished,this,[this]{
        m_busy=false;const auto r=m_watcher.result();
        if(m_stop&&!m_stop->load()){
            if(r.error.isEmpty()){
                if(m_cache.size()>=8)m_cache.erase(m_cache.begin());
                m_cache.insert(m_activeKey,r);refresh();
            }else{refresh();m_result->setText(QStringLiteral("F%1 · 评估未完成：%2").arg(r.frame).arg(r.error.toHtmlEscaped()));}
        }else if(!m_pending)refresh();
        if(m_pending)m_delay.start();
    });
    refresh();
}
PiqePanel::~PiqePanel(){cancel();m_watcher.waitForFinished();}
void PiqePanel::cancel(){m_pending=false;m_delay.stop();if(m_stop)m_stop->store(true);}
void PiqePanel::setStream(StreamPtr stream){cancel();m_stream=std::move(stream);m_frame=-1;m_cache.clear();refresh();}
void PiqePanel::setFrame(int frame){if(frame==m_frame)return;cancel();m_frame=frame;refresh();}
void PiqePanel::hideEvent(QHideEvent *event){cancel();refresh();QWidget::hideEvent(event);}
QString PiqePanel::cacheKey() const {
    const QFileInfo f(m_stream?m_stream->filePath:QString());
    return QStringLiteral("%1/%2/%3").arg(m_frame).arg(f.size()).arg(f.lastModified().toMSecsSinceEpoch());
}
void PiqePanel::refresh(){
    const bool available=m_stream&&m_frame>=0&&m_frame<m_stream->frames.size();
    m_compute->setEnabled(available&&!m_pending&&!m_busy);m_cancel->setEnabled(m_pending||m_busy);
    const QString key=available?cacheKey():QString();
    if(available&&m_cache.contains(key)){
        const auto &r=m_cache[key];
        const QString score=std::isfinite(r.score)?QString::number(r.score,'f',2)+QStringLiteral(" / 100（越低通常越好）"):QStringLiteral("不适用（活动块不足）");
        m_result->setText(QStringLiteral("<b>F%1 · PIQE %2</b><br>%3 × %4 · 活动块 %5 / %6 · 疑似块状失真 %7 · 疑似噪声 %8<br>POC 帧号 / 显示序号 %9 · 首次耗时 %10 ms · 已缓存%11")
            .arg(r.frame).arg(score).arg(r.width).arg(r.height).arg(r.activeBlocks).arg(r.totalBlocks).arg(r.artifactBlocks).arg(r.noiseBlocks).arg(r.displayFrame).arg(r.elapsedMs)
            .arg(r.notice.isEmpty()?QString():QStringLiteral("<br>")+r.notice.toHtmlEscaped()));
        m_map->plain=r.picture;m_map->marked=r.overlay;
    }else{
        m_result->setText(available?QStringLiteral("F%1 · 尚未评估，点击“评估当前帧”开始").arg(m_frame):QStringLiteral("请选择当前帧后进行无参考评估"));
        m_map->plain={};m_map->marked={};
    }
    m_map->update();
}
void PiqePanel::request(){
    if(!m_stream||m_frame<0||m_frame>=m_stream->frames.size())return;
    if(m_cache.contains(cacheKey())){refresh();return;}
    cancel();m_pending=true;m_compute->setEnabled(false);m_cancel->setEnabled(true);
    m_result->setText(QStringLiteral("F%1 · 等待预览空闲后评估…").arg(m_frame));m_delay.start();
}
void PiqePanel::start(){
    if(!m_pending)return;
    if(m_busy||(m_previewIdle&&!m_previewIdle())){m_delay.start();return;}
    m_pending=false;m_busy=true;m_activeKey=cacheKey();m_stop=std::make_shared<std::atomic_bool>(false);
    m_result->setText(QStringLiteral("F%1 · 正在后台提取原始像素并评估… 远端帧可能需从前面解码，可随时取消").arg(m_frame));
    PreviewProvider locator;const auto ffmpeg=locator.ffmpegPath();
    m_watcher.setFuture(QtConcurrent::run(&m_pool,[stream=m_stream,frame=m_frame,ffmpeg,stop=m_stop]{return calculateFramePiqe(stream,frame,ffmpeg,stop);}));
}
}
