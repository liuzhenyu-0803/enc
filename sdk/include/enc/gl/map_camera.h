// 把平面 Mercator 地图宿主的相机换成绘制、后台选图和点击共用的物理像素视口。
#pragma once
#include <enc/gl/chart_base.h>

namespace enc::gl {
// anchorPixel 是已知经纬度所在的帧缓冲像素，自左上起算。可以传带 padding 的相机中心。
// pixelRatio 是每个地图逻辑像素对应的物理像素数；physicalDpi 用于实地显示比例尺。
// 仅用于无地形的 Mercator，bearing 和 pitch 单位为度。参数无效或相机不支持时返回空。
std::optional<ChartBaseView> northUpMercatorView(GeoPoint anchor,std::array<double,2> anchorPixel,
    int framebufferWidth,int framebufferHeight,double zoom,double pixelRatio,double physicalDpi,
    double bearing,double pitch);
}
