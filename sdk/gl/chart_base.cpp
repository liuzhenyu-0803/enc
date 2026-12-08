// 海图基础面线的可移植准备和剖分。裁剪在双精度连续墨卡托坐标中完成。
#include <enc/gl/chart_base.h>
#include <enc/gl/line_style.h>
#include <enc/depth_portrayal.h>
#include <cpl_conv.h>
#include <cpl_quad_tree.h>
#include <ogr_geometry.h>
#include <tesselator.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace enc::gl
{
namespace
{
using Geometry = std::unique_ptr<OGRGeometry>;
constexpr double pi = 3.14159265358979323846;

// 向同一连续世界副本投影，独立内环和跨日期线的源边沿用最短经度变化。
void project(const Ring& points, OGRLineString& path, double reference, bool closed)
{
    const bool wholeWorld = closed && !points.empty() && std::all_of(points.begin(), points.end(), [](GeoPoint p) {
                                return std::abs(p.lon) == 180.;
                            });
    double x = reference;
    for (const auto p : points) {
        if (!std::isfinite(p.lon) || !std::isfinite(p.lat))
            throw std::runtime_error("海图路径包含无效坐标");
        const double lon = (p.lon + 180.) / 360.;
        x = wholeWorld ? lon : x + std::remainder(lon - x, 1.);
        const double latitude = std::clamp(p.lat, -85.05112877980659, 85.05112877980659) * pi / 180.;
        path.addPoint(x, .5 - std::asinh(std::tan(latitude)) / (2. * pi));
    }
    if (closed)
        path.closeRings();
}

// 环自交时先取得有效的面几何，GEOS 才能一致处理孔和不同面片之间的接触。
Geometry polygon(const Polygon& input, double reference)
{
    auto output = std::make_unique<OGRPolygon>();
    if (input.outer.size() < 3)
        return output;
    OGRLinearRing exterior;
    project(input.outer, exterior, reference, true);
    output->addRing(&exterior);
    for (const auto& part : input.holes) {
        if (part.size() < 3)
            continue;
        OGRLinearRing hole;
        project(part, hole, exterior.getX(0), true);
        output->addRing(&hole);
    }
    if (output->IsValid())
        return output;
    Geometry valid(output->MakeValid());
    if (!valid)
        throw std::runtime_error("不能修复海图面");
    return valid;
}

// 将靠近日期线的覆盖片对齐后求并，并排除 CATCOV=2 的位置。
Geometry coverageOf(const Cell& cell, double reference)
{
    Geometry coverage;
    for (const auto& area : cell.coverage) {
        auto piece = polygon(area, reference);
        if (piece->IsEmpty())
            continue;
        coverage = coverage ? Geometry(coverage->Union(piece.get())) : std::move(piece);
        if (!coverage)
            throw std::runtime_error("海图覆盖并集计算失败");
    }
    if (!coverage)
        return std::make_unique<OGRPolygon>();
    OGREnvelope extent;
    coverage->getEnvelope(&extent);
    for (const auto& excluded : cell.exclusions) {
        auto mask = polygon(excluded, reference);
        if (mask->IsEmpty())
            continue;
        OGREnvelope cut;
        mask->getEnvelope(&cut);
        const auto first = static_cast<int>(std::ceil(extent.MinX - cut.MaxX));
        const auto last = static_cast<int>(std::floor(extent.MaxX - cut.MinX));
        for (int copy = first; copy <= last; ++copy) {
            auto shifted = copy ? polygon(excluded, reference + copy) : Geometry{};
            coverage.reset(coverage->Difference(copy ? shifted.get() : mask.get()));
            if (!coverage)
                throw std::runtime_error("海图覆盖排除区计算失败");
        }
    }
    return coverage;
}

// OGR 的几何操作可能返回集合；仅按请求遍历具有面积或长度的子几何。
template <class Visit> void eachGeometry(const OGRGeometry& shape, OGRwkbGeometryType kind, const Visit& visit)
{
    if (shape.IsEmpty())
        return;
    const auto type = wkbFlatten(shape.getGeometryType());
    if (type == kind)
        visit(shape);
    else if (OGR_GT_IsSubClassOf(type, wkbGeometryCollection)) {
        for (const auto* part : *shape.toGeometryCollection())
            eachGeometry(*part, kind, visit);
    }
}

// 以屏幕中心为局部原点剖分，避免单精度的全球坐标吞掉窄岸线和细小面孔。
void triangles(const OGRGeometry& shape, const ChartBaseView& view, const std::array<std::uint8_t, 3>& color,
               std::vector<Vertex>& vertices)
{
    eachGeometry(shape, wkbPolygon, [&](const OGRGeometry& part) {
        std::unique_ptr<TESStesselator, decltype(&tessDeleteTess)> tess(tessNewTess(nullptr), tessDeleteTess);
        if (!tess)
            throw std::bad_alloc();
        const auto ring = [&](const OGRLinearRing& boundary) {
            const auto n = boundary.getNumPoints() - 1;
            if (n < 3)
                return;
            std::vector<std::array<TESSreal, 2>> coords(n);
            for (int i = 0; i < n; ++i)
                coords[i] = {static_cast<float>((boundary.getX(i) - view.centerX) * view.worldPixels),
                             static_cast<float>((boundary.getY(i) - view.centerY) * view.worldPixels)};
            tessAddContour(tess.get(), 2, coords.data(), sizeof(coords[0]), n);
        };
        const auto& poly = *part.toPolygon();
        ring(*poly.getExteriorRing());
        for (int i = 0; i < poly.getNumInteriorRings(); ++i)
            ring(*poly.getInteriorRing(i));
        if (!tessTesselate(tess.get(), TESS_WINDING_ODD, TESS_POLYGONS, 3, 2, nullptr))
            throw std::runtime_error("不能剖分海图面");
        const auto* points = tessGetVertices(tess.get());
        const auto* indices = tessGetElements(tess.get());
        for (int i = 0; i < tessGetElementCount(tess.get()) * 3; ++i) {
            const auto k = indices[i];
            if (k == TESS_UNDEF)
                throw std::runtime_error("海图三角形不完整");
            vertices.push_back({static_cast<float>(points[2 * k] / view.worldPixels),
                                static_cast<float>(points[2 * k + 1] / view.worldPixels), 0, 0, color[0] / 255.f,
                                color[1] / 255.f, color[2] / 255.f, 1});
        }
    });
}

// 在投影中构建有序裁剪矩形，供 GEOS 对真实单元覆盖与视口求交。
OGRPolygon rectangle(const OGREnvelope& box)
{
    OGRLinearRing ring;
    ring.addPoint(box.MinX, box.MinY);
    ring.addPoint(box.MaxX, box.MinY);
    ring.addPoint(box.MaxX, box.MaxY);
    ring.addPoint(box.MinX, box.MaxY);
    ring.closeRings();
    OGRPolygon result;
    result.addRing(&ring);
    return result;
}

// 沿原始几何量取全程距离，使平移视口时虚线起点稳定。只生成靠近本帧的段。
Geometry dashed(const OGRLineString& line, const OGREnvelope& box, double width)
{
    auto result = std::make_unique<OGRMultiLineString>();
    const double dash = 4 * width, period = 6 * width;
    double distance = 0;
    for (int i = 1; i < line.getNumPoints(); ++i) {
        const double x = line.getX(i - 1), y = line.getY(i - 1);
        const double dx = line.getX(i) - x, dy = line.getY(i) - y, length = std::hypot(dx, dy);
        if (length == 0)
            continue;
        // Liang–Barsky 参数区间用于只访问本视口穿过的虚线周期。
        double first = 0., last = 1.;
        const auto cut = [&](double p, double q) {
            if (p == 0)
                return q >= 0;
            if (p < 0)
                first = std::max(first, q / p);
            else
                last = std::min(last, q / p);
            return last >= first;
        };
        if (cut(-dx, x - box.MinX) && cut(dx, box.MaxX - x) && cut(-dy, y - box.MinY) && cut(dy, box.MaxY - y)) {
            const double lo = first * length, hi = last * length;
            for (double a = lo - std::fmod(distance + lo, period); a < hi; a += period) {
                const double from = std::max(a, lo), to = std::min(a + dash, hi);
                if (from >= to)
                    continue;
                OGRLineString stroke;
                stroke.addPoint(x + dx * from / length, y + dy * from / length);
                stroke.addPoint(x + dx * to / length, y + dy * to / length);
                result->addGeometry(&stroke);
            }
        }
        distance += length;
    }
    return result;
}
} // namespace

// 路径及其属性在单元载入时编译；安全线、显示类别、比例尺及调色在每帧求值。
struct ChartBase::Impl {
    struct Item {
        Geometry path;
        OGREnvelope bounds;
        DayObject object;
        DepthAreaRules depth{};
        DepthContourRules contour{};
        int scaleMinimum = 0, coastCategory = 0, radar = 0, quality = 0;
        struct Edge {
            double shallow, deep;
            std::optional<double> contour;
        };
        std::optional<Edge> edge;
    };
    Geometry coverage;
    OGREnvelope bounds;
    std::vector<Item> items;
    std::vector<double> levels;
    std::unique_ptr<CPLQuadTree, decltype(&CPLQuadTreeDestroy)> tree{nullptr, CPLQuadTreeDestroy};

    // 每个世界副本分别筛选并编译当前视口，日期线可同时出现连续的两侧。
    void appendView(const ChartBaseView& view, const DepthDisplaySettings& settings, const ChartPalette& palette,
                    std::vector<Vertex>& output) const;
};

ChartBase::ChartBase(const Cell& cell, const DayChart& chart) : impl_(std::make_unique<Impl>())
{
    if (!chart.error.empty())
        throw std::runtime_error(chart.error);
    if (!OGRGeometryFactory::haveGEOS())
        throw std::runtime_error("海图裁剪需要启用 GEOS 的 GDAL");
    double reference = .5;
    for (const auto& area : cell.coverage)
        if (!area.outer.empty()) {
            reference = (area.outer.front().lon + 180.) / 360.;
            break;
        }
    auto& target = *impl_;
    target.coverage = coverageOf(cell, reference);
    if (target.coverage->IsEmpty())
        return;
    target.coverage->getEnvelope(&target.bounds);
    reference = (target.bounds.MinX + target.bounds.MaxX) / 2.;
    const auto add = [&](const DayFeature& feature, Geometry shape, const SeabedEdge* edge) {
        if (shape->IsEmpty())
            return;
        Impl::Item item;
        shape->getEnvelope(&item.bounds);
        if (!item.bounds.Intersects(target.bounds))
            return;
        item.path = std::move(shape);
        item.object = feature.object;
        item.depth = prepareDepthArea(feature);
        item.contour = prepareDepthContour(feature);
        item.scaleMinimum = feature.scaleMinimum;
        item.coastCategory = feature.coastCategory;
        item.radar = feature.radarConspicuous;
        item.quality = feature.positionQuality;
        if (edge)
            item.edge = Impl::Item::Edge{edge->shallowLimit, edge->deepLimit, edge->contourDepth};
        target.items.push_back(std::move(item));
    };
    // 整世界覆盖可能把同一条跨日期线的边拆在零和一两侧。两段都要进入空间索引。
    const auto addCopies = [&](const DayFeature& feature, const SeabedEdge* edge, const auto& make) {
        Geometry shape = make(reference);
        if (shape->IsEmpty())
            return;
        OGREnvelope box;
        shape->getEnvelope(&box);
        if (box.MaxX - box.MinX < 1.) {
            const auto first = static_cast<int>(std::ceil(target.bounds.MinX - box.MaxX));
            const auto last = static_cast<int>(std::floor(target.bounds.MaxX - box.MinX));
            for (int copy = first; copy <= last; ++copy)
                if (copy)
                    add(feature, make(reference + copy), edge);
        }
        add(feature, std::move(shape), edge);
    };
    const auto addLine = [&](const DayFeature& feature, const Ring& points, const SeabedEdge* edge) {
        if (points.size() < 2)
            return;
        addCopies(feature, edge, [&](double center) {
            auto shape = std::make_unique<OGRLineString>();
            project(points, *shape, center, false);
            return shape;
        });
    };
    for (const auto& feature : chart.features) {
        if (feature.object == DayObject::DepthContour && feature.contourDepth && std::isfinite(*feature.contourDepth) &&
            std::any_of(feature.lines.begin(), feature.lines.end(), [](const Ring& r) { return r.size() >= 2; }))
            target.levels.push_back(*feature.contourDepth);
        for (const auto& area : feature.areas)
            addCopies(feature, nullptr, [&](double center) { return polygon(area, center); });
        for (const auto& line : feature.lines)
            addLine(feature, line, nullptr);
    }
    for (const auto& edge : chart.seabedEdges) {
        DayFeature feature;
        feature.object = DayObject::DepthContour;
        feature.positionQuality = edge.positionQuality;
        addLine(feature, edge.points, &edge);
    }
    std::sort(target.levels.begin(), target.levels.end());
    target.levels.erase(std::unique(target.levels.begin(), target.levels.end()), target.levels.end());
    // 面填色同优先级时，陆面压住与海水几何重合的部分，读入要素顺序不影响岸边。
    std::stable_partition(target.items.begin(), target.items.end(),
                          [](const Impl::Item& item) { return item.object == DayObject::DepthArea; });
    // items 构造完毕后其地址固定。查询只访问可能在视口出现的源部件。
    const CPLRectObj extent{target.bounds.MinX, target.bounds.MinY, target.bounds.MaxX, target.bounds.MaxY};
    target.tree.reset(CPLQuadTreeCreate(&extent, nullptr));
    if (!target.tree)
        throw std::bad_alloc();
    for (auto& item : target.items) {
        const CPLRectObj box{item.bounds.MinX, item.bounds.MinY, item.bounds.MaxX, item.bounds.MaxY};
        CPLQuadTreeInsertWithBounds(target.tree.get(), &item, &box);
    }
}

ChartBase::~ChartBase() = default;

std::vector<Vertex> ChartBase::vertices(const ChartBaseView& request, const DepthDisplaySettings& settings,
                                        const ChartPalette& palette) const
{
    std::vector<Vertex> output;
    constexpr double maxViewport = std::numeric_limits<int>::max();
    if (!std::isfinite(request.centerX) || !std::isfinite(request.centerY) || !std::isfinite(request.worldPixels) ||
        request.worldPixels < 1 || !std::isfinite(request.width) || request.width <= 0 || request.width > maxViewport ||
        !std::isfinite(request.height) || request.height <= 0 || request.height > maxViewport ||
        !std::isfinite(request.scaleDenominator) || request.scaleDenominator <= 0 || impl_->coverage->IsEmpty())
        return output;
    auto view = request;
    const double reference = (impl_->bounds.MinX + impl_->bounds.MaxX) / 2.;
    const double center = reference + std::remainder(view.centerX - reference, 1.);
    const double halfWidth = view.width / (2 * view.worldPixels);
    // 比整圈更宽的目标会看到多个连续的世界副本。每个副本单独传入自己的局部原点。
    const double first = std::ceil(impl_->bounds.MinX - center - halfWidth);
    const double last = std::floor(impl_->bounds.MaxX - center + halfWidth);
    for (double turn = first; turn <= last; ++turn) {
        view.centerX = center + turn;
        impl_->appendView(view, settings, palette, output);
    }
    return output;
}

void ChartBase::Impl::appendView(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                 const ChartPalette& palette, std::vector<Vertex>& output) const
{
    OGREnvelope box;
    box.MinX = view.centerX - view.width / (2 * view.worldPixels);
    box.MaxX = 2 * view.centerX - box.MinX;
    box.MinY = view.centerY - view.height / (2 * view.worldPixels);
    box.MaxY = 2 * view.centerY - box.MinY;
    if (!box.Intersects(bounds))
        return;
    auto screen = rectangle(box);
    Geometry mask(coverage->Intersection(&screen));
    if (!mask)
        throw std::runtime_error("海图视口裁剪计算失败");
    if (mask->IsEmpty())
        return;
    const auto selected = selectSafetyContour(levels, settings.safetyContour);
    struct Command {
        const Impl::Item* item;
        ChartColor color;
        double width;
        bool dashed;
    };
    std::array<std::vector<Command>, 9> priorities;
    const auto queue = [&](const Impl::Item& item, int p, ChartColor color, double width = 0., bool dash = false) {
        priorities[p].push_back({&item, color, width, dash});
    };
    // 给可见范围增加最宽线的半线宽，以便边缘外的中心线仍可落墨于图内。
    OGREnvelope padded = box;
    // 固定版本 RenderGLLS 只在显示密度超过 7 px/mm 时按名义线宽的六分之一毫米放大。
    const double margin = cartographicLineWidth(4., settings.displayPixelsPerMm) / view.worldPixels;
    padded.MinX -= margin;
    padded.MaxX += margin;
    padded.MinY -= margin;
    padded.MaxY += margin;
    const CPLRectObj boundsQuery{padded.MinX, padded.MinY, padded.MaxX, padded.MaxY};
    int count = 0;
    std::unique_ptr<void*, decltype(&CPLFree)> hits(CPLQuadTreeSearch(tree.get(), &boundsQuery, &count), CPLFree);
    std::vector<const Item*> ordered;
    ordered.reserve(count);
    for (int i = 0; i < count; ++i)
        ordered.push_back(static_cast<const Item*>(hits.get()[i]));
    std::sort(ordered.begin(), ordered.end());
    for (const auto* candidate : ordered) {
        const auto& item = *candidate;
        const bool tooSmall = item.scaleMinimum > 0 && item.scaleMinimum < view.scaleDenominator;
        if (item.object == DayObject::DepthContour) {
            const auto line = item.edge ? DepthContourStyle{true, item.contour.lowAccuracy}
                                        : depthContourStyle(item.contour, settings.safetyContour, selected);
            if (item.edge && !showSeabedSafetyEdge(item.edge->shallow, item.edge->deep, item.edge->contour,
                                                   settings.safetyContour, selected))
                continue;
            if (!line.safety && (tooSmall || settings.displayCategory < 2))
                continue;
            queue(item, line.priority(), line.color(), line.width(), line.lowAccuracy);
        } else if (!tooSmall) {
            if (item.object == DayObject::DepthArea && !item.depth.unsurveyed)
                queue(item, 1, depthAreaStyle(item.depth.lower, item.depth.upper, settings.safetyContour).color);
            else if (item.object == DayObject::LandArea)
                queue(item, 1, ChartColor::LANDA);
            else if (item.object == DayObject::Coastline) {
                const int c = item.coastCategory;
                const bool dash = c == 6 || c == 7 || c == 8 || c == 10;
                if (!dash && item.quality >= 2 && item.quality <= 9)
                    continue;
                if (!dash && item.radar == 1)
                    queue(item, 7, ChartColor::CHMGF, 3);
                queue(item, 7, ChartColor::CSTLN, 1, dash);
            }
        }
    }
    // 对完整笔迹求交，防止半线宽渗进无数据孔；平端及斜接与海图简单线几何一致。
    const char* options[] = {"ENDCAP_STYLE=FLAT", "JOIN_STYLE=MITRE", nullptr};
    auto lineClip = rectangle(padded);
    for (const auto& group : priorities)
        for (const auto& command : group) {
            const auto& item = *command.item;
            Geometry strokes, pattern, shortened;
            const OGRGeometry* source = item.path.get();
            if (command.width > 0) {
                const double width =
                    cartographicLineWidth(command.width, settings.displayPixelsPerMm) / view.worldPixels;
                if (command.dashed) {
                    pattern = dashed(*source->toLineString(), padded, width);
                    source = pattern.get();
                } else if (!padded.Contains(item.bounds)) {
                    // 长岸线先截在视口外的余量处，平移不必缓冲远处已不可见的几千个顶点。
                    shortened.reset(source->Intersection(&lineClip));
                    if (!shortened)
                        throw std::runtime_error("海图线段裁剪计算失败");
                    source = shortened.get();
                }
                strokes.reset(source->BufferEx(width / 2, options));
                if (!strokes)
                    throw std::runtime_error("海图线宽轮廓计算失败");
                source = strokes.get();
            }
            Geometry clipped(source->Intersection(mask.get()));
            if (!clipped)
                throw std::runtime_error("海图要素裁剪计算失败");
            triangles(*clipped, view, palette[static_cast<std::size_t>(command.color)], output);
        }
}
} // namespace enc::gl
