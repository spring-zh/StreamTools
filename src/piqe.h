#pragma once
#include "framepsnr.h"
#include <limits>

namespace bitscope {
struct PiqeResult {
    int frame=-1,displayFrame=-1,width=0,height=0;
    int activeBlocks=0,artifactBlocks=0,noiseBlocks=0,totalBlocks=0;
    double score=std::numeric_limits<double>::quiet_NaN();
    qint64 elapsedMs=0;
    QByteArray blockFlags; // bit 0: active, bit 1: artifact, bit 2: noise.
    QImage picture,overlay; // Bounded diagnostic images, never scoring inputs.
    QString error,notice;
};
PiqeResult evaluatePiqe(const QVector<float> &luma,int width,int height,
                       const std::shared_ptr<std::atomic_bool> &stop={});
PiqeResult calculateFramePiqe(const StreamPtr &stream,int frame,const QString &ffmpeg,
                             const std::shared_ptr<std::atomic_bool> &stop);
}
