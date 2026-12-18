// 从目录而非显示帧执行全航线检查，按覆盖区域选择最详细的可用图幅。
#include "route_check_internal.h"
#include "route_geometry.h"

#include <limits>
#include <tuple>

namespace enc::nav::detail {
namespace {

// 无论是中心线还是检查带都要排除布尔运算在共享边上产生的零面积余片。
bool effective(const OGRGeometry& part, const Strip& strip)
{
    if (strip.radius==0)
        return wkbFlatten(part.getGeometryType())==wkbLineString && part.toLineString()->get_Length()>1.e-6;
    return wkbFlatten(part.getGeometryType())==wkbPolygon && part.toPolygon()->get_Area()>1.e-6;
}

// 判断剩余空间是否值得继续读取其他图幅。
bool hasExtent(const OGRGeometry& shape, const Strip& strip)
{
    bool found=false;
    parts(shape,[&](const OGRGeometry& part){ found|=effective(part,strip); });
    return found;
}

// 对每个航段分别裁切有效覆盖。严格扣除排除面，即使排除面吞掉完整单元。
Geometry cellMask(const Cell& cell, Strip& strip)
{
    if (strip.remaining && !hasExtent(*strip.remaining,strip)) return {};
    Geometry mask;
    for (const auto& polygon : cell.coverage) {
        const Bounds bounds(polygon.outer);
        if (!strip.near(bounds)) continue;
        strip.prepare();
        auto shape=strip.polygon(polygon,bounds);
        auto hit=checked(strip.remaining->Intersection(shape.get()));
        if (!hasExtent(*hit,strip)) continue;
        mask=mask ? checked(mask->Union(hit.get())) : std::move(hit);
    }
    if (!mask) return {};
    for (const auto& polygon : cell.exclusions) {
        const Bounds bounds(polygon.outer);
        if (!strip.near(bounds)) continue;
        auto shape=strip.polygon(polygon,bounds);
        mask=checked(mask->Difference(shape.get()));
    }
    if (!hasExtent(*mask,strip)) return {};
    strip.remaining=checked(strip.remaining->Difference(mask.get()));
    return mask;
}

// 当前图幅在一个子段上负责的部分。缺深余区独立于图幅覆盖，避免只凭有图就判断已检查水深。
struct Region {
    const Strip& strip;
    Geometry mask;
    Geometry missing;
};

// 将连通部分在航向上的投影换为累计里程，圆端外缘的目标定位到对应端点。
void append(RiskReport& report, const Strip& strip, const OGRGeometry& part, RiskItem item)
{
    OGREnvelope box;
    part.getEnvelope(&box);
    item.leg=strip.leg;
    item.fromMeters=strip.offset+std::clamp(box.MinX,0.,strip.length);
    item.toMeters=strip.offset+std::clamp(box.MaxX,0.,strip.length);
    // 只在原航点附近求精确距离，避免把投影落在端点附近但仍可绕开的区域归因于航点。
    const auto touches=[&](double x) {
        const OGRPoint point(x,0.);
        const auto d=part.Distance(&point);
        if (!(d>=0)) throw std::runtime_error("无法核实航点与图元的距离");
        return d<=strip.radius+1.e-6;
    };
    item.touchesStart=strip.first && box.MinX<=strip.radius+1.e-6 && touches(0.);
    item.touchesEnd=strip.last && box.MaxX>=strip.length-strip.radius-1.e-6 && touches(strip.length);
    report.items.push_back(std::move(item));
}

// 在结果中保留未知范围，用户可以同时看到其他图幅中已经发现的具体风险。
void unknown(RiskReport& report, const Strip& strip, const OGRGeometry& shape,
             RiskKind kind, const std::string& cell, const std::string& reason)
{
    RiskItem item;
    item.kind=kind;
    item.cellId=cell;
    if (kind==RiskKind::NoCoverage) item.title="缺少海图覆盖";
    if (kind==RiskKind::NoDepth) item.title="缺少水深资料";
    item.note=reason;
    parts(shape,[&](const OGRGeometry& part) {
        if (effective(part,strip)) append(report,strip,part,item);
    });
}

// 一幅图只读取和遍历一次，先用包围盒初筛，再对候选进行连续的几何相交。
class ChartCheck {
public:
    const Cell& cell;
    const DayChart& chart;
    std::vector<Region>& regions;
    const CancelCheck& cancelled;
    RiskReport& report;
    double limit;
    RiskOptions options;

    // 保留图幅、图元记录号及识别用深度，多个部件可追溯至同一源记录。
    RiskItem source(int object, RiskKind kind, std::optional<double> depth={}) const
    {
        RiskItem item;
        item.kind=kind;
        item.cellId=cell.id;
        if (object>=0) item.recordId=chart.objects.at(object).recordId;
        item.depth=depth;
        item.level=RiskLevel::Caution;
        return item;
    }

