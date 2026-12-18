// 将窗口内按编图优先级裁切的原始海图转换为可搜索水域，不依赖显示比例尺和图层开关。
#include "planning_grid.h"
#include "route_geometry.h"

namespace enc::nav::detail {
namespace {

// 与原始图形复查共用连续经度包围盒。以格心为整数坐标，整条边在同一世界副本内展开。
struct Window {
    const PlanningGrid& grid;

    // 远离本窗口的图元无需构造 OGR 几何。
    bool near(const Bounds& b) const
    {
        const double dy=grid.height*.5*grid.step/grid.metersPerLat;
        if (b.north<grid.center.lat-dy || b.south>grid.center.lat+dy) return false;
        const double dx=grid.width*.5*grid.step/grid.metersPerLon;
        return b.world || std::abs(std::remainder((b.west+b.east)*.5-grid.center.lon,360.))<=dx+(b.east-b.west)*.5;
    }

    // 日期线两侧的顶点先展开再投影，防止把远处的岛屿连接到窗口中部。
    void path(OGRLineString& line, const Ring& source, const Bounds& b) const
    {
        double lon=(b.west+b.east)*.5;
        const double shift=std::round((lon-grid.center.lon)/360.)*360.;
        for (auto p : source) {
            lon+=std::remainder(p.lon-lon,360.);
            const auto delta=b.world?p.lon:lon-shift-grid.center.lon;
            line.addPoint((grid.width-1)*.5+delta*grid.metersPerLon/grid.step,
                          (grid.height-1)*.5+(grid.center.lat-p.lat)*grid.metersPerLat/grid.step);
        }
    }

    // 保留所有内环。异常几何无法恢复成有效面时停止建图。
    Geometry polygon(const Polygon& source) const
    {
        const Bounds outer(source.outer);
        if (!near(outer)) return {};
        auto shape=std::make_unique<OGRPolygon>();
        const auto append=[&](const Ring& points,const Bounds& bounds) {
            if (points.size()<3) throw std::runtime_error("海图面缺少有效顶点");
            OGRLinearRing ring;
            path(ring,points,bounds);
            ring.closeRings();
            if (shape->addRing(&ring)!=OGRERR_NONE) throw std::runtime_error("海图面构造失败");
        };
        append(source.outer,outer);
        for (const auto& hole : source.holes) append(hole,Bounds(hole));
        if (shape->IsValid()) return shape;
        auto fixed=checked(shape->MakeValid());
        if (fixed->IsEmpty() || fixed->getDimension()!=2 || !fixed->IsValid())
            throw std::runtime_error("海图面无法修复，未完成水域建图");
        return fixed;
    }

    // 从尚未分配的部分切出本图实际负责区域，排除面和孔洞可由下一幅图补齐。
    Geometry take(const Cell& cell, Geometry& remaining) const
    {
        Geometry mask;
        for (const auto& polygon : cell.coverage) {
            auto shape=this->polygon(polygon);
            if (!shape) continue;
            auto hit=checked(remaining->Intersection(shape.get()));
            if (hit->IsEmpty() || hit->getDimension()!=2) continue;
            mask=mask ? checked(mask->Union(hit.get())) : std::move(hit);
        }
        if (!mask) return {};
        for (const auto& polygon : cell.exclusions)
            if (auto shape=this->polygon(polygon)) mask=checked(mask->Difference(shape.get()));
        if (mask->IsEmpty() || mask->getDimension()!=2) return {};
        remaining=checked(remaining->Difference(mask.get()));
        return mask;
    }
};

// 栅格化已裁到窗口内的阻塞物。逐行覆盖边穿过的所有格，不会漏过格心以外的细小目标。
struct Blocked {
    const PlanningGrid& grid;
    std::vector<WaterCell> cells;
    static constexpr double edge=.50000001; // 共边、共顶点时两侧均阻塞，容纳浮点舍入。

    // 只写阻塞类别，重合处保留具体障碍，避免被缺深或覆盖余区重新标为未知。
    void span(int row,double a,double b,WaterCell kind)
    {
        const int left=std::max(0,static_cast<int>(std::ceil(std::min(a,b)-edge)));
        const int right=std::min(grid.width-1,static_cast<int>(std::floor(std::max(a,b)+edge)));
        for (int x=left;x<=right;++x) {
            auto& cell=cells[std::size_t(row)*grid.width+x];
            cell=std::max(cell,kind);
        }
    }

