// 航线检查使用局部米制坐标。几何只存在于一次任务中，不依赖当前海图的投影相机。
#pragma once
#include <enc/navigation.h>
#include <ogr_geometry.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>

namespace enc::nav::detail {
using Geometry = std::unique_ptr<OGRGeometry>;
constexpr double radians = 3.14159265358979323846 / 180.;
constexpr double metersPerDegree = 6371008.8 * radians;

// GEOS 区分“结果为空”和“运算失败”。后者必须上报，不能当成没有交叉。
inline Geometry checked(OGRGeometry* result)
{
    if (!result) throw std::runtime_error("海图空间运算失败，未完成航线检查");
    return Geometry(result);
}

// 逐个访问连通部分，避免用整个多面的包围盒填掉中间的可分离区间。
template<class Visit> void parts(const OGRGeometry& geometry, const Visit& visit)
{
    if (geometry.IsEmpty()) return;
    if (OGR_GT_IsSubClassOf(wkbFlatten(geometry.getGeometryType()), wkbGeometryCollection)) {
        for (const auto* child : *geometry.toGeometryCollection()) parts(*child, visit);
    } else visit(geometry);
}

// 经度沿最短变化展开。初筛和精确运算必须放在同一世界副本上。
struct Bounds {
    double west, east, south, north;
    bool world = false;

    // 点状记录也按同一规则初筛。
    explicit Bounds(GeoPoint p) : west(p.lon), east(p.lon), south(p.lat), north(p.lat)
    {
        if (!std::isfinite(p.lon) || !std::isfinite(p.lat) || std::abs(p.lat)>90)
            throw std::runtime_error("海图坐标无效，未完成航线检查");
    }

    // 世界范围的矩形在日期线两侧都有端点，不能缩成同一条线。
    explicit Bounds(const Ring& ring) : Bounds(ring.empty() ? GeoPoint{} : ring.front())
    {
        if (ring.empty()) throw std::runtime_error("海图中存在空路径");
        double lon=west;
        bool seam=true, both=false;
        for (const auto p : ring) {
            if (!std::isfinite(p.lon) || !std::isfinite(p.lat) || std::abs(p.lat)>90)
                throw std::runtime_error("海图路径坐标无效");
            seam &= std::abs(p.lon)==180.;
            both |= p.lon!=ring.front().lon;
            lon+=std::remainder(p.lon-lon,360.);
            west=std::min(west,lon);
            east=std::max(east,lon);
            south=std::min(south,p.lat);
            north=std::max(north,p.lat);
        }
        world=seam && both;
    }
};

// 以大圆子段起点为原点，沿航向为 x，横向为 y。保留本段可供较小比例尺图幅补齐的余区。
struct Strip {
    std::size_t leg;
    double offset, length;
    GeoPoint origin;
    double cosLat, east, north, factor, radius, marginX, marginY;
    OGRLineString axis;
    Geometry remaining;
    std::optional<double> beginSlope, endSlope;
    bool first=false, last=false; // 标出原航段的两个端点，排除内部细分接缝。

    // 使用球面里程定标纵轴。绕端点的圆形检查区同时覆盖转角和终点外缘。
    Strip(std::size_t index, double base, double meters, GeoPoint a, GeoPoint b, double corridor)
        : leg(index), offset(base), length(meters), origin(a)
    {
        cosLat=std::cos((a.lat+b.lat)*.5*radians);
        east=std::remainder(b.lon-a.lon,360.)*cosLat*metersPerDegree;
        north=(b.lat-a.lat)*metersPerDegree;
        const double norm=std::hypot(east,north);
        if (!(norm>0)) throw std::runtime_error("无法确定航段方向");
        factor=length/norm;
        east/=norm;
        north/=norm;
        axis.addPoint(0.,0.);
        axis.addPoint(length,0.);
        // 纬度变化和圆弧多边形化均向外包络，避免漏掉临界位置的目标。
        const double farLat=std::max(std::abs(a.lat),std::abs(b.lat))+corridor/metersPerDegree;
        const double stretch=std::max(1.,cosLat/std::cos(farLat*radians))*std::max(1.,factor);
        radius=corridor>0 ? (corridor*stretch+.05)/std::cos(3.14159265358979323846/128) : 0.;
        marginY=(length+radius+1)/metersPerDegree;
        marginX=marginY/cosLat;
    }

    // 首先剔除不与该段外包矩形相交的图幅和要素。
    bool near(const Bounds& box) const
    {
        if (origin.lat+marginY<box.south || origin.lat-marginY>box.north) return false;
        const double delta=std::remainder((box.west+box.east)*.5-origin.lon,360.);
        return box.world || std::abs(delta)<=marginX+(box.east-box.west)*.5;
    }

