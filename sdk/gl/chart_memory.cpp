// 图层在构造或 GL 线程更新时计算各组件保留的 CPU 空间，并向准备队列发布原子快照。
#include "chart_memory.h"
#include "base_strokes.h"
#include "geometry_marks.h"
#include "hazard_edges.h"
#include "stroke_coverage.h"
#include <enc/gl/light_marks.h>

namespace enc::gl {
std::size_t GeometryMarks::estimatedCpuBytes() const {
    auto bytes=memory::storage(objects_);
    for (const auto& obj:objects_) bytes+=memory::geometry(obj.source)+memory::record(obj.info);
    return bytes+cachedStrokeBytes_;
}
std::size_t BaseStrokes::estimatedCpuBytes() const {
    auto bytes=memory::storage(parts_)+memory::storage(levels_);
    for (const auto& p:parts_)
        bytes+=memory::storage(p.topology)+memory::storage(p.world)+memory::storage(p.meters)+memory::storage(p.segments);
    return bytes;
}
std::size_t StrokeCoverage::estimatedCpuBytes() const { return memory::storage(edges_); }
std::size_t LightMarks::estimatedCpuBytes() const {
    auto bytes=memory::storage(lights_)+slotByObject_.size()*(sizeof(std::pair<const int,std::size_t>)+sizeof(void*)*2);
    for (const auto& l:lights_) bytes+=memory::record(l.info);
    return bytes;
}
std::size_t HazardMarks::estimatedCpuBytes() const { return memory::storage(points_); }
std::size_t HazardEdges::estimatedCpuBytes() const {
    auto bytes=memory::storage(boundaries_);
    for (const auto& b:boundaries_) bytes+=memory::storage(b.parts)+memory::polygons(b.areas);
    return bytes;
}
std::size_t PointMarks::estimatedCpuBytes() const { return memory::storage(entries_)+memory::storage(periods_)+memory::storage(namedHazards_)+memory::records(objects_); }
}
