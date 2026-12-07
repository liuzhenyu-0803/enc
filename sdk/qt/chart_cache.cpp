// 按源文件和实际输入版本管理已编译的日间单元，每次最多解码一个单元。
#include <enc/qt/chart_cache.h>
#include <enc/day_chart.h>
#include "day_portrayal.h"

#include <algorithm>
#include <list>
#include <unordered_map>

namespace enc::qt {
namespace fs = std::filesystem;
namespace {

// 预读时预留 GDAL 数据集、原始几何和编译路径同时存在的工作空间。
// 倍率用于冷单元的事前估算，入缓存前另核对编译结果的实际分配容量。
bool prefetchFits(const Cell& cell, std::size_t available)
{
    constexpr std::uintmax_t workingRatio = 8;
    constexpr std::size_t workingOverhead = 128U * 1024U;
    if (available <= workingOverhead || cell.sourceFingerprints.empty())
        return false;
    auto allowance = (available - workingOverhead) / workingRatio;
    fs::path path = cell.sourcePath;
    for (std::size_t i = 0; i < cell.sourceFingerprints.size(); ++i) {
        if (i != 0) {
            // 再发行基础图自带非零更新号，指纹中只包含其后实际应用的更新。
            const auto number = cell.update + 1 - static_cast<int>(cell.sourceFingerprints.size() - i);
            path.replace_extension(std::to_string(1000 + number).substr(1));
        }
        std::error_code error;
        const auto bytes = fs::file_size(path, error);
        if (error || bytes > allowance)
            return false;
        allowance -= bytes;
    }
    return true;
}

} // namespace

// LRU 队首最近使用；路径查找表避免平移时逐个检查所有缓存单元。
struct ChartCache::Storage {
    // 仅保留身份与版本，不复制目录内的覆盖几何。
    struct Version {
        fs::path path;
        std::string id;
        int edition, update;
        decltype(Cell::sourceFingerprints) fingerprints;

        // 基础图和任一实际输入更新变化，都需要重新编译绘图数据。
        bool matches(const Cell& cell) const
        {
            return path == cell.sourcePath && id == cell.id && edition == cell.edition && update == cell.update &&
                   fingerprints == cell.sourceFingerprints;
        }
    };
    // 已纳入预算的路径和索引，缓存持有共享所有权。
    struct Entry {
        Version version;
        std::shared_ptr<const DayPortrayal> portrayal;
        std::size_t bytes;
    };
    // 仍在已发布或正在构建的帧中的图，只留弱引用，最后一帧释放时立即回收。
    struct FrameEntry {
        Version version;
        std::weak_ptr<const DayPortrayal> portrayal;
        std::size_t bytes;
    };
    std::list<Entry> recent;
    std::unordered_map<fs::path, std::list<Entry>::iterator> byPath;
    std::vector<FrameEntry> frames;
    ChartCacheStats stats;

    // 在串行工作队列里清理已交还的帧，并统计不同于 LRU 的额外内存占用。
    std::size_t frameBytes()
    {
        frames.erase(std::remove_if(frames.begin(), frames.end(), [](const auto& entry) {
            return entry.portrayal.expired();
        }), frames.end());
        std::size_t bytes = 0;
        for (const auto& entry : frames)
            bytes += entry.bytes;
        return bytes;
    }

    // 同步释放索引和 LRU 条目，外部帧持有的只读图仍可用。
    void erase(std::list<Entry>::iterator entry)
    {
        stats.bytes -= entry->bytes;
        byPath.erase(entry->version.path);
        if (entry->portrayal.use_count() > 1)
            frames.push_back({std::move(entry->version), entry->portrayal, entry->bytes});
        recent.erase(entry);
    }

