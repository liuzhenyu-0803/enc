// 在归一化 Web Mercator 底图上按视口选图、接边、绘制和点选。
#pragma once

#include <enc/qt/chart_overlay.h>
#include <enc/qt/viewport_charts.h>

namespace enc::qt {

// 绑定一次只读目录发布。后台串行准备快照，界面线程可用先前的快照继续画图和点选。
class QuiltOverlay {
public:
    // 在后台构造以编译目录覆盖；此时还不解码单元内的海图要素。
    explicit QuiltOverlay(std::shared_ptr<const Catalog> catalog);
    // 仅加载并缓存对屏内有实际贡献的单元；若详细单元读取失败，重新分配它占用的覆盖。
    ViewportCharts prepare(const OverlayFrame& frame, const std::function<bool()>& cancelled = {});
    // charts 来自本实例；同一选图比例尺区间内，平移可继续使用各层的缓冲覆盖。
    void paint(QPainter& painter, const OverlayFrame& frame, const ViewportCharts& charts,
               const DepthDisplaySettings& settings = {}, ColorScheme scheme = ColorScheme::Day) const;
    // 只查询负责该像素的单元，所用掩膜、比例尺和世界副本与绘制一致。
    std::vector<FeatureHit> featuresAt(const QPointF& screen, const OverlayFrame& frame,
                                       const ViewportCharts& charts, double dpi,
                                       const DepthDisplaySettings& settings = {}) const;

private:
    std::shared_ptr<const Catalog> catalog_;
    ChartQuilt quilt_;
    ChartCache cache_;
};

} // namespace enc::qt
