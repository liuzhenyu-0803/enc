// 将直通道的海图字形或位图提交到当前绘图设备。
#pragma once
#include <QImage>
#include <QRectF>
class QPainter;

namespace enc::qt {
// 文字沿用上游的二次幂透明边距，图集符号保留原始采样坐标。
enum class ImageInk { Symbol, Text, VectorSymbol };
// 同一绘图状态下、按原顺序连续提交的一组纹理。
struct StraightImage {
    QRectF target;
    QImage source;
    ImageInk ink;
    QRect sourceRect; // 图集子框保持原始 UV，线性过滤可以读取边缘相邻纹素。
    QSize textureExtent; // 文字符号可显式指定屏幕 DC 确定的实际纹理尺寸。
};
void drawStraightImages(QPainter& painter, const StraightImage* sprites, int count);
inline void drawStraightImage(QPainter& painter, const QRectF& target, const QImage& source, ImageInk ink,
                              const QRect& sourceRect = {}, const QSize& textureExtent = {})
{
    const StraightImage sprite{target,source,ink,sourceRect,textureExtent};
    drawStraightImages(painter,&sprite,1);
}
}
