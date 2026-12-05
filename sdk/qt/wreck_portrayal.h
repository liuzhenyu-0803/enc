// 沉船的条件符号、点标记和面样式，使用航海员所选的安全等深线与安全水深。
#pragma once

#include "nav_symbols.h"
#include <enc/depth_display.h>
#include <optional>

namespace enc { struct Wreck; }
namespace enc::qt {

// 标识与显示库的具体符号一一对应，None 表示无需中心符号。
enum class WreckGlyph { None, DANGER01, DANGER02, WRECKS01, WRECKS04, WRECKS05, ISODGR01, FOULGND1, LOWACC01 };

// 解码后即可确定的测深、符号属性与邻接水域阈值。推定深度只用来判断危险。
struct WreckRules {
    std::optional<double> depth, deepestWaterMinimum;
    double dangerDepth = 0;
    int category = 0, waterLevel = 0;
    bool area = false, lowAccuracy = false, swept = false, unreliable = false;
};

// 同一份动态选择同时控制绘制、比例尺过滤和点选排序。
struct WreckStyle {
    WreckGlyph glyph = WreckGlyph::None;
    int priority = 4, boundaryWidth = 2; // 边宽以简单线的线宽单位表示。
    bool showDepth = false, lowAccuracy = false, displayBase = false;
    bool ignoreScaleMinimum = false, useEdgeQuality = true;
    std::optional<ChartColor> fill;
    ChartColor boundaryColor = ChartColor::CSTLN;
    Qt::PenStyle boundaryStyle = Qt::DotLine;
};

// LOWACC01 的问号向锚点左上方伸出约 13.3 mm。
constexpr double wreckMarginMm = 14.0;

// 提前归纳底质水域与空间质量，避免调参或移动视口时重复遍历源几何。
WreckRules prepareWreck(const Wreck& wreck);
// 优先判断是否位于安全水域，再按已知深度、外露状态和空间类型选符号。
WreckStyle wreckStyle(const WreckRules& rules, const DepthDisplaySettings& settings);
// 返回在各色表间共享的物理尺寸图形。
const NavSymbol& wreckSymbol(WreckGlyph glyph);
// 绘制当前选中的中心符号、位置质量标记或实际测深。
void drawWreckMark(QPainter& painter, const WreckRules& rules, const WreckStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme);
}
