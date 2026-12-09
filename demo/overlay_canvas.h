// 单幅与多幅海图叠加场景共用的宿主画布、相机和鼠标手势。
#pragma once

#include "overlay_basemap.h"
#include <QWidget>
#include <optional>

class QLabel;
class QThreadPool;
class QuiltSceneLayer;
class NativeGlCanvas;
namespace enc::qt { struct NativeObjects; }
namespace enc::gl { class ChartBase; class ChartLayer; class HazardSymbols; }

// 宿主先绘制独立底图，再将同一组屏幕变换交给叠加层绘制和点选。
class OverlayCanvas final : public QWidget {
public:
    // 单元已在后台读取完毕，可立即显示。
    OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> overlay, enc::GeoPoint anchor, double scale,
                  enc::qt::OverlayProjection projection, QLabel* hit, QWidget* parent);
    // 多单元按本画布的相机请求后台选图。
    OverlayCanvas(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                  QLabel* hit, QLabel* status, QWidget* parent);
    // 同一个相机可切换原生 GL 两条要素与现有的 Qt 栅格参考。
    OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> reference,
                  std::shared_ptr<const enc::qt::NativeObjects> objects, enc::GeoPoint anchor,
                  double scale, QLabel* hit, QLabel* status, QWidget* parent,
                  std::shared_ptr<const enc::gl::ChartBase> base = {}, std::shared_ptr<enc::gl::ChartLayer> layer = {},
                  std::shared_ptr<const enc::gl::HazardSymbols> symbols = {}, std::string cellId = {});
    void setSafety(double contour, double depth);
    void setSoundings(bool enabled);
    // 图集和色表一起发布；当前相机与图幅数据在播放不同配色时复用。
    void setChartPalette(enc::ColorScheme scheme, std::shared_ptr<const enc::gl::HazardSymbols> symbols);
    // 元对象开关同时交给原生层和 Qt 对照。
    void setShowMeta(bool enabled);
    void setNativeBackend(bool enabled);
    // 网格准备、Qt 画面与点选共用同一组参考设置。
    static enc::DepthDisplaySettings referenceSettings();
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
    friend class NativeGlCanvas; // 宿主切换绘图表面时共享同一个视口与开关。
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
    NativeGlCanvas* native_ = nullptr;
    OverlayBasemap basemap_;
    QPointF center_, press_, pressCenter_;
    std::optional<QPointF> picked_;
    double initialScale_, pixelsPerUnit_ = 0;
    QLabel* hit_;
    enc::DepthDisplaySettings settings_;
    enc::ColorScheme scheme_ = enc::ColorScheme::Day;
    bool layerVisible_ = true, dragging_ = false, atInitialView_ = true;
};
