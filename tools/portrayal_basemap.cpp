// 从宿主底图的地理多边形独立绘制背景；不读取 ENC 要素或基准像素。
#include "portrayal_basemap.h"
#include <enc/gl/color.h>
#include <ogrsf_frmts.h>
#include <QPainter>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace {
constexpr double pi = 3.14159265358979323846;

// 将已裁入本帧的 WGS84 地理位置投到宿主墨卡托世界。
QPointF world(double lon, double lat)
{
    return {.5 + lon / 360., .5 - std::asinh(std::tan(lat * pi / 180.)) / (2*pi)};
}

// 多部件和孔洞保留原始环，避免港湾被底图陆地填平。
void appendPolygon(QPainterPath& path, const OGRGeometry& geo, const QTransform& transform)
{
    if (geo.IsEmpty()) return;
    const auto type = wkbFlatten(geo.getGeometryType());
    if (type == wkbMultiPolygon || type == wkbGeometryCollection) {
        for (const auto* part : *geo.toGeometryCollection()) appendPolygon(path, *part, transform);
    } else if (type == wkbPolygon) {
        for (const auto* ring : *geo.toPolygon()) {
            QPolygonF points;
            points.reserve(ring->getNumPoints());
            for (int i = 0; i < ring->getNumPoints(); ++i)
                points.append(transform.map(world(ring->getX(i), ring->getY(i))));
            path.addPolygon(points);
        }
    }
}
}

// 取视口内实际底图陆地。比例尺分级由采集清单记录，颜色沿用上游 GSHHS 与世界底图着色器。
void paintReferenceBasemap(QPainter& painter, const enc::qt::OverlayFrame& frame, const QString& path,
                           enc::ColorScheme scheme)
{
    auto* dataset = static_cast<GDALDataset*>(GDALOpenEx(path.toUtf8(), GDAL_OF_VECTOR, nullptr, nullptr, nullptr));
    std::unique_ptr<GDALDataset, decltype(&GDALClose)> handle(dataset, GDALClose);
    if (!handle || !dataset->GetLayerCount()) throw std::runtime_error("Cannot open host basemap");
    const auto inv = frame.worldToScreen.inverted();
    const auto nw = inv.map(frame.screenRect.topLeft());
    const auto se = inv.map(frame.screenRect.bottomRight());
    const auto latitude = [](double y) { return std::atan(std::sinh((.5-y)*2*pi))*180./pi; };
    auto* layer = dataset->GetLayer(0);
    const double west=(nw.x()-.5)*360., east=(se.x()-.5)*360., south=latitude(se.y()), north=latitude(nw.y());
    // 在地理坐标中裁剪后再投影，使城港尺度的 GL 设备只接收屏内坐标。
    if (west < -180 || east > 180) throw std::runtime_error("Host basemap replay across antimeridian unsupported");
    OGRLinearRing border;
    border.addPoint(west,south); border.addPoint(east,south); border.addPoint(east,north);
    border.addPoint(west,north); border.closeRings();
    OGRPolygon region;
    region.addRing(&border);
    layer->SetSpatialFilter(&region);
    const double dim = scheme == enc::ColorScheme::Day ? 1. : scheme == enc::ColorScheme::Dusk ? .5 : .25;
    // 上游 GL 以 GSHHS 水色清屏，再以 ShapeBaseChartSet 自身的陆色绘制多边形。
    const auto color = [](int r, int g, int b, double dim) {
        const auto channel = [dim](int c) { return enc::gl::shaderColorByte(static_cast<std::uint8_t>(c * dim)); };
        return QColor(channel(r),channel(g),channel(b));
    };
    painter.fillRect(frame.screenRect, color(170,195,240,dim));
    for (auto&& feature : *layer) {
        const auto* geometry = feature->GetGeometryRef();
        if (!geometry) continue;
        std::unique_ptr<OGRGeometry> clipped(geometry->Intersection(&region));
        if (!clipped) throw std::runtime_error("Failed to clip host basemap");
        QPainterPath shape;
        appendPolygon(shape, *clipped, frame.worldToScreen);
        painter.fillPath(shape, color(170,175,80,1.));
    }
}
