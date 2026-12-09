// 可移植的具名颜色、面图案与 HPGL 复合线样式。资源独立于宿主窗口与 GL 上下文。
#pragma once
#include <enc/color_scheme.h>
#include <enc/gl/overlay_renderer.h>
#include <filesystem>
#include <optional>
#include <string_view>

namespace enc::gl {
// 所有 HPGL 坐标都是相对原始 pivot、向右向下为正的毫米。
struct HpglPoint { double x=0,y=0; };
enum class HpglKind { Stroke, Fill, Dot };
struct HpglInk {
    std::string color;
    int transparency=0,penWidth=1;
    HpglKind kind=HpglKind::Stroke;
    std::vector<std::vector<HpglPoint>> paths;
    std::optional<double> boundaryMarkX;
};
// periodMm 是上游 draw_lc_poly 的重复步长，即 XML 右边缘相对于定位点的距离。
struct LineGraphic { double periodMm=0; std::vector<HpglInk> ink; double reachMm=0; };
class AreaGraphics {
public:
    AreaGraphics(const std::filesystem::path& directory,ColorScheme scheme);
    ~AreaGraphics();
    std::optional<std::array<std::uint8_t,3>> color(std::string_view name) const;
    // ChartSymbols::GetColor 只读五字节色名，wx 哈希表对未知键值初始化 RGB 为零。
    std::array<std::uint8_t,3> instructionColor(std::string_view name) const;
    const LineGraphic* line(std::string_view name) const;
    // LC 编译按原始八字节查表，缺项返回点表 QUESMRK1 的 HPGL 线型。
    const LineGraphic* instructionLine(std::string_view name) const;
    // 图集须与构造时的色表对应。返回的双行交错纹理设置最近邻和重复采样。
    std::shared_ptr<const SymbolAtlas> tile(std::string_view name,double pixelsPerMm,const SymbolAtlas& atlas) const;
private:
    struct Data;
    std::unique_ptr<Data> data_;
};
}
