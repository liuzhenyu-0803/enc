// 五张查找表中线面要素的 AC、AP、LS、LC，提交裁过的实际墨迹并保留源编号。
#pragma once
#include <enc/gl/hazard_marks.h>
#include "senc_stroke_path.h"
#include "../src/senc_edge_order.h"
#include "../src/senc_edge_priorities.h"

namespace enc::gl {
class GeometryMarks {
public:
    explicit GeometryMarks(const DayChart& chart);
    std::size_t estimatedCpuBytes() const;
    std::size_t cachedStrokeBytes() const { return cachedStrokeBytes_; }
    void append(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const DepthDisplaySettings&,
                double physicalDpi,const HazardSymbols&,const senc::ConnectorDirections&,bool connectorsChanged,const senc::EdgePriorities& owners={}) const;
private:
    struct Object { ChartGeometry source; FeatureInfo info; double x1,y1,x2,y2; FeaturePeriod period;
        mutable double density=0;mutable std::vector<SencStrokePath> simple; };
    std::vector<Object> objects_;
    std::optional<GeoPoint> origin_;
    int compilationScale_=0;
    mutable std::size_t cachedStrokeBytes_=0;
};
}
