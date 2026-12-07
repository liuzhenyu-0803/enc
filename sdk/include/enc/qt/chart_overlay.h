// 在宿主提供的 Qt 绘图表面上叠加真实海图，并沿同一帧的坐标变换点选要素。
#pragma once

#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include <enc/qt/feature_hit.h>
#include <enc/qt/overlay_projection.h>
#include <QPainterPath>
#include <QTransform>
#include <memory>
#include <string>
#include <vector>

class QPainter;
namespace enc { struct Cell; struct DayChart; }

namespace enc::qt {

class DayPortrayal;

// 北向上的 PC 视口。宿主把构造时指定的世界坐标沿正轴缩放、平移到逻辑像素。
// 两种模式均可跨日期线或平移整圈。视口至少一个逻辑像素，横向至多两个世界，
// 缩放上限相当于每个世界宽 36 亿逻辑像素。超出支持范围的帧跳过绘制和点选。
struct OverlayFrame {
    QTransform worldToScreen;
    QRectF screenRect;             // 与点选坐标同源，支持画布内的子矩形。
    double scaleDenominator = 0;  // 水平显示比例尺分母，供 SCAMIN 等显示规则使用。
};

// 一次编译一个单元的覆盖与图示，后续各帧由宿主传入相机和显示设置。
class ChartOverlay {
public:
    // chart 取自同一 cell。构造时按选定投影编译几何与索引，之后可释放解码结果。
    // WebMercator 将纬度限制在 ±85.05112878°，横向世界坐标可以连续超过 [0,1]。
    ChartOverlay(const Cell& cell, const DayChart& chart, OverlayProjection projection = OverlayProjection::Geographic);
    // 释放海图编译数据。
    ~ChartOverlay();
    // 仅绘制有效覆盖与视口内的可见要素，保留底图、宿主裁剪和画笔状态。
    void paint(QPainter& painter, const OverlayFrame& frame, const DepthDisplaySettings& settings = {},
               ColorScheme scheme = ColorScheme::Day) const;
    // 按上层优先返回真实要素；logicalDpi 取本帧绘制设备的 logicalDpiX()。
    std::vector<FeatureHit> featuresAt(const QPointF& screen, const OverlayFrame& frame, double logicalDpi,
                                       const DepthDisplaySettings& settings = {}) const;

private:
    OverlayProjection projection_;
    std::string cellId_;
    QPainterPath coverage_;
    std::unique_ptr<DayPortrayal> portrayal_;
};

} // namespace enc::qt
