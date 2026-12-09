// 连接段和内部段沿用 OpenCPN 的三段式身份。地理锚点保留双精度，设备线使用 float 米。
#include "senc_stroke_path.h"
#include "../src/senc_coordinates.h"
#include "../src/senc_edge_order.h"
#include <cmath>
namespace enc::gl {
SencStrokePath prepareSencEdge(const Ring& ring,bool reversed,bool connectorReversed,GeoPoint origin,double tolerance) {
    SencStrokePath path;
    if (ring.size()<2) return path;
    const double unit=senc::radius*senc::radians,north=senc::northing(origin.lat);
    for (const auto pos:ring) {
        const double mx=std::remainder(pos.lon-origin.lon,360.)*unit,my=senc::northing(pos.lat)-north;
        path.vertices.push_back({{.5+(origin.lon+float(mx)/unit)/360.,.5-(north+float(my))/(360*unit)},{mx,my}});
    }
    senc::edgeRuns(0,{ring.size()-1,reversed},connectorReversed,tolerance,[&](auto i) {
        const auto p=path.vertices[i].meters;return std::make_pair(p.x,p.y);
    },[&](const auto& indices) {
        for (std::size_t i=1;i<indices.size();++i) path.segments.emplace_back(indices[i-1],indices[i]);
    });
    return path;
}
}
