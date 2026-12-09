// OpenCPN 的 LIGHTS05 在该版本转入 LIGHTS06；两个绘制端共用对象规则和同位文字行。
#pragma once
#include <enc/day_chart.h>

namespace enc {
// symbol 为真时，name 是 SY 图名；圆弧时为 CA 颜色。方位角从真北顺时针量取。
struct LightGraphic {
    std::string name;
    double bearing = 0, start = 0, end = 0, radiusMm = 0, legsMm = 0;
    bool symbol = true, faint = false;
};
// LITDSN01 的公制图面灯质，详情窗可另行显示原始属性。
std::string lightChartDescription(const FeatureInfo& light);
// 按单元 SENC 原序处理连续灯的 TX 偏移；-1 代表源过程不生成可见灯质。
struct LightRule { LightGraphic graphic; std::string text; int row = -1; };
// 每个宿主有独立的上一个灯标，拼图中的多个单元共用自己的宿主游标。
struct LightSequence { GeoPoint previous; std::string lastDescription; };
LightRule evaluateLight(const FeatureInfo& light, GeoPoint position, LightSequence& sequence);
}
