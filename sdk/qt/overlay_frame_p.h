// 单图与多图叠加层共用宿主相机检查和内部的 360 宽连续坐标。
#pragma once

#include <enc/qt/chart_overlay.h>

namespace enc::qt::detail {

// projection 和 view 始终使用同一世界副本，空 view 表示宿主帧不可用。
struct LocalFrame {
    QTransform projection;
    QRectF view;
};

// 将宿主逻辑像素和指定投影换算到已编译单元的坐标。
LocalFrame localFrame(const OverlayFrame& frame, OverlayProjection space);

} // namespace enc::qt::detail
