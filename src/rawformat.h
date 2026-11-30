#pragma once
#include <QString>
#include <QStringList>

namespace bitscope {
struct RawVideoFormat {
    QString pixelFormat = QStringLiteral("I420");
    int width = 1920, height = 1080;
    double fps = 25;
    QString matrix = QStringLiteral("BT.709");
    bool fullRange = false;
    qint64 headerBytes = 0;
    int stride0 = 0, stride1 = 0, stride2 = 0; // Bytes per row; zero = tightly packed.
    bool ignoreTrailing = false;
    bool rgb() const { return pixelFormat == "RGBA" || pixelFormat == "ARGB"; }
    int depth() const { return pixelFormat == "P010" ? 10 : 8; }
    static QStringList formats() { return {"I420", "NV12", "NV21", "YUY2", "UYVY", "P010", "RGBA", "ARGB"}; }
};
}
