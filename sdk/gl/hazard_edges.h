// 编译水下危险物的可见源边，使用与 OpenCPN 简单线相同的物理宽度和片元虚线相位。
#pragma once
#include <enc/gl/hazard_marks.h>
#include <enc/hazard_portrayal.h>
#include "../src/senc_edge_priorities.h"

namespace enc::gl {
class HazardEdges {
public:
    explicit HazardEdges(const DayChart&);
    std::size_t estimatedCpuBytes() const;
    void append(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const DepthDisplaySettings&,
                double physicalDpi,const ChartPalette&,const HazardSymbols&,const senc::EdgePriorities& owners={}) const;
private:
    // east、south 以归一化世界表示。原始起点保留至裁剪之后，以便移动相机时保持相位。
    struct Segment { double ax,ay,bx,by; bool reversed,coastOwned,begin; int edge; bool orientation; unsigned subpart; };
    struct Boundary { HazardRules rules; int object,scamin; std::vector<Segment> parts; std::vector<Polygon> areas; double centerY=0; FeaturePeriod period; };
    int compilationScale_=0;
    std::vector<Boundary> boundaries_;
    std::optional<GeoPoint> origin_;
};
}
