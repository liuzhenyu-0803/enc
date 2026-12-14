// 宿主拥有上下文、颜色附件和相机。图形与文字可按固定版 OpenCPN 的两个阶段分别提交。
#pragma once
#include <enc/gl/point_marks.h>
#include <memory>
#include <set>

namespace enc::gl {
struct LightRulesCache;

// 被点中的源记录，以及同一组 SOUNDG 中落在该笔迹上的原始米制深度。
struct ChartFeatureHit {
    FeatureInfo feature;
    std::optional<double> soundingDepth;
    int stage=0; // 供拼图按实际提交顺序合并命中。
};

// 字体由平台宿主提供。返回的字形包含原始定位点、物理避让尺寸和直通道纹理。
using ChartTextRasterizer=std::function<std::shared_ptr<const WreckLabelImage>(const ChartTextRequest&,ColorScheme,double)>;

// 单元级原生绘制入口。将基础面线、点危险物和独立注记合成到当前宿主目标。
class ChartLayer {
public:
    ChartLayer(const Cell&, const DayChart&);
    // 拼图宿主按单元复用灯的首次可见状态与原指令缓存。
    ChartLayer(const Cell&, const DayChart&, std::shared_ptr<LightRulesCache>);
    ~ChartLayer();
    // 准备线程可读取此原子快照。计入编译几何和已提交帧的 CPU 副本，共用符号资源由宿主计费。
    std::size_t estimatedCpuBytes() const;
    std::optional<double> effectiveSafetyContour(double safety,double deep) const;
    bool initialize(const ResolveProc&, bool openGles, std::string& error);
    // 显示独立测深点时必须提供设备字形，缺少则返回明确错误。
    void setSoundingFontProvider(SoundingFontProvider provider);
    // 拼图已选各单元的有效覆盖并集，约束伸入邻图的笔迹。单幅叠加无需设置。
    void setQuiltCoverage(std::shared_ptr<const Cell> coverage);
    // 已选文字组产生注记时需要宿主提供字形；仅提交无字底图时可清空文字组。
    void setTextRasterizer(ChartTextRasterizer rasterizer);
    // view 和 DPI 均为物理像素。符号图集及可选文字资源不可变，可以跨相机帧共享。
    bool drawGraphics(const ChartBaseView& view, const std::array<int,4>& scissor,
                      const DepthDisplaySettings&, ColorScheme, double physicalDpi,
                      std::shared_ptr<const HazardSymbols>, std::shared_ptr<const WreckLabelImage>,
                      std::string& error);
    void drawText(const std::array<int,4>& scissor);
    // 查询相对于当前 viewport 左上角的物理像素，第一条是最后实际绘出的可见笔迹。
    std::vector<ChartFeatureHit> featureHitsAt(double x, double y) const;
    std::vector<FeatureInfo> featuresAt(double x, double y) const;
    void release();
    void contextLost();
private:
    friend class ChartQuiltLayer;
    // 拼图先准备各单元的缓冲，再按共同的阶段逐批提交，归属回调只在准备时使用。
    bool prepareGraphics(const ChartBaseView&,const std::array<int,4>&,const DepthDisplaySettings&,ColorScheme,double,
                         std::shared_ptr<const HazardSymbols>,std::shared_ptr<const WreckLabelImage>,std::string&,
                         const std::function<bool(GeoPoint)>& ownsMark,std::set<int>* stages,bool reuse);
    // 灯光保持从粗到细的首次求值顺序，文字另按选图优先级共享一份屏幕避让结果。
    static bool prepareText(const std::vector<ChartLayer*>& layers,std::string& error);
    void drawStage(int stage);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
