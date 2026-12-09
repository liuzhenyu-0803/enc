// 从 OpenCPN 5.14.2 的 BuildTessGLU 和 IsPointInObjArea 移植 S-57 面的输入和查询路径。
// Copyright (C) 2010 David S. Register. SPDX-License-Identifier: GPL-2.0-or-later
#include "senc_area_mesh.h"
#include "senc_coordinates.h"
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include "../../third_party/opencpn/geoprim/poly_math.h"
#include "../../third_party/opencpn/glu/include/GL/glu.h"

#include <ogr_feature.h>
#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <memory>
#include <stdexcept>

// 独立符号保留 OpenCPN 所带 GDAL 版本的选边和闭环顺序。
OGRGeometryH encSencPolygonFromEdges(OGRGeometryH, int, int, double, OGRErr*);

namespace enc::senc {
namespace {

// 与 isRingClockwise 相同，按要素局部墨卡托双精度点列的有向面积确定次序。
bool clockwise(const std::vector<MyPoint>& points)
{
    double area = 0;
    for (size_t i = 1; i < points.size(); ++i)
        area += points[i-1].x * points[i].y - points[i-1].y * points[i].x;
    area += points.back().x * points.front().y - points.back().y * points.front().x;
    return area < 0;
}

// 建库只简化超过 20 个不同顶点的外环，首末各两个顶点均为锚点。
void reduceOuter(std::vector<double>& xyz, double tolerance)
{
    const int count = static_cast<int>(xyz.size() / 3);
    if (count <= 20 || tolerance <= .01)
        return;
    std::vector<bool> keep(count);
    keep[0] = keep[1] = keep[count-2] = keep[count-1] = true;
    DouglasPeuckerDI(xyz.data(), 1, count-2, tolerance, keep);
    size_t kept = 0;
    for (int i = 0; i < count; ++i) {
        if (!keep[i])
            continue;
        for (int axis = 0; axis < 3; ++axis)
            xyz[3*kept + axis] = xyz[3*i + axis];
        ++kept;
    }
    xyz.resize(3 * kept);
}

// BuildTessGLU 的 TESS_HORZ 路径会交换横纵轴，同时排除首尾闭合点和连续重复点。
std::vector<double> contour(const OGRLinearRing& ring, GeoPoint center, double centerNorth,
                            bool exterior, double tolerance)
{
    std::vector<MyPoint> points;
    points.reserve(ring.getNumPoints());
    for (int i = 0; i < ring.getNumPoints(); ++i)
        points.push_back({easting(ring.getX(i), center.lon), northing(ring.getY(i)) - centerNorth});
    std::vector<double> xyz;
    if (points.empty())
        return xyz;
    xyz.reserve(3 * points.size());
    const bool reverse = exterior != clockwise(points);
    auto previous = reverse ? points.front() : points.back();
    for (size_t i = 0; i < points.size(); ++i) {
        const auto p = points[reverse ? points.size() - 1 - i : i];
        if (std::abs(p.x - previous.x) > 1.e-7 || std::abs(p.y - previous.y) > 1.e-7)
            xyz.insert(xyz.end(), {p.y, p.x, 0.});
        previous = p;
    }
    if (exterior)
        reduceOuter(xyz, tolerance);
    return xyz;
}

// 细分回调共用本次建库的局部状态；新产生的交点在 EndPolygon 返回前保持有效。
struct TessOutput {
    AreaMesh& mesh;
    MyPoint offset;
    OGREnvelope meters;
    std::deque<std::array<double, 3>> intersections;
    std::exception_ptr failure;
    GLenum error = 0;

