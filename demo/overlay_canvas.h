// 单幅与多幅海图叠加场景共用的宿主画布、相机和鼠标手势。
#pragma once

#include "overlay_basemap.h"
#include <QWidget>
#include <optional>

class QLabel;
class QThreadPool;
class QuiltSceneLayer;

// 宿主先绘制独立底图，再将同一组屏幕变换交给叠加层绘制和点选。
class OverlayCanvas final : public QWidget {
public:
    // 单元已在后台读取完毕，可立即显示。
    OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> overlay, enc::GeoPoint anchor, double scale,
                  enc::qt::OverlayProjection projection, QLabel* hit, QWidget* parent);
    // 多单元按本画布的相机请求后台选图。
    OverlayCanvas(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                  QLabel* hit, QLabel* status, QWidget* parent);
    // 显示和点选一起切换，保留相机。
    void setLayerVisible(bool visible);
    // 还原参考场景相机，指定分母时切换多图幅预设。
    void resetCamera(double scale = 0);
    // 新选图结果到达时更新图面，并用相同帧刷新用户刚刚点选的要素。
    void quiltFramePublished();

protected:
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    // 各叠加层共用的画布设置。
    OverlayCanvas(OverlayBasemap basemap, double scale, QLabel* hit, QWidget* parent);
    QRectF plotRect() const;
    enc::qt::OverlayFrame frame() const;
    void changed();
    void dragTo(const QPointF& screen);
    void moveCenter(const QPointF& center);
    void showPick(const QPointF& screen);

    std::shared_ptr<const enc::qt::ChartOverlay> overlay_;
    QuiltSceneLayer* quilt_ = nullptr;
    OverlayBasemap basemap_;
    QPointF center_, press_, pressCenter_;
    std::optional<QPointF> picked_;
    double initialScale_, pixelsPerUnit_ = 0;
    QLabel* hit_;
    enc::DepthDisplaySettings settings_;
    bool layerVisible_ = true, dragging_ = false, atInitialView_ = true;
};
