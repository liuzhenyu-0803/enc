// 在一次单元解码中关联沉船几何、空间质量和相交水域。
#pragma once

#include "enc/day_chart.h"
#include "s57_reader.h"

#include <cpl_quad_tree.h>
#include <unordered_map>

namespace enc::s57 {

// 临时索引仅存活至本单元读完，不进入常驻绘制缓存。
class WreckReader {
public:
    // 将读取结果写入与其他图层共享的单元。
    explicit WreckReader(DayChart& chart) : chart_(chart) {}
    // 读取更新后的点、面、空间引用与原始属性。
    void append(const OGRFeature& feature);
    // 在遍历水域之前固定索引条目的地址。
    void index();
    // 仅对包围盒相交的候选做精确水域判定。
    void associate(const OGRFeature& feature);
    // 依次还原面边界的定位质量、方向和掩蔽标志。
    void appendEdge(int id, const Ring& points, int quality);
    // 指向相同孤立节点的多个要素共享 QUAPOS。
    std::unordered_map<int, std::vector<std::size_t>> pointNodes;
    // 每条源边的目标沉船部件范围。
    struct EdgeRef { std::size_t first, end; bool reversed; };
    std::unordered_map<int, std::vector<EdgeRef>> edgeRefs;

private:
    DayChart& chart_;
    // 单个沉船部件的连续经度平面几何，用于水域交集和面内符号锚点。
    struct Part {
        std::unique_ptr<OGRGeometry> geometry;
        CPLRectObj bounds;
        std::size_t index;
    };
    std::vector<Part> parts_;
    std::unique_ptr<CPLQuadTree, decltype(&CPLQuadTreeDestroy)> tree_{nullptr, CPLQuadTreeDestroy};
};

} // namespace enc::s57
