// 从完整解码单元生成水深区、陆面、岸线和等深线的 OpenGL 三角形。
#pragma once

#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <enc/gl/overlay_renderer.h>
#include <enc/portrayal_style.h>

namespace enc::gl
{

// 北向上的 Web Mercator 相机。像素均为帧缓冲物理像素，世界宽为 1。
struct ChartBaseView {
    double centerX, centerY, worldPixels, width, height, scaleDenominator;
};

// 由宿主从当前 S-52 色表取得各具名颜色，通道均为 0 至 255。
using ChartPalette = std::array<std::array<std::uint8_t, 3>, static_cast<std::size_t>(ChartColor::Count)>;

// 按单元准备有效覆盖、地理路径与安全线候选；不需要窗口系统或 GL 上下文。
// 支持有深度的 DEPARE、面 LNDARE、实线/虚线/雷达岸线、等深线和海底拓扑安全边。
// 复杂定位质量岸线、未测水域图案、点符号和注记属于基础面线之外的图示。
class ChartBase final
{
public:
    ChartBase(const Cell& cell, const DayChart& chart);
    ~ChartBase();
    ChartBase(const ChartBase&) = delete;
    ChartBase& operator=(const ChartBase&) = delete;

    // 返回相对于视口中心的归一化顶点，按显示优先级排列；有效覆盖之外保留宿主画面。
    std::vector<Vertex> vertices(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                 const ChartPalette& palette) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace enc::gl
