// 将源海图水域与沉船图示编译到局部墨卡托网格，帧间复用三角形和物理尺寸符号。
#include <enc/qt/native_objects.h>
#include <enc/depth_portrayal.h>
#include "depth_symbols.h"
#include "geo_path.h"
#include "hazard_portrayal.h"
#include <tesselator.h>

#include <QPolygonF>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace enc::qt {
namespace {
constexpr auto mercator = OverlayProjection::WebMercator;

// 类别与记录号联合定位源对象，避免把不同图层中相同的 RCID 混用。
int objectIndex(const DayChart& chart, const char* objectClass, int id)
{
    const auto entry = std::find_if(chart.objects.begin(), chart.objects.end(), [=](const FeatureInfo& info) {
        return info.objectClass == objectClass && info.recordId == id;
    });
    if (entry == chart.objects.end())
        throw std::runtime_error(std::string("Missing chart object ") + objectClass + " #" + std::to_string(id));
    return static_cast<int>(entry - chart.objects.begin());
}

// 地理坐标以局部投影度输入，符号坐标以 96 DPI 的像素输入。
enum class VertexSpace { ProjectedDegrees, SymbolPixels };

// 同一次剖分提交所有轮廓，保留填充规则、内环和凹边界。复杂曲线在编译期一次展平。
void appendTriangles(std::vector<gl::Vertex>& vertices, const QPainterPath& path, QColor color, VertexSpace space)
{
    if (path.isEmpty())
        return;
    const bool symbol = space == VertexSpace::SymbolPixels;
    const double detail = symbol ? 8. : 1.;
    const auto contours = path.toSubpathPolygons(QTransform::fromScale(detail, detail));
    using Tess = std::unique_ptr<TESStesselator, decltype(&tessDeleteTess)>;
    Tess tess(tessNewTess(nullptr), tessDeleteTess);
    if (!tess)
        throw std::bad_alloc();
    bool hasContour = false;
    for (const auto& contour : contours) {
        if (contour.size() < 3)
            continue;
        std::vector<std::array<TESSreal,2>> points;
        points.reserve(contour.size());
        for (const auto& point : contour)
            points.push_back({static_cast<TESSreal>(point.x()/detail), static_cast<TESSreal>(point.y()/detail)});
        if (points.front() == points.back())
            points.pop_back();
        if (points.size() >= 3) {
            tessAddContour(tess.get(), 2, points.data(), static_cast<int>(sizeof(points.front())),
                           static_cast<int>(points.size()));
            hasContour = true;
        }
    }
    if (!hasContour)
        return;
    const int winding = path.fillRule() == Qt::OddEvenFill ? TESS_WINDING_ODD : TESS_WINDING_NONZERO;
    if (!tessTesselate(tess.get(), winding, TESS_POLYGONS, 3, 2, nullptr))
        throw std::runtime_error("Cannot tessellate chart geometry");
    const auto* positions = tessGetVertices(tess.get());
    const auto* indices = tessGetElements(tess.get());
    const auto count = static_cast<std::size_t>(tessGetElementCount(tess.get())) * 3;
    vertices.reserve(vertices.size() + count);
    const float r = static_cast<float>(color.redF()), g = static_cast<float>(color.greenF());
    const float b = static_cast<float>(color.blueF()), a = static_cast<float>(color.alphaF());
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = indices[i];
        if (index == TESS_UNDEF)
            throw std::runtime_error("Incomplete chart triangle");
        const float x = positions[2*index], y = positions[2*index+1];
        if (symbol)
            vertices.push_back({0, 0, x, y, r, g, b, a});
        else
            vertices.push_back({x/360.f, y/360.f, 0, 0, r, g, b, a});
    }
}
}

DayChart selectNativeObjects(const DayChart& chart, int areaId, int wreckId)
{
    if (!chart.error.empty())
        throw std::runtime_error(chart.error);
    const int waterIndex = objectIndex(chart, "DEPARE", areaId);
    const int shipIndex = objectIndex(chart, "WRECKS", wreckId);
    DayChart result;
    result.objects = {chart.objects[waterIndex], chart.objects[shipIndex]};
    for (const auto& feature : chart.features) {
        if (feature.objectIndex == waterIndex && feature.object == DayObject::DepthArea && !feature.areas.empty()) {
            result.features.push_back(feature);
            result.features.back().objectIndex = 0;
        }
    }
    for (const auto& wreck : chart.wrecks) {
        if (wreck.objectIndex == shipIndex) {
            result.wrecks.push_back(wreck);
            result.wrecks.back().objectIndex = 1;
        }
    }
    if (result.features.empty() || result.wrecks.size() != 1 || result.wrecks.front().geometry != HazardGeometry::Point)
        throw std::runtime_error("Expected a depth polygon and one wreck point");
    return result;
}

NativeObjects buildNativeObjects(const Cell& cell, const DayChart& chart, int areaId, int wreckId,
                                 const DepthDisplaySettings& settings, ColorScheme scheme)
{
    const auto selected = selectNativeObjects(chart, areaId, wreckId);
    const auto& wreck = selected.wrecks.front();
    if (!std::isfinite(wreck.position.lon) || !std::isfinite(wreck.position.lat))
        throw std::runtime_error("Invalid wreck point");
    const auto coverage = geo::coveragePath(cell, mercator);
    const auto anchor = geo::projectAnchor(wreck.position, coverage.boundingRect().center().x(), mercator);
    NativeObjects result;
    result.origin = anchor / geo::period + QPointF(.5, .5);
    for (const auto& feature : selected.features) {
        const auto water = prepareDepthArea(feature);
        if (water.unsurveyed || feature.scaleMinimum > 0)
            throw std::runtime_error("Expected a surveyed depth area without SCAMIN");
        const auto color = chartColor(scheme, depthAreaStyle(water.lower, water.upper, settings.safetyContour).color);
        for (const auto& area : feature.areas) {
            const auto shape = geo::alignTo(geo::projectPolygon(area, mercator), anchor.x());
            const auto clipped = shape.intersected(coverage);
            // 先在双精度空间减去原点，再把小范围坐标交给剖分库的单精度顶点。
            appendTriangles(result.vertices, clipped.translated(-anchor), color, VertexSpace::ProjectedDegrees);
        }
    }
    result.areaVertexCount = result.vertices.size();

    const auto rules = prepareHazard(wreck);
    const auto style = hazardStyle(rules, settings);
    result.wreckScaleMinimum = style.ignoreScaleMinimum ? 0 : wreck.scaleMinimum;
    if (!coverage.contains(anchor) || (settings.displayCategory < 2 && !style.displayBase))
        return result;
    // 先主符号，再叠测深与定位质量。所有符号部件共享同一地理锚点。
    const auto addMark = [&](HazardGlyph glyph) {
        for (const auto& part : hazardSymbol(glyph).parts) {
            auto color = chartColor(scheme, part.color);
            color.setAlphaF((4 - part.transparency) / 4.);
            appendTriangles(result.vertices, part.shape, color, VertexSpace::SymbolPixels);
        }
    };
    addMark(style.glyph);
    if (style.showDepth && rules.depth) {
        const auto shape = soundingOutline(*rules.depth, rules.swept, rules.unreliable);
        const auto ink = *rules.depth <= settings.safetyDepth ? ChartColor::SNDG2 : ChartColor::SNDG1;
        appendTriangles(result.vertices, shape, chartColor(scheme, ink), VertexSpace::SymbolPixels);
    }
    if (style.lowAccuracy)
        addMark(HazardGlyph::LOWACC01);
    return result;
}

} // namespace enc::qt
