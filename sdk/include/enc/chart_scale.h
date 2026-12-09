// 宿主根据海图参考单元和当前屏幕比例尺决定是否显示过比例提示。
#pragma once
#include <cmath>

namespace enc {
// 固定版 OpenCPN ChartCanvas::EmbossOverzoomIndicator 的 ENC 判定，比例尺均为分母。
inline bool isChartOverzoom(double referenceScale, double displayScale)
{
    return referenceScale > 0 && displayScale > 0 && std::isfinite(referenceScale) &&
           std::isfinite(displayScale) && referenceScale / displayScale > 3.9;
}
}