    // 与每行宽一格的闭带裁切，同时记录格心扫描线的奇偶填充交点。水平边只覆盖边界。
    void segment(double ax,double ay,double bx,double by,WaterCell kind,
                 std::vector<std::vector<double>>* cuts=nullptr,int offset=0)
    {
        if (ay>by) {std::swap(ax,bx);std::swap(ay,by);}
        const int first=std::max(0,static_cast<int>(std::ceil(ay-edge)));
        const int last=std::min(grid.height-1,static_cast<int>(std::floor(by+edge)));
        const auto x=[&](double y){return ax+(bx-ax)*((y-ay)/(by-ay));};
        for (int row=first;row<=last;++row) {
            if (ay==by) span(row,ax,bx,kind);
            else {
                span(row,x(std::max(ay,row-edge)),x(std::min(by,row+edge)),kind);
                if (cuts && ay<=row && row<by) (*cuts)[row-offset].push_back(x(row));
            }
        }
    }

    // 外环和内环共用一组交点，湖心岛、覆盖孔洞和极窄缺深带都按真实边界处理。
    void paint(const OGRGeometry& shape,WaterCell kind)
    {
        parts(shape,[&](const OGRGeometry& part) {
            switch (wkbFlatten(part.getGeometryType())) {
            case wkbPoint: {
                const auto p=part.toPoint();
                segment(p->getX(),p->getY(),p->getX(),p->getY(),kind);
                break;
            }
            case wkbLineString: {
                const auto line=part.toLineString();
                for (int i=1;i<line->getNumPoints();++i)
                    segment(line->getX(i-1),line->getY(i-1),line->getX(i),line->getY(i),kind);
                break;
            }
            case wkbPolygon: {
                OGREnvelope box;
                part.getEnvelope(&box);
                const int first=std::max(0,static_cast<int>(std::ceil(box.MinY)));
                const int last=std::min(grid.height-1,static_cast<int>(std::floor(box.MaxY)));
                std::vector<std::vector<double>> cuts(last-first+1);
                for (const auto* ring : *part.toPolygon()) {
                    for (int i=1;i<ring->getNumPoints();++i)
                        segment(ring->getX(i-1),ring->getY(i-1),ring->getX(i),ring->getY(i),kind,&cuts,first);
                }
                for (int row=first;row<=last;++row) {
                    auto& xs=cuts[row-first];
                    if (xs.size()%2) throw std::runtime_error("海图面交点不完整，未完成水域建图");
                    std::sort(xs.begin(),xs.end());
                    for (std::size_t i=1;i<xs.size();i+=2) span(row,xs[i-1],xs[i],kind);
                }
                break;
            }
            default: throw std::runtime_error("遇到无法栅格化的海图几何");
            }
        });
    }
};

// 水深达标和区间待核实均有图载范围。两者只从缺深余区扣除，不擦除独立障碍。
struct WaterChart {
    const Window& window;
    Blocked& blocked;
    const OGRGeometry& mask;
    Geometry missing;
    double limit;
    const CancelCheck& stop;
    RiskOptions options;

    // 仅从当前桥梁的阻塞几何中扣除桥孔，不擦掉支柱、限区、缺深或其他桥梁。
    void block(const OGRGeometry& shape,WaterCell kind,const OGRGeometry* opening)
    {
        auto hit=checked(mask.Intersection(&shape));
        if (opening && !hit->IsEmpty()) hit=checked(hit->Difference(opening));
        blocked.paint(*hit,kind);
    }

    // 面只对当前图幅有效覆盖内的水域负责。
    void areas(const std::vector<Polygon>& polygons,WaterCell kind,const OGRGeometry* opening=nullptr)
    {
        for (const auto& polygon : polygons) {
            if (stop()) return;
            auto shape=window.polygon(polygon);
            if (!shape) continue;
            if (kind==WaterCell::Water || kind==WaterCell::UncertainDepth) {
                if (!missing->IsEmpty()) missing=checked(missing->Difference(shape.get()));
            }
            if (kind!=WaterCell::Water) block(*shape,kind,opening);
        }
    }

    // 有效区间单独编码，缺失、异常和明确过浅均不可用于模拟绕行。
    static WaterCell depth(DepthRange range)
    {
        switch (range.state) {
        case DepthState::Sufficient: return WaterCell::Water;
        case DepthState::Insufficient: return WaterCell::Shallow;
        case DepthState::Uncertain: return WaterCell::UncertainDepth;
        default: return WaterCell::Unknown;
        }
    }

    // 只按源点位置阻断，不使用显示符号的图面坐标。
    void point(GeoPoint p,WaterCell kind)
    {
        if (!window.near(Bounds(p))) return;
        const auto q=window.grid.project(p);
        OGRPoint hit(q.x,q.y);
        blocked.paint(*checked(mask.Intersection(&hit)),kind);
    }

    // 按原始边逐段保留线状障碍。
    void line(const Ring& points,WaterCell kind,const OGRGeometry* opening=nullptr)
    {
        const Bounds bounds(points);
        if (!window.near(bounds)) return;
        if (points.size()<2) throw std::runtime_error("海图线缺少有效顶点");
        OGRLineString shape;
        window.path(shape,points,bounds);
        block(shape,kind,opening);
    }

