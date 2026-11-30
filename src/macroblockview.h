#pragma once

#include "bitstreamtypes.h"

#include <QWidget>
#include <QPainterPath>

class QMouseEvent;
class QResizeEvent;
class QWheelEvent;
class QLabel;
class QHideEvent;

namespace bitscope {

class MacroblockView final : public QWidget {
    Q_OBJECT
public:
    explicit MacroblockView(QWidget *parent = nullptr);
    void setStream(StreamPtr stream);
    void setFrame(int frameIndex);
    void setFrameImage(int frameIndex, const QImage &image, bool fullResolution=false);
    void setRawFrameData(int frameIndex, const QByteArray &bytes);
    void setFrameError(int frameIndex, const QString &error);
    void setGridVisible(bool visible);
    void setSliceOverlayVisible(bool visible);
    void setQpOverlayVisible(bool visible);
    void refreshFrameData();
    double zoom() const { return m_zoom; }
    void setZoom(double zoom);
    void zoomBy(double factor);
    void resetView();
    QSize minimumSizeHint() const override { return {360,240}; }

Q_SIGNALS:
    void unitHovered(const QString &description);
    void zoomChanged(double zoom);
    void motionRequested(int frame);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    friend struct MainWindowStatusTest;
    void hideBubble();
    void showBubble();
    QString blockDetails(int address);
    QVector<IntraPredictionInfo> hoveredIntraBlocks() const;
    QString intraDetails(const QVector<IntraPredictionInfo> &blocks) const;
    void paintIntraOverlay(QPainter &painter, const QRectF &picture) const;
    void requestPredictionGrid();
    void rebuildPredictionGrid();
    void paintPredictionGrid(QPainter &painter, const QRectF &picture) const;
    QMap<int, QPainterPath> m_avcIntraGrid, m_avcInterGrid;
    QRectF basePictureRect() const;
    QRectF pictureRect() const;
    QRectF sourceRect(int x, int y, int width, int height,
                      const QRectF &picture) const;
    QRectF unitRect(const FrameInfo &frame, int column, int row,
                    const QRectF &picture) const;
    void setZoomAt(double zoom, const QPointF &anchor);
    void clampPan();
    QColor regionColor(const QString &type, int sliceIndex = -1) const;
    StreamPtr m_stream;
    int m_frameIndex = -1;
    QImage m_image;
    bool m_fullResolution = false;
    QByteArray m_rawBytes;
    QString m_error;
    bool m_showGrid = true;
    bool m_showSlices = true;
    bool m_showQp = false;
    QPoint m_hover = {-1,-1};
    int m_hoverCu = -1;
    double m_zoom = 1.0;
    QPointF m_pan;
    QPointF m_lastPanPosition;
    bool m_panning = false;
    QLabel *m_hoverBubble = nullptr;
    QPointF m_hoverPosition;
    QPointF m_pressPosition;
    bool m_pressed = false;
    bool m_dragged = false;
};

} // namespace bitscope
