// OpenCPN 的 SENC 点标位先按单元参考点转为浮点米，渲染时再换到当前相机。
#pragma once
#include <enc/day_chart.h>
#include <algorithm>
#include <cmath>

namespace enc::senc {
constexpr double radians = 3.14159265358979323846 / 180.;
constexpr double radius = 6378137. * .9996;

inline double northing(double lat)
{
    const double s=std::sin(std::clamp(lat,-89.999999,89.999999)*radians);
    return .5*std::log((1+s)/(1-s))*radius;
}

// 上游 toSM 的换相只在异号且经差超过 180 度时发生。
inline double easting(double lon,double origin)
{
    if (lon*origin<0 && std::abs(lon-origin)>180) lon+=lon<0 ? 360 : -360;
    return (lon-origin)*radians*radius;
}

// fromSM 按图幅原点反算经纬度，保留原版浮点运算次序和日期线副本。
inline double latitude(double y,double originNorth)
{
    constexpr double halfPi=3.14159265358979323846/2.;
    return (2.*std::atan(std::exp((originNorth+y)/radius))-halfPi)/radians;
}

inline GeoPoint associationReference(HazardExtent box,HazardGeometry geometry,GeoPoint origin)
{
    if (geometry==HazardGeometry::Line)
        box={float(box.west),float(box.south),float(box.east),float(box.north)};
    const auto y0=northing(origin.lat);
    const auto x=(easting(box.west,origin.lon)+easting(box.east,origin.lon))*.5;
    const auto y=((northing(box.south)-y0)+(northing(box.north)-y0))*.5;
    return {origin.lon+x/(radians*radius),latitude(y,y0)};
}

// 拼图归属使用原始范围的双精度墨卡托中心，保留跨日期线的连续经度。
inline GeoPoint sourceHazardCenter(HazardExtent e)
{
    const double y=(northing(e.south)+northing(e.north))/(2.*radius);
    return {(e.west+e.east)*.5,std::atan(std::sinh(y))/radians};
}

// SetLineGeometry 和 SetAreaGeometry 使用源几何两角的墨卡托中点；只有线记录的角点经过 float。
inline GeoPoint hazardCenter(HazardExtent e,HazardGeometry geometry)
{
    if (geometry==HazardGeometry::Line) e={float(e.west),float(e.south),float(e.east),float(e.north)};
    return sourceHazardCenter(e);
}

// o_senc 以 CATCOV=1 的浮点范围计算单元公共参考点。
inline std::optional<GeoPoint> cellOrigin(const DayChart& chart)
{
    // CreateCOVRTables 以 ±179 起算，完全位于日期线最后一度内的单元也保留该哨兵。
    float west = 179, east = -179, south = 90, north = -90;
    for (const auto& shape : chart.lookupFeatures) {
        if (shape.objectIndex < 0 || size_t(shape.objectIndex) >= chart.objects.size()) continue;
        const auto& info = chart.objects[shape.objectIndex];
        if (info.objectClass != "M_COVR" || info.attribute("CATCOV") != "1") continue;
        for (const auto& part : shape.areas) for (const auto& p : part.outer) {
            west = std::min(west, float(p.lon));
            east = std::max(east, float(p.lon));
            south = std::min(south, float(p.lat));
            north = std::max(north, float(p.lat));
        }
    }
    if (west > east || south > north) return std::nullopt;
    return GeoPoint{(west + east)/2., (south + north)/2.};
}

// 重点是入参先截为 float 米。结果为经度和向南的球面墨卡托角度。
inline std::pair<double,double> projectedPoint(GeoPoint p, GeoPoint origin, double originNorth)
{
    const float east=float(std::remainder(p.lon-origin.lon,360.)*radians*radius);
    const float north=float(northing(p.lat)-originNorth);
    return {origin.lon+east/(radians*radius),-(originNorth+north)/(radians*radius)};
}
}
