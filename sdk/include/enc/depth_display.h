// 日间深度显示参数，深度单位均为米。
#pragma once
#include <set>

namespace enc {

// 分别控制安全线选取、测深颜色和测深显示，不依赖 Qt。
struct DepthDisplaySettings {
    double safetyContour = 30.0; // 航海员请求的安全等深线，各单元分别选线。
    double safetyDepth = 30.0;   // 测深点小于或等于此值时使用浅水数字色。
    bool showSoundings = true;
    int displayCategory = 2; // 0 基本、1 标准、2 其他（含前两类）。
    bool symbolizedBoundaries = false;
    bool simplifiedPoints = true;
    std::set<int> textGroups{-1}; // -1 开启全部文字组，空集关闭文字。
    bool showQuality = false; // 由航海员单独开启测量质量叠加。
};

} // namespace enc
