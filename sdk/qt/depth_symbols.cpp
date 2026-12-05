// 按 SNDFRM02 的米制码位独立绘制数字。所有点共用字形，不依赖系统字体。
#include "depth_symbols.h"
#include "chart_palette.h"

#include <QPainter>
#include <QPainterPath>
#include <array>
#include <cmath>

namespace enc::qt {
namespace {

// 字身 6 × 10，码距 7，各码位以测点为共同锚点。曲线以字身左上角为原点。
const std::array<QPainterPath, 10>& digits()
{
    static const auto paths = [] {
        std::array<QPainterPath, 10> glyph;
        glyph[0].addRoundedRect(QRectF(0.7, 0.6, 4.6, 8.6), 2.2, 2.2);

        glyph[1].moveTo(1.1, 2.3);
        glyph[1].lineTo(3.4, 0.6);
        glyph[1].lineTo(3.4, 9.2);

        glyph[2].moveTo(0.7, 2.5);
        glyph[2].cubicTo(1.4, -0.7, 5.7, -0.1, 5.2, 3.0);
        glyph[2].quadTo(4.8, 4.9, 0.7, 9.2);
        glyph[2].lineTo(5.4, 9.2);

        glyph[3].moveTo(0.7, 1.7);
        glyph[3].cubicTo(4.9, -1.8, 7.2, 3.6, 2.6, 4.5);
        glyph[3].cubicTo(7.2, 4.1, 5.5, 12.2, 0.6, 8.0);

        glyph[4].moveTo(4.2, 9.4);
        glyph[4].lineTo(4.2, 0.6);
        glyph[4].lineTo(0.5, 6.2);
        glyph[4].lineTo(5.5, 6.2);

        glyph[5].moveTo(5.2, 0.7);
        glyph[5].lineTo(1.1, 0.7);
        glyph[5].lineTo(0.9, 4.7);
        glyph[5].cubicTo(7.2, 1.4, 6.3, 12.4, 0.6, 8.2);

        glyph[6].moveTo(4.9, 1.0);
        glyph[6].cubicTo(1.0, -0.5, 0.2, 4.6, 0.8, 7.1);
        glyph[6].cubicTo(1.4, 11.1, 6.1, 9.6, 5.2, 6.0);
        glyph[6].quadTo(4.4, 2.8, 0.8, 5.7);

        glyph[7].moveTo(0.6, 0.7);
        glyph[7].lineTo(5.4, 0.7);
        glyph[7].lineTo(1.8, 9.3);

        glyph[8].addEllipse(QRectF(0.9, 0.6, 4.2, 4.0));
        glyph[8].addEllipse(QRectF(0.6, 4.6, 4.8, 4.7));

        glyph[9].moveTo(1.0, 9.0);
        glyph[9].cubicTo(5.1, 10.6, 5.7, 5.3, 5.2, 2.8);
        glyph[9].cubicTo(4.5, -1.3, -0.3, 0.3, 0.8, 4.1);
        glyph[9].quadTo(1.9, 7.1, 5.1, 4.3);
        return glyph;
    }();
    return paths;
}

} // namespace

void drawSounding(QPainter& painter, QPointF anchor, double depth, double safetyDepth,
                  bool swept, bool unreliable, double pixelsPerMm, ColorScheme scheme)
{
    // 米制数字采用五个整数码位；无有效码位的源值不应变成另一个水深。
    const double magnitude = std::abs(depth);
    if (!(magnitude < 100000.0))
        return;
    const int decimetres = int(std::floor(magnitude * 10.0 + 1e-8));
    const int whole = decimetres / 10;
    const int fraction = whole < 31 ? decimetres % 10 : 0;
    const auto ink = chartColor(scheme, depth <= safetyDepth ? ChartColor::SNDG2 : ChartColor::SNDG1);
    painter.save();
    painter.translate(anchor);
    // 以 96 DPI 处的符号码位为基准，缩放视图不改变符号的物理尺寸。
    const double unit = pixelsPerMm * 25.4 / 96.0;
    painter.scale(unit, unit);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (unreliable)
        painter.drawEllipse(QPointF(0, 0), 14.0, 14.0);
    if (swept) {
        const QPointF bracket[] = {{-12, 8}, {-12, 12}, {10, 12}, {10, 8}};
        painter.drawPolyline(bracket, 4);
    }
    if (depth < 0)
        painter.drawLine(QPointF(-7, 7.5), QPointF(1, 7.5));

    const auto drawDigit = [&](int digit, int x, int y) {
        painter.translate(x, y);
        painter.drawPath(digits()[digit]);
        painter.translate(-x, -y);
    };
    // 小数码位在右侧下沉；较大深度的整数利用测点两侧的码位居中排列。
    int unitsX = -5;
    if (whole >= 1000)
        unitsX = 9;
    else if (whole >= 100 || (whole >= 31 && depth >= 0))
        unitsX = 2;
    int value = whole;
    do {
        drawDigit(value % 10, unitsX, -4);
        unitsX -= 7;
        value /= 10;
    } while (value > 0);
    if (fraction)
        drawDigit(fraction, 2, 0);
    painter.restore();
}

} // namespace enc::qt
