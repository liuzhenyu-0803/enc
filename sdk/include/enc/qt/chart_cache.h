// 后台按单元及数据版本复用日间绘图路径和空间索引。
#pragma once

#include <enc/day_chart.h>
#include <enc/qt/overlay_projection.h>
#include <memory>

namespace enc::qt {

class DayPortrayal;

// 出图使用共享只读结果；取消时图与错误均为空，读取失败携带单元级错误。
struct ChartLoad {
    std::shared_ptr<const DayPortrayal> portrayal;
    std::string error;
    std::size_t items = 0;
};

// decodes 含预读与失败的解码尝试；bytes 为缓存占用，frameBytes 为仅由活动帧持有的额外估算占用。
struct ChartCacheStats {
    std::size_t decodes = 0, hits = 0, evictions = 0;
    std::size_t bytes = 0, entries = 0, prefetchDecodes = 0, budgetBytes = 0, frameBytes = 0;
};

// 每个实例由一个后台队列串行调用；已经交给视口的画面可跨线程继续绘制。
class ChartCache {
public:
    static constexpr std::size_t defaultBudgetBytes = 64U * 1024U * 1024U;
    // 一个缓存内的路径共用固定投影，显式传入字节预算可限制驻留。
    explicit ChartCache(std::size_t budgetBytes = defaultBudgetBytes,
                        OverlayProjection projection = OverlayProjection::Geographic);
    ChartCache(std::size_t budgetBytes,OverlayProjection projection,SencBuildSettings build);
    // 释放缓存持有的共享引用。
    ~ChartCache();
    // 加载可见单元。超出单元缓存预算时仍可用于本帧，释放帧后即回收。
    ChartLoad load(const Cell& cell, double referenceLongitude,
                   const std::function<bool()>& cancelled = {});
    // 由请求方在可见单元加载和发布后调用；只使用剩余预算，随下一视口请求取消。
    void prefetch(const Cell& cell, double referenceLongitude,
                  const std::function<bool()>& cancelled = {});
    // 目录刷新后释放已移除或已换版的单元，保留当前目录中相同版本。
    void retainCatalog(const Catalog& catalog);
    // 从所属后台队列获取统计快照，再随当前视口结果发布。
    ChartCacheStats stats() const;

private:
    struct Storage;
    std::unique_ptr<Storage> storage_;
    OverlayProjection projection_;
    const SencBuildSettings build_;
    // 共用同一解码流程；区分可见请求的淘汰策略与预读的剩余空间限制。
    ChartLoad fetch(const Cell& cell, double referenceLongitude,
                    const std::function<bool()>& cancelled, bool speculative);
};

} // namespace enc::qt
