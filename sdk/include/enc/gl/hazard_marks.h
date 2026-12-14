// 编译 S-57 点危险物、图集符号和标深。宿主负责覆盖掩膜及多个图层之间的排序。
#pragma once
#include <enc/color_scheme.h>
#include <enc/gl/chart_base.h>
#include <enc/gl/area_graphics.h>
#include <enc/hazard_portrayal.h>
#include <enc/raster_symbol.h>
#include <enc/lookup_rules.h>
#include <map>
#include <functional>

namespace enc::gl {

// 原始图集的像素矩形及相对左上角的锚点；锚点允许落在图块之外。
struct AtlasMark {
    RasterSymbolBox source{};
    int pivotX = 0, pivotY = 0;
};

// 随设备 DPI 和配色取得的 Wk 直通道 RGBA 字形。left、top 相对海图锚点，均用物理像素。
struct WreckLabelImage {
    SymbolAtlas image;
    double left = 0, top = 0;
    double collisionWidth = 0, collisionHeight = 0;  // 字体实测避让框，与 POT 纹理共享起点。
    // 可选。宿主先填写 image.width/height 和避让尺寸，确认文字实际可见后再生成同尺寸纹理。
    std::function<std::shared_ptr<const SymbolAtlas>()> texture;
};

// 每种配色加载一次。OpenCPN 的原始图集和符号坐标共用同一版本。
class HazardSymbols {
public:
    static HazardSymbols load(const std::filesystem::path& directory, ColorScheme scheme);
    const SymbolAtlas& atlas() const { return atlas_; }
    const AtlasMark* find(const std::string& name) const;
    // LIGHTS 的 BBObj 只对真正选用的位图扩张。表中也可为同名矢量保留备选图块。
    const AtlasMark* selectedRaster(const std::string& name) const {return vectors_.count(name) ? nullptr : find(name);}
    ColorScheme scheme() const { return scheme_; }
    const AreaGraphics& areas() const { return *areas_; }
    const LookupRules& rules() const { return *rules_; }
    const std::filesystem::path& directory() const { return directory_; }
    // 将实际选中的源图块或矢量墨迹追加到同一批次，像素坐标相对于经纬标位。
    void appendSymbol(std::vector<Vertex>& output,float x,float y,const std::string& name,
                      double physicalDpi,double rotationDegrees=0) const;
    // 面积 SY 在整个图块落入源物标地理范围时绘制，参数为物理屏幕锚点与归一化世界半宽、高。
    bool fitsArea(const std::string& name,double dpi,const ChartBaseView& view,double screenX,double screenY,
                  double halfWidth,double halfHeight) const;
    double reach96() const { return reach96_; }
private:
    HazardSymbols() = default;
    ColorScheme scheme_{};
    std::filesystem::path directory_;
    std::shared_ptr<const LookupRules> rules_;
    std::shared_ptr<const AreaGraphics> areas_;
    std::map<std::string,std::vector<Vertex>> vectors_; // 预三角化的毫米笔迹，保留每个源笔的颜色和透明度。
    SymbolAtlas atlas_;
    std::map<std::string,AtlasMark> symbols_;
    double reach96_ = 0;
    // HPGL 标深修饰符的线段，坐标和笔宽均为相对定位点的毫米。
    struct Stroke { double x1,y1,x2,y2,width; };
    std::map<std::string,std::vector<Stroke>> strokes_;
    friend class HazardMarks;
};

// 一条已排序的源记录。顶点位置相对于帧中心的归一化墨卡托坐标，dx/dy 为物理像素。
struct HazardMark {
    int objectIndex = -1, priority = 0;
    std::int64_t order = 0;
    double screenX = 0, screenY = 0;  // 左上原点、物理像素。
    std::vector<Vertex> vertices;     // 交给 OverlayRenderer，使用 HazardSymbols::atlas()。
    bool wantsWreckLabel = false;     // 海图文字开关通过，宿主还需执行注记避让。
    std::vector<Vertex> labelVertices; // 传入字形才生成，独立文字通路使用 WreckLabelImage::image。
    int primitive=1; // 中心符号随它的点、线或面所在的原始绘制通路排序。
    GeoPoint anchor{}; // 拼图归属使用原始经纬标位或线面注记中心，不含 SENC 浮点量化和屏幕偏移。

    // 按实际三角形、双线性纹素与显式绘出的注记命中；宿主可先筛覆盖区及裁剪。
    bool containsLabel(double screenPixelX, double screenPixelY, const WreckLabelImage& label) const;
    bool contains(double screenPixelX, double screenPixelY, const HazardSymbols& symbols,
                  const WreckLabelImage* drawnLabel = nullptr) const;
};

// 导入时预计算危险规则，按纬度索引；设置、物理密度和相机变化时只布局可见部分。
class HazardMarks {
public:
    explicit HazardMarks(const DayChart& chart);
    std::size_t estimatedCpuBytes() const;
    std::vector<HazardMark> layout(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                   double physicalDpi, const HazardSymbols& symbols,
                                   const WreckLabelImage* label = nullptr) const;
private:
    // x、y 沿用 SENC 显示坐标，anchor 独立保留用于拼图归属的经纬度。
    struct Point {
        double x,y,halfWidth,halfHeight;
        GeoPoint anchor;
        int object,scamin;
        std::int64_t order;
        HazardRules rules;
        FeaturePeriod period;
    };
    int compilationScale_=0;
    std::vector<Point> points_;
};
}