    // 以已经展开的经差作平面仿射变换，保证同一源边及相邻内环投影的一致性。
    OGRPoint project(double delta, double latitude) const
    {
        const double x=delta*cosLat*metersPerDegree;
        const double y=(latitude-origin.lat)*metersPerDegree;
        return OGRPoint((x*east+y*north)*factor,y*east-x*north);
    }

    // 先对齐面或线的包围盒中心，再依次展开路径。
    void projectPath(const Ring& ring, const Bounds& box, OGRLineString& line) const
    {
        double lon=(box.east+box.west)*.5;
        const double shift=std::round((lon-origin.lon)/360.)*360.;
        for (auto p : ring) {
            lon+=std::remainder(p.lon-lon,360.);
            const auto point=project(box.world?p.lon:lon-shift-origin.lon,p.lat);
            line.addPoint(point.getX(),point.getY());
        }
    }

    // 保留内环。自交等源几何问题交给 GEOS 修复，无法恢复有效面时中止检查。
    Geometry polygon(const Polygon& source, const Bounds& bounds) const
    {
        auto shape=std::make_unique<OGRPolygon>();
        const auto append=[&](const Ring& path,const Bounds& box) {
            if (path.size()<3) throw std::runtime_error("海图面缺少有效顶点");
            OGRLinearRing ring;
            projectPath(path,box,ring);
            ring.closeRings();
            shape->addRing(&ring);
        };
        append(source.outer,bounds);
        for (const auto& hole : source.holes) append(hole,Bounds(hole));
        if (shape->IsValid()) return shape;
        auto fixed=checked(shape->MakeValid());
        if (fixed->IsEmpty() || fixed->getDimension()!=2 || !fixed->IsValid())
            throw std::runtime_error("海图面无法修复，未完成航线检查");
        return fixed;
    }

    // 同一大圆航段内部以真实方位的垂线分区。相邻子段在地理坐标中使用完全相同的切线。
    double seamSlope(GeoPoint boundary, double bearing) const
    {
        const double dx=std::cos(bearing*radians)/std::cos(boundary.lat*radians);
        const double dy=-std::sin(bearing*radians);
        const auto normal=project(dx/metersPerDegree,origin.lat+dy/metersPerDegree);
        return normal.getX()/normal.getY();
    }

    // 仅保留真实航点的圆端。内部接缝共用一条横截线，防止长航段出现重复的近旁风险。
    void prepare()
    {
        if (remaining) return;
        remaining=checked(radius>0?axis.Buffer(radius,32):axis.clone());
        if (radius==0 || (!beginSlope && !endSlope)) return;
        const double r=radius+1;
        const auto start=[&](double y){return beginSlope ? y*beginSlope.value() : -r;};
        const auto end=[&](double y){return length+(endSlope ? y*endSlope.value() : r);};
        OGRLinearRing ring;
        ring.addPoint(start(-r),-r);
        ring.addPoint(end(-r),-r);
        ring.addPoint(end(r),r);
        ring.addPoint(start(r),r);
        ring.closeRings();
        OGRPolygon mask;
        mask.addRing(&ring);
        remaining=checked(remaining->Intersection(&mask));
    }
};

// 自适应细分球面短弧，控制中点平面弦差。风险来自每段完整几何相交，不按采样点判定。
inline void divide(std::vector<Strip>& out, const Ring& leg, std::size_t index, double base,
                   double from, double to, GeoPoint a, GeoPoint b, double corridor,
                   const std::function<bool()>& cancelled)
{
    if (cancelled && cancelled()) return;
    const auto sample=simulate(leg,1.,(from+to)*.5*3600./1852.);
    const auto midpoint=sample.position;
    if (std::max({std::abs(a.lat),std::abs(b.lat),std::abs(midpoint.lat)})>85.05112878)
        throw std::runtime_error("航线超出海图可检查纬度范围");
    const double delta=std::remainder(midpoint.lon-a.lon,360.)-std::remainder(b.lon-a.lon,360.)*.5;
    const double error=metersPerDegree*std::hypot(delta*std::cos(midpoint.lat*radians),midpoint.lat-(a.lat+b.lat)*.5);
    if (to-from>5000 || error>.05) {
        const double mid=(from+to)*.5;
        divide(out,leg,index,base,from,mid,a,midpoint,corridor,cancelled);
        const auto seam=out.size();
        divide(out,leg,index,base,mid,to,midpoint,b,corridor,cancelled);
        if (seam && out.size()>seam && corridor>0) {
            out[seam-1].endSlope=out[seam-1].seamSlope(midpoint,sample.bearingDegrees);
            out[seam].beginSlope=out[seam].seamSlope(midpoint,sample.bearingDegrees);
        }
    } else out.emplace_back(index,base+from,to-from,a,b,corridor);
}

} // namespace enc::nav::detail
