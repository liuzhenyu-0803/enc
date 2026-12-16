// 沿预设航线按模拟时间采样。只用于演示，不判断航线能否通行。
#pragma once

#include "enc/catalog.h"

namespace enc::nav {

// 当前航段的模拟状态。方位从真北顺时针计，单位为度，抵达时保留末段的到达方位。
struct Sample {
    GeoPoint position;
    double totalMeters;
    double remainingMeters;
    double bearingDegrees;
    std::size_t nextIndex; // 从零计，经过途经点即指向下一点，抵达后仍指向终点。
    bool arrived;
};

// 各段按球面短弧匀速行进。传入零秒预览，超过总时长则停在终点。
// 需要至少两点，相邻点相距至少一米且不能互为对跖点。经度范围 ±180°，纬度 ±90°。
// 航速须为正，模拟秒数非负。无效或非有限的输入抛出 std::invalid_argument。
Sample simulate(const std::vector<GeoPoint>& route, double speedKnots, double elapsedSeconds);

} // namespace enc::nav
