// 按 SP/SW/ST、PU/PD、PM/CI/FP 编译原表中的矢量点符号；图形与点选共用一份三角形。
#include "point_symbol_geometry.h"
#include <tesselator.h>
#include <ogr_geometry.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace enc::gl {
namespace {
using Point=std::array<double,2>;
using Rings=std::vector<std::vector<Point>>;
constexpr double tau=6.2831853071795864769;

// 奇偶规则适用于闭合源多边形及加粗中心线产生的内环。
void tessellate(const Rings& rings,const Vertex& ink,std::vector<Vertex>& out)
{
    std::unique_ptr<TESStesselator,decltype(&tessDeleteTess)> tess(tessNewTess(nullptr),tessDeleteTess);
    if (!tess) throw std::bad_alloc();
    bool any=false;
    for (const auto& ring:rings) {
        if (ring.size()<3) continue;
        std::vector<std::array<TESSreal,2>> points;
        for (const auto& p:ring) points.push_back({TESSreal(p[0]),TESSreal(p[1])});
        tessAddContour(tess.get(),2,points.data(),sizeof(points[0]),int(points.size()));
        any=true;
    }
    if (!any) return;
    if (!tessTesselate(tess.get(),TESS_WINDING_ODD,TESS_POLYGONS,3,2,nullptr))
        throw std::runtime_error("Invalid HPGL filled polygon");
    const auto* pts=tessGetVertices(tess.get()); const auto* ix=tessGetElements(tess.get());
    for (int i=0;i<3*tessGetElementCount(tess.get());++i) {
        auto v=ink; v.dx=pts[2*ix[i]]; v.dy=pts[2*ix[i]+1]; out.push_back(v);
    }
}

// 收集缓冲后的实线轮廓与内环，保证半透明笔画的折角只混合一次。
void appendGeometry(const OGRGeometry& geometry,const Vertex& ink,std::vector<Vertex>& out)
{
    if (wkbFlatten(geometry.getGeometryType())==wkbPolygon) {
        const auto* poly=geometry.toPolygon();
        Rings rings;
        for (int i=-1;i<poly->getNumInteriorRings();++i) {
            const auto* ring=i<0 ? poly->getExteriorRing() : poly->getInteriorRing(i);
            if (!ring) continue;
            rings.emplace_back();
            for (int j=0;j<ring->getNumPoints();++j) rings.back().push_back({ring->getX(j),ring->getY(j)});
        }
        tessellate(rings,ink,out);
    } else if (OGR_GT_IsSubClassOf(geometry.getGeometryType(),wkbGeometryCollection)) {
        for (const auto* part: *geometry.toGeometryCollection()) appendGeometry(*part,ink,out);
    }
}

// CI 与无参数 PD 在纸面单位中生成圆周，设备缩放保持毫米尺寸。
std::vector<Point> circle(Point c,double r)
{
    std::vector<Point> ring;
    constexpr int sides=64;
    for (int i=0;i<=sides;++i)
        ring.push_back({c[0]+r*std::cos(tau*i/sides),c[1]+r*std::sin(tau*i/sides)});
    return ring;
}
}

std::vector<Vertex> compilePointSymbol(const CPLXMLNode* node,const AreaGraphics& colors)
{
    std::vector<Vertex> out;
    for (const auto& part:hpgl::compileHpgl(node)) {
        const auto rgb=colors.color(part.color);
        if (!rgb || part.transparency>=4) continue;
        Vertex ink{}; ink.u=ink.v=-1; ink.a=1.f-.25f*part.transparency;
        ink.r=(*rgb)[0]/255.f; ink.g=(*rgb)[1]/255.f; ink.b=(*rgb)[2]/255.f;
        Rings rings;
        for (const auto& path:part.paths) {
            auto& ring=rings.emplace_back();
            for (const auto& p:path) ring.push_back({p.x,p.y});
        }
        const double width=.30*part.penWidth;
        if (part.kind==HpglKind::Fill) {
            tessellate(rings,ink,out);
        } else if (part.kind==HpglKind::Dot) {
            for (const auto& r:rings) if (!r.empty()) tessellate({circle(r.front(),width*.5)},ink,out);
        } else {
            OGRMultiLineString paths;
            for (const auto& line:rings) {
                if (line.size()<2) continue;
                OGRLineString path;
                for (const auto& p:line) path.addPoint(p[0],p[1]);
                paths.addGeometry(&path);
            }
            if (paths.IsEmpty()) continue;
            std::unique_ptr<OGRGeometry> outline(paths.Buffer(width*.5,12));
            if (!outline) throw std::runtime_error("Cannot buffer HPGL point symbol");
            appendGeometry(*outline,ink,out);
        }
    }
    return out;
}
}
