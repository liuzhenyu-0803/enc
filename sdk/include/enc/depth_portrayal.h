// 由 S-57 深度属性和航海员的设置选取水域填色、安全线样式和绘制优先级。
#pragma once

#include <enc/day_chart.h>
#include <enc/portrayal_style.h>

namespace enc {

// 水深区面的绘制输入；上下限同时缺失时采用未测水域图案。
struct DepthAreaRules {
    double lower, upper;
    bool unsurveyed;
};

// 从解码后的面读取 DRVAL1、DRVAL2，并为缺失或倒置的范围提供绘制边界。
DepthAreaRules prepareDepthArea(const DayFeature& feature);

// 水深区面在海底优先级绘制；同一个填色同时可用于绘图后端和显示库 AC 指令。
struct DepthAreaStyle {
    static constexpr int priority = 1;
    ChartColor color;
    const char* fillInstruction;
};

// 将给定的上下限分到深水、中深、浅水、极浅或干出水域。
DepthAreaStyle depthAreaStyle(double lower, double upper, double safetyContour);

// 源等深线或线状水深区的深度范围与定位质量；几何仍使用原 DayFeature::lines。
struct DepthContourRules {
    double lower, upper;
    bool areaLine, lowAccuracy;
};

// 读取 VALDCO 或 DRVAL1/DRVAL2，保留未知深度。
DepthContourRules prepareDepthContour(const DayFeature& feature);

// 对每个海图单元已排序的、具有可见几何的等深值选取等于请求或紧邻深侧的值。
std::optional<double> selectSafetyContour(const std::vector<double>& sortedLevels, double requested);

// 线宽沿用当前渲染基线的逻辑像素；绘制和查询按同一优先级排列。
struct DepthContourStyle {
    bool safety, lowAccuracy;
    ChartColor color() const { return safety ? ChartColor::DEPSC : ChartColor::DEPCN; }
    int width() const { return safety ? 2 : 1; }
    int priority() const { return safety ? 8 : 6; }
};

// 缺少精确安全线时，选中的下一级深线与跨越阈值的线状水深区均参与安全线显示。
DepthContourStyle depthContourStyle(const DepthContourRules& rules, double requested, std::optional<double> selected);

// 沿海底水域相邻边补画安全线；与已高亮的共享 DEPCNT 重合时只画一次。
bool showSeabedSafetyEdge(double shallowLimit, double deepLimit, std::optional<double> sharedContour,
                          double requested, std::optional<double> selected);

} // namespace enc
