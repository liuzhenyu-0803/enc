// 单幅与多幅海图叠加场景共用的宿主画布、相机和鼠标手势。
#pragma once

#include "overlay_basemap.h"
#include <QWidget>
#include <enc/gl/chart_base.h>
#include <optional>

class QLabel;
class QThreadPool;
class QuiltSceneLayer;
class NativeGlCanvas;
namespace enc::gl { class ChartBase; class ChartLayer; class HazardSymbols; }

// 宿主先绘制独立底图，再将同一组屏幕变换交给叠加层绘制和点选。
class OverlayCanvas final : public QWidget {
public:
    // 多单元按本画布的相机请求后台选图。
    OverlayCanvas(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                  QLabel* hit, QLabel* status, QWidget* parent);
    // 后台准备单幅海图；独立控制点底图和海图共用墨卡托相机。
    OverlayCanvas(enc::GeoPoint anchor, double scale, OverlayBasemap::Marks marks, bool grid, bool fullSettings,
                  QLabel* hit, QLabel* status, QWidget* parent, std::shared_ptr<const enc::gl::ChartBase> base,
                  std::shared_ptr<enc::gl::ChartLayer> layer, std::shared_ptr<const enc::gl::HazardSymbols> symbols,
                  std::string cellId);
    void setSafety(double contour, double depth);
    void setSoundings(bool enabled);
    // 图集和色表一起发布；当前相机与图幅数据在播放不同配色时复用。
    void setChartPalette(enc::ColorScheme scheme, std::shared_ptr<const enc::gl::HazardSymbols> symbols);
    // 将元对象显示开关送入海图层。
    void setShowMeta(bool enabled);
    // 原生绘制与点选共用同一组参考设置。
    static enc::DepthDisplaySettings referenceSettings();
    // 显示和点选一起切换，保留相机。
    void setLayerVisible(bool visible);
    // 还原参考场景相机，指定分母时切换多图幅预设。
    void resetCamera(double scale = 0);
    // 将宿主相机换算为原生层使用的设备像素。
    enc::gl::ChartBaseView nativeView() const;
    // 新选图结果到达时更新图面，并用相同帧刷新用户刚刚点选的要素。
    void quiltFramePublished();

protected:
    void showEvent(QShowEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

private:
    friend class NativeGlCanvas; // 原生画布使用宿主相机、底图及显示设置。
    // 各叠加层共用的画布设置。
    OverlayCanvas(OverlayBasemap basemap, double scale, QLabel* hit, QWidget* parent);
    QRectF plotRect() const;
    enc::qt::OverlayFrame frame() const;
    void changed();
    void dragTo(const QPointF& screen);
    void moveCenter(const QPointF& center);
    void showPick(const QPointF& screen);

    bool grid_ = true;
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
