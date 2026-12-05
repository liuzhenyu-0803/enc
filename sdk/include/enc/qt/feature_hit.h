// Qt 视口一次点选返回的、从当前已发布单元复制的要素信息。
#pragma once

#include <enc/feature_info.h>
#include <optional>

namespace enc::qt {

// 测深要素包含一组点，额外保留本次命中点的原始米制深度。
struct FeatureHit {
    FeatureInfo feature;
    std::optional<double> soundingDepth;
    std::string cellId;
};

} // namespace enc::qt
