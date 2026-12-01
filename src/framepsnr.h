#pragma once
#include "rawvideo.h"

namespace bitscope {
struct FramePsnrResult {
    PsnrValues values;
    int frame = -1, displayFrame = -1, referenceFrame = -1, outputOrdinal = -1;
    qint64 elapsedMs = 0;
    QString error, notice;
};
struct NativeFramePixels {
    RawVideoFormat format;
    QByteArray bytes;
    int displayFrame = -1, outputOrdinal = -1;
    QString error, notice;
};
struct QualityFrameMapping {
    int outputOrdinal=-1, displayFrame=-1;
    QString error,notice;
};
// Decoder output is dense; reference numbering retains inferred missing slots.
// pocStep=0 uses HEVC step 1 or infers AVC cadence; callers may override it.
QualityFrameMapping qualityFrameMapping(const StreamPtr &stream,int frame,int pocStep=0);
QString qualityPtsNotice(bool container,const QString &decodedPts,double expectedPts);
NativeFramePixels readNativeFrame(const StreamPtr &stream,int frame,const QString &ffmpeg,
                                  const std::shared_ptr<std::atomic_bool> &stop);
// Returns a display ordinal, never a decoder-input ordinal. Ambiguous mappings
// fail explicitly instead of presenting a plausible PSNR for the wrong picture.
int psnrDisplayOrdinal(const StreamPtr &stream,int frame,QString &error);
RawVideoFormat psnrNativeFormat(const StreamPtr &stream,QString &error);
FramePsnrResult calculateFramePsnr(const StreamPtr &stream,int frame,const QString &reference,
                                 const RawVideoFormat &format,int offset,const QString &ffmpeg,
                                 const std::shared_ptr<std::atomic_bool> &stop,int pocStep=0);
}
