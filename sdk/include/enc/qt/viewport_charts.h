// 一次视口选图、加载与接边的结果，供 Qt 宿主按请求版本发布。
#pragma once

#include "enc/qt/chart_cache.h"
#include "enc/qt/chart_quilt.h"

namespace enc::qt {

// 失败单元单独报告，成功单元按实际可绘制区域接边。
struct ViewportCharts {
    std::vector<QuiltLayer> layers;
    bool hasDayFeatures = false;
    std::vector<std::string> errors;
    std::vector<int> prefetch;
    ChartCacheStats stats{};
    // 掩膜所在的连续世界坐标范围，供相机跨世界平移后对齐同一批已发布图层。
    QuiltViewport viewport;
    std::string referenceCell;
    int referenceScale=0;
};

// 在同一后台线程复用缓存。失败区域允许重新分配给覆盖它的其他单元。
ViewportCharts readViewportCharts(const Catalog& catalog, const ChartQuilt& quilt,
                                  const QuiltViewport& viewport, ChartCache& cache,
                                  const std::function<bool()>& cancelled = {});

} // namespace enc::qt
