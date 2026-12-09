// 将源海图水域与沉船图示编译到局部墨卡托网格，帧间复用三角形和物理尺寸符号。
#include <enc/qt/native_objects.h>
#include <enc/depth_portrayal.h>
#include "depth_symbols.h"
#include "geo_path.h"
#include "hazard_portrayal.h"
#include "lookup_engine.h"
#include <tesselator.h>

#include <QPolygonF>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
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

// 在编译场景时打包本次使用的符号。每个图块只产生两个三角形，移动相机时复用纹理。
class AtlasBuilder {
public:
    // 顶点先保存图集像素坐标，等所有图块加入后一次归一化。
    void add(NativeObjects& scene, const QImage& image, const QRectF& box, QRect sourceRect = {})
    {
        if (sourceRect.isEmpty()) sourceRect = image.rect();
        const QRect border = sourceRect.adjusted(-1,-1,1,1).intersected(image.rect());
        const QRect tile(QPoint(1,height_+1),sourceRect.size());
        tiles_.push_back({image.copy(border).convertToFormat(QImage::Format_RGBA8888),
                          sourceRect.translated(-border.topLeft())});
        width_ = std::max(width_, tile.width() + 2);
        height_ += tile.height() + 2;
        const auto corner = [&](bool right, bool bottom) -> gl::Vertex {
            return {0, 0, float(right ? box.right() : box.left()), float(bottom ? box.bottom() : box.top()),
                    1, 1, 1, 1, float(tile.x() + (right ? tile.width() : 0)),
                    float(tile.y() + (bottom ? tile.height() : 0))};
        };
        const auto tl = corner(false, false), tr = corner(true, false);
        const auto bl = corner(false, true), br = corner(true, true);
        scene.vertices.insert(scene.vertices.end(), {tl, tr, br, tl, br, bl});
    }

    // 重排小图集时保留原图集的四邻纹素，只有抵达源纹理外缘时才钳制到边。
    void finish(NativeObjects& scene) const
    {
        if (tiles_.empty()) return;
        auto& atlas = scene.atlas;
        atlas.width = width_;
        atlas.height = height_;
        atlas.rgba.resize(std::size_t(width_) * height_ * 4);
        int top = 0;
        for (const auto& tile : tiles_) {
            const auto& image = tile.image;
            const auto& box = tile.content;
            for (int y = -1; y <= box.height(); ++y) {
                const auto* source = image.constScanLine(std::clamp(box.y()+y,0,image.height()-1));
                auto* row = atlas.rgba.data() + std::size_t(top+y+1)*width_*4;
                std::memcpy(row,source+std::max(0,box.left()-1)*4,4);
                std::memcpy(row+4,source+box.left()*4,box.width()*4);
                std::memcpy(row+4+box.width()*4,source+std::min(image.width()-1,box.right()+1)*4,4);
            }
            top += box.height() + 2;
        }
        for (auto i = scene.areaVertexCount; i < scene.vertices.size(); ++i) {
            auto& vertex = scene.vertices[i];
            if (vertex.u < 0) continue;
            vertex.u /= width_;
            vertex.v /= height_;
        }
    }

private:
    struct Tile { QImage image; QRect content; }; // content 外侧一圈供双线性采样。
    std::vector<Tile> tiles_;
    int width_ = 0, height_ = 0;
};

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
    result.compilationScale=chart.compilationScale;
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
    result.display=settings;
    result.compilationScale=selected.compilationScale;
    result.areaPeriod=FeaturePeriod::from(selected.objects[0]);
    result.wreckPeriod=FeaturePeriod::from(selected.objects[1]);
    result.origin = anchor / geo::period + QPointF(.5, .5);
    for (const auto& feature : selected.features) {
        const auto water = prepareDepthArea(feature);
        if (water.unsurveyed)
            throw std::runtime_error("Expected a surveyed depth area");
        const auto color = chartColor(scheme, depthAreaStyle(water.lower, water.upper, settings).color);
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
    result.wreckScaleMinimum = wreck.scaleMinimum;
    result.wreckLookupCategory=style.ignoreScaleMinimum ? 0 : 2;
    result.wreckCategory=style.displayBase ? 0 : 2;
    if (!coverage.contains(anchor) || !featureScale(settings,"WRECKS",result.wreckLookupCategory,4,result.wreckCategory,
                                                   wreck.scaleMinimum,1,result.compilationScale))
        return result;
    AtlasBuilder atlas;
    const auto addVector = [&](const NavSymbol& symbol) {
        for (const auto& part : symbol.parts) {
            if (!part.visible(&settings.textGroups)) continue;
            auto color = chartColor(scheme, part.color);
            color.setAlphaF((4 - part.transparency) / 4.);
            appendTriangles(result.vertices, part.shape, color, VertexSpace::SymbolPixels);
        }
    };
    const auto addMark = [&](HazardGlyph glyph) {
        if (const auto* bitmap = hazardBitmap(glyph, scheme))
            atlas.add(result,lookupEngine().symbolAtlas(scheme),bitmap->bounds96,bitmap->atlasRect);
    };
    // 按上游指令叠放中心符号、文字、净空线、测深和位置质量标志。
    addMark(style.glyph);
    result.labelFirst=result.vertices.size();
    if (style.showWreckLabel && (settings.textGroups.count(-1) || settings.textGroups.count(21))) {
        const auto run = wreckLabel(96,1,scheme,true);
        if (!run.image.isNull()) atlas.add(result,run.image,run.bounds);
    }
    result.labelCount=result.vertices.size()-result.labelFirst;
    if (style.showSafeClearance)
        addMark(HazardGlyph::WRECKS07);
    if (style.showDepth && rules.depth) {
        for (const auto* digit : wreckSoundingGlyphs(*rules.depth, settings.safetyDepth, rules.swept, rules.unreliable, scheme, settings.depthUnit)) {
            if (digit->image.isNull()) addVector(digit->vector);
            else atlas.add(result,lookupEngine().symbolAtlas(scheme),digit->bounds96,digit->atlasRect);
        }
    }
    if (style.lowAccuracy)
        addMark(style.qualityGlyph);
    atlas.finish(result);
    return result;
}

} // namespace enc::qt