    // 穿陆只高亮中心线实际交叉区。检查带内独立的邻岸或近障区间使用不同的提示。
    void evaluate(Region& region, const OGRGeometry& shape, const RiskItem& item, bool baseArea,
                  const Polygon* opening=nullptr)
    {
        if (baseArea && !region.missing->IsEmpty())
            region.missing=checked(region.missing->Difference(&shape));
        if (baseArea && item.level==RiskLevel::Clear) return;
        auto inside=checked(region.mask->Intersection(&shape));
        // 必须检查整条船宽和横向余量，中心线在桥孔内不足以放行。
        Geometry gate;
        if (opening && !inside->IsEmpty())
            gate=region.strip.polygon(*opening,Bounds(opening->outer));
        parts(*inside,[&](const OGRGeometry& part) {
            const auto& strip=region.strip;
            if (baseArea && item.kind!=RiskKind::Land) {
                // 保留整条船宽和预留带触及水深面的区间，避免中心线在更远处才进入时漏报端点。
                if (effective(part,strip)) append(report,strip,part,item);
                return;
            }
            auto found=item;
            if (gate) {
                // 航点可能位于桥孔内，但后续航段斜穿桥体。只将孔外及接触边缘的部分
                // 记作阻断，避免把可以保留的指定点误报为必须移动。
                const auto boundary=checked(gate->Boundary());
                if (!gate->Contains(&part) || boundary->Intersects(&part)) {
                    const auto blocked=[&](const OGRGeometry& hit){append(report,strip,hit,found);};
                    parts(*checked(part.Difference(gate.get())),blocked);
                    parts(*checked(part.Intersection(boundary.get())),blocked);
                    return;
                }
                found.title="固定桥孔静态核验通过";
                found.blocksPlanning=false;
                found.level=RiskLevel::Clear;
                found.areas.reset(); // 只标绿本次检查的航段，不能把整座桥画成可通行区。
            }
            auto direct=checked(part.Intersection(&strip.axis));
            const bool land=found.kind==RiskKind::Land;
            const bool hazard=found.kind==RiskKind::Rock || found.kind==RiskKind::Wreck ||
                              found.kind==RiskKind::Obstruction;
            if (land) {
                found.note=direct->IsEmpty() ? "检查范围内邻近陆地" : "航线与陆地相交";
            } else if (hazard) {
                found.note=direct->IsEmpty() ? "检查范围内存在障碍" : "航线与障碍相交";
                if (!found.depth) found.note+="，标深未知";
            }
            if (direct->IsEmpty()) {
                append(report,strip,part,found);
            } else {
                if (land || (hazard && (!found.depth || !exceedsDepth(*found.depth,limit))) || found.kind==RiskKind::Sounding)
                    found.level=RiskLevel::Danger;
                parts(*direct,[&](const OGRGeometry& hit){ append(report,strip,hit,found); });
            }
        });
    }

    // 陆地、水深区、疏浚区和未测区共同决定哪些位置已有基础分类。
    void areas(const std::vector<Polygon>& polygons, RiskItem item, bool baseArea,const Polygon* opening=nullptr)
    {
        for (const auto& polygon : polygons) {
            const Bounds bounds(polygon.outer);
            for (auto& region : regions) {
                if (!region.strip.near(bounds)) continue;
                if (!baseArea && !item.title.empty() && !item.areas)
                    item.areas=std::make_shared<const std::vector<Polygon>>(polygons);
                auto shape=region.strip.polygon(polygon,bounds);
                evaluate(region,*shape,item,baseArea,opening);
            }
        }
    }

    // 逐测点判断，不能用同组 SOUNDG 的代表坐标代替所有测深。
    void point(GeoPoint position, RiskItem item)
    {
        item.featurePosition=position;
        const Bounds box(position);
        for (auto& region : regions) {
            const auto& s=region.strip;
            if (!s.near(box)) continue;
            const auto p=s.project(std::remainder(position.lon-s.origin.lon,360.),position.lat);
            if (std::abs(p.getY())>s.radius+1.e-6 || p.getX()<-s.radius || p.getX()>s.length+s.radius)
                continue;
            evaluate(region,p,item,false);
        }
    }

    // 线状陆地及水下障碍逐边相交，并在输出时恢复同一记录的连续区间。
    void line(const Ring& path, const RiskItem& item,const Polygon* opening=nullptr)
    {
        const Bounds bounds(path);
        for (auto& region : regions) {
            if (!region.strip.near(bounds)) continue;
            OGRLineString segment;
            region.strip.projectPath(path,bounds,segment);
            evaluate(region,segment,item,false,opening);
        }
    }

