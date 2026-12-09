// 普通 Demo 的 UI 用例直接采集当前原生画布，海图地理点由同一帧投影定位。
#pragma once

#include <enc/gl/chart_base.h>
#include <enc/qt/map_view.h>
#include <QImage>
#include <QOpenGLWidget>
#include <algorithm>
#include <cmath>

namespace enc::reference {

// 物理画布左上原点处的屏幕像素，转换到 Qt 鼠标事件的逻辑像素。
inline QPoint demoPoint(const qt::MapView& map,GeoPoint point)
{
    constexpr double pi=3.14159265358979323846;
    const auto camera=map.nativeView();
    const double y=.5-std::asinh(std::tan(point.lat*pi/180.))/(2*pi);
    const double x=.5+point.lon/360.;
    const auto ratio=map.devicePixelRatioF();
    return {qRound((camera.width*.5+std::remainder(x-camera.centerX,1.)*camera.worldPixels)/ratio),
            qRound((camera.height*.5+(y-camera.centerY)*camera.worldPixels)/ratio)};
}

// 对有透明中心的点图示，检查锚点附近能点中该源记录的实际笔迹。
inline bool demoHitNear(const qt::MapView& map,QPoint anchor,const char* kind,int rcid,int radius=12)
{
    for (int dy=-radius;dy<=radius;++dy)
        for (int dx=-radius;dx<=radius;++dx) {
            const auto hits=map.featuresAt(anchor+QPoint(dx,dy));
            if (std::any_of(hits.begin(),hits.end(),[&](const auto& hit) {
                return hit.feature.objectClass==kind && hit.feature.recordId==rcid;
            })) return true;
        }
    return false;
}

inline QImage demoFrame(const qt::MapView& map)
{
    auto* canvas=map.findChild<QOpenGLWidget*>("nativeChartCanvas");
    if (!canvas || !canvas->isValid()) return {};
    auto frame=canvas->grabFramebuffer();
    frame.setDevicePixelRatio(canvas->devicePixelRatioF());
    return frame;
}

} // namespace enc::reference
