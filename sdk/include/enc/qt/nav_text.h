// Qt 宿主和地图共用的 S-57 灯质标注。
#pragma once

#include <QString>

namespace enc {
struct FeatureInfo;
}

namespace enc::qt {
// 将 LIGHTS 记录中实际给出的特征、组号、颜色、周期、灯高、射程和扇区组合为米制灯质。
QString lightDescription(const FeatureInfo& feature);
}
