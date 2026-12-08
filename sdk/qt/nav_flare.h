// 固定版 Windows 离屏灯芒纹理及其物理像素范围，绘制与拾取共用。
#pragma once
#include "nav_symbols.h"
#include <QImage>

namespace enc::qt {
struct FlareTexture {
    QImage image;
    QPainterPath ink;
    bool active = false;
};
// HPGL 灯芒与其它灯光的可用色名，绘制纹理及矢量轮廓共用。
ChartColor lightInkColor(const QString& name);
// 以 HPGL 原坐标记录本图中最长的灯芒缓冲边，用当前物理密度换算视口查询余量。
double lightFlareHpglExtent(const NavSymbol&);
int lightFlarePixelExtent(double hpglExtent, double physicalPixelsPerMm);
FlareTexture lightFlareTexture(const NavSymbol&, double physicalPixelsPerMm, ColorScheme);
} // namespace enc::qt
