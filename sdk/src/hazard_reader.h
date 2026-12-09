// 在一次单元解码中关联沉船、碍航物与岩礁的空间质量和相交水域。
#pragma once

#include "enc/day_chart.h"
#include "s57_reader.h"

#include <cpl_quad_tree.h>
#include <array>
#include <unordered_map>

namespace enc::s57 {

// S-57 将孤立节点与连接节点分别编号，同一 RCID 可能同时出现在两张节点表。
enum class PointNode { Isolated, Connected };

// 临时索引仅存活至本单元读完，不进入常驻绘制缓存。
class HazardReader {
public:
    // 将读取结果写入与其他图层共享的单元。
    explicit HazardReader(DayChart& chart,SencBuildSettings build={});
    // 读取更新后的点、线、面、空间引用与原始属性。
    void append(const OGRFeature& feature, HazardKind kind);
    // 在遍历水域之前固定索引条目的地址。
    void index(GDALDataset* source=nullptr);
    // 仅对包围盒相交的候选做精确水域判定。
    bool nearby(const OGRFeature& feature) const;
    void associate(const OGRFeature& feature,const std::function<Ring(int)>& edgePoints={});
    // 还原线和面边界上的定位质量及方向，已掩蔽的边不登记引用。
    void appendEdge(int id, const Ring& points, int quality, int firstNode, int lastNode);
    // 指向相同类别和编号节点的多个要素共享 QUAPOS，处理后移除待查节点。
    void setPointQuality(PointNode node, int id, int quality);
    // 读取结束后仍有待查节点表示单元的空间引用不完整。
    bool hasPendingPoints(PointNode node) const { return !pointNodes_[std::size_t(node)].empty(); }
    // 完成所有空间引用后，剔除多线几何中的全掩蔽部件。
    void discardMaskedLines();
    // 每条源边的目标部件范围。
    struct EdgeRef { std::size_t first, end; bool reversed; int order; };
    std::unordered_map<int, std::vector<EdgeRef>> edgeRefs;

private:
    DayChart& chart_;
    double tolerance_; // PolyTessGeo 外环简化容差，米。
    std::array<std::unordered_map<int, std::vector<std::size_t>>, 2> pointNodes_;
    // 连续经度平面几何，用于水域交集和线、面符号定位；下标指向对应类别的结果集合。
    struct Part {
        std::unique_ptr<OGRGeometry> geometry;
        CPLRectObj bounds;
        std::size_t index;
        HazardKind kind;
        int anchorEdgeOrder = -1; // 部分掩蔽的线以源次序第一条可见边定位中心标记。
        HazardExtent sourceBounds{}; // 所有部件共用原始经纬度范围，未折回日期线。
        GeoPoint reference{}; // 原版以图幅原点投影源外包框、取中点、反投影所得。
        std::optional<std::int64_t> waterOrder; // 已命中的最早 SENC 序号，跨水域图层比较。
    };
    std::vector<Part> parts_;
    std::optional<GeoPoint> cellOrigin_; // 通用 M_COVR 图层读完后取得共同的 SENC 投影原点。
    UnderwaterHazard& hazard(const Part& part);
    std::unique_ptr<CPLQuadTree, decltype(&CPLQuadTreeDestroy)> tree_{nullptr, CPLQuadTreeDestroy};
};

} // namespace enc::s57
