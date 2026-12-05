// 航标的日间图形、标注及相同坐标下的点击轮廓。
#pragma once

#include <QColor>
#include <QPainterPath>
#include <QString>
#include <vector>

class QPainter;
namespace enc {
struct FeatureInfo;
}

namespace enc::qt {
// 各部件以标位为原点、96 DPI 逻辑像素为单位；笔迹也预编译成可填充轮廓。
struct NavSymbol {
    // 一个固定颜色的填充笔迹，可包含一个文字符号或一组字形。
    struct Part {
        QPainterPath shape;
        QColor color;
    };
    std::vector<Part> parts;
    QRectF bounds;
    int priority = 0;
    QString label;
};

// 从航标属性选取简化图形，多盏同位灯按序号错开文字。
NavSymbol compileNavSymbol(const FeatureInfo& feature, int colocatedLightIndex = 0);
// 在屏幕逻辑坐标中保持图形的物理大小，继承调用者的裁剪和变换。
void drawNavSymbol(QPainter& painter, const NavSymbol& symbol, QPointF screenAnchor, double dpi);
// 按同一组矢量轮廓及标位命中，容差单位为当前逻辑像素。
bool hitNavSymbol(const NavSymbol& symbol, QPointF screenOffset, double dpi, double tolerancePx = 3.0);
// 缓存预算同时计入矢量字形、符号、标注和容器分配。
std::size_t navSymbolBytes(const NavSymbol& symbol);
}
