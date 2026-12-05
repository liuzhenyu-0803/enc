// 沉船、碍航物与岩礁共享危险判断、几何样式及中心符号。
#pragma once

#include "nav_symbols.h"
#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <optional>

namespace enc::qt {

// 标识与显示库的具体符号一一对应，None 表示无需中心符号。
enum class HazardGlyph { None, DANGER01, DANGER02, DANGER03, WRECKS01, WRECKS04, WRECKS05, ISODGR01,
                         FOULGND1, FLTHAZ02, ACHARE02, OBSTRN01, OBSTRN03, OBSTRN11, UWTROC03, UWTROC04, LOWACC01 };

// 解码后即可确定的测深、符号属性与邻接水域阈值。推定深度只用来判断危险。
struct HazardRules {
    std::optional<double> depth, deepestWaterMinimum;
    double dangerDepth = 0;
    int category = 0, waterLevel = 0;
    HazardKind kind = HazardKind::Wreck;
    HazardGeometry geometry = HazardGeometry::Point;
    bool lowAccuracy = false, swept = false, unreliable = false;
};

// 同一份动态选择同时控制绘制、比例尺过滤和点选排序。
struct HazardStyle {
    HazardGlyph glyph = HazardGlyph::None;
    int priority = 4, boundaryWidth = 2; // 边宽以简单线的线宽单位表示。
    bool showDepth = false, lowAccuracy = false, displayBase = false;
    bool ignoreScaleMinimum = false, useEdgeQuality = true;
    bool foulPattern = false;
    std::optional<ChartColor> fill;
    ChartColor boundaryColor = ChartColor::CSTLN;
    Qt::PenStyle boundaryStyle = Qt::DotLine;
};

// LOWACC01 的问号向锚点左上方伸出约 13.3 mm。
constexpr double hazardMarginMm = 14.0;

// 提前归纳底质水域与空间质量，避免调参或移动视口时重复遍历源几何。
HazardRules prepareHazard(const UnderwaterHazard& hazard);
// 优先判断是否位于安全水域，再按已知深度、外露状态和空间类型选符号。
HazardStyle hazardStyle(const HazardRules& rules, const DepthDisplaySettings& settings);
// OBSTRN 的特定查找行优先于普通条件符号化。
std::optional<HazardStyle> obstructionLookup(const HazardRules& rules);
// 在通用危险判定之后补入点、线和面的 OBSTRN07 指令。
void selectObstruction(const HazardRules& rules, const DepthDisplaySettings& settings, HazardStyle& style);
// 返回在各色表间共享的物理尺寸图形。
const NavSymbol& hazardSymbol(HazardGlyph glyph);
// 绘制当前选中的中心符号、位置质量标记或实际测深。
void drawHazardMark(QPainter& painter, const HazardRules& rules, const HazardStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme);
}