    // 可见单元先从较久未用且已离开视口的单元中腾空间；预读只使用现有余量。
    void admit(Version version, const std::shared_ptr<const DayPortrayal>& portrayal, std::size_t cost,
               std::size_t otherFrameBytes, bool speculative)
    {
        const auto capacity = stats.budgetBytes - std::min(stats.budgetBytes, otherFrameBytes);
        auto fits = [&] { return stats.bytes <= capacity && cost <= capacity - stats.bytes; };
        for (auto it = recent.end(); !speculative && !fits() && it != recent.begin();) {
            --it;
            if (it->portrayal.use_count() == 1) {
                auto victim = it++;
                erase(victim);
                ++stats.evictions;
            }
        }
        if (fits()) {
            // 未被使用过的预读单元排在队尾，首次可见时提升到队首。
            auto entry = recent.insert(speculative ? recent.end() : recent.begin(),
                                       {std::move(version), portrayal, cost});
            byPath.emplace(entry->version.path, entry);
            stats.bytes += cost;
        } else if (!speculative) {
            frames.push_back({std::move(version), portrayal, cost});
        }
    }
};

ChartCache::ChartCache(std::size_t budgetBytes, OverlayProjection projection)
    : storage_(std::make_unique<Storage>()), projection_(projection)
{
    storage_->stats.budgetBytes = budgetBytes;
}

ChartCache::~ChartCache() = default;

ChartCacheStats ChartCache::stats() const
{
    auto totals = storage_->stats;
    totals.entries = storage_->recent.size();
    totals.frameBytes = storage_->frameBytes();
    return totals;
}

void ChartCache::retainCatalog(const Catalog& catalog)
{
    std::unordered_map<fs::path, const Cell*> current;
    for (const auto& cell : catalog.cells)
        current.emplace(cell.sourcePath, &cell);
    for (auto it = storage_->recent.begin(); it != storage_->recent.end();) {
        auto entry = it++;
        const auto found = current.find(entry->version.path);
        if (found == current.end() || !entry->version.matches(*found->second))
            storage_->erase(entry);
    }
}

ChartLoad ChartCache::load(const Cell& cell, double referenceLongitude,
                           const std::function<bool()>& cancelled)
{
    return fetch(cell, referenceLongitude, cancelled, false);
}

void ChartCache::prefetch(const Cell& cell, double referenceLongitude,
                          const std::function<bool()>& cancelled)
{
    fetch(cell, referenceLongitude, cancelled, true);
}

ChartLoad ChartCache::fetch(const Cell& cell, double referenceLongitude,
                            const std::function<bool()>& cancelled, bool speculative)
{
    if (cancelled && cancelled())
        return {};
    if (!lookupEngine().ready())
        return {{}, lookupEngine().error().toStdString(), 0};
    auto& data = *storage_;
    auto& stats = data.stats;
    const auto found = data.byPath.find(cell.sourcePath);
    if (found != data.byPath.end()) {
        const auto entry = found->second;
        if (entry->version.matches(cell)) {
            if (!speculative) {
                data.recent.splice(data.recent.begin(), data.recent, entry);
                ++stats.hits;
            }
            return {entry->portrayal, {}, entry->portrayal->itemCount()};
        }
        data.erase(entry);
    }

    const auto frameBytes = data.frameBytes();
    for (auto frame = data.frames.begin(); frame != data.frames.end(); ++frame) {
        if (frame->version.matches(cell)) {
            if (auto portrayal = frame->portrayal.lock()) {
                if (!speculative) {
                    ++stats.hits;
                    auto version = std::move(frame->version);
                    const auto bytes = frame->bytes;
                    data.frames.erase(frame);
                    data.admit(std::move(version), portrayal, bytes, frameBytes - bytes, false);
                }
                return {portrayal, {}, portrayal->itemCount()};
            }
        }
    }
    const auto cacheFree = stats.budgetBytes - stats.bytes;
    const auto available = cacheFree - std::min(frameBytes, cacheFree);
    if (speculative && !prefetchFits(cell, available))
        return {};
    ++stats.decodes;
    if (speculative)
        ++stats.prefetchDecodes;
    std::shared_ptr<const DayPortrayal> portrayal;
    {
        auto decoded = readDayChart(cell, cancelled);
        if (cancelled && cancelled())
            return {};
        if (!decoded.error.empty())
            return {{}, std::move(decoded.error), 0};
        portrayal = std::make_shared<DayPortrayal>(decoded, referenceLongitude, projection_);
    } // 原始解码几何在发布或编译下一个单元前释放。
    if (cancelled && cancelled())
        return {};
    const std::size_t cost = portrayal->estimatedBytes() + sizeof(Storage::Entry) +
                             2 * cell.sourcePath.native().size() * sizeof(fs::path::value_type) +
                             cell.id.size() + cell.sourceFingerprints.size() * sizeof(cell.sourceFingerprints[0]);
    Storage::Version version{cell.sourcePath, cell.id, cell.edition, cell.update, cell.sourceFingerprints};
    data.admit(std::move(version), portrayal, cost, data.frameBytes(), speculative);
    return {portrayal, {}, portrayal->itemCount()};
}

} // namespace enc::qt
