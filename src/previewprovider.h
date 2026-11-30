#pragma once

#include "bitstreamtypes.h"
#include "rawvideo.h"
#include <QFutureWatcher>

#include <QObject>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <functional>

namespace bitscope {

class PreviewProvider final : public QObject {
    Q_OBJECT
public:
    explicit PreviewProvider(QObject *parent = nullptr);
    ~PreviewProvider() override;
    void setStream(StreamPtr stream);
    void requestFrame(int frameIndex);
    void requestRange(int first, int last);
    void forgetFrame(int frameIndex);
    QString ffmpegPath() const;
    bool isIdle() const;
    void setFullResolutionMode(std::function<bool()> idleCheck);
    void cancelRequests();
    void setRawPlane(int plane) { m_rawPlane = plane; }

Q_SIGNALS:
    void thumbnailReady(int frameIndex, const QImage &image);
    void fullFrameReady(int frameIndex, const QImage &image);
    void rawFrameReady(int frameIndex, const QImage &image, const QByteArray &bytes);
    void decodedUnitsReady(int frameIndex, const QVector<DecodedUnitInfo> &units);
    void decodedUnitsUnavailable(int frameIndex, const QString &reason);
    void statusChanged(const QString &status);
    void previewFailed(int frameIndex, const QString &reason);
    void queueIdle();

private Q_SLOTS:
    void processQueue();
    void processFinished(int exitCode, QProcess::ExitStatus status);
    void processError(QProcess::ProcessError error);

private:
    friend struct PreviewProviderLogTest;
    friend struct PreviewProviderDiagnosticsTest;
    friend struct FullResolutionTest;
    void cacheFullFrame(int index,const QImage &image);
    int nearestStart(int frameIndex) const;
    QByteArray accessUnit(int frameIndex, bool includeParameters) const;
    QByteArray segment(int first, int last) const;
    void clearActiveFiles();
    QString failureReason(const QString &summary, const QString &stderrText = {},
                          const QString &outputPath = {}) const;
    void failActivePreviews(const QString &reason);
    QVector<QVector<DecodedUnitInfo>> parseAvcDecodedUnits(const QByteArray &log,
                                                           int expectedFrames) const;

    StreamPtr m_stream;
    QProcess m_process;
    QTemporaryDir m_temp;
    QSet<int> m_pending;
    QSet<int> m_cached;
    QSet<int> m_failed;
    QVector<int> m_activeRequested;
    QVector<int> m_activeOutputOrder;
    int m_activeStart = 0;
    int m_activeEnd = 0;
    int m_priorityFrame = -1;
    int m_job = 0;
    bool m_cancelled = false;
    QString m_activeInput;
    QString m_activePrefix;
    QString m_processIoError;
    QTimer m_queueTimer;
    QFutureWatcher<RawFrameResult> m_rawWatcher;
    std::shared_ptr<std::atomic_bool> m_rawStop;
    bool m_rawBusy = false;
    bool m_rawActiveFull = false;
    int m_rawFullFrame = -1;
    int m_rawPlane = 0;
    bool m_fullResolution = false;
    std::function<bool()> m_idleCheck;
    QMap<int,QImage> m_fullCache;
    QList<int> m_fullLru;
    qint64 m_fullBytes = 0;
    QTimer m_fullTimeout;
};

} // namespace bitscope
