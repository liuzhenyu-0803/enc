// 灯光符号与显示库色名，灯弧和界线按从海上观测的真方位绘制。
#include "nav_parts.h"
#include "nav_flare.h"
#include "lookup_graphics.h"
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
ChartColor lightColour(const QStringList& colours)
{
    const auto pair = [&](const char* a, const char* b) {
        return colours.size() == 2 && colours.contains(a) && colours.contains(b);
    };
    if (colours == QStringList{"3"} || pair("1","3")) return ChartColor::LITRD;
    if (colours == QStringList{"4"} || pair("1","4")) return ChartColor::LITGN;
    if (colours == QStringList{"1"} || colours == QStringList{"6"} || colours == QStringList{"11"} ||
        pair("5","6")) return ChartColor::LITYW;
    return ChartColor::CHMGD;
}

// 起止角保留跨真北的方向，空角、非法角及全周灯分别由调用者处理。
struct Sector { double start, sweep; };
std::optional<Sector> sectorOf(const FeatureInfo& feature)
{
    const auto start = value(feature,"SECTR1"), end = value(feature,"SECTR2");
    if (!start || !end || *start > 360 || *end > 360) return {};
    const double sweep = *end - *start;
    return Sector{*start,sweep < 0 ? sweep + 360. : sweep};
}

// 方位从真北顺时针量取，海图投影已经转换成屏幕向下的纵轴。
QPointF bearingPoint(double radius, double degrees)
{
    const double r = degrees * 3.14159265358979323846 / 180.;
    return {radius * std::sin(r), -radius * std::cos(r)};
}

// 以固定的显示尺寸画灯光范围示意弧，只有边界的方向具有地理意义。
void arc(NavSymbol& symbol, double radius, double start, double sweep, ChartColor colour, bool faint = false)
{
    const QRectF circle(-radius, -radius, 2 * radius, 2 * radius);
    QPainterPath path;
    path.arcMoveTo(circle, 90 - start);
    path.arcTo(circle, 90 - start, -sweep);
    if (faint) {
        QPainterPathStroker pen;
        pen.setWidth(.32 * mm);
        pen.setCapStyle(Qt::FlatCap);
        pen.setDashPattern(Qt::DashLine);
        fill(symbol,pen.createStroke(path),ChartColor::CHBLK);
    } else {
        stroke(symbol,path,ChartColor::OUTLW,4 * .32 * mm);
        stroke(symbol,path,colour,2 * .32 * mm);
    }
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

// 直接复用显示库矢量的真实笔迹、定位点及透明度；点选使用相同轮廓。
void lightSymbol(NavSymbol& symbol, const char* name, double bearing = 0)
{
    const auto* graphic = lookupEngine().symbolGraphic(QString::fromLatin1(name));
    if (!graphic || graphic->ink.isEmpty()) {
        question(symbol,{});
        return;
    }
    QTransform transform;
    transform.rotate(bearing);
    transform.scale(mm,mm);
    const bool flare = !graphic->vectorPivot.isNull();
    if (flare) {
        symbol.flareName = QString::fromLatin1(name);
        symbol.flareBearing = bearing;
    }
    for (const auto& part : graphic->ink) {
        fill(symbol,transform.map(part.path),lightInkColor(part.color));
        symbol.parts.back().transparency = part.transparency;
        symbol.parts.back().lightFlare = flare;
    }
}
}

bool extendSectorArc(const FeatureInfo& light, const FeatureInfo& other)
{
    const auto a = sectorOf(light), b = sectorOf(other);
    if (!a || !b || a->sweep < 1 || b->sweep <= a->sweep || b->sweep >= 360) return false;
    const double offset = std::fmod(b->start - a->start + 360.,360.);
    return offset < a->sweep || offset + b->sweep > 360.;
}

void addLight(NavSymbol& symbol, const FeatureInfo& f, int, bool colocatedLights, bool extendedArc)
{
    const auto cats = attribute(f, "CATLIT").split(',', Qt::SkipEmptyParts);
    const auto colours = attribute(f, "COLOUR").split(',', Qt::SkipEmptyParts);
    const ChartColor ink = lightColour(colours);
    // 泛光灯、聚光灯和条形灯有独立符号，不解释成闪光航标。
    if (cats.contains("8") || cats.contains("11")) {
        lightSymbol(symbol,"LIGHTS82");
        return;
    }
    if (cats.contains("9")) {
        lightSymbol(symbol,"LIGHTS81");
        return;
    }
    const auto sector = sectorOf(f);
    const double range = value(f, "VALNMR").value_or(9);
    // 扇区角度是自航海者看向灯位，绘制灯照向海面的限界需反转 180°。
    if (sector && sector->sweep >= 1 && sector->sweep < 360) {
        leg(symbol,sector->start + 180);
        leg(symbol,sector->start + sector->sweep + 180);
        const auto vis = attribute(f,"LITVIS").split(',');
        const bool faint = vis.contains("3") || vis.contains("7") || vis.contains("8");
        arc(symbol,(extendedArc ? 25 : 20) * mm,sector->start + 180,sector->sweep,ink,faint);
        return;
    }
    const char* flare = ink == ChartColor::LITRD ? "LIGHTS11" : ink == ChartColor::LITGN ? "LIGHTS12" :
                        ink == ChartColor::LITYW ? "LIGHTS13" : "LITDEF11";
    if (!sector && (cats.contains("1") || cats.contains("16"))) {
        const auto orientation = value(f,"ORIENT");
        if (orientation && *orientation <= 360) {
            leg(symbol,*orientation + 180);
            lightSymbol(symbol,flare,*orientation + 180);
        } else lightSymbol(symbol,"QUESMRK1");
        return;
    }
    if (sector || (range >= 10 && !cats.contains("5") && !cats.contains("6") && attribute(f,"LITCHR") != "12")) {
        double ringMm = range < 7 ? 3 : range < 15 ? 10 : range < 30 ? 15 : 20;
        if (ink == ChartColor::LITRD)
            ringMm += 1;
        else if (ink == ChartColor::LITYW)
            ringMm += 2;
        else if (ink == ChartColor::CHMGD)
            ringMm += colours.isEmpty() || colours == QStringList{"12"} ? 3 : 5;
        const double radius = ringMm * mm;
        arc(symbol, radius, 0, 360, ink);
        return;
    }
    const bool offsetFlare = colocatedLights && (colours.contains("1") || colours.contains("6") || colours.contains("11"));
    symbol.flareAt45 = offsetFlare;
    lightSymbol(symbol,flare,offsetFlare ? 45. : 135.);
}
}
