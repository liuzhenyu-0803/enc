// 海图叠加层的世界坐标约定，供宿主相机和单元编译共用。
#pragma once

namespace enc::qt {

// Geographic 使用 (经度, -纬度)；WebMercator 使用西北角 (0,0)、东南角 (1,1) 的世界坐标。
enum class OverlayProjection { Geographic, WebMercator };

} // namespace enc::qt
