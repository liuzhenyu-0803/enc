// 单元原点与设备分辨率固定时缓存 SENC 的显示端点。相机平移只转换命中的线段。
#pragma once
#include "chart_strokes.h"
namespace enc::gl {
struct SencVertex { ScreenPoint world,meters; };
struct SencStrokePath {
    std::vector<SencVertex> vertices;
    std::vector<std::pair<std::size_t,std::size_t>> segments;
};
SencStrokePath prepareSencEdge(const Ring&,bool reversed,bool connectorReversed,GeoPoint origin,double tolerance);
}
