// 固定版 OpenCPN 的 LIGHTS06 点标位、灯质、全周圈及扇区，跨宿主使用物理像素。
#pragma once
#include <cstdint>
#include <enc/gl/chart_layer.h>
#include <enc/light_procedure.h>
#include <atomic>
#include <unordered_map>

namespace enc::gl {
// 源点的经纬度包围框保存为相对灯位的度数，可跨日期线并绕灯位缩放。
struct LightBounds {
    double west=-1./60.,south=-1./60.,east=1./60.,north=1./60.;
    bool valid=true;
};
// 屏幕包围范围以物理像素度量，独立于符号透明像素与灯芒纹理大小。
struct LightPixelBox { double left,top,right,bottom; };
// 按真实指令次序分别写回 SY/CA 和 TX，跨日期线时合并之前必须先还原经度。
struct LightDrawnBounds { std::optional<HazardExtent> graphic,text; };
using LightMeasurement=std::function<LightDrawnBounds(const LightRule&,GeoPoint,int,int)>;
std::optional<LightPixelBox> lightGraphicBounds(const LightGraphic&,const RasterSymbolBox*,double worldPixels,
                                                int scamin,double density,double displayMm);
ChartTextRequest lightTextRequest(const LightRule&);

// 同一单元的不同拼图裁剪变体共享首次求值结果，只在宿主渲染线程读写缓存。
struct LightRulesCache {
    explicit LightRulesCache(std::shared_ptr<LightSequence> host = std::make_shared<LightSequence>()) : sequence(std::move(host)) {}
    std::shared_ptr<LightSequence> sequence;
    std::optional<DepthDisplaySettings> display;
    std::vector<LightRule> rules;
    std::size_t ready = 0;
    double maxTextWidth96 = 0;
    double maxArcRadiusMm = 0, groupedScale = 0;
    double lastWorldPixels = 0;
    std::int64_t displayDate = 0;
    LightBounds initial;
    std::unordered_map<std::size_t,LightBounds> drawnBounds;
    double latitudeReach=1./60.;
    std::atomic<std::size_t> bytes{0};
};
// 每个对象只保留一次不可变属性，按纬度索引。帧输出与其他点共用优先级、文字避让和图集提交。
class LightMarks {
public:
    explicit LightMarks(const DayChart& chart, std::shared_ptr<LightRulesCache> cache = {});
    std::size_t cachedBytes() const { return cache_->bytes.load(std::memory_order_relaxed); }
    // 两种宿主以相同地理框和 SENC 次序求值，保留未展开的日界线副本。
    void prepareVisible(double centerLon,double widthDegrees,double south,double north,double worldPixels,
                        double scale,const DepthDisplaySettings&,const LookupRules&,const LightMeasurement&,bool renderGlSymbols=false) const;
    double glBearing(int rcid,const LightGraphic& symbol,bool submit) const {
        return cache_->sequence->glBearing(rcid,symbol,submit);
    }
    void bindGlContext(std::uint64_t id) {
        if (cache_->sequence->glContextId!=id) {
            clearGlBearings();
            cache_->sequence->glContextId=id;
        }
    }
    void clearGlBearings() { cache_->sequence->glLightBearings.clear(); }
    const LightRule* ruleForObject(int index) const;
    // 准备可见对象后给宿主预筛选提供本单元最外层灯弧半径。
    double maxArcRadiusMm() const { return cache_->maxArcRadiusMm; }
    std::size_t estimatedCpuBytes() const;
    std::vector<PointMark> layout(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                  double physicalDpi, const HazardSymbols& symbols,const ChartTextRasterizer& text={}) const;
private:
    struct Light {
        FeatureInfo info;
        int index, scamin;
        std::size_t slot;
        GeoPoint position;
        double x, y;
        FeaturePeriod period;
    };
    int compilationScale_=0;
    std::vector<Light> lights_;
    std::unordered_map<int,std::size_t> slotByObject_;
    double maxProjectionOffsetY_ = 0;
    std::shared_ptr<LightRulesCache> cache_;
};
}
