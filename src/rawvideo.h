#pragma once
#include "bitstreamtypes.h"
#include <atomic>

namespace bitscope {
struct RawLayout {
    qint64 offsets[3] = {0,0,0};
    int strides[3] = {0,0,0};
    qint64 frameBytes = 0, frameCount = 0, trailingBytes = 0;
    QString error;
};
struct RawFrameResult {
    int index = -1;
    QImage image;
    QImage thumbnail;
    QByteArray bytes;
    QString error;
};
enum class ImportKind { Bitstream, Raw, Unknown };
struct PsnrValues {
    QStringList components;
    QVector<double> db;
    double overall = 0;
    QString error;
};
PsnrValues compareRawFrames(const RawVideoFormat &a, const QByteArray &aBytes,
                            const RawVideoFormat &b, const QByteArray &bBytes,
                            const std::shared_ptr<std::atomic_bool> &stop = {});
QVector<float> rawLumaSamples(const RawVideoFormat &format,const QByteArray &bytes,
                             const std::shared_ptr<std::atomic_bool> &stop,QString &error);
ImportKind detectImportKind(const QString &path);
RawLayout rawLayout(const RawVideoFormat &format, qint64 fileSize);
StreamPtr openRawVideo(const QString &path, const RawVideoFormat &format);
RawFrameResult readRawFrame(const StreamPtr &stream, int index, bool fullSize,
                            const std::shared_ptr<std::atomic_bool> &stop, int plane = 0);
QString rawPixelDescription(const RawVideoFormat &format, const QByteArray &bytes, int x, int y);
QImage renderRawFrame(const RawVideoFormat &format, const QByteArray &bytes, bool fullSize,
                      const std::shared_ptr<std::atomic_bool> &stop = {}, int plane = 0);
}
