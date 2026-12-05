// S-57 水深面相邻空间边及与其共边的等深线。
#pragma once

#include "enc/catalog.h"
#include <optional>

namespace enc {

// 请求水深在 (shallowLimit, deepLimit] 内时，该边分隔安全水域和不安全水域。
struct SeabedEdge {
    Ring points;
    double shallowLimit = 0, deepLimit = 0;
    int positionQuality = 0, objectIndex = -1;
    std::optional<double> contourDepth; // 已有 DEPCNT 的 VALDCO，可避免同一空间边被重复强调。
    int edgeId = 0; // 当前单元的空间边 RCID，和要素 RCID 分开。
};

} // namespace enc
