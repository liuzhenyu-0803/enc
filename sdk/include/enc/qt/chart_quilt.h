// SDK 的海图接边规划：视口、有效覆盖与日间绘制共用连续经度及向南的 y 轴。
#pragma once

#include <enc/qt/overlay_projection.h>
#include <enc/quilt_selection.h>
#include <mutex>
#include <QPainterPath>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace enc { struct Catalog; }

namespace enc::qt {

class DayPortrayal;

// 地图控件的实际可见世界范围、水平显示比例尺分母和每经度的逻辑像素数。
struct QuiltViewport {
    QRectF bounds;
    double scale = 0;
    double pixelsPerDegree = 0;
    double boundaryMarkMargin = 0; // 航标制度字样可能从视口外可见源边伸入的逻辑像素距离。
    double quiltDenominator = 0;
};

// 同一参考图和裁剪分配可复用的比例尺区间。
struct QuiltScaleBand {
    double minScale = 0, maxScale = std::numeric_limits<double>::infinity();
    double minPixels = 0, maxPixels = std::numeric_limits<double>::infinity();
    // 进入另一档后必须等后台重新决定港图、沿岸图等的优先级。
    bool contains(const QuiltViewport& view) const
    {
        return view.scale > minScale && view.scale <= maxScale &&
               view.pixelsPerDegree >= minPixels && view.pixelsPerDegree < maxPixels;
    }
};

// 当前视口归属一个单元的部分，mask 已展开到视口所在经度，可包括多个世界副本。
struct QuiltPatch {
    int index;
    QPainterPath mask;
    // 仅已选可见图持有四周各 1/8 视口内的实际归属；不包含相邻单元或无资料孔洞。
    QPainterPath bufferedMask;
    QuiltScaleBand scales;
    // 手工提供的图层可以只指定屏内掩膜；规划器生成的图层支持连续平移。
    const QPainterPath& drawingMask() const { return bufferedMask.isEmpty() ? mask : bufferedMask; }
};

// visible 按选用优先级排列，prefetch 是只与附近缓冲带相交的单元下标。
struct QuiltPlan {
    std::vector<QuiltPatch> visible;
    std::vector<int> prefetch;
    std::string referenceCell;
    enc::quilt::State selection;
};

// 可发布的一层，画面和点选均以 patch 中同一片有效覆盖为准。
struct QuiltLayer {
    QuiltPatch patch;
    std::shared_ptr<const DayPortrayal> portrayal;
};

// 与一次目录发布相对应的只读覆盖数据，可在后台构造和选择，传给视口直接显示。
class ChartQuilt {
public:
    // 按给定投影合并每个单元的有效覆盖，扣除内环和所有显式无数据区。
    explicit ChartQuilt(const Catalog& catalog, OverlayProjection projection = OverlayProjection::Geographic);
    // 以视口和显示比例尺分配不重叠的覆盖；读取失败的单元可排除并由其他图幅补面。
    QuiltPlan plan(const QuiltViewport& viewport, const std::vector<int>& unavailable = {},
                   const std::function<bool()>& cancelled = {}) const;
    // 读取成功且未取消后更新参考图。失败重试沿用上次已发布状态。
    void accept(enc::quilt::State state) const;
    // 获取单元覆盖的参考经度，日间图使用此经度对齐原始要素。
    double referenceLongitude(int index) const;
    // 返回与覆盖索引对应的源单元名称，供点选结果标识出处。
    const std::string& cellId(int index) const { return entries_.at(index).id; }
    // 图面需要的 DSPM 编图比例尺分母和 DSID 航海用途。
    int compilationScale(int index) const { return entries_.at(index).scale; }
    int usage(int index) const { return entries_.at(index).usage; }
    // 覆盖概览与定位共用选图器缓存的投影路径和顺序。
    const std::vector<QPainterPath>& paths() const { return paths_; }
    const QPainterPath& footprint(int index) const {return footprints_.at(index);}
    const std::vector<int>& overviewOrder() const { return overviewOrder_; }
    const QRectF& bounds() const { return bounds_; }

private:
    // 保留排序所需的摘要；原目录释放后仍可规划。
    struct Entry {
        std::string id;
        int scale;
        int usage;
    };
    std::vector<Entry> entries_;
    OverlayProjection projection_;
    std::vector<QPainterPath> paths_;
    std::vector<enc::quilt::CenterCoverage> centers_;
    std::vector<QPainterPath> footprints_;
    std::vector<int> overviewOrder_;
    QRectF bounds_;
    mutable std::mutex selectionMutex_;
    mutable enc::quilt::State selection_;
};

} // namespace enc::qt
