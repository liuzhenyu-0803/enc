// 从完整折线生成 OpenCPN 复合线，含 HPGL 笔组、普通尾段和 M_NSYS 的跨边界字样。
#pragma once
#include "chart_strokes.h"
#include <enc/gl/area_graphics.h>

namespace enc::gl {
void appendComplexPath(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const AreaGraphics&,
                       const LineGraphic&,const std::vector<ScreenPoint>&,double pixelsPerMm,
                       int object,int priority,int primitive,bool externalBuoyage=false,double symbolScale=1);
}
