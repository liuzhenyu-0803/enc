// 由 S-57 深度属性和航海员的设置选取水域填色、安全线样式和绘制优先级。
#pragma once

#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <enc/portrayal_style.h>

namespace enc {

// 水深区面的绘制输入；unsurveyed 记录两限同时缺失，仍按原表的 DEPARE01 选择填色。
struct DepthAreaRules {
    double lower, upper;
    bool unsurveyed;
};

// 从解码后的面读取 DRVAL1、DRVAL2，并为缺失或倒置的范围提供绘制边界。
DepthAreaRules prepareDepthArea(const DayFeature& feature);

// 水深区面在海底优先级绘制；同一个填色同时可用于绘图后端和显示库 AC 指令。
std::string depthAreaCommands(const FeatureInfo& feature,double safetyContour);
std::string depthAreaCommands(const FeatureInfo& feature,const DepthDisplaySettings& display);

struct DepthAreaStyle {
    static constexpr int priority = 1;
    ChartColor color;
    const char* fillInstruction;
};

// 将给定的上下限分到深水、中深、浅水、极浅或干出水域。
DepthAreaStyle depthAreaStyle(double lower, double upper, double safetyContour);
DepthAreaStyle depthAreaStyle(double lower, double upper, const DepthDisplaySettings& display);

// 源等深线或线状水深区的深度范围与定位质量；几何仍使用原 DayFeature::lines。
struct DepthContourRules {
    double lower, upper;
    bool areaLine, lowAccuracy;
    int positionQuality = 0; // 原始 QUAPOS 可让特定线没有任何绘制指令。
};

// 读取 VALDCO 或 DRVAL1/DRVAL2，保留未知深度。
DepthContourRules prepareDepthContour(const DayFeature& feature);

// 按图幅源对象次序收集 VALDCO，再按上游 BuildDepthContourArray 排序。
std::vector<double> chartContourLevels(const DayChart& chart);
// 选择达到安全等深线且未超过深水分界的最小候选值。
std::optional<double> selectSafetyContour(const std::vector<double>& sortedLevels, double requested, double deepContour = 30.0);

// 线宽沿用当前渲染基线的逻辑像素；绘制和查询按同一优先级排列。
struct DepthContourStyle {
    bool safety, lowAccuracy;
    bool visible = true;
    bool areaLine = false;
    ChartColor color() const { return safety ? ChartColor::DEPSC : ChartColor::DEPCN; }
    int width() const { return safety ? 2 : 1; }
    // DEPCNT 和线状 DEPARE 的表列 DPRI 分别为 5 和 3，进入基本类别仍在原桶绘制。
    int priority() const { return areaLine ? 3 : 5; }
    // DEPCNT02 给安全线写入固定 SCAMIN；普通线保留源值或 S57Obj 的缺省值。
    bool aboveScaleMinimum(double denominator, int sourceScamin) const {
        const int scamin = safety ? 100000001 : (sourceScamin > 0 ? sourceScamin : 100000002);
        return denominator > scamin;
    }
};

// 缺少精确安全线时，选中的下一级深线与跨越阈值的线状水深区均参与安全线显示。
DepthContourStyle depthContourStyle(const DepthContourRules& rules, double requested, std::optional<double> selected);

// 可用于查询共边两侧的深度跨度；OpenCPN 绘制只使用海图编码的深度线。
bool showSeabedSafetyEdge(double shallowLimit, double deepLimit, std::optional<double> sharedContour,
                          double requested, std::optional<double> selected);

} // namespace enc
