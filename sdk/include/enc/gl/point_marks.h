// 将显示库的点指令和要素文字编译成当前视口内的实际图示。
#pragma once
#include <enc/gl/hazard_marks.h>
#include <enc/gl/sounding_font.h>

namespace enc::gl {
// 直通道字形由宿主字体服务提供，UTF-8 内容与显示库字体规格跨平台传递。
struct ChartTextRequest {
    std::string text, colorName;
    int bodyPoints=10, weight=5, horizontal=3, vertical=1, xOffset=0, yOffset=0, group=0;
};

// 每个图示携带同一源对象的图形与零个或多个文字请求，先图后字。
struct PointMark {
    HazardMark graphics;
    float localX=0,localY=0; // 相对于相机的归一化墨卡托世界坐标。
    int primitive=1; // 源几何类型决定同优先级叠放顺序（3 面、2 线、1 点）。
    std::vector<ChartTextRequest> labels;
    std::shared_ptr<const SymbolAtlas> graphicsAtlas; // 如灯芒具有单独纹理则随命令传给宿主。
    std::vector<Vertex> soundingVertices; // 数字位通过 SoundingFont::atlas 在图形通路批量绘制。
    std::optional<std::array<double,2>> soundingPosition; // 供布局使用的测点墨卡托坐标，原始经纬度见 graphics.anchor。
    std::optional<double> soundingDepth; // 保留换算显示单位及排版前的原始米数。
    std::optional<GeoPoint> lightPosition; // 用原始灯位确定接缝归属，不从屏幕浮点偏移反推。
};

// 点状航标、其余查表点和 SOUNDG 共用 SENC 锚点、比例尺、类别与可见范围。
class PointMarks {
public:
    explicit PointMarks(const DayChart& chart);
    // 点符号、绘制顺序和点选均按相同的源记录下标访问这张只读表。
    const std::vector<FeatureInfo>& sourceObjects() const { return objects_; }
    std::size_t estimatedCpuBytes() const;
    std::vector<PointMark> layout(const ChartBaseView& camera, const DepthDisplaySettings& display,
                                  double physicalDpi,const HazardSymbols& symbols,const SoundingFont* font=nullptr) const;
private:
    // 绘制坐标和原始经纬标位随同一条记录排序，每个 SOUNDG 测点独立保留。
    struct Entry {
        double x,y;
        GeoPoint anchor;
        int id,scamin,quality,primitive;
        bool floating=false,swept=false,unreliable=false;
        std::optional<double> depth;
        double halfWidth=0,halfHeight=0; // 原始面的归一化范围，用于面积中心位图裁决。
        int nameIndex=-1; // 有名称的危险物按自身的动态显示类别处理注记。
    };
    std::vector<HazardRules> namedHazards_;
    std::vector<Entry> entries_;
    int compilationScale_=0;
    std::vector<FeaturePeriod> periods_;
    std::vector<FeatureInfo> objects_;
    double textReach96_=0,arcReachMm_=0,arcBorderPixels_=0;
};
}
