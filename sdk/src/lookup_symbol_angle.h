// OpenCPN RenderSY 先取补充的整数字面角，再由物标 ORIENT 覆盖。普通表行可完全省略角度。
#pragma once
#include <enc/feature_info.h>
#include "portrayal_number.h"
#include <cstdlib>

namespace enc {
// 原生与 Qt 矢量符号都采用这个角度。栅格符号走上游不旋转的图集路径。
inline double lookupSymbolAngle(const FeatureInfo& feature,std::string_view parameter)
{
    if (const auto orient=portrayalNumber(feature.attribute("ORIENT"))) {
        float angle=static_cast<float>(*orient);
        if (feature.objectClass=="LIGHTS") {
            angle+=180;
            if (angle>360) angle-=360;
        }
        return angle;
    }
    // RenderSY 对可选参数用 atoi 仅读取十进制整数前缀，随后存入 float。
    return static_cast<float>(std::strtol(std::string(parameter).c_str(),nullptr,10));
}
}
