// OpenCPN RenderSY 先取补充的整数字面角，再由物标 ORIENT 覆盖。普通表行可完全省略角度。
#pragma once
#include <enc/feature_info.h>
#include "portrayal_number.h"

namespace enc {
// 原生与 Qt 矢量符号都采用这个角度。栅格符号走上游不旋转的图集路径。
inline double lookupSymbolAngle(const FeatureInfo& feature,std::string_view parameter)
{
    if (const auto angle=portrayalNumber(feature.attribute("ORIENT"))) return *angle;
    return std::trunc(portrayalNumber(parameter).value_or(0.));
}
}
