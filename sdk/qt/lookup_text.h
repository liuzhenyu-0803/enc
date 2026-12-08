// 通用 TX/TE 与条件程序使用同一套字形度量、屏幕布局和纹理。
#pragma once
#include <QColor>
#include <QImage>
#include <QRectF>

namespace enc::qt {
struct LookupTextSpec {
    int bodyPoints, weight, horizontal, vertical, xOffset, yOffset;
};
struct LookupTextImage {
    QRectF bounds; // 相对对象标位的逻辑像素。
    QImage image;
    QSize textureExtent; // RenderText 以屏幕 DC 实测宽高分配的二次幂纹理。
    QRectF collisionBounds; // 上游以屏幕 DC 的尺寸进行避让。
};

LookupTextImage lookupTextImage(const QString& text, LookupTextSpec spec, QColor color, double dpi,
                                double ratio, bool rasterize, const QRectF* relativeClip = nullptr);
}
