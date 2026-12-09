// 水下危险物的绘制决策。调用方按返回的优先级、具名符号及边界样式绘制源几何。
#pragma once

#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <enc/portrayal_style.h>
#include <array>

namespace enc {

// 标识与显示库的具体符号一一对应，None 表示无需中心符号。
enum class HazardGlyph { None, DANGER01, DANGER02, DANGER03, WRECKS01, WRECKS04, WRECKS05, ISODGR01,
                         FOULGND1, FLTHAZ02, ACHARE02, OBSTRN01, OBSTRN03, OBSTRN11, UWTROC03, UWTROC04,
                         LOWACC01, DANGER51, DANGER52, WRECKS07, LNDARE01, DANGER53, ISODGR51,
                         QUAPOS01, QUAPOS02, QUAPOS03, LOWACC03 };

// 解码后即可确定的测深、符号属性与邻接水域阈值。推定深度只用来判断危险。
struct HazardRules {
    std::optional<double> depth, deepestWaterMinimum;
    double dangerDepth = 0;
    int category = 0, waterLevel = 0;
    HazardKind kind = HazardKind::Wreck;
    HazardGeometry geometry = HazardGeometry::Point;
    bool lowAccuracy = false, swept = false, unreliable = false;
    bool safeClearance = false; // QUASOU 列表含 7，所标数值保证净空，实际最浅水深未知。
    int positionQuality = 0, exposition = 0;
};

inline const char* hazardObjectClass(HazardKind kind) {
    return kind==HazardKind::Wreck ? "WRECKS" : kind==HazardKind::Rock ? "UWTROC" : "OBSTRN";
}

// 同一份动态选择同时控制绘制、比例尺过滤和点选排序。
struct HazardStyle {
    HazardGlyph glyph = HazardGlyph::None;
    int priority = 4, boundaryWidth = 2; // 危险物所有查找行均在 Point Symbol 桶；边宽为简单线单位。
    bool showDepth = false, lowAccuracy = false, displayBase = false;
    bool ignoreScaleMinimum = false, useEdgeQuality = false;
    bool foulPattern = false, symbolizedBoundary = false;
    std::optional<ChartColor> fill;
    ChartColor boundaryColor = ChartColor::CSTLN;
    StrokePattern boundaryStyle = StrokePattern::Dots;
    bool showWreckLabel = false, showSafeClearance = false; // WRECKS02 的 Wk（文字组 21）和 WRECKS07。
    HazardGlyph qualityGlyph = HazardGlyph::LOWACC01; // lowAccuracy 为真时所用的位置质量图示。
    bool showBoundary = true; // 线条件过程可返回空指令串，绘制和点选同时跳过其空间边。
    // 基本类别的直接表行豁免 SCAMIN，条件过程提升的危险物仍使用原记录限制。
    bool aboveScaleMinimum(double denominator, int sourceScamin) const {
        return !ignoreScaleMinimum && denominator > (sourceScamin > 0 ? sourceScamin : 100000002);
    }
    // 简单边线沿用显示库的 0.32 mm 宽度单位，虚线的节距独立于笔宽。
    double boundaryWidthMm() const { return boundaryWidth * 0.32; }
    std::optional<std::array<double, 2>> dashPatternMm() const;
    // LC 选中的完整边界资源；只有 LS 简单线才返回空指针。
    const char* complexBoundary() const;
};

// 提前归纳底质水域与空间质量，避免调参或移动视口时重复遍历源几何。
HazardRules prepareHazard(const UnderwaterHazard& hazard);
// 优先判断是否位于安全水域，再按已知深度、外露状态和空间类型选符号。
HazardStyle hazardStyle(const HazardRules& rules, const DepthDisplaySettings& settings);
// 点危险物的 SY 标识与 SNDFRM02 标深指令，供所有宿主共用。
const char* hazardSymbolName(HazardGlyph glyph);
std::vector<std::string> soundingSymbolNames(double depth, double safetyDepth, bool swept, bool unreliable, DepthUnit unit = DepthUnit::Metres);
} // namespace enc
