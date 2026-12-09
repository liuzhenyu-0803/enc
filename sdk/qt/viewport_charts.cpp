// 联结覆盖规划与单元绘制缓存，在有局部读取错误时仍发布可用海图。
#include <enc/qt/viewport_charts.h>
#include "portrayal_profile.h"
#include "day_portrayal.h"
#include <enc/catalog.h>

#include <map>

namespace enc::qt {

ViewportCharts readViewportCharts(const Catalog& catalog, const ChartQuilt& quilt,
                                  const QuiltViewport& viewport, ChartCache& cache,
                                  const std::function<bool()>& cancelled)
{
    ViewportCharts result;
    std::vector<int> unavailable;
    std::map<int, ChartLoad> loaded;
    while (!cancelled || !cancelled()) {
        const auto planStart = profile::reading ? profile::Clock::now() : profile::Time{};
        auto plan = quilt.plan(viewport, unavailable, cancelled);
        if (profile::reading) profile::reading->planMs += profile::milliseconds(planStart);
        const auto previousFailures = unavailable.size();
        for (const auto& patch : plan.visible) {
            if (cancelled && cancelled())
                return {};
            if (loaded.count(patch.index))
                continue;
            const auto& cell = catalog.cells.at(patch.index);
            const auto loadStart = profile::reading ? profile::Clock::now() : profile::Time{};
            auto data = cache.load(cell, quilt.referenceLongitude(patch.index), cancelled);
            if (profile::reading) profile::reading->loadMs += profile::milliseconds(loadStart);
            if (cancelled && cancelled())
                return {};
            if (!data.portrayal) {
                unavailable.push_back(patch.index);
                result.errors.push_back(cell.id + " 海图未显示：" + data.error);
            }
            loaded.emplace(patch.index, std::move(data));
        }
        if (previousFailures != unavailable.size())
            continue;
        for (auto& patch : plan.visible) {
            const auto& data = loaded.at(patch.index);
            if (patch.mask.isEmpty() && !data.portrayal->hasBoundaryMarks())
                continue;
            result.hasDayFeatures |= data.items != 0;
            result.layers.push_back({std::move(patch), data.portrayal});
        }
        if (cancelled && cancelled()) return {};
        if (!plan.referenceCell.empty()) result.referenceScale=quilt.compilationScale(plan.selection.reference);
        quilt.accept(std::move(plan.selection));
        result.referenceCell = std::move(plan.referenceCell);
        result.prefetch = std::move(plan.prefetch);
        result.stats = cache.stats();
        result.viewport = viewport;
        return result;
    }
    return {};
}

} // namespace enc::qt
