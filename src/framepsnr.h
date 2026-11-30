#pragma once
#include "rawvideo.h"

namespace bitscope {
struct FramePsnrResult {
    PsnrValues values;
    int frame = -1, displayFrame = -1, referenceFrame = -1;
    qint64 elapsedMs = 0;
    QString error;
};
struct NativeFramePixels {
    RawVideoFormat format;
    QByteArray bytes;
    int displayFrame = -1;
    QString error;
};
NativeFramePixels readNativeFrame(const StreamPtr &stream,int frame,const QString &ffmpeg,
                                  const std::shared_ptr<std::atomic_bool> &stop);
// Returns a display ordinal, never a decoder-input ordinal. Ambiguous mappings
// fail explicitly instead of presenting a plausible PSNR for the wrong picture.
int psnrDisplayOrdinal(const StreamPtr &stream,int frame,QString &error);
RawVideoFormat psnrNativeFormat(const StreamPtr &stream,QString &error);
FramePsnrResult calculateFramePsnr(const StreamPtr &stream,int frame,const QString &reference,
                                 const RawVideoFormat &format,int offset,const QString &ffmpeg,
                                 const std::shared_ptr<std::atomic_bool> &stop);
}
