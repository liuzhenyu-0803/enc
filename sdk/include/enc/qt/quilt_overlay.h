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
    QuiltOverlay(std::shared_ptr<const Catalog> catalog,SencBuildSettings build);
    // 用显示设置及设备物理 DPI 规划可见图幅，包含真实源边在屏外而航标制度字样伸入的情形。
    ViewportCharts prepare(const OverlayFrame& frame, const std::function<bool()>& cancelled = {},
                           const DepthDisplaySettings& settings = {}, double physicalDpi = 96.);
    // charts 来自本实例；同一选图比例尺区间内，平移可继续使用各层的缓冲覆盖。
    void paint(QPainter& painter, const OverlayFrame& frame, const ViewportCharts& charts,
               const DepthDisplaySettings& settings = {}, ColorScheme scheme = ColorScheme::Day) const;
    // 将拼接图面或文字单独提交到宿主当前的颜色附件。
    void paint(QPainter& painter, const OverlayFrame& frame, const ViewportCharts& charts,
               const DepthDisplaySettings& settings, ColorScheme scheme, ChartPass pass) const;
    // 覆盖内查询该处所属单元，覆盖外只查询实际可见的航标制度字样。
    std::vector<FeatureHit> featuresAt(const QPointF& screen, const OverlayFrame& frame,
                                       const ViewportCharts& charts, double dpi,
                                       const DepthDisplaySettings& settings = {}) const;

private:
    std::shared_ptr<const Catalog> catalog_;
    ChartQuilt quilt_;
    ChartCache cache_;
};

} // namespace enc::qt
