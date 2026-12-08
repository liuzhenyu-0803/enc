// 原生和 Qt 图幅缓存共用 S-57 更新链的预读空间估算。
#pragma once
#include <enc/catalog.h>

namespace enc {
// 预读时预留 GDAL 数据集、原始几何和编译路径同时存在的工作空间。
// 倍率用于冷单元的事前估算，入缓存前另核对编译结果的实际分配容量。
inline bool prefetchFits(const Cell& cell, std::size_t available)
{
    constexpr std::uintmax_t workingRatio = 8;
    constexpr std::size_t workingOverhead = 128U * 1024U;
    if (available <= workingOverhead || cell.sourceFingerprints.empty())
        return false;
    auto allowance = (available - workingOverhead) / workingRatio;
    std::filesystem::path path = cell.sourcePath;
    for (std::size_t i = 0; i < cell.sourceFingerprints.size(); ++i) {
        if (i != 0) {
            // 再发行基础图自带非零更新号，指纹中只包含其后实际应用的更新。
            const auto number = cell.update + 1 - static_cast<int>(cell.sourceFingerprints.size() - i);
            path.replace_extension(std::to_string(1000 + number).substr(1));
        }
        std::error_code error;
        const auto bytes = std::filesystem::file_size(path, error);
        if (error || bytes > allowance)
            return false;
        allowance -= bytes;
    }
    return true;
}
}
