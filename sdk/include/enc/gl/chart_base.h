// 从完整解码单元生成水深区、陆面、岸线和等深线的 OpenGL 三角形。
#pragma once

#include <enc/day_chart.h>
#include <enc/depth_display.h>
#include <enc/gl/overlay_renderer.h>
#include <enc/portrayal_style.h>
#include <optional>

namespace enc::gl
{

// 北向上的 Web Mercator 相机。像素均为帧缓冲物理像素，世界宽为 1。
struct ChartBaseView {
    double centerX, centerY, worldPixels, width, height, scaleDenominator;
    double quiltDenominator=0; // 每投影米的像素比例。0 时从中心纬度换算。
    bool operator==(const ChartBaseView& v) const {
        return centerX==v.centerX && centerY==v.centerY && worldPixels==v.worldPixels &&
               width==v.width && height==v.height && scaleDenominator==v.scaleDenominator && quiltDenominator==v.quiltDenominator;
    }
};

// 由宿主从当前 S-52 色表取得各具名颜色，通道均为 0 至 255。
using ChartPalette = std::array<std::array<std::uint8_t, 3>, static_cast<std::size_t>(ChartColor::Count)>;

// 一条实际绘制命令的顶点区间与原始 DayChart 对象编号，end 不包含在区间内。
struct ChartDrawRange {
    std::size_t first, end;
    int objectIndex, priority;
    // 拼接模式先画各优先级的填充，再按优先级提交面边界、线和点。
    int primitive=2;
    bool fill=false;
    std::shared_ptr<const SymbolAtlas> texture;
    bool exterior=false; // 属于边界的完整笔迹可跨覆盖外缘。
    std::size_t strokeFirst=0,strokeEnd=0;
    float strokeWidth=0;
    bool screenCoverage=false; // 在片元着色器中按有效覆盖裁剪符号与文字。
    std::optional<double> soundingDepth; // 本段数字或附记所属测点的原始米制深度。
    bool acrossCells=false; // 标位唯一归属，整组图示可越过内部接缝，仍受拼图有效覆盖约束。
    // 各单元按同一次序提交填充、边界和线，再分优先级提交点符号。
    int stage() const { return fill ? 0 : primitive==1 ? 2+priority : 1; }
};

// 同一 SOUNDG 记录可有多个测点，命中值取自当前实际覆盖点击位置的图元。
struct ChartObjectHit {
    int objectIndex;
    std::optional<double> soundingDepth;
    int stage=0;
};

// 保存裁剪后的显示几何。点选沿本帧真正提交的三角形逆序检查，覆盖孔洞自然保留。
struct ChartBaseMesh {
    std::vector<Vertex> vertices;
    std::vector<ChartDrawRange> ranges;
    std::vector<Vertex> strokes; // 成对的真实 GL_LINES 端点，拾取和窄线设备复用对应三角形。
    // x、y 为相对相机中心、向东向南的归一化世界坐标。
    // 落在邻幅时只查询跨幅笔迹，落在整幅拼图以外时只查询允许伸出外缘的笔迹。
    std::vector<ChartObjectHit> objectHitsAt(double x, double y, int priority = -1, double worldPixels = 1.,
                                            bool covered = true, bool adjacent = false) const;
    std::vector<int> objectsAt(double x, double y, int priority = -1, double worldPixels = 1., bool covered = true) const;
};

// CPU 顶点查询裁到视口。原生渲染器可保留邻近端点，由 GPU 决定屏幕边缘的亚像素覆盖。
enum class AreaClip { Viewport, Gpu };

// 按单元准备有效覆盖、地理路径与安全线候选；不需要窗口系统或 GL 上下文。
// 支持有深度的 DEPARE、面 LNDARE、实线/虚线/雷达岸线、等深线和海底拓扑安全边。
// 复杂定位质量岸线、未测水域图案、点符号和注记属于基础面线之外的图示。
class ChartBase final
{
public:
    ChartBase(const Cell& cell, const DayChart& chart);
    std::size_t estimatedCpuBytes() const;
    ~ChartBase();
    ChartBase(const ChartBase&) = delete;
    ChartBase& operator=(const ChartBase&) = delete;

    // 返回相对于视口中心的归一化顶点，按显示优先级排列；有效覆盖之外保留宿主画面。
    std::vector<Vertex> vertices(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                 const ChartPalette& palette) const;
    // 准备宿主帧缓冲绘制与点选共用的快照。
    ChartBaseMesh mesh(const ChartBaseView& view, const DepthDisplaySettings& settings,
                       const ChartPalette& palette, bool includeLines=true) const;
    ChartBaseMesh mesh(const ChartBaseView& view, const DepthDisplaySettings& settings,
                       const ChartPalette& palette, bool includeLines, AreaClip areaClip) const;
    // 按本单元内的源编号取属性；无源记录的合成数据不参与要素查询。
    // 供显示表中 AC/AP 共用的裁剪及剖分。
    std::vector<Vertex> fillArea(const ChartBaseView&, const std::vector<Polygon>&, std::array<std::uint8_t,3> color) const;
    const FeatureInfo* feature(int objectIndex) const;
    const std::string& cellId() const;
    // 使用与实际绘制共享的单元等深线档位。
    std::optional<double> effectiveSafetyContour(double safety,double deep) const;
    // 墨卡托世界坐标下的有效覆盖，按世界副本处理孔洞与排除区。
    bool covers(double worldX, double worldY) const;
    // 将点符号的实际三角形裁到覆盖区，沿新切边插值纹理坐标。dx/dy 为物理像素。
    std::vector<Vertex> clipMarks(const ChartBaseView& view, const std::vector<Vertex>& marks) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace enc::gl
