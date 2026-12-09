// 海图基础面线的可移植准备和剖分。裁剪在双精度连续墨卡托坐标中完成。
#include "frame_profile.h"
#include "chart_memory.h"
#include <enc/gl/chart_base.h>
#include "chart_geometry.h"
#include <enc/gl/line_style.h>
#include <enc/depth_portrayal.h>
#include <cpl_conv.h>
#include <cpl_quad_tree.h>
#include <ogr_geometry.h>
#include <ogr_api.h>
#include <tesselator.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>

namespace enc::gl
{
namespace
{
using namespace geo;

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

// 保留穿过屏幕的原始边及两个端点。只在它们外侧裁掉远处几何，避免整块海岸参与剖分。
OGREnvelope areaClipBounds(const OGRGeometry& shape, const OGREnvelope& screen, const ChartBaseView& view)
{
    auto bounds=screen;
    eachGeometry(shape,wkbPolygon,[&](const OGRGeometry& part) {
        for (const auto* ring : *part.toPolygon()) {
            if (!ring->getNumPoints()) continue;
            double ax=ring->getX(0), ay=ring->getY(0);
            for (int i=1;i<ring->getNumPoints();++i) {
                const double bx=ring->getX(i), by=ring->getY(i);
                if (std::max(ax,bx)>=screen.MinX && std::min(ax,bx)<=screen.MaxX &&
                    std::max(ay,by)>=screen.MinY && std::min(ay,by)<=screen.MaxY) {
                    bounds.Merge(ax,ay);
                    bounds.Merge(bx,by);
                }
                ax=bx; ay=by;
            }
        }
    });
    // 给保留的原端点留一个物理像素；极长边仍在双精度下裁到单精度可保留 8 位亚像素的范围。
    const double pixel=1./view.worldPixels;
    const double limit=32768.*pixel;
    bounds.MinX=std::max(bounds.MinX-pixel,std::min(view.centerX-limit,screen.MinX));
    bounds.MaxX=std::min(bounds.MaxX+pixel,std::max(view.centerX+limit,screen.MaxX));
    bounds.MinY=std::max(bounds.MinY-pixel,std::min(view.centerY-limit,screen.MinY));
    bounds.MaxY=std::min(bounds.MaxY+pixel,std::max(view.centerY+limit,screen.MaxY));
    return bounds;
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
        bool polygonInCoverage=false;
        int objectIndex = -1;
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
    OGRPreparedGeometryUniquePtr prepared;
    bool rectangular = false;
    std::string cellId;
    std::map<int, FeatureInfo> features;
    OGREnvelope bounds;
    std::vector<Item> items;
    std::vector<double> levels;
    std::unique_ptr<CPLQuadTree, decltype(&CPLQuadTreeDestroy)> tree{nullptr, CPLQuadTreeDestroy};

    // 每个世界副本分别筛选并编译当前视口，日期线可同时出现连续的两侧。
    void appendView(const ChartBaseView& view, const DepthDisplaySettings& settings, const ChartPalette& palette,
                    ChartBaseMesh& output,bool includeLines,AreaClip areaClip) const;
};

std::size_t ChartBase::estimatedCpuBytes() const {
    const auto& s=*impl_;
    auto bytes=sizeof(s)+s.cellId.capacity()+memory::storage(s.items)+memory::storage(s.levels);
    // OGR 内部容器不公开容量，以含坐标、环头和部件头的 WKB 大小计几何负载。
    if (s.coverage) bytes+=s.coverage->WkbSize()*(s.prepared?2:1);
    for (const auto& item:s.items) bytes+=item.path->WkbSize()+sizeof(OGRGeometry);
    for (const auto& entry:s.features) bytes+=sizeof(entry)+3*sizeof(void*)+memory::record(entry.second);
    if (s.tree) {
        int count=0,nodes=0,depth=0,bucket=0;
        CPLQuadTreeGetStats(s.tree.get(),&count,&nodes,&depth,&bucket);
        bytes+=std::size_t(nodes)*(sizeof(CPLRectObj)+7*sizeof(void*))+std::size_t(count)*sizeof(void*);
    }
    return bytes;
}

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
    target.cellId = cell.id;
    target.coverage = coverageOf(cell, reference);
    if (target.coverage->IsEmpty())
        return;
    target.coverage->getEnvelope(&target.bounds);
    target.rectangular=target.coverage->IsRectangle();
    if (!target.rectangular)
        target.prepared.reset(OGRCreatePreparedGeometry(OGRGeometry::ToHandle(target.coverage.get())));
    reference = (target.bounds.MinX + target.bounds.MaxX) / 2.;
    const auto add = [&](const DayFeature& feature, Geometry shape, const SeabedEdge* edge) {
        if (shape->IsEmpty())
            return;
        Impl::Item item;
        item.objectIndex = edge ? edge->objectIndex : feature.objectIndex;
        if (item.objectIndex >= 0 && std::size_t(item.objectIndex) < chart.objects.size())
            target.features.try_emplace(item.objectIndex,chart.objects[item.objectIndex]);
        else
            item.objectIndex = -1;
        shape->getEnvelope(&item.bounds);
        if (!item.bounds.Intersects(target.bounds))
            return;
        if (shape->getDimension()==2) {
            // 仅一次将源面裁到本图归属，平移时只需矩形视口。孔中或已分给邻幅的部件不进空间树。
            const bool covered=target.rectangular ? target.bounds.Contains(item.bounds) :
                (target.prepared ? OGRPreparedGeometryContains(target.prepared.get(),OGRGeometry::ToHandle(shape.get())) :
                                   target.coverage->Contains(shape.get()));
            if (!covered) {
                shape.reset(shape->Intersection(target.coverage.get()));
                if (!shape) throw std::runtime_error("Cannot intersect source area with chart coverage");
                if (shape->IsEmpty() || shape->getDimension()<2) return;
                shape->getEnvelope(&item.bounds);
            }
            item.polygonInCoverage=true;
        }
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

std::vector<Vertex> ChartBase::fillArea(const ChartBaseView& view,const std::vector<Polygon>& polygons,
                                        std::array<std::uint8_t,3> color) const
{
    profile::Timer frameTimer(profile::FillArea);
    std::vector<Vertex> vertices;
    if (impl_->coverage->IsEmpty()) return vertices;
    const double halfX=view.width*.5/view.worldPixels,halfY=view.height*.5/view.worldPixels;
    OGREnvelope box;
    box.Merge(view.centerX-halfX,view.centerY-halfY);
    box.Merge(view.centerX+halfX,view.centerY+halfY);
    const double origin=(impl_->bounds.MinX+impl_->bounds.MaxX)*.5;
    for (const auto& area:polygons) {
        auto shape=polygon(area,origin);
        OGREnvelope extent;
        shape->getEnvelope(&extent);
        if (extent.MaxY<box.MinY || extent.MinY>box.MaxY) continue;
        for (double turn=std::ceil(box.MinX-extent.MaxX);turn<=std::floor(box.MaxX-extent.MinX);++turn) {
            auto local=view;
            local.centerX-=turn;
            OGREnvelope window=box;
            window.MinX-=turn; window.MaxX-=turn;
            auto rect=rectangle(window);
            Geometry visible(shape->Intersection(&rect));
            if (!visible) throw std::runtime_error("Cannot clip chart polygon to viewport");
            if (visible->IsEmpty()) continue;
            const bool covered=impl_->rectangular ? impl_->bounds.Contains(extent) :
                (impl_->prepared ? OGRPreparedGeometryContains(impl_->prepared.get(),OGRGeometry::ToHandle(visible.get())) :
                                   impl_->coverage->Contains(visible.get()));
            if (!covered)
                visible.reset(visible->Intersection(impl_->coverage.get()));
            if (!visible) throw std::runtime_error("Cannot clip chart polygon to coverage");
            triangles(*visible,local,color,vertices);
        }
    }
    return vertices;
}

ChartBase::~ChartBase() = default;

const std::string& ChartBase::cellId() const { return impl_->cellId; }

const FeatureInfo* ChartBase::feature(int objectIndex) const
{
    const auto it = impl_->features.find(objectIndex);
    return it == impl_->features.end() ? nullptr : &it->second;
}

bool ChartBase::covers(double worldX, double worldY) const
{
    profile::Timer frameTimer(profile::CoverageTest);
    if (impl_->coverage->IsEmpty() || !std::isfinite(worldX) || !std::isfinite(worldY)) return false;
    const auto& box = impl_->bounds;
    if (worldY < box.MinY || worldY > box.MaxY) return false;
    for (double copy = std::ceil(box.MinX-worldX); copy <= std::floor(box.MaxX-worldX); ++copy) {
        OGRPoint point(worldX+copy,worldY);
        if (impl_->rectangular || (impl_->prepared
            ? OGRPreparedGeometryIntersects(impl_->prepared.get(),OGRGeometry::ToHandle(&point))
            : impl_->coverage->Intersects(&point))) return true;
    }
    return false;
}

std::vector<Vertex> ChartBase::clipMarks(const ChartBaseView& view, const std::vector<Vertex>& marks) const
{
    profile::Timer frameTimer(profile::ClipMarks);
    std::vector<Vertex> result;
    if (marks.empty() || impl_->coverage->IsEmpty()) return result;
    // 多数整组笔迹都在覆盖区内部，只对真正跨边或孔洞的组逐三角形裁剪。
    OGREnvelope bounds;
    for (const auto& p:marks)
        bounds.Merge(view.centerX+p.x+p.dx/view.worldPixels,view.centerY+p.y+p.dy/view.worldPixels);
    if (bounds.MaxY<impl_->bounds.MinY || bounds.MinY>impl_->bounds.MaxY) return result;
    const auto& domain=impl_->bounds;
    bool intersects=false;
    // 用一次编制的 GEOS 预处理索引筛整组符号；完全落在邻图或孔里的图元无须逐三角形求交。
    for (double turn=std::ceil(domain.MinX-bounds.MaxX);turn<=std::floor(domain.MaxX-bounds.MinX);++turn) {
        auto shifted=bounds;
        shifted.MinX+=turn; shifted.MaxX+=turn;
        if (impl_->rectangular) {
            if (domain.Contains(shifted)) return marks;
            intersects=true;
        } else {
            auto box=rectangle(shifted);
            auto handle=OGRGeometry::ToHandle(&box);
            if (domain.Contains(shifted) && (impl_->prepared ? OGRPreparedGeometryContains(impl_->prepared.get(),handle)
                                                            : impl_->coverage->Contains(&box))) return marks;
            if (impl_->prepared ? OGRPreparedGeometryIntersects(impl_->prepared.get(),handle)
                                : impl_->coverage->Intersects(&box)) intersects=true;
        }
    }
    if (!intersects) return result;
    result.reserve(marks.size());
    for (std::size_t i=0; i+2<marks.size(); i+=3) {
        const auto* v = &marks[i];
        double x[3], y[3];
        OGREnvelope box;
        for (int j=0; j<3; ++j) {
            x[j]=view.centerX+v[j].x+v[j].dx/view.worldPixels;
            y[j]=view.centerY+v[j].y+v[j].dy/view.worldPixels;
            box.Merge(x[j],y[j]);
        }
        const double determinant=(x[1]-x[0])*(y[2]-y[0])-(y[1]-y[0])*(x[2]-x[0]);
        if (determinant==0 || box.MinY>impl_->bounds.MaxY || box.MaxY<impl_->bounds.MinY) continue;
        const auto last=std::floor(impl_->bounds.MaxX-box.MinX);
        for (double copy=std::ceil(impl_->bounds.MinX-box.MaxX); copy<=last; ++copy) {
            OGRLinearRing ring;
            for (int j=0; j<3; ++j) ring.addPoint(x[j]+copy,y[j]);
            ring.closeRings();
            OGRPolygon triangle;
            triangle.addRing(&ring);
            auto handle=OGRGeometry::ToHandle(&triangle);
            if (impl_->prepared ? OGRPreparedGeometryContains(impl_->prepared.get(),handle)
                                : impl_->coverage->Contains(&triangle)) {
                result.insert(result.end(),v,v+3);
                break;
            }
            if (impl_->prepared && !OGRPreparedGeometryIntersects(impl_->prepared.get(),handle)) continue;
            Geometry clipped(triangle.Intersection(impl_->coverage.get()));
            if (!clipped) throw std::runtime_error("不能裁剪点符号与海图覆盖区");
            if (clipped->IsEmpty()) continue;
            auto local=view;
            local.centerX+=copy;
            const auto first=result.size();
            triangles(*clipped,local,{255,255,255},result);
            for (std::size_t j=first; j<result.size(); ++j) {
                auto& point=result[j];
                const double dx=view.centerX+point.x-x[0], dy=view.centerY+point.y-y[0];
                const auto b=(dx*(y[2]-y[0])-dy*(x[2]-x[0]))/determinant;
                const auto c=((x[1]-x[0])*dy-(y[1]-y[0])*dx)/determinant;
                const auto value=[&](float Vertex::*field) {
                    return float(v[0].*field + b*(v[1].*field-v[0].*field)+c*(v[2].*field-v[0].*field));
                };
                point.r=value(&Vertex::r); point.g=value(&Vertex::g);
                point.b=value(&Vertex::b); point.a=value(&Vertex::a);
                point.u=value(&Vertex::u); point.v=value(&Vertex::v);
                point.dashX=value(&Vertex::dashX); point.dashY=value(&Vertex::dashY);
                point.dashPeriod=v[0].dashPeriod; point.dashFraction=v[0].dashFraction;
            }
        }
    }
    return result;
}

std::vector<Vertex> ChartBase::vertices(const ChartBaseView& request, const DepthDisplaySettings& settings,
                                        const ChartPalette& palette) const
{
    return mesh(request, settings, palette).vertices;
}

ChartBaseMesh ChartBase::mesh(const ChartBaseView& view, const DepthDisplaySettings& settings,
                              const ChartPalette& palette, bool includeLines) const
{
    return mesh(view,settings,palette,includeLines,AreaClip::Viewport);
}

ChartBaseMesh ChartBase::mesh(const ChartBaseView& request, const DepthDisplaySettings& settings,
                              const ChartPalette& palette, bool includeLines, AreaClip areaClip) const
{
    profile::Timer frameTimer(profile::BaseMesh);
    ChartBaseMesh output;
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
        impl_->appendView(view,settings,palette,output,includeLines,areaClip);
    }
    return output;
}

void ChartBase::Impl::appendView(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                 const ChartPalette& palette, ChartBaseMesh& output,bool includeLines,AreaClip areaClip) const
{
    OGREnvelope box;
    box.MinX = view.centerX - view.width / (2 * view.worldPixels);
    box.MaxX = 2 * view.centerX - box.MinX;
    box.MinY = view.centerY - view.height / (2 * view.worldPixels);
    box.MaxY = 2 * view.centerY - box.MinY;
    if (!box.Intersects(bounds))
        return;
    auto screen = rectangle(box);
    Geometry mask;
    if (includeLines) {
        mask.reset(coverage->Intersection(&screen));
        if (!mask) throw std::runtime_error("海图视口裁剪计算失败");
        if (mask->IsEmpty()) return;
    }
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
        if (!includeLines && (!item.polygonInCoverage || item.object==DayObject::DepthContour || item.object==DayObject::Coastline)) continue;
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
    for (int priority = 0; priority < int(priorities.size()); ++priority)
        for (const auto& command : priorities[priority]) {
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
            Geometry clipped;
            const auto clipTo=[&](const OGRGeometry& maskArea) {
                clipped.reset(source->Intersection(&maskArea));
                if (!clipped) throw std::runtime_error("海图要素裁剪计算失败");
                source=clipped.get();
            };
            if (!item.polygonInCoverage) {
                clipTo(*mask);
            } else if (!box.Contains(item.bounds)) {
                const auto cut=areaClip==AreaClip::Gpu ? areaClipBounds(*source,box,view) : box;
                if (!cut.Contains(item.bounds)) {
                    auto rect=rectangle(cut);
                    clipTo(rect);
                }
            }
            const auto first = output.vertices.size();
            triangles(*source, view, palette[static_cast<std::size_t>(command.color)], output.vertices);
            if (first < output.vertices.size())
                output.ranges.push_back({first,output.vertices.size(),item.objectIndex,priority,command.width>0 ? 2 : 3,command.width<=0});
        }
}

std::vector<int> ChartBaseMesh::objectsAt(double x, double y, int priority, double worldPixels,bool covered) const
{
    std::vector<int> hits;
    // 反向检查所有真正覆盖该点的图元；同一物标跨多段或有两层笔画时只返回一次。
    const auto xy=[&](const Vertex& p) { return std::array<double,2>{double(p.x)+p.dx/worldPixels,double(p.y)+p.dy/worldPixels}; };
    const auto side=[](const std::array<double,2>& a,const std::array<double,2>& b,double px,double py) {
        return (b[0]-a[0])*(py-a[1])-(b[1]-a[1])*(px-a[0]);
    };
    for (auto it = ranges.rbegin(); it != ranges.rend(); ++it) {
        if (!covered && !it->exterior) continue;
        if (priority >= 0 && priority != it->priority) continue;
        if (it->objectIndex < 0 || std::find(hits.begin(),hits.end(),it->objectIndex) != hits.end()) continue;
        for (std::size_t i = it->first; i+2 < it->end; i += 3) {
            const auto& a = vertices[i]; const auto& b = vertices[i+1]; const auto& c = vertices[i+2];
            const auto pa=xy(a),pb=xy(b),pc=xy(c);
            const double area = side(pa,pb,pc[0],pc[1]);
            if (area == 0) continue;
            const double ab = side(pa,pb,x,y), bc = side(pb,pc,x,y), ca = side(pc,pa,x,y);
            if ((area > 0 && ab >= 0 && bc >= 0 && ca >= 0) || (area < 0 && ab <= 0 && bc <= 0 && ca <= 0)) {
                if (a.u < -1.5f) {
                    // 灯弧矩形的透明内外侧和扇区以外的背景均可落到下层对象。
                    const double dx=(bc*a.dx+ca*b.dx+ab*c.dx)/area;
                    const double dy=(bc*a.dy+ca*b.dy+ab*c.dy)/area;
                    const double tau=2*std::acos(-1.);
                    double angle=std::atan2(dx,-dy);
                    if (angle<0) angle+=tau;
                    if (!((angle>a.dashPeriod && angle<a.dashFraction) ||
                          (a.dashFraction>tau && angle<a.dashFraction-tau))) continue;
                    const double d=std::hypot(dx,dy),halfWidth=(-2.-a.u)*.5;
                    if (d>a.v+halfWidth || d<=a.v-halfWidth-.9) continue;
                } else if (a.dashPeriod>0) {
                    const double dx=(bc*a.dashX+ca*b.dashX+ab*c.dashX)/area;
                    const double dy=(bc*a.dashY+ca*b.dashY+ab*c.dashY)/area;
                    if (std::fmod(std::hypot(dx,dy),a.dashPeriod)>=a.dashPeriod*a.dashFraction) continue;
                }
                if (it->texture && a.u>=0) {
                    const auto& tile=*it->texture;
                    const double u=(bc*a.u+ca*b.u+ab*c.u)/area,v=(bc*a.v+ca*b.v+ab*c.v)/area;
                    const double sx=u*tile.width-.5,sy=v*tile.height-.5;
                    const auto alpha=[&](int col,int row) {
                        const auto pos=[&](int i,int n) { return tile.repeat ? (i%n+n)%n : std::clamp(i,0,n-1); };
                        return tile.rgba[(std::size_t(pos(row,tile.height))*tile.width+pos(col,tile.width))*4+3];
                    };
                    const int col=int(std::floor(sx)),row=int(std::floor(sy));
                    const double fx=sx-col,fy=sy-row;
                    const double ink=tile.nearest ? alpha(int(std::floor(sx+.5)),int(std::floor(sy+.5))) :
                        (1-fy)*((1-fx)*alpha(col,row)+fx*alpha(col+1,row))+fy*((1-fx)*alpha(col,row+1)+fx*alpha(col+1,row+1));
                    if (ink<.5) continue;
                }
                hits.push_back(it->objectIndex);
                break;
            }
        }
    }
    return hits;
}
} // namespace enc::gl
