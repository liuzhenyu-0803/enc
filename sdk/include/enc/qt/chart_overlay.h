// 在宿主提供的 Qt 绘图表面上叠加真实海图，并沿同一帧的坐标变换点选要素。
#pragma once

#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include <enc/qt/feature_hit.h>
#include <QPainterPath>
#include <QTransform>
#include <memory>
#include <string>
#include <vector>

class QPainter;
namespace enc { struct Cell; struct DayChart; }

namespace enc::qt {

class DayPortrayal;

// 北向上的 PC 视口。宿主把 (经度, -纬度) 平移并沿正轴缩放到设备逻辑像素。
// 与 MapView 的缩放范围一致：视口至少一个逻辑像素，横向不超过 720°，每轴最多一千万像素/度。
// 连续经度可以跨日期线或整圈平移；超出支持范围的帧跳过绘制和点选。
struct OverlayFrame {
    QTransform worldToScreen;
    QRectF screenRect;             // 与点选坐标同源，支持画布内的子矩形。
    double scaleDenominator = 0;  // 水平显示比例尺分母，供 SCAMIN 等显示规则使用。
};

// 一次编译一个单元的覆盖与图示，后续各帧由宿主传入相机和显示设置。
class ChartOverlay {
public:
    // chart 取自同一 cell；构造完成后，源单元与解码结果均可释放。
    ChartOverlay(const Cell& cell, const DayChart& chart);
    // 释放海图编译数据。
    ~ChartOverlay();
    // 仅绘制有效覆盖与视口内的可见要素，保留底图、宿主裁剪和画笔状态。
    void paint(QPainter& painter, const OverlayFrame& frame, const DepthDisplaySettings& settings = {},
               ColorScheme scheme = ColorScheme::Day) const;
    // 按上层优先返回真实要素；logicalDpi 取本帧绘制设备的 logicalDpiX()。
    std::vector<FeatureHit> featuresAt(const QPointF& screen, const OverlayFrame& frame, double logicalDpi,
                                       const DepthDisplaySettings& settings = {}) const;

private:
    std::string cellId_;
    QPainterPath coverage_;
    std::unique_ptr<DayPortrayal> portrayal_;
};

} // namespace enc::qt
