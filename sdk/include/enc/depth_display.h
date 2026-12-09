// 日间深度显示参数，深度单位均为米。
#pragma once
#include <set>
#include <string_view>

namespace enc {

// 分别控制安全线选取、测深颜色和测深显示，不依赖 Qt。
struct DepthDisplaySettings {
    double safetyContour = 30.0; // 航海员请求的安全等深线，各单元分别选线。
    double safetyDepth = 30.0;   // 测深点小于或等于此值时使用浅水数字色。
    bool showSoundings = true;
    int displayCategory = 2; // 0 基本、1 标准、2 其他（含前两类）。
    bool symbolizedBoundaries = false;
    bool simplifiedPoints = true;
    std::set<int> textGroups{-1}; // -1 开启全部文字组，空集关闭文字。
    bool showQuality = false; // 由航海员单独开启测量质量叠加。
    bool showAtonText = true; // 点状航标名称与灯质说明可分别控制。
    bool showLightDescriptions = true;
    bool declutterText = false; // 按上游绘制次序隐藏与较早注记相交的文字。
    double displayPixelsPerMm = 0; // 屏幕每毫米的物理像素数，0 由绘图设备确定。
    bool showAnchorInfo = true;
    double displayWidthMm = 0; // 完整显示屏的物理宽度，未提供时按视口宽度估算灯弧大小。

    bool showMeta = false; // OpenCPN 的元对象开关，独立于 M_QUAL 的质量开关。

    // 与固定桌面版 ObjectRenderCheckRules 的元对象过滤相同。
    bool showsMetadata(std::string_view kind, int ruleCategory) const
    {
        if (kind.substr(0, 2) != "M_") return true;
        if (displayCategory == 2 && ruleCategory != 2) return true;
        return showMeta && (displayCategory != 2 || kind != "M_QUAL" || showQuality);
    }

    // OpenCPN 在 OTHER 类别下用锚泊信息开关统一控制七类要素的图形和文字。
    bool showsAnchorClass(std::string_view kind) const
    {
        return showAnchorInfo || displayCategory != 2 ||
               (kind != "ACHBRT" && kind != "ACHARE" && kind != "CBLSUB" && kind != "PIPARE" &&
                kind != "PIPSOL" && kind != "TUNNEL" && kind != "SBDARE");
    }

    // OpenCPN s57chart 将 LIGHTS、LIT*、BCN*、BOY* 点对象标为航标。
    bool showsPointText(std::string_view kind) const
    {
        if (kind == "LIGHTS") return showLightDescriptions;
        const auto prefix = kind.substr(0, 3);
        return (prefix != "BOY" && prefix != "BCN" && prefix != "LIT") || showAtonText;
    }

    // 航标符号始终可画；灯光另外区分名称组 21 和灯质说明组 23。
    const std::set<int>& navigationTextGroups(std::string_view kind) const
    {
        static const std::set<int> none, description{23};
        if (!showsPointText(kind)) return none;
        if (kind == "LIGHTS" && !showAtonText)
            return textGroups.count(-1) || textGroups.count(23) ? description : none;
        return textGroups;
    }
};

} // namespace enc
