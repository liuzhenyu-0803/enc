// 单幅海图中一条实测水深区与一处点状沉船的原生绘制数据。
#pragma once

#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <enc/color_scheme.h>
#include <enc/gl/overlay_renderer.h>
#include <QPointF>
#include <cstddef>

namespace enc::qt {

// 水域的顶点相对原点使用归一化墨卡托坐标；沉船各部件以 96 DPI 像素偏移定位。
struct NativeObjects {
    QPointF origin;
    std::vector<gl::Vertex> vertices;
    std::size_t areaVertexCount = 0;
    int wreckScaleMinimum = 0;
    gl::SymbolAtlas atlas;
    DepthDisplaySettings display;
    FeaturePeriod areaPeriod,wreckPeriod;
    int compilationScale=0, wreckLookupCategory=2, wreckCategory=2;
    std::size_t labelFirst=0,labelCount=0;
    double wreckScale(double denominator) const {
        return wreckPeriod.allows(display.visibility) ? featureScale(display,"WRECKS",wreckLookupCategory,4,
                wreckCategory,wreckScaleMinimum,denominator,compilationScale) : 0;
    }
};

// 按源类与记录号提取两条对象；保留沉船所处水域与质量信息，用于 Qt 参考绘制和点选。
DayChart selectNativeObjects(const DayChart& chart, int areaId, int wreckId);

// 在后台将两条对象编译成三角形。接受有测深范围的水域及点状沉船。
// 未找到指定对象或输入几何不适用时抛 std::runtime_error；无需当前图形上下文。
NativeObjects buildNativeObjects(const Cell& cell, const DayChart& chart, int areaId, int wreckId,
                                 const DepthDisplaySettings& settings = {}, ColorScheme scheme = ColorScheme::Day);

} // namespace enc::qt
