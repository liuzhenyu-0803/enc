// 汇总水下危险物属性；有标深的普通点状沉船按 OpenCPN WRECKS02 选择符号。
#include <enc/hazard_portrayal.h>
#include "obstruction_portrayal.h"
#include "rule_program.h"
#include "s52_source.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace enc {
namespace {
// 判断源属性列表中是否存在所需的测量或质量代码。
bool has(const std::vector<int>& values, int code)
{
    return std::find(values.begin(), values.end(), code) != values.end();
}

// 没有实测深度时推定用于危险判断的阈值。推定值绝不能当作数字标到图上。
double defaultDangerDepth(const UnderwaterHazard& hazard)
{
    if (hazard.kind != HazardKind::Wreck) {
        // OBSTRN04 在 EXPSOU=1 时保留 UNKNOWN，原始测深与完整相交水域仍保存在输入对象中。
        if (hazard.exposition == 1) return std::numeric_limits<double>::infinity();
        if (hazard.category == 6 || hazard.waterLevel == 3)
            return 0.01;
        return hazard.waterLevel == 5 ? 0.0 : -15.0;
    }
    // 固定版 _DEPVAL01 返回 UNKNOWN。WRECKS02 对已填类别先行取值，缺类别才读取水面状态。
    switch (hazard.category) {
    case 1: return 20.;
    case 2: return 0.;
    case 4: case 5: return -15.;
    case 0: break;
    default: return std::numeric_limits<double>::infinity();
    }
    switch (hazard.waterLevel) {
    case 3: return .01;
    case 5: return 0.;
    case 0: case 1: case 2: case 4: case 6: return -15.;
    default: return std::numeric_limits<double>::infinity();
    }
}

// 上游以分号或记录分隔符终止绘制指令。SY 的资源名称按八个字节索引。
template<typename Visitor>
void eachCommand(std::string_view commands,Visitor visit)
{
    while (!commands.empty()) {
        const auto end=commands.find_first_of(";\x1f");
        const auto cmd=commands.substr(0,end);
        if (!cmd.empty()) visit(cmd);
        if (end==commands.npos) break;
        commands.remove_prefix(end+1);
    }
}

// 把原指令翻译成既有 SDK 的绘制和点选数据。所有条件判断都在原版函数内执行。
HazardStyle decodeStyle(std::string_view program,const HazardRules& rules,bool base)
{
    HazardStyle style;
    style.displayBase=base;
    style.showBoundary=rules.geometry==HazardGeometry::Point;
    if (rules.kind!=HazardKind::Wreck) style.boundaryColor=ChartColor::CHBLK;
    eachCommand(program,[&](std::string_view cmd) {
        if (cmd.size()<4 || cmd.back()!=')') return;
        const auto arg=cmd.substr(3,cmd.size()-4);
        if (cmd.substr(0,3)=="SY(") {
            const auto name=arg.substr(0,8);
            if (name.substr(0,5)=="SOUND") { style.showDepth=true; return; }
            for (int i=1;i<=static_cast<int>(HazardGlyph::LOWACC03);++i) {
                const auto glyph=static_cast<HazardGlyph>(i);
                if (name!=hazardSymbolName(glyph)) continue;
                if (name.substr(0,6)=="QUAPOS" || name.substr(0,6)=="LOWACC") {
                    style.lowAccuracy=true;
                    style.qualityGlyph=glyph;
                } else if (glyph==HazardGlyph::WRECKS07) style.showSafeClearance=true;
                else style.glyph=glyph;
                break;
            }
        } else if (cmd.substr(0,3)=="LS(") {
            style.showBoundary=true;
            style.boundaryStyle=arg.substr(0,4)=="SOLD" ? StrokePattern::Solid :
                                arg.substr(0,4)=="DASH" ? StrokePattern::Dashes : StrokePattern::Dots;
            style.boundaryWidth=arg[5]-'0';
            const auto color=arg.substr(7);
            style.boundaryColor=color=="CHBLK" ? ChartColor::CHBLK : color=="CHGRD" ? ChartColor::CHGRD :
                                color=="CHMGD" ? ChartColor::CHMGD : ChartColor::CSTLN;
        } else if (cmd=="LC(NAVARE51)") {
            style.showBoundary=true;
            style.symbolizedBoundary=true;
        } else if (cmd=="LC(LOWACC41)" || cmd=="LC(LOWACC31)") {
            style.showBoundary=true;
            style.useEdgeQuality=true;
            style.boundaryColor=cmd=="LC(LOWACC31)" ? ChartColor::CHGRD : ChartColor::CHBLK;
        } else if (cmd.substr(0,3)=="AC(") {
            style.fill=arg=="DEPIT" ? ChartColor::DEPIT : arg=="CHBRN" ? ChartColor::CHBRN : ChartColor::DEPVS;
        } else if (cmd=="AP(FOULAR01)") style.foulPattern=true;
        else if (cmd.substr(0,7)=="TX('Wk'") style.showWreckLabel=true;
    });
    return style;
}
}