    // 沉船、礁石及碍航物保留真实点、线、面，不能以图标中心替代。
    void hazard(const UnderwaterHazard& h)
    {
        const auto kind=h.kind==HazardKind::Wreck ? RiskKind::Wreck :
                        h.kind==HazardKind::Rock ? RiskKind::Rock : RiskKind::Obstruction;
        auto item=source(h.objectIndex,kind,h.depth);
        if (h.geometry==HazardGeometry::Point) point(h.position,item);
        else if (h.geometry==HazardGeometry::Area) areas(h.areas,item,false);
        else {
            if (h.edges.empty()) throw std::runtime_error("线状障碍缺少空间边");
            for (const auto& edge : h.edges) line(edge.points,item);
        }
    }

    // 无标深障碍仍保留；已知水深高于阈值的障碍仅作注意提示。
    void run()
    {
        for (const auto& area : chart.features) {
            if (cancelled && cancelled()) return;
            if (area.object==DayObject::LandArea)
                areas(area.areas,source(area.objectIndex,RiskKind::Land),true);
            if (area.object==DayObject::DepthArea) {
                auto item=source(area.objectIndex,RiskKind::ShallowArea);
                describeDepth(item,assessDepth(area.depthMin,area.depthMax,limit),limit);
                areas(area.areas,item,true);
            }
        }
        for (const auto& other : chart.lookupFeatures) {
            if (cancelled && cancelled()) return;
            if (other.objectIndex<0) continue;
            const auto& info=chart.objects.at(other.objectIndex);
            if (auto rule=passageFor(chart,other,options)) {
                auto& item=rule->item;
                item.cellId=cell.id;
                const auto* opening=rule->opening ? &*rule->opening : nullptr;
                if (other.primitive==1) point(other.anchor,item);
                for (const auto& path : other.lines) line(path,item,opening);
                areas(other.areas,item,false,opening);
            }
            if (info.objectClass=="LNDARE") {
                const auto item=source(other.objectIndex,RiskKind::Land);
                if (other.primitive==1) point(other.anchor,item);
                for (const auto& path : other.lines) line(path,item);
            }
            if (info.objectClass=="DRGARE" || info.objectClass=="UNSARE") {
                auto item=source(other.objectIndex,RiskKind::ShallowArea);
                if (info.objectClass=="DRGARE") describeDepth(item,dredgedDepth(info,limit),limit,true);
                else {
                    item.kind=RiskKind::NoDepth;
                    item.level=RiskLevel::Unknown;
                    item.title="未测水域";
                    item.note="UNSARE · 此区域缺少可供检查的测深资料。";
                }
                areas(other.areas,item,true);
            }
        }
        for (const auto& group : chart.soundings) {
            for (const auto& p : group.points) {
                if (cancelled && cancelled()) return;
                if (exceedsDepth(p.depth,limit)) continue;
                auto item=source(group.objectIndex,RiskKind::Sounding);
                describeSounding(item,p.depth,limit);
                point(p.position,item);
            }
        }
        for (const auto& h : chart.wrecks) {
            if (cancelled && cancelled()) return;
            hazard(h);
        }
        for (const auto& h : chart.obstructions) {
            if (cancelled && cancelled()) return;
            hazard(h);
        }
        for (const auto& region : regions)
            unknown(report,region.strip,*region.missing,RiskKind::NoDepth,cell.id,"检查范围缺少水深区资料");
    }
};

// 合并子段切分出来的同源连续区间，保留孔洞、独立风险、转向点和图幅切换。
void finish(RiskReport& report, const Ring& route, const std::vector<double>& bases)
{
    const auto key=[](const RiskItem& i) {
        const auto point=i.featurePosition.value_or(GeoPoint{});
        return std::tuple_cat(std::tie(i.leg,i.cellId,i.recordId,i.kind,i.level,i.depth,i.depthMax,i.title,i.blocksPlanning,i.note),
                              std::make_tuple(i.featurePosition.has_value(),point.lon,point.lat));
    };
    auto& items=report.items;
    std::sort(items.begin(),items.end(),[&](const RiskItem& a,const RiskItem& b){
        if (key(a)!=key(b)) return key(a)<key(b);
        return a.fromMeters<b.fromMeters;
    });
    std::size_t count=0;
    for (std::size_t i=0;i<items.size();++i) {
        if (count && key(items[count-1])==key(items[i]) && items[i].fromMeters<=items[count-1].toMeters+.001) {
            items[count-1].toMeters=std::max(items[count-1].toMeters,items[i].toMeters);
            items[count-1].touchesStart|=items[i].touchesStart;
            items[count-1].touchesEnd|=items[i].touchesEnd;
        } else {
            if (i!=count) items[count]=std::move(items[i]);
            ++count;
        }
    }
    items.resize(count);
    for (auto& item : items) {
        const double at=(item.fromMeters+item.toMeters)*.5-bases[item.leg];
        item.position=simulate({route[item.leg],route[item.leg+1]},1.,std::max(0.,at)*3600./1852.).position;
    }
    std::stable_sort(items.begin(),items.end(),[](const RiskItem& a,const RiskItem& b) {
        return std::tie(a.fromMeters,a.level,a.toMeters)<std::tie(b.fromMeters,b.level,b.toMeters);
    });
}

} // namespace

// 先分配编图比例尺分母小的单元；比例尺相同时使用航海用途和单元号稳定排序。
std::vector<const Cell*> ordered(const Catalog& catalog)
{
    std::vector<const Cell*> result;
    for (const auto& cell : catalog.cells) result.push_back(&cell);
    std::stable_sort(result.begin(),result.end(),[](const Cell* a,const Cell* b) {
        const auto scale=[](const Cell* c){return c->scale>0 ? c->scale : std::numeric_limits<int>::max();};
        if (scale(a)!=scale(b)) return scale(a)<scale(b);
        if (a->usage!=b->usage) return a->usage>b->usage;
        return a->id<b->id;
    });
    return result;
}

// 每幅图的详细数据在处理完本图后即可释放。加载失败的负责范围保留为未知，不用粗图替代。
RiskReport inspect(const Catalog& catalog, const Ring& route, RiskOptions options,
                   const CancelCheck& requested, const LoadChart& load)
{
    RiskReport aborted;
    aborted.cancelled=true;
    bool stopped=false;
    const CancelCheck cancelled=[&] { return stopped || (stopped=requested && requested()); };
    try {
        if (cancelled && cancelled()) return aborted;
        if (!validOptions(options))
            throw std::invalid_argument("检查参数无效，请核对吃水、船宽、水上高度和各项余量");
        if (!OGRGeometryFactory::haveGEOS()) throw std::runtime_error("当前环境缺少 GEOS，无法检查航线");
        simulate(route,1.,0.);
        std::vector<double> bases;
        std::vector<Strip> strips;
        double base=0;
        for (std::size_t i=1;i<route.size();++i) {
            const Ring leg{route[i-1],route[i]};
            const double length=simulate(leg,1.,0.).totalMeters;
            bases.push_back(base);
            const auto first=strips.size();
            divide(strips,leg,i-1,base,0.,length,leg.front(),leg.back(),options.halfWidth(),cancelled);
            if (cancelled && cancelled()) return aborted;
            strips.at(first).first=true;
            strips.back().last=true;
            base+=length;
        }
        RiskReport report;
        if (!catalog.errors.empty()) {
            RiskItem item;
            item.note="目录有 "+std::to_string(catalog.errors.size())+" 项读取问题，覆盖完整性待核实。"+catalog.errors.front();
            report.items.push_back(std::move(item));
        }
        for (const auto* cell : ordered(catalog)) {
            if (cancelled && cancelled()) return aborted;
            std::vector<Region> regions;
            for (auto& strip : strips) {
                if (cancelled && cancelled()) return aborted;
                auto mask=cellMask(*cell,strip);
                if (!mask) continue;
                auto missing=checked(mask->clone());
                regions.push_back({strip,std::move(mask),std::move(missing)});
            }
            if (regions.empty()) continue;
            auto chart=load(*cell,cancelled);
            if (cancelled && cancelled()) return aborted;
            if (!chart.error.empty()) {
                for (const auto& region : regions)
                    unknown(report,region.strip,*region.mask,RiskKind::DataError,cell->id,chart.error);
                continue;
            }
            ++report.cellsRead;
            ChartCheck{*cell,chart,regions,cancelled,report,options.draft+options.allowance,options}.run();
        }
        for (auto& strip : strips) {
            if (cancelled && cancelled()) return aborted;
            if (!strip.remaining) {
                RiskItem item;
                item.kind=RiskKind::NoCoverage;
                item.title="缺少海图覆盖";
                item.note="检查范围缺少有效海图覆盖";
                append(report,strip,strip.axis,item);
            } else unknown(report,strip,*strip.remaining,RiskKind::NoCoverage,{},"检查范围缺少有效海图覆盖");
        }
        finish(report,route,bases);
        if (cancelled && cancelled()) return aborted;
        return report;
    } catch (const std::exception& ex) {
        RiskReport failure;
        failure.error=ex.what();
        return failure;
    }
}

} // namespace enc::nav::detail

// 保留源几何和整条更新链的校验，不依赖渲染所用简化精度或驻留图幅。
enc::nav::RiskReport enc::nav::checkRoute(const Catalog& catalog, const Ring& route, RiskOptions options,
                                          const std::function<bool()>& cancelled)
{
    return detail::inspect(catalog,route,options,cancelled,[](const Cell& c,const detail::CancelCheck& stop) {
        return readDayChart(c,stop);
    });
}
