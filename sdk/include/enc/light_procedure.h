// OpenCPN 的 LIGHTS05 在该版本转入 LIGHTS06；两个绘制端共用对象规则和同位文字行。
#pragma once
#include <enc/day_chart.h>
#include <enc/chart_text_settings.h>
#include <map>

namespace enc {
// symbol 为真时，name 是 SY 图名；圆弧时为 CA 颜色。方位角从真北顺时针量取。
struct LightGraphic {
    std::string name;
    double bearing = 0, start = 0, end = 0, radiusMm = 0, legsMm = 0;
    bool symbol = true, faint = false, flare = false;
    // 同位灯共享屏幕限幅和无 SCAMIN 时的缩放。保留单灯初始半径，允许可见成员变化后重新排弧。
    double nominalRadiusMm = 0, groupRadiusMm = 0, groupInnerMm = 0;
    bool groupHasScamin = false, groupNarrow = false;
    // 从起始方位顺时针到终止方位，跨北时只展开一次。
    double sweep() const { return end>start ? end-start : 360.-start+end; }
};
// LITDSN01 按当前高度单位生成的图面灯质，详情窗可另行显示原始属性。
std::string lightChartDescription(const FeatureInfo& light, ChartTextSettings settings = {});
// 按单元 SENC 原序处理连续灯的 TX 偏移；-1 代表源过程不生成可见灯质。
struct LightRule { LightGraphic graphic; std::string text; int row = -1; };
// 每个宿主有独立的上一个灯标，拼图中的多个单元共用自己的宿主游标。
struct LightSequence {
    GeoPoint previous;
    std::string lastDescription;
    // 固定表中四个灯芒及 LIGHTS82 的 colRef 各不相同，点符号名与这些色引用一一对应。
    std::map<std::pair<int,std::string>,double> glLightBearings;
    std::uint64_t glContextId=0;
    double glBearing(int lookupId,const LightGraphic& symbol,bool submit) {
        if (!symbol.flare && symbol.name!="LIGHTS82") return symbol.bearing;
        const auto key=std::make_pair(lookupId,symbol.name);
        if (submit) return glLightBearings.try_emplace(key,symbol.bearing).first->second;
        const auto it=glLightBearings.find(key);
        return it==glLightBearings.end() ? symbol.bearing : it->second;
    }
};
// 宿主按原始 SECTR 方位绘制，包含小于一度的非零扇区。
LightRule evaluateLight(const FeatureInfo& light, GeoPoint position, LightSequence& sequence, ChartTextSettings settings = {});
// 独立回归入口保留固定版 OpenCPN 的整圈阈值与一位小数 CA 指令。
LightRule evaluateOpenCpnLight(const FeatureInfo& light, GeoPoint position, LightSequence& sequence, ChartTextSettings settings = {});
}
