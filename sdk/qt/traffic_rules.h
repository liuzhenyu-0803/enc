// 航行限制和限制区条件指令。颜色、线形和完整符号仍由所选显示库解释。
#pragma once

#include <QString>
#include <optional>

namespace enc {
struct FeatureInfo;
struct DepthDisplaySettings;
}

namespace enc::qt {
// 已识别过程返回展开指令，空指令表示该要素没有附加限制。
std::optional<QString> trafficProcedure(const QString& name, const FeatureInfo& feature,
                                        const DepthDisplaySettings& settings, int& priority);
}