    // C 细分器不能接收 C++ 异常，等待其释放内部网格后再将分配错误交给调用方。
    template<class Operation> void capture(Operation&& operation) noexcept
    {
        if (!failure && !error) {
            try { operation(); }
            catch (...) { failure = std::current_exception(); }
        }
    }
};

// 每次 BEGIN 决定一组三角形的解释方式及独立的地理粗筛范围。
void begin(GLenum type, void* data)
{
    auto& output = *static_cast<TessOutput*>(data);
    output.capture([&] {
        output.mesh.primitives.push_back({static_cast<PrimitiveType>(type), {}, {}});
        output.meters = OGREnvelope{};
    });
}

// 先记录 double 米范围，再将图幅相对米坐标按 SENC 的 float 格式存储。
void vertex(void* coords, void* data)
{
    auto& output = *static_cast<TessOutput*>(data);
    output.capture([&] {
        const auto* p = static_cast<double*>(coords);
        const double x = p[1] + output.offset.x, y = p[0] + output.offset.y;
        output.meters.Merge(x, y);
        output.mesh.primitives.back().vertices.push_back({static_cast<float>(x), static_cast<float>(y)});
    });
}

// 原版 END 按当前图元的局部极值反算两角，而非取整个要素或单精度顶点的范围。
void end(void* data)
{
    auto& output = *static_cast<TessOutput*>(data);
    output.capture([&] {
        const auto& box = output.meters;
        const auto& mesh = output.mesh;
        output.mesh.primitives.back().bounds = {
            mesh.origin.lon + box.MinX / (radians * radius), latitude(box.MinY, mesh.originNorth),
            mesh.origin.lon + box.MaxX / (radians * radius), latitude(box.MaxY, mesh.originNorth)};
    });
}

// SGI GLU 在交边处构造双精度顶点，后续输出继续引用该坐标。
void combine(double p[3], void*[4], float[4], void** result, void* data)
{
    auto& output = *static_cast<TessOutput*>(data);
    *result = nullptr;
    output.capture([&] {
        output.intersections.push_back({p[0], p[1], p[2]});
        *result = output.intersections.back().data();
    });
}

// 保留 GLU 的错误码，由 SDK 正常报告读取错误。
void error(GLenum code, void* data)
{
    static_cast<TessOutput*>(data)->error = code;
}

// LLBBox::Contains 在跨日期线时将查询经度调整到本图元的连续副本。
bool inBounds(HazardExtent box, GeoPoint p)
{
    if (p.lat < box.south || p.lat > box.north)
        return false;
    if (box.east > 180) {
        if (p.lon < box.east - 360) p.lon += 360;
    } else if (box.west < -180 && p.lon > box.west + 360) {
        p.lon -= 360;
    }
    return p.lon >= box.west && p.lon <= box.east;
}

} // namespace

std::unique_ptr<OGRPolygon> assembleArea(const OGRFeature& feature, const std::function<Ring(int)>& edgePoints)
{
    int count = 0, directions = 0;
    const auto* ids = feature.GetFieldAsIntegerList("NAME_RCID", &count);
    const auto* orientation = feature.GetFieldAsIntegerList("ORNT", &directions);
    if (!ids) return {};
    OGRGeometryCollection lines;
    for (int i = 0; i < count; ++i) {
        auto points = edgePoints(ids[i]);
        // 原版跳过找不到的边，继续用其余边组环。仅含一个坐标的线不能贡献面边。
        if (points.size() < 2) continue;
        if (orientation && i < directions && orientation[i] == 2)
            std::reverse(points.begin(), points.end());
        auto line = std::make_unique<OGRLineString>();
        for (const auto& p : points) line->addPoint(p.lon, p.lat);
        if (lines.addGeometryDirectly(line.get()) != OGRERR_NONE)
            throw std::runtime_error("无法添加 SENC 水域空间边");
        line.release(); // 成功时几何集合接管内存。
    }
    OGRErr status;
    // 与原版相同，保留可以组装的轮廓；非闭合或退化环也按原版的返回面交给 GLU。
    const auto handle = encSencPolygonFromEdges(OGRGeometry::ToHandle(&lines), true, false, 0, &status);
    if (!handle) return {};
    return std::unique_ptr<OGRPolygon>(OGRGeometry::FromHandle(handle)->toPolygon());
}

AreaMesh buildAreaMesh(const OGRPolygon& polygon, GeoPoint origin, double tolerance)
{
    AreaMesh mesh{origin, northing(origin.lat), {}};
    if (polygon.IsEmpty())
        return mesh;
    OGREnvelope box;
    polygon.getEnvelope(&box);
    const GeoPoint center{box.MinX + (box.MaxX - box.MinX)/2., box.MinY + (box.MaxY - box.MinY)/2.};
    const double centerNorth = northing(center.lat);
    TessOutput output{mesh, {easting(center.lon, origin.lon), centerNorth - mesh.originNorth}, {}, {}, {}};
    std::vector<std::vector<double>> rings;
    for (auto* ring : polygon)
        rings.push_back(contour(*ring, center, centerNorth, ring == polygon.getExteriorRing(), tolerance));

    std::unique_ptr<GLUtesselator, decltype(&gluDeleteTess)> tess(gluNewTess(), gluDeleteTess);
    if (!tess) throw std::bad_alloc();
    gluTessCallback(tess.get(), GLU_TESS_BEGIN_DATA, reinterpret_cast<_GLUfuncptr>(begin));
    gluTessCallback(tess.get(), GLU_TESS_VERTEX_DATA, reinterpret_cast<_GLUfuncptr>(vertex));
    gluTessCallback(tess.get(), GLU_TESS_END_DATA, reinterpret_cast<_GLUfuncptr>(end));
    gluTessCallback(tess.get(), GLU_TESS_COMBINE_DATA, reinterpret_cast<_GLUfuncptr>(combine));
    gluTessCallback(tess.get(), GLU_TESS_ERROR_DATA, reinterpret_cast<_GLUfuncptr>(error));
    gluTessProperty(tess.get(), GLU_TESS_WINDING_RULE, GLU_TESS_WINDING_POSITIVE);
    gluTessNormal(tess.get(), 0, 0, 1);
    gluTessBeginPolygon(tess.get(), &output);
    for (auto& ring : rings) {
        gluTessBeginContour(tess.get());
        for (size_t i = 0; i < ring.size(); i += 3)
            gluTessVertex(tess.get(), ring.data()+i, ring.data()+i);
        gluTessEndContour(tess.get());
    }
    gluTessEndPolygon(tess.get());
    if (output.failure) std::rethrow_exception(output.failure);
    if (output.error) throw std::runtime_error("水域 SENC 三角剖分错误 " + std::to_string(output.error));
    return mesh;
}

bool AreaMesh::contains(GeoPoint position) const
{
    const GeoPoint p{static_cast<float>(position.lon), static_cast<float>(position.lat)};
    const float x = static_cast<float>(easting(p.lon, origin.lon));
    const float y = static_cast<float>(northing(p.lat) - originNorth);
    for (const auto& group : primitives) {
        if (!inBounds(group.bounds, p))
            continue;
        const auto& v = group.vertices;
        const size_t step = group.type == PrimitiveType::Triangles ? 3 : 1;
        for (size_t i = 0; i + 2 < v.size(); i += step) {
            const auto& a = group.type == PrimitiveType::Fan ? v.front() : v[i];
            MyPoint triangle[]{{a[0], a[1]}, {v[i+1][0], v[i+1][1]}, {v[i+2][0], v[i+2][1]}};
            if (G_PtInPolygon(triangle, 3, x, y))
                return true;
        }
    }
    return false;
}

} // namespace enc::senc
