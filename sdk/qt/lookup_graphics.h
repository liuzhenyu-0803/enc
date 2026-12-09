// 查找表内部资源表示。矢量坐标统一转换为毫米，位图保留图集中的原始矩形。
#pragma once
#include "lookup_engine.h"
#include <enc/lookup_rules.h>
#include <QHash>
#include <QImage>
#include <QStringList>
#include <QVector>
#include <QXmlStreamReader>
#include <array>
#include <optional>

namespace enc::qt::lookup {
// 编译后的墨迹轮廓，自带颜色令牌与透明度。
struct Ink {
    QPainterPath path;
    QString color;
    int transparency = 0;
    QPainterPath centerline; // LC 的 HPGL 笔宽由屏幕物理像素密度确定。
    int penWidth = 1;
    std::optional<double> boundaryMarkX; // 所属外缘字样的中心在原始线图元中的毫米坐标。
    std::optional<QPointF> patternDot; // 面纹理的无参数 PD 在离屏设备上绘一像素线段。
};

// 符号、线型或图案的物理边框均相对定位点，定义宽高还决定图案重复周期。
struct Graphic {
    QRectF bounds;
    QRectF inkBounds;
    double spacing = 0;
    bool staggered = false;
    QRect raster;
    QPoint rasterPivot; // 原图像素定位点，可以位于图框外。
    QVector<Ink> ink;
    QPoint vectorOrigin, vectorPivot; // 原始 HPGL 单位，供灯芒离屏旋转与纹理裁剪。
};

// 在目录指定的色表和图集中查色并绘制共用几何。
struct Palette {
    QHash<QString,QColor> colors;
    QImage atlas;
};

// 从 symbol、pattern 或 line-style 元素编译形状，返回其资源名。
QString readGraphic(QXmlStreamReader& xml, Graphic& graphic, Graphic* missingLine=nullptr);
// 根据物理尺寸、定位点和方向，将已编译墨迹写入屏幕坐标。
void paintGraphic(QPainter& painter, const Graphic& graphic, const Palette& palette,
                  QPointF anchor, double pixelsPerMm, double rotation = 0);
// 在每条连续边中重复具名线型，只绘制与屏幕裁剪相交的周期。
void paintComplexLine(QPainter& painter, const Graphic& graphic, const Palette& palette,
                      const QPainterPath& path, const QRectF& clip, double pixelsPerMm,
                      const QPainterPath* visibleSource = nullptr,double symbolScale=1);
// 将具名图案按间距和交错方式铺在面内，保留孔洞及稳定的地理相位。
void paintPattern(QPainter& painter, const Graphic& graphic, const Palette& palette,
                  const QPainterPath& path, const QRectF& clip, double pixelsPerMm);
}

namespace enc::qt {
// 一次载入，后台、UI 和点选只访问不可变资源。
struct LookupEngine::Data {
    std::unique_ptr<enc::LookupRules> rules;
    std::vector<LookupRule> qtRules;
    std::array<lookup::Palette,3> palettes;
    QHash<QString,lookup::Graphic> symbols, lines, patterns;
    lookup::Graphic missingLine; // 点表 QUESMRK1 在 LC 指令中的原始 HPGL 和定位。
    QString error;
};
}
