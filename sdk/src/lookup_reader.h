// 共享查找表要素的空间边与点质量在一次单元解码中按引用解析。
#pragma once
#include <enc/day_chart.h>
#include "s57_reader.h"
#include <unordered_map>

namespace enc::s57 {
class LookupReader {
public:
    explicit LookupReader(DayChart& chart) : chart_(chart) {}
    // 保留 GDAL 的完整面几何，对掩蔽线或按空间质量绘制的边界另行装配。
    void append(const OGRFeature& feature, int objectIndex = -1);
    // 将含首尾节点的完整空间边放回要素里原有的 FSPT 位置。
    void attachEdge(int id, const Ring& line, int quality);
    // 记录点符号定位质量，区分孤立节点与连接节点。
    void attachNode(int kind, int id, int quality);
    // 是否仍有图示点待解析指定类型的节点。
    bool needsNodes(int kind) const;
    struct EdgeRef { std::size_t index, slot; bool reversed, anchorHere; };
    std::unordered_map<int, std::vector<EdgeRef>> edges;
private:
    DayChart& chart_;
    std::unordered_map<int, std::vector<std::size_t>> isolated_, connected_;
};
}