// 返回 S-52 以毫米表示的笔划和空白长度；实线没有虚线周期。
std::optional<std::array<double, 2>> HazardStyle::dashPatternMm() const
{
    switch (boundaryStyle) {
    case StrokePattern::Dashes: return std::array<double, 2>{3.6, 1.8};
    case StrokePattern::Dots: return std::array<double, 2>{0.6, 1.2};
    case StrokePattern::Solid: return std::nullopt;
    }
    return std::nullopt;
}

// LC 作用于整条空间边界，源指令已完成对定位质量的判断。
const char* HazardStyle::complexBoundary() const
{
    if (symbolizedBoundary) return "NAVARE51";
    if (useEdgeQuality) return boundaryColor==ChartColor::CHGRD ? "LOWACC31" : "LOWACC41";
    return nullptr;
}

// DE(P/RG)ARE 的浅限控制安全水域判断；相邻水域和实际覆盖的海底分别汇总。
HazardRules prepareHazard(const UnderwaterHazard& hazard)
{
    HazardRules rules;
    rules.kind = hazard.kind;
    // 面几何本身也可识别早期仅给出 areas 的 SDK 调用端。
    rules.geometry = hazard.areas.empty() ? hazard.geometry : HazardGeometry::Area;
    rules.depth = hazard.depth;
    rules.category = hazard.category;
    rules.waterLevel = hazard.waterLevel;
    rules.exposition = hazard.exposition;
    rules.positionQuality = hazard.positionQuality;
    rules.lowAccuracy = hazard.positionQuality >= 2 && hazard.positionQuality <= 9;
    rules.swept = has(hazard.technique, 6);
    rules.safeClearance = has(hazard.quality, 7);
    rules.unreliable = rules.lowAccuracy || has(hazard.status, 18) || has(hazard.quality, 3)
        || has(hazard.quality, 4) || has(hazard.quality, 5) || has(hazard.quality, 8) || has(hazard.quality, 9);

    const auto& associated = hazard.portrayalWaters ? *hazard.portrayalWaters : hazard.waters;
    for (const auto& water : associated) {
        if (water.objectClass != "DEPARE" && water.objectClass != "DRGARE") continue;
        const double minimum = water.depthMin.value_or(0.);
        if (!rules.deepestWaterMinimum || minimum > *rules.deepestWaterMinimum)
            rules.deepestWaterMinimum = minimum;
    }
    rules.dangerDepth = rules.depth ? *rules.depth : defaultDangerDepth(hazard);
    return rules;
}

// 安全等深线参与孤立危险和点状沉船判断，安全水深控制数字颜色。
HazardStyle hazardStyle(const HazardRules& rules, const DepthDisplaySettings& settings)
{
    const auto lookup=hazardLookup(rules,settings);
    if (lookup.program.find("CS(")==std::string_view::npos) {
        auto style=decodeStyle(lookup.program,rules,lookup.base);
        style.ignoreScaleMinimum=lookup.base;
        return style;
    }
    const auto conditional=s52::hazardCommands(rules,settings);
    // 常规 WRECKS02、OBSTRN04 只含一个 CS；直接消费一次源指令，避免每帧重组字符串。
    if (lookup.program.find(';')==std::string_view::npos)
        return decodeStyle(conditional.text,rules,conditional.displayBase);
    const auto program=s52::expandRuleSource(lookup.program,[&](std::string_view) {
        return std::string_view(conditional.text);
    });
    auto style=decodeStyle(program,rules,lookup.base || conditional.displayBase);
    style.ignoreScaleMinimum=lookup.base;
    return style;
}

// 按枚举顺序返回固定版条件过程产生的 SY 参数。
const char* hazardSymbolName(HazardGlyph glyph)
{
    static constexpr std::array names{
        "", "DANGER01", "DANGER02", "DANGER03", "WRECKS01", "WRECKS04", "WRECKS05", "ISODGR01",
        "FOULGND1", "FLTHAZ02", "ACHARE02", "OBSTRN01", "OBSTRN03", "OBSTRN11", "UWTROC03", "UWTROC04",
        "LOWACC01", "DANGER51", "DANGER52", "WRECKS07", "LNDARE01", "DANGER53", "ISODGR51",
        "QUAPOS01", "QUAPOS02", "QUAPOS03", "LOWACC03"
    };
    static_assert(names.size() == static_cast<std::size_t>(HazardGlyph::LOWACC03) + 1);
    const auto index = static_cast<std::size_t>(glyph);
    return index < names.size() ? names[index] : "";
}

// 保留 SNDFRM02 对舍入、整数/小数码位及测量修饰符的顺序。
std::vector<std::string> soundingSymbolNames(double depth, double safetyDepth, bool swept, bool unreliable, DepthUnit unit)
{
    std::vector<std::string> result;
    if (!std::isfinite(depth) || !std::isfinite(safetyDepth)) return result;

    eachCommand(s52::soundings(depth,safetyDepth,swept,unreliable,unit),[&](std::string_view cmd) {
        if (cmd.substr(0,3)=="SY(" && cmd.size()>=12) result.emplace_back(cmd.substr(3,8));
    });
    return result;
}

} // namespace enc