    // 复查中的障碍即使有足够标深也会给出注意项，搜索阶段同样绕开。
    void hazard(const UnderwaterHazard& h)
    {
        if (h.geometry==HazardGeometry::Point) point(h.position,WaterCell::Hazard);
        else if (h.geometry==HazardGeometry::Area) areas(h.areas,WaterCell::Hazard);
        else {
            if (h.edges.empty()) throw std::runtime_error("线状障碍缺少空间边");
            for (const auto& edge : h.edges) line(edge.points,WaterCell::Hazard);
        }
    }

    // 全部危险源与独立复查采用同一要素范围。未确认的深度余区最后统一阻塞。
    void run(const DayChart& chart)
    {
        for (const auto& f : chart.features) {
            if (stop()) return;
            if (f.object==DayObject::LandArea) areas(f.areas,WaterCell::Land);
            if (f.object==DayObject::DepthArea) areas(f.areas,depth(assessDepth(f.depthMin,f.depthMax,limit)));
        }
        for (const auto& f : chart.lookupFeatures) {
            if (stop()) return;
            if (f.objectIndex<0) continue;
            const auto& info=chart.objects.at(f.objectIndex);
            const auto rule=passageFor(chart,f,options);
            const bool restricted=rule && rule->item.blocksPlanning;
            if (info.objectClass=="LNDARE" || restricted) {
                const auto kind=restricted?WaterCell::Restricted:WaterCell::Land;
                const auto opening=restricted && rule->opening ? window.polygon(*rule->opening) : Geometry{};
                if (f.primitive==1) point(f.anchor,kind);
                for (const auto& path : f.lines) line(path,kind,opening.get());
                if (restricted) areas(f.areas,kind,opening.get());
            }
            if (info.objectClass=="DRGARE") areas(f.areas,depth(dredgedDepth(info,limit)));
            if (info.objectClass=="UNSARE") areas(f.areas,WaterCell::Unknown);
        }
        for (const auto& group : chart.soundings) {
            for (const auto& p : group.points) {
                if (stop()) return;
                if (!exceedsDepth(p.depth,limit))
                    point(p.position,std::isfinite(p.depth)?WaterCell::Shallow:WaterCell::Unknown);
            }
        }
        for (const auto& h : chart.wrecks) {if (stop()) return; hazard(h);}
        for (const auto& h : chart.obstructions) {if (stop()) return; hazard(h);}
        blocked.paint(*missing,WaterCell::Unknown);
    }
};

} // namespace

// 仅完成整个窗口的图幅分配、深度分类和障碍裁切后才发布格网。加载失败或取消不留下局部水域。
void buildWaterGrid(PlanningGrid& grid,const Catalog& catalog,RiskOptions options,
                    const CancelCheck& cancelled,const LoadChart& load)
{
    grid.cells.assign(std::size_t(grid.width)*grid.height,WaterCell::Unknown);
    bool stopped=false;
    const CancelCheck stop=[&]{return stopped || (stopped=cancelled && cancelled());};
    if (stop()) return;
    if (!catalog.errors.empty()) throw std::runtime_error("海图目录读取失败："+catalog.errors.front());
    if (!OGRGeometryFactory::haveGEOS()) throw std::runtime_error("当前环境缺少 GEOS，无法建立水域格网");
    const Window window{grid};
    const double x=grid.width-.5,y=grid.height-.5;
    OGRLinearRing ring;
    ring.addPoint(-.5,-.5);ring.addPoint(x,-.5);ring.addPoint(x,y);ring.addPoint(-.5,y);ring.closeRings();
    OGRPolygon bounds;
    if (bounds.addRing(&ring)!=OGRERR_NONE) throw std::runtime_error("无法构造搜索窗口");
    auto remaining=checked(bounds.clone());
    Blocked blocked{grid,std::vector<WaterCell>(grid.cells.size(),WaterCell::Water)};
    for (const auto* cell : ordered(catalog)) {
        if (stop()) return;
        if (remaining->IsEmpty()) break;
        auto mask=window.take(*cell,remaining);
        if (!mask) continue;
        auto chart=load(*cell,stop);
        if (stop()) return;
        if (!chart.error.empty()) throw std::runtime_error(cell->id+" 读取失败："+chart.error);
        WaterChart{window,blocked,*mask,checked(mask->clone()),options.draft+options.allowance,stop,options}.run(chart);
    }
    if (stop()) return;
    blocked.paint(*remaining,WaterCell::Unknown);
    if (!stop()) grid.cells.swap(blocked.cells);
}

} // namespace enc::nav::detail
