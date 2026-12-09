// Mapbox 使用 512 逻辑像素的零级世界，S-57 显示比例尺按视口中心纬度计算。
#include <enc/gl/map_camera.h>
#include <cmath>

namespace enc::gl {
std::optional<ChartBaseView> northUpMercatorView(GeoPoint anchor,std::array<double,2> anchorPixel,
    int width,int height,double zoom,double pixelRatio,double dpi,double bearing,double pitch) {
    constexpr double pi=3.14159265358979323846;
    constexpr double maxLatitude=85.0511287798066;
    if (width<=0 || height<=0 || !(pixelRatio>0 && dpi>0) || !std::isfinite(dpi) ||
        !std::isfinite(anchor.lon) || !(std::abs(anchor.lat)<=maxLatitude) ||
        !std::isfinite(anchorPixel[0]) || !std::isfinite(anchorPixel[1]) ||
        std::remainder(bearing,360.)!=0 || pitch!=0) return {};
    const double world=512.*std::exp2(zoom)*pixelRatio;
    if (!std::isfinite(world) || world<1) return {};
    const double cx=.5+anchor.lon/360.+(width*.5-anchorPixel[0])/world;
    const double cy=.5-std::asinh(std::tan(anchor.lat*pi/180.))/(2*pi)+(height*.5-anchorPixel[1])/world;
    const double scale=2*pi*6378137./std::cosh((.5-cy)*2*pi)/world*dpi/.0254;
    if (!std::isfinite(cx) || !std::isfinite(scale) || scale<=0) return {};
    return ChartBaseView{cx,cy,world,double(width),double(height),scale,scale*std::cosh((.5-cy)*2*pi)*.9996};
}
}
