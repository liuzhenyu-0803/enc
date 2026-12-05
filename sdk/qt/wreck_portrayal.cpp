// 根据 WRECKS05、DEPVAL02 和 UDWHAZ05 选择沉船符号；规则不依赖 Qt Demo。
#include "wreck_portrayal.h"
#include "depth_symbols.h"
#include <enc/day_chart.h>
#include <algorithm>

namespace enc::qt {
namespace {
// 判断源属性列表中是否存在所需的测量或质量代码。
bool has(const std::vector<int>& values, int code)
{
    return std::find(values.begin(), values.end(), code) != values.end();
}

// 没有实测深度时推定用于危险判断的阈值。推定值绝不能当作数字标到图上。
double defaultDangerDepth(const Wreck& wreck, std::optional<double> seabed)
{
    if (seabed && wreck.waterLevel == 3 && (wreck.exposition == 1 || wreck.exposition == 3))
        return *seabed;
    if (wreck.category == 1)
        return std::max(20.1, seabed.value_or(0.0) - 66.0);
    if (wreck.waterLevel == 3 || wreck.waterLevel == 5)
        return 0.0;
    return -15.0;
}

// 以沉船类别和水面状态选择无实测值且未显示孤立危险标记的点符号。
WreckGlyph unknownDepthGlyph(const WreckRules& rules)
{
    if (rules.waterLevel == 3 && rules.category == 1)
        return WreckGlyph::WRECKS04;
    if (rules.category == 4 || rules.category == 5 || rules.waterLevel == 1
        || rules.waterLevel == 2 || rules.waterLevel == 4 || rules.waterLevel == 5)
        return WreckGlyph::WRECKS01;
    return WreckGlyph::WRECKS05;
}
}

// DE(P/RG)ARE 的浅限控制安全水域判断；相邻水域和实际覆盖的海底分别汇总。
WreckRules prepareWreck(const Wreck& wreck)
{
    WreckRules rules;
    rules.area = !wreck.areas.empty();
    rules.depth = wreck.depth;
    rules.category = wreck.category;
    rules.waterLevel = wreck.waterLevel;
    rules.lowAccuracy = wreck.positionQuality >= 2 && wreck.positionQuality <= 9;
    rules.swept = has(wreck.technique, 6);
    rules.unreliable = rules.lowAccuracy || has(wreck.status, 18) || has(wreck.quality, 3)
        || has(wreck.quality, 4) || has(wreck.quality, 5) || has(wreck.quality, 8) || has(wreck.quality, 9);

    std::optional<double> seabed;
    bool unsurveyed = false;
    for (const auto& water : wreck.waters) {
        if (water.objectClass == "UNSARE") {
            unsurveyed |= water.underlying;
            continue;
        }
        if (!water.depthMin || (water.objectClass != "DEPARE" && water.objectClass != "DRGARE"))
            continue;
        if (!rules.deepestWaterMinimum || *water.depthMin > *rules.deepestWaterMinimum)
            rules.deepestWaterMinimum = water.depthMin;
        if (water.underlying && (!seabed || *water.depthMin < *seabed))
            seabed = water.depthMin;
    }
    rules.dangerDepth = rules.depth.value_or(defaultDangerDepth(wreck, unsurveyed ? std::nullopt : seabed));
    return rules;
}

// 安全等深线决定是否提升为危险物，安全水深独立控制普通危险圈和边界。
WreckStyle wreckStyle(const WreckRules& rules, const DepthDisplaySettings& settings)
{
    WreckStyle result;
    if (rules.category == 3) {
        // 分散残骸在简化点/普通边界查找表里有更具体的直接指令。
        result.glyph = rules.area ? WreckGlyph::None : WreckGlyph::FOULGND1;
        result.boundaryColor = ChartColor::CHBLK;
        result.boundaryStyle = Qt::DashLine;
        result.boundaryWidth = 1;
        result.useEdgeQuality = false;
        return result;
    }
    const bool exposed = rules.waterLevel == 1 || rules.waterLevel == 2;
    result.displayBase = rules.dangerDepth <= settings.safetyContour
        && rules.deepestWaterMinimum && *rules.deepestWaterMinimum >= settings.safetyContour;
    result.ignoreScaleMinimum = result.displayBase && !exposed;
    result.priority = result.displayBase ? 8 : 4;
    result.lowAccuracy = rules.lowAccuracy;
    if (result.ignoreScaleMinimum)
        result.glyph = WreckGlyph::ISODGR01;

    const bool shallow = rules.depth && *rules.depth <= settings.safetyDepth;
    result.showDepth = rules.depth.has_value() && !result.ignoreScaleMinimum;
    if (!rules.area) {
        if (!result.ignoreScaleMinimum)
            result.glyph = rules.depth ? (shallow ? WreckGlyph::DANGER01 : WreckGlyph::DANGER02)
                                      : unknownDepthGlyph(rules);
        return result;
    }

    if (!rules.depth)
        result.fill = exposed ? ChartColor::CHBRN :
            (rules.waterLevel == 4 ? ChartColor::DEPIT : ChartColor::DEPVS);
    if (result.ignoreScaleMinimum || rules.depth) {
        result.boundaryColor = ChartColor::CHBLK;
        result.boundaryStyle = result.ignoreScaleMinimum || shallow ? Qt::DotLine : Qt::DashLine;
    } else if (exposed) {
        result.boundaryStyle = Qt::SolidLine;
    } else if (rules.waterLevel == 4) {
        result.boundaryStyle = Qt::DashLine;
    }
    return result;
}

// 以同一地理锚点承载主符号与测深；测深属于沉船记录本身，随宿主符号绘制。
void drawWreckMark(QPainter& painter, const WreckRules& rules, const WreckStyle& style,
                   QPointF anchor, double dpi, double safetyDepth, ColorScheme scheme)
{
    drawNavSymbol(painter, wreckSymbol(style.glyph), anchor, dpi, scheme);
    if (style.showDepth && rules.depth)
        drawSounding(painter, anchor, *rules.depth, safetyDepth, rules.swept, rules.unreliable, dpi / 25.4, scheme);
    if (style.lowAccuracy)
        drawNavSymbol(painter, wreckSymbol(WreckGlyph::LOWACC01), anchor, dpi, scheme);
}
}
