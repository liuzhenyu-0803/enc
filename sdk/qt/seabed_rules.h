// DEPARE03 / SEABED01 的显示指令，适用于水深面及疏浚区。
#pragma once
#include <enc/depth_display.h>
#include <enc/feature_info.h>
#include <QString>
#include <optional>

namespace enc::qt {
// 展开受深度设置影响的条件指令，其他过程交回调用者。
std::optional<QString> seabedProcedure(const QString& name, const FeatureInfo& object,
                                       const DepthDisplaySettings& settings);
}
