// 多单元原生图层。后台按目录覆盖准备可见帧，宿主渲染线程提交并按同一帧点选。
#pragma once
#include <enc/gl/chart_layer.h>
#include <enc/chart_scale.h>
#include <enc/gl/sounding_font.h>

namespace enc::gl {
struct ChartQuiltOwnership;
// 第一项为最先命中的实际笔迹。源单元名和 S-57 记录共同标识对象。
struct QuiltFeature { std::string cellId; FeatureInfo feature; std::optional<double> soundingDepth; };

// 只读帧可以从串行准备队列移交给同一个图层的渲染线程。
class ChartQuiltFrame {
public:
    // 宿主只在当前地图相机仍匹配时提交准备好的帧；过期帧不能覆盖新位置的底图。
    bool matchesView(const ChartBaseView& v) const {return view_==v;}
    const std::vector<std::string>& visibleCells() const { return visible_; }
    // 本项目拼图选中的参考单元。宿主可用此值绘制提示，GL 海图层始终保持透明叠加。
    const std::string& referenceCell() const { return referenceCell_; }
    // 查询此帧覆盖掩膜的源单元。经纬度位于无覆盖区时返回空字符串。
    std::string cellAt(GeoPoint point) const;
    // 可见单元所用安全等深线，次序与 visibleCells 相同。
    std::vector<std::optional<double>> effectiveSafetyContours(double safety,double deep) const;
    int referenceScale() const { return referenceScale_; }
    bool overzoom() const { return isChartOverzoom(referenceScale_, view_.scaleDenominator); }
    const std::vector<std::string>& errors() const { return errors_; }
private:
    friend class ChartQuiltLayer;
    // 标位可在视口外而图示仍在屏内，所以绘制时的归属查询不裁视口。
    std::size_t ownerAt(GeoPoint point,bool checkViewport) const;
    ChartBaseView view_{};
    int referenceScale_ = 0;
    std::shared_ptr<const char> owner_;
    std::string referenceCell_;
    std::vector<std::string> visible_,errors_;
    std::vector<std::shared_ptr<const ChartQuiltOwnership>> owned_;
    std::vector<std::shared_ptr<ChartLayer>> layers_;
    std::shared_ptr<const Cell> quiltCoverage_;
    std::vector<std::size_t> prefetch_;
};

// 同一预算涵盖已解码单元及编译图层的 CPU 几何、索引和当前网格。宿主图集、驱动资源和已从
// 缓存淘汰但仍被调用方持有的活动帧由其所有者管理。entries 与 compiledEntries 分别列两种条目。
struct QuiltCacheStats {
    std::size_t decodes=0,hits=0,evictions=0,prefetchDecodes=0,preparedLayers=0;
    std::size_t bytes=0,entries=0,budgetBytes=0,compiledEntries=0;
};

class ChartQuiltLayer {
public:
    explicit ChartQuiltLayer(Catalog catalog,std::size_t cacheBytes=64u*1024u*1024u);
    // 建库设置在本图层整个生命期内固定，准备和后台预读使用同一份解码缓存。
    ChartQuiltLayer(Catalog catalog,std::size_t cacheBytes,SencBuildSettings build);
    ~ChartQuiltLayer();
    // 在一个串行工作队列操作。取消返回空指针；加载失败的细图由有效的低优先图补面。
    std::shared_ptr<const ChartQuiltFrame> prepare(const ChartBaseView&,const std::function<bool()>& cancelled={});
    // 宿主可在视口稳定后调用，只在剩余预算内预读四周各八分之一视口范围的至多两幅。
    void prefetch(const ChartQuiltFrame&,const std::function<bool()>& cancelled={});
    QuiltCacheStats cacheStats() const;
    // 以下方法在同一渲染线程调用。底图、当前帧缓冲及上下文均属于宿主。
    void setTextRasterizer(ChartTextRasterizer);
    void setSoundingFontProvider(SoundingFontProvider);
    void initialize(ResolveProc resolve,bool openGles);
    // 新相机的帧未就绪时可传空，保留宿主底图并立即撤下旧帧的拾取。
    bool drawGraphics(std::shared_ptr<const ChartQuiltFrame>,const std::array<int,4>& scissor,
                      const DepthDisplaySettings&,ColorScheme,double physicalDpi,
                      std::shared_ptr<const HazardSymbols>,std::shared_ptr<const WreckLabelImage>,std::string& error);
    void drawText(const std::array<int,4>& scissor);
    std::vector<QuiltFeature> featuresAt(double x,double y) const;
    void release();
    void contextLost();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
