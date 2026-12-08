// 航标制度字样与航道边界笔画的外缘绘制。源边、外部空间和宿主视口分别保留。
#pragma once
#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include <enc/qt/feature_hit.h>
#include <enc/qt/overlay_projection.h>
#include <enc/qt/chart_quilt.h>
#include <QPainterPath>
#include <QTransform>

class QPainter;
namespace enc
{
struct Cell;
}
namespace enc::qt
{
class DayPortrayal;

// 只使用覆盖面的外环作为阻挡区：内孔及 CATCOV=2 不接收从本幅边缘伸出的字样。
QPainterPath chartFootprint(const Cell&, OverlayProjection);
QPainterPath nearbyCoverage(const QPainterPath& path, const QRectF& view);
QPainterPath quiltFootprint(const ChartQuilt&, const std::vector<QuiltLayer>&, const QRectF& view);

// 几何使用连续世界坐标，screen 为宿主逻辑像素。blocked 包含本幅和其它可见图幅的完整外环。
struct BoundaryFrame {
    QTransform projection;
    QRectF screen;
    QPainterPath owned, blocked;
    double scale;
    const QPainterPath* hostClip = nullptr;
};
void paintBoundaryMarks(QPainter&, const DayPortrayal&, const BoundaryFrame&, const DepthDisplaySettings&, ColorScheme);
std::vector<FeatureHit> pickBoundaryMarks(const DayPortrayal&, const BoundaryFrame&, QPointF screen,
                                          const DepthDisplaySettings&, double dpi, double ratio, bool gl);
} // namespace enc::qt
