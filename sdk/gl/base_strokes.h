// 把岸线、等深线和海底安全边按固定版 SENC 的分段与物理线宽提交给宿主 GL。
#pragma once
#include "chart_strokes.h"
#include "../src/senc_edge_order.h"
#include "../src/senc_edge_priorities.h"
#include <enc/gl/area_graphics.h>
#include <enc/depth_portrayal.h>
namespace enc::gl {
class BaseStrokes {
public:
    explicit BaseStrokes(const DayChart&);
    std::size_t estimatedCpuBytes() const;
    void append(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const DepthDisplaySettings&,double,const ChartPalette&,const AreaGraphics&,const senc::ConnectorDirections&,bool connectorsChanged,const senc::EdgePriorities& owners={});
private:
    struct Part {
        int object,scamin,coast,radar,quality;
        bool isCoast;
        DepthContourRules contour;
        std::vector<LineEdgeEnd> topology;
        std::vector<ScreenPoint> world,meters;
        std::vector<std::pair<std::size_t,std::size_t>> segments;
        double minX,maxX,minY,maxY;
        FeaturePeriod period;
    };
    std::vector<Part> parts_;
    std::vector<double> levels_;
    int compilationScale_=0;
    double density_=0;
    std::optional<GeoPoint> origin_;
};
}
