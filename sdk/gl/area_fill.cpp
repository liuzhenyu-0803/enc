// OpenCPN 的 AP 以完整物标外包框选择相位，不随视口中的可见片段改变。
#include "area_fill.h"
#include "../src/senc_coordinates.h"
#include <cmath>
namespace enc::gl {
void appendChartArea(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,const std::vector<Polygon>& areas,
                     int object,int priority,std::array<std::uint8_t,3> color,float alpha,
                     std::shared_ptr<const SymbolAtlas> tile,const std::optional<GeoPoint>& origin,double centerWorldY) {
    auto vertices=base.fillArea(v,areas,color);
    if (vertices.empty()) return;
    if (tile) {
        double px=0,py=0;
        if (origin) {
            const float lat=float(std::atan(std::sinh((.5-centerWorldY)*360*senc::radians))/senc::radians);
            const double unit=senc::radius*360*senc::radians;
            const double ox=.5+origin->lon/360+lat/unit;
            const double oy=.5-senc::northing(origin->lat)/unit-lat/unit;
            px=v.width*.5+std::remainder(ox-v.centerX,1.)*v.worldPixels;
            py=v.height*.5+(oy-v.centerY)*v.worldPixels;
        }
        px=std::remainder(std::round(px),double(tile->width));
        py=std::remainder(v.height+std::round(py),double(tile->height));
        for (auto& p:vertices) {
            p.r=p.g=p.b=1;
            p.u=float(2+(p.x*v.worldPixels+v.width*.5-px)/tile->width);
            p.v=float((p.y*v.worldPixels+v.height*.5-py)/tile->height);
        }
    } else if (alpha!=1) for (auto& p:vertices) p.a=alpha;
    const auto first=mesh.vertices.size();
    mesh.vertices.insert(mesh.vertices.end(),vertices.begin(),vertices.end());
    mesh.ranges.push_back({first,mesh.vertices.size(),object,priority,3,true,std::move(tile)});
}
}
