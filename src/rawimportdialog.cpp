#include "rawimportdialog.h"
#include "rawvideo.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace bitscope {
std::optional<RawVideoFormat> configureRawVideo(QWidget *parent, const QString &path,
                                               const std::optional<RawVideoFormat> &initial) {
    RawVideoFormat f;
    QSettings settings;
    f.pixelFormat=settings.value("raw/format",f.pixelFormat).toString();
    f.width=settings.value("raw/width",f.width).toInt();
    f.height=settings.value("raw/height",f.height).toInt();
    f.fps=settings.value("raw/fps",f.fps).toDouble();
    if(initial) f=*initial;
    else {
        const QString name=QFileInfo(path).fileName();
        const auto match=QRegularExpression("(?:^|[^0-9])([0-9]{2,5})[xX]([0-9]{2,5})(?:[^0-9]|$)").match(name);
        if(match.hasMatch()){f.width=match.captured(1).toInt();f.height=match.captured(2).toInt();}
        for(const auto &format:RawVideoFormat::formats())
            if(name.contains(format,Qt::CaseInsensitive)){f.pixelFormat=format;break;}
    }
    QDialog dialog(parent);dialog.setWindowTitle(QStringLiteral("导入原始图像"));dialog.setMinimumWidth(530);
    dialog.setObjectName("rawImportDialog");
    auto *layout=new QVBoxLayout(&dialog);
    auto *intro=new QLabel(QStringLiteral("%1\n原始像素没有可靠的格式头，请确认以下参数。取消不会关闭当前文件。").arg(QFileInfo(path).fileName()),&dialog);
    intro->setWordWrap(true);layout->addWidget(intro);
    auto *form=new QFormLayout;layout->addLayout(form);
    auto *format=new QComboBox;format->setObjectName("rawPixelFormat");format->addItems(RawVideoFormat::formats());format->setCurrentText(f.pixelFormat);
    form->addRow(QStringLiteral("像素格式"),format);
    auto spin=[&](const QString &label,int value,int maximum){auto *s=new QSpinBox;s->setRange(0,maximum);s->setValue(value);form->addRow(label,s);return s;};
    auto *width=spin(QStringLiteral("宽度"),f.width,16384);width->setMinimum(1);width->setObjectName("rawWidth");
    auto *height=spin(QStringLiteral("高度"),f.height,16384);height->setMinimum(1);height->setObjectName("rawHeight");
    auto *fps=new QDoubleSpinBox;fps->setRange(.001,240);fps->setDecimals(3);fps->setValue(f.fps);form->addRow(QStringLiteral("帧率（用于时间轴）"),fps);
    auto *matrix=new QComboBox;matrix->addItems({"BT.601","BT.709","BT.2020"});matrix->setCurrentText(f.matrix);form->addRow(QStringLiteral("YUV 色彩矩阵"),matrix);
    auto *range=new QCheckBox(QStringLiteral("全范围（未选中为有限范围）"));range->setChecked(f.fullRange);form->addRow(QStringLiteral("YUV 范围"),range);
    auto *stride0=spin(QStringLiteral("首平面行跨度 / 字节（0 = 紧密排列）"),f.stride0,1048576);
    auto *stride1=spin(QStringLiteral("U 或 UV 平面行跨度 / 字节"),f.stride1,1048576);
    auto *stride2=spin(QStringLiteral("V 平面行跨度 / 字节（I420）"),f.stride2,1048576);
    auto *offset=new QLineEdit(QString::number(f.headerBytes));form->addRow(QStringLiteral("跳过文件头 / 字节"),offset);
    auto *tail=new QCheckBox(QStringLiteral("忽略文件尾部不足一帧的数据"));tail->setChecked(f.ignoreTrailing);layout->addWidget(tail);
    auto *note=new QLabel(QStringLiteral("RGBA / ARGB 按名称的字节顺序、非预乘 Alpha 读取。\nP010 为小端 16-bit 容器的高 10 位；预览为 8-bit，不执行 HDR 色调映射。"));note->setWordWrap(true);layout->addWidget(note);
    auto *summary=new QLabel;summary->setWordWrap(true);summary->setObjectName("rawLayoutSummary");layout->addWidget(summary);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);layout->addWidget(buttons);
    auto update=[&]{
        f.pixelFormat=format->currentText();f.width=width->value();f.height=height->value();f.fps=fps->value();f.matrix=matrix->currentText();f.fullRange=range->isChecked();
        f.stride0=stride0->value();f.stride1=stride1->value();f.stride2=stride2->value();f.ignoreTrailing=tail->isChecked();
        bool valid=false;f.headerBytes=offset->text().toLongLong(&valid);if(!valid)f.headerBytes=-1;
        const bool planar=f.pixelFormat=="I420", semi=f.pixelFormat=="NV12"||f.pixelFormat=="NV21"||f.pixelFormat=="P010";
        matrix->setEnabled(!f.rgb());range->setEnabled(!f.rgb());stride1->setEnabled(planar||semi);stride2->setEnabled(planar);
        const auto l=rawLayout(f,QFileInfo(path).size());
        summary->setText(l.error.isEmpty()?QStringLiteral("每帧 %1 字节 · %2 帧 · %3 秒\n尾部忽略 %4 字节；行跨度 %5 / %6 / %7").arg(l.frameBytes).arg(l.frameCount).arg(l.frameCount/f.fps,0,'f',3).arg(l.trailingBytes).arg(l.strides[0]).arg(l.strides[1]).arg(l.strides[2]):l.error);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(l.error.isEmpty());
    };
    for(auto *s:{width,height,stride0,stride1,stride2})QObject::connect(s,qOverload<int>(&QSpinBox::valueChanged),&dialog,update);
    for(auto *c:{format,matrix})QObject::connect(c,qOverload<int>(&QComboBox::currentIndexChanged),&dialog,update);
    for(auto *c:{range,tail})QObject::connect(c,&QCheckBox::toggled,&dialog,update);
    QObject::connect(fps,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,update);
    QObject::connect(offset,&QLineEdit::textChanged,&dialog,update);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    update();if(dialog.exec()!=QDialog::Accepted)return {};
    settings.setValue("raw/format",f.pixelFormat);settings.setValue("raw/width",f.width);settings.setValue("raw/height",f.height);settings.setValue("raw/fps",f.fps);
    return f;
}
}
