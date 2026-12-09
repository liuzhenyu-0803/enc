// 水域建库得到的 SENC 三角图元，只供解析阶段匹配危险物参考点。
#pragma once

#include <enc/day_chart.h>
#include <array>
#include <functional>
#include <memory>
#include <vector>

class OGRPolygon;
class OGRFeature;

namespace enc::senc {

// 数值与 SENC 201 GEOMETRY_RECORD_AREA 中的图元类型相同。
enum class PrimitiveType : unsigned char { Triangles = 4, Strip = 5, Fan = 6 };

// OpenCPN 在写入单精度顶点前，按这组顶点的双精度墨卡托米反算地理范围。
struct AreaPrimitive {
    PrimitiveType type;
    HazardExtent bounds;
    std::vector<std::array<float, 2>> vertices;
};

// 同一个水域的图元共用图幅原点；保留组边界以复现原版的地理粗筛和射线判定。
struct AreaMesh {
    GeoPoint origin;
    double originNorth;
    std::vector<AreaPrimitive> primitives;

    // 按 IsPointInObjArea 的 float 经纬度入口，在三角网内选中点。
    bool contains(GeoPoint position) const;
};

// 保留上游 OGR 面的源经度与起点，不预先展开日期线。容差以米计，只用于外环。
AreaMesh buildAreaMesh(const OGRPolygon& polygon, GeoPoint origin, double tolerance);

// 按上游 S57Reader 的 FSPT 方向和建环顺序组装输入面，包含掩蔽边和两端连接节点。
std::unique_ptr<OGRPolygon> assembleArea(const OGRFeature& feature, const std::function<Ring(int)>& edgePoints);

}
