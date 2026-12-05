// 灯光符号与显示库色名，灯弧和界线按从海上观测的真方位绘制。
#include "nav_parts.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace enc::qt::nav {
namespace {
constexpr double mm = 96. / 25.4;

// 缺失或越界的灯光参数保持未知，0° 与缺项区分。
std::optional<double> value(const FeatureInfo& f, const char* key)
{
    bool ok = false;
    const double v = attribute(f, key).toDouble(&ok);
    return ok && std::isfinite(v) && v >= 0 ? std::optional<double>{v} : std::nullopt;
}

// 白红交替与白绿交替按相应红绿灯色显示，未分类的组合采用默认灯光色。
ChartColor lightColour(QStringList colours)
{
    if (colours.size() == 2)
        colours.removeOne("1");
    if (colours.size() == 1) {
        if (colours[0] == "3")
            return ChartColor::LITRD;
        if (colours[0] == "4")
            return ChartColor::LITGN;
        if (colours[0] == "1" || colours[0] == "6" || colours[0] == "9")
            return ChartColor::LITYW;
    }
    return ChartColor::CHMGD;
}

// 方位从真北顺时针量取，海图投影已经转换成屏幕向下的纵轴。
QPointF bearingPoint(double radius, double degrees)
{
    const double r = degrees * 3.14159265358979323846 / 180.;
    return {radius * std::sin(r), -radius * std::cos(r)};
}

// 以固定的显示尺寸画灯光范围示意弧，只有边界的方向具有地理意义。
void arc(NavSymbol& symbol, double radius, double start, double sweep, ChartColor colour)
{
    const QRectF circle(-radius, -radius, 2 * radius, 2 * radius);
    QPainterPath path;
    path.arcMoveTo(circle, 90 - start);
    path.arcTo(circle, 90 - start, -sweep);
    // LIGHTS05 的普通灯弧用 OUTLW，弱光扇区外边线用 CHBLK。
    stroke(symbol, path, colour == ChartColor::CHBRN ? ChartColor::CHBLK : ChartColor::OUTLW, 3.4);
    stroke(symbol, path, colour, 1.8);
}

// 方位线使用分段笔迹，让绘制和点选同时保留虚线空隙。
void leg(NavSymbol& symbol, double angle)
{
    QPainterPath path;
    for (double r = 0; r < 25 * mm; r += 7) {
        path.moveTo(bearingPoint(r, angle));
        path.lineTo(bearingPoint(std::min(25 * mm, r + 4), angle));
    }
    stroke(symbol, path, ChartColor::CHBLK, 0.9);
}

// 从灯位伸向右下的一瓣短程灯芒。主体留出浮标本身的可见部分。
void flare(NavSymbol& symbol, double bearing, ChartColor colour)
{
    QPainterPath path;
    path.moveTo(0, -2);
    path.cubicTo(-0.5, -5, -4.3, -14.5, -3.5, -18.6);
    path.cubicTo(-2.4, -22.7, 2.4, -22.7, 3.5, -18.6);
    path.cubicTo(4.3, -14.5, 0.5, -5, 0, -2);
    path.closeSubpath();
    const auto turned = QTransform().rotate(bearing).map(path);
    fill(symbol, turned, colour);
    stroke(symbol, turned, ChartColor::CHBLK, 1.0);
}
}

void addLight(NavSymbol& symbol, const FeatureInfo& f, int lightIndex)
{
    const auto cats = attribute(f, "CATLIT").split(',', Qt::SkipEmptyParts);
    const auto colours = attribute(f, "COLOUR").split(',', Qt::SkipEmptyParts);
    const ChartColor ink = lightColour(colours);
    // 泛光灯、聚光灯和条形灯有独立符号，不解释成闪光航标。
    if (cats.contains("8") || cats.contains("11")) {
        QPainterPath lamp;
        lamp.moveTo(-22, -10);
        lamp.lineTo(-17, -8);
        lamp.lineTo(-17, -3);
        lamp.lineTo(-22, -1);
        for (int y : {-8, -4, 0}) {
            lamp.moveTo(-15, y - 1);
            lamp.lineTo(-7, y + (y + 4) * 0.4);
        }
        stroke(symbol, lamp, ChartColor::CHMGD, 1.4);
        return;
    }
    if (cats.contains("9")) {
        QPainterPath strip;
        strip.moveTo(-5, 3);
        for (int x : {-3, 0, 3}) {
            strip.lineTo(x, -4);
            strip.lineTo(x, 3);
        }
        strip.lineTo(6, -4);
        stroke(symbol, strip, ChartColor::CHMGD, 1.4);
        return;
    }
    const auto start = value(f, "SECTR1"), end = value(f, "SECTR2");
    const double range = value(f, "VALNMR").value_or(9);
    // 扇区角度是自航海者看向灯位，绘制灯照向海面的限界需反转 180°。
    const bool sector = start && end && *start <= 360 && *end <= 360;
    if (sector) {
        double sweep = *end - *start;
        if (sweep < 0)
            sweep += 360;
        if (sweep >= 1 && sweep < 360) {
            const double radius = (range < 15 ? 10 : range < 30 ? 15 : 20) * mm;
            leg(symbol, *start + 180);
            leg(symbol, *end + 180);
            const auto vis = attribute(f, "LITVIS").split(',');
            const bool faint = vis.contains("3") || vis.contains("7") || vis.contains("8");
            arc(symbol, radius, *start + 180, sweep, faint ? ChartColor::CHBRN : ink);
            return;
        }
    }
    if (sector || range >= 10) {
        double ringMm = range < 7 ? 3 : range < 15 ? 10 : range < 30 ? 15 : 20;
        if (ink == ChartColor::LITRD)
            ringMm += 1;
        else if (ink == ChartColor::LITYW)
            ringMm += 2;
        else if (ink == ChartColor::CHMGD)
            ringMm += colours == QStringList{"12"} ? 3 : 5;
        const double radius = ringMm * mm;
        arc(symbol, radius, 0, 360, ink);
        return;
    }
    if (cats.contains("1") || cats.contains("16")) {
        const auto orientation = value(f, "ORIENT");
        if (orientation && *orientation <= 360) {
            leg(symbol, *orientation + 180);
            flare(symbol, *orientation + 180, ink);
            return;
        }
        question(symbol, {});
        return;
    }
    flare(symbol, (lightIndex % 2) ? 45.0 : 135.0, ink);
}
}
