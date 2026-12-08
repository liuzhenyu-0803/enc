// AC 与 AP 共用覆盖裁剪与网格。重复图案由对象中心纬度及单元 SENC 原点确定相位。
#pragma once
#include <enc/gl/chart_base.h>
namespace enc::gl {
void appendChartArea(ChartBaseMesh&,const ChartBase&,const ChartBaseView&,const std::vector<Polygon>&,
                     int object,int priority,std::array<std::uint8_t,3> color,float alpha,
                     std::shared_ptr<const SymbolAtlas> tile,const std::optional<GeoPoint>& origin,double centerWorldY);
}
