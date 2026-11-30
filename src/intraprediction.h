#pragma once
#include "bitstreamtypes.h"
#include <QPointF>
#include <cmath>

namespace bitscope {
// Vectors describe reference-edge -> predicted samples, never motion displacement.
struct IntraVisual {
    IntraVisual(QString text, QPointF vector = {}, bool usesTop = false, bool usesLeft = false)
        : name(std::move(text)), direction(vector), top(usesTop), left(usesLeft) {}
    QString name;
    QPointF direction;
    bool top = false, left = false;
};
inline IntraVisual avcIntraVisual(int size,int mode,bool chroma=false){
    if(mode==-2)return {QStringLiteral("PCM · 直接编码采样，无帧内预测")};
    if(mode<0)return {QStringLiteral("未获取 / 无独立色度模式")};
    if(chroma){const int map[]{2,1,0,3};if(mode>3)return {QStringLiteral("未知模式")};mode=map[mode];size=16;}
    if(size==16){
        switch(mode){
        case 0:return {QStringLiteral("垂直 Vertical"),{0,1},true,false};
        case 1:return {QStringLiteral("水平 Horizontal"),{1,0},false,true};
        case 2:return {QStringLiteral("DC 均值（使用可用邻边）"),{},true,true};
        case 3:return {QStringLiteral("Plane 平面"),{},true,true};
        }
    }else{
        static const char *names[]{"垂直 Vertical","水平 Horizontal","DC 均值（使用可用邻边）","左下 Diagonal down-left","右下 Diagonal down-right","右偏垂直 Vertical-right","下偏水平 Horizontal-down","左偏垂直 Vertical-left","上偏水平 Horizontal-up"};
        static const QPointF dirs[]{{0,1},{1,0},{},{-1,1},{1,1},{.5,1},{1,.5},{-.5,1},{1,-.5}};
        if(mode<=8)return {QString::fromUtf8(names[mode]),dirs[mode],mode!=1&&mode!=8,mode==1||mode==2||mode==4||mode==5||mode==6||mode==8};
    }
    return {QStringLiteral("未知模式")};
}
inline IntraVisual hevcIntraVisual(int mode){
    if(mode==-2)return {QStringLiteral("PCM · 直接编码采样，无帧内预测")};
    if(mode==36)return {QStringLiteral("DM · 从亮度派生（色度语法值）")};
    if(mode==0)return {QStringLiteral("Planar 平面"),{},true,true};
    if(mode==1)return {QStringLiteral("DC 均值"),{},true,true};
    if(mode<2||mode>34)return {QStringLiteral("未获取 / 无色度")};
    const bool vertical=mode>=18;
    const int index=vertical?mode-26:10-mode;
    const int angles[]{0,2,5,9,13,17,21,26,32};
    const int angle=(index<0?-1:1)*angles[std::abs(index)];
    return {mode==26?QStringLiteral("垂直 Vertical"):mode==10?QStringLiteral("水平 Horizontal"):QStringLiteral("Angular 角度预测"),
        vertical?QPointF(-angle,32):QPointF(32,-angle),vertical||angle<0,!vertical||angle<0};
}
inline IntraVisual av1IntraVisual(const Av1CodingBlockInfo &b){
    if(b.paletteSize>0)return {QStringLiteral("Palette 调色板（%1 色），非方向预测").arg(b.paletteSize)};
    if(b.filterIntraMode>=0)return {QStringLiteral("Filter Intra 滤波帧内模式 %1，非单一方向").arg(b.filterIntraMode),{},true,true};
    const QString mode=b.predictionMode;
    if(mode=="DC PRED")return {QStringLiteral("DC 均值"),{},true,true};
    if(mode=="PAETH PRED")return {QStringLiteral("Paeth 邻域预测"),{},true,true};
    if(mode.startsWith("SMOOTH"))return {QStringLiteral("%1 · 平滑预测").arg(mode),{},true,true};
    int base=-1;
    if(mode=="V PRED")base=90;else if(mode=="H PRED")base=180;
    else if(mode.startsWith('D'))base=mode.section(' ',0,0).mid(1).toInt();
    if(base<=0||base>270)return {mode};
    if(b.intraAngleDelta < -3||b.intraAngleDelta>3||b.filterIntraMode==-2||b.paletteSize<0)
        return {QStringLiteral("%1 · 基准 %2°，角度明细未导出（不绘制推测箭头）").arg(mode).arg(base)};
    const int angle=base+3*b.intraAngleDelta;
    const double radians=angle*3.14159265358979323846/180.;
    return {QStringLiteral("%1 · %2°（基准 %3° + %4×3°）").arg(mode).arg(angle).arg(base).arg(b.intraAngleDelta),
        {-std::cos(radians),std::sin(radians)},angle<180,angle>90};
}
}
