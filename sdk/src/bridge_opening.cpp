// 只使用同一图幅上与固定桥实体相接的桥塔或桥墩定位桥孔。不能用整座桥的中心代替通航孔。
#include "route_check_internal.h"
#include "route_geometry.h"

namespace enc::nav::detail {
namespace {
// 以桥上首点向东建立局部米制坐标，复用航线检查对跨日期线物标的处理。
Strip bridgeProjection(const ChartGeometry& bridge)
{
    auto a=bridge.anchor;
    if (!bridge.areas.empty() && !bridge.areas.front().outer.empty()) a=bridge.areas.front().outer.front();
    else if (!bridge.lines.empty() && !bridge.lines.front().empty()) a=bridge.lines.front().front();
    return Strip(0,0,metersPerDegree*std::cos(a.lat*radians),a,{a.lon+1,a.lat},0);
}

// 线桥和面桥均使用与复查相同的连续经度展开。分离的多部件无法唯一分配净空。
Geometry bridgeShape(const ChartGeometry& bridge,const Strip& projection)
{
    if (bridge.primitive==1) return std::make_unique<OGRPoint>(0.,0.);
    if (bridge.areas.size()==1 && bridge.lines.empty()) {
        const auto& area=bridge.areas.front();
        return projection.polygon(area,Bounds(area.outer));
    }
    if (bridge.lines.size()==1 && bridge.areas.empty() && bridge.lines.front().size()>=2) {
        const auto& path=bridge.lines.front();
        auto line=std::make_unique<OGRLineString>();
        projection.projectPath(path,Bounds(path),*line);
        return line;
    }
    return {};
}
} // namespace

// 仅当桥跨完整落在同一个 M_VDAT 面内时，才接受该面的局部垂直基准。
std::optional<std::string_view> areaDatum(const DayChart& chart,const ChartGeometry& bridge)
{
    const auto local=bridgeProjection(bridge);
    Geometry shape;
    std::optional<std::string_view> datum;
    for (const auto& f:chart.lookupFeatures) {
        if (f.objectIndex<0) continue;
        const auto& info=chart.objects.at(f.objectIndex);
        if (info.objectClass!="M_VDAT") continue;
        if (!shape) shape=bridgeShape(bridge,local);
        if (!shape || f.areas.empty()) return std::string_view{};
        for (const auto& area:f.areas) {
            const auto region=local.polygon(area,Bounds(area.outer));
            if (!region->Intersects(shape.get())) continue;
            if (datum || !region->Contains(shape.get())) return std::string_view{};
            datum=info.attribute("VERDAT");
        }
    }
    return datum;
}

// 仅在唯一的一对支撑点之间建立局部窗口，桥孔边界之外的桥体仍须阻断。
std::optional<Polygon> bridgeOpening(const DayChart& chart,const ChartGeometry& bridge,double width)
{
    if (bridge.primitive==1 || bridge.positionQuality>1 ||
        std::any_of(bridge.visibleEdgeQualities.begin(),bridge.visibleEdgeQualities.end(),
                    [](int quality){return quality>1;})) return {};
    const auto local=bridgeProjection(bridge);
    const auto origin=local.origin;
    if (std::abs(origin.lat)>85.) return {};
    const auto shape=bridgeShape(bridge,local);
    if (!shape || !shape->IsValid()) return {};
    Ring supports;
    OGRLineString axis;
    for (const auto& f:chart.lookupFeatures) {
        if (f.objectIndex<0) continue;
        const auto& info=chart.objects.at(f.objectIndex);
        if (info.objectClass!="PYLONS") continue;
        // 额外面状支撑或低质量点不能在筛选后消失，造成仅剩一对可用桥墩的假象。
        if (f.primitive!=1) {
            for (const auto& area:f.areas)
                if (shape->Intersects(local.polygon(area,Bounds(area.outer)).get())) return {};
            continue;
        }
        const auto p=local.project(std::remainder(f.anchor.lon-origin.lon,360.),f.anchor.lat);
        const double distance=shape->Distance(&p);
        if (!(distance>=0)) return {};
        if (distance>=.01) continue;
        const auto kind=info.attribute("CATPYL");
        if ((kind!="4" && kind!="5") || f.positionQuality>1) return {};
        supports.push_back(f.anchor);
        axis.addPoint(p.getX(),p.getY());
        if (supports.size()>2) return {};
    }
    if (supports.size()!=2) return {};
    // 两支点间的直线必须沿同一桥体，不能跨弯、跨洞或连接邻桥。
    const auto gap=checked(axis.Difference(shape.get()));
    bool broken=false;
    parts(*gap,[&](const auto& part) {
        if (wkbFlatten(part.getGeometryType())==wkbLineString && part.toLineString()->get_Length()>.01)
            broken=true;
    });
    if (broken) return {};
    const auto a=supports[0], b=supports[1];
    const double lat=(a.lat+b.lat)*.5,scale=metersPerDegree*std::cos(lat*radians);
    const double dx=std::remainder(b.lon-a.lon,360.)*scale,dy=(b.lat-a.lat)*metersPerDegree;
    const auto span=std::hypot(dx,dy);
    // 水平净宽不能大于支点距离。若净宽只占一小段，不能假定其居中。
    // 将所有可能的宽度为 width 的开口求公共区间 [span-width,width]，两侧再由检查带收缩。
    if (!(span>=width && span<2*width)) return {};
    const auto vertex=[&](double along,double across) {
        return GeoPoint{std::remainder(a.lon+(dx*along-dy*across)/(span*scale),360.),
                        a.lat+(dy*along+dx*across)/(span*metersPerDegree)};
    };
    const auto left=span-width,right=width;
    const double reach=width*.5;
    return Polygon{{vertex(left,-reach),vertex(right,-reach),vertex(right,reach),vertex(left,reach)},{}};
}
} // namespace enc::nav::detail
