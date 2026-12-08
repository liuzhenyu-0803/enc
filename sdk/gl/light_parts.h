// LIGHTS06 的内部图元入口。实际显示库色名、HPGL 与字体请求在独立灯光批次共享。
#pragma once
#include <enc/gl/light_marks.h>

namespace enc::gl::lights {
// 读取一个原始数值或枚举列表；未报告的属性一直保留未知。
std::optional<double> number(const FeatureInfo& info, std::string_view key);
std::vector<int> codes(const FeatureInfo& info, std::string_view key);
std::string description(const FeatureInfo& info);
// 图集保留完整 POT 宽高及色键透明边缘，以便 GL_REPEAT 与原版一致。
std::shared_ptr<const SymbolAtlas> flare(const HazardSymbols& symbols,const std::string& name,double density,double bearing);
// 以厘米以下的物理显示尺度布局灯弧与方位线，并按比例尺处理未设 SCAMIN 的光圈。
void arc(PointMark& mark,const HazardSymbols& symbols,const ChartBaseView& view,double density,double displayMm,
         int scamin,double start,double sweep,double radiusMm,double legsMm,const char* color,bool faint);
}
