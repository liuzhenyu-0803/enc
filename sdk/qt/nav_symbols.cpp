// 在单元解码后一次构建航标、灯光和文字的绘制与查询轮廓。
#include "nav_parts.h"
#include "nav_flare.h"
#include "straight_image.h"
#include <enc/qt/nav_text.h>
#include "lookup_engine.h"

#include <QFont>
#include <QGuiApplication>
#include <QPainter>
#include <QPaintEngine>
#include <QPainterPathStroker>
#include <algorithm>
#include <cmath>
#include <limits>

namespace enc::qt::nav {
QString attribute(const FeatureInfo& feature, const char* key)
{
    const auto text = feature.attribute(key);
    return QString::fromUtf8(text.data(), static_cast<int>(text.size())).trimmed();
}

void fill(NavSymbol& symbol, const QPainterPath& path, ChartColor ink)
{
    if (!path.isEmpty()) {
        symbol.parts.push_back({path, ink});
        symbol.bounds = symbol.bounds.united(path.boundingRect());
    }
}

void stroke(NavSymbol& symbol, const QPainterPath& path, ChartColor ink, double width)
{
    QPainterPathStroker pen;
    pen.setWidth(width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    fill(symbol, pen.createStroke(path), ink);
}

QPainterPath polygon(std::initializer_list<QPointF> points)
{
    QPainterPath path;
    path.moveTo(*points.begin());
    for (auto p = points.begin() + 1; p != points.end(); ++p)
        path.lineTo(*p);
    path.closeSubpath();
    return path;
}

// 在同一轮廓中固定内部颜色和轮廓线，简化侧面浮标附有黑色定位点。
void body(NavSymbol& s, const QPainterPath& path, ChartColor ink)
{
    fill(s, path, ink);
    stroke(s, path, ChartColor::OUTLW, 1.25);
}

// 由中心和半径构建圆形。可用于位置点、简化浮标，以及球形顶标。
QPainterPath circle(QPointF center, double radius)
{
    QPainterPath p;
    p.addEllipse(center, radius, radius);
    return p;
}

void question(NavSymbol& s, QPointF at)
{
    QPainterPath mark;
    mark.moveTo(-3, -3);
    mark.cubicTo(-3, -8, 4, -8, 3, -3);
    mark.cubicTo(3, -0.5, 0, 0, 0, 3);
    stroke(s, mark.translated(at), ChartColor::CHMGD, 1.5);
    fill(s, circle(at + QPointF(0, 6), 0.9), ChartColor::CHMGD);
}

// 简化的锥形或罐形侧面浮标，基准点位于倾斜符号内部。
void buoyShape(NavSymbol& s, bool cone, ChartColor colour)
{
    const auto path =
        cone ? polygon({{-9, 4}, {4, -9}, {4, 4}}) : polygon({{-8, 6}, {-3, -6}, {7, -6}, {2, 6}});
    body(s, path, colour);
}

// 对照 BOYLAT 的 BOYSHP、CATLAM、COLOUR 分支确定锥形与罐形。
void lateralBuoy(NavSymbol& s, const FeatureInfo& f)
{
    const auto colours = attribute(f, "COLOUR");
    const bool isRed = colours == "3" || colours == "3,4,3";
    const bool isGreen = colours == "4" || colours == "4,3,4";
    const int shape = attribute(f, "BOYSHP").toInt(), category = attribute(f, "CATLAM").toInt();
    const bool banded = colours.contains(',');
    const bool cone = shape == 1 || (shape != 2 && category == (banded ? 4 : 2));
    const bool can = shape == 2 || (shape != 1 && category == (banded ? 3 : 1));
    if ((!isRed && !isGreen) || (!cone && !can)) {
        body(s, circle({}, 6), ChartColor::CHGRD);
        question(s, {12, 0});
        return;
    }
    buoyShape(s, cone, isRed ? ChartColor::CHRED : ChartColor::CHGRN);
}

// 特种浮标按类别和形状采用黄锥、黄罐、黄圆、超级浮标或缺资料符号。
void specialBuoy(NavSymbol& s, const FeatureInfo& f)
{
    const int shape = attribute(f, "BOYSHP").toInt();
    const auto cats = attribute(f, "CATSPM").split(',');
    if (cats.contains("52")) {
        body(s, circle({}, 6), ChartColor::CHGRD);
        question(s, {12, 0});
    } else if (cats.contains("15") || shape == 7 || (!shape && cats.contains("9"))) {
        fill(s, polygon({{-12, 7}, {-8, -2}, {-1, -2}, {-1, -7}, {1, -7}, {1, -2}, {8, -2}, {12, 7}}),
             ChartColor::CHBLK);
    } else if (shape == 1 || shape == 2) {
        buoyShape(s, shape == 1, ChartColor::CHYLW);
    } else {
        body(s, circle({}, 6), ChartColor::CHYLW);
    }
}

// 用叠置的两个圆或锥体表示孤立危险和四方位标，浮式标记使用倾斜轴。
void pairedMark(NavSymbol& s, const FeatureInfo& f, bool floating)
{
    const bool danger = f.objectClass == "BOYISD" || f.objectClass == "BCNISD";
    const int cardinal = attribute(f, "CATCAM").toInt();
    if (!danger && (cardinal < 1 || cardinal > 4)) {
        QPainterPath fallback;
        if (floating)
            fallback = circle({}, 6);
        else
            fallback.addRect(-3, -6, 6, 12);
        body(s, fallback, ChartColor::CHGRD);
        question(s, {12, 0});
        return;
    }
    QTransform tilt;
    if (floating)
        tilt.shear(-0.34, 0);
    for (int i = 0; i < 2; ++i) {
        const double y = i ? 5 : -5;
        const bool up = cardinal == 1 || (cardinal == 2 && !i) || (cardinal == 4 && i);
        const int sign = up ? 1 : -1;
        const auto shape = danger
                               ? circle({0, y}, 3.8)
                               : polygon({{0, y - sign * 4.2}, {-4.2, y + sign * 4.2}, {4.2, y + sign * 4.2}});
        body(s, tilt.map(shape), danger ? ChartColor::CHRED : ChartColor::CHYLW);
    }
}

// 为侧面、特种和安全水域立标选择窄桩或较宽的主要立标形状。
void beacon(NavSymbol& s, const FeatureInfo& f)
{
    const int shape = attribute(f, "BCNSHP").toInt();
    const bool special = f.objectClass == "BCNSPP";
    const auto cats = attribute(f, "CATSPM").split(',');
    if (shape == 6) {
        const ChartColor ink = attribute(f, "CONVIS") == "1" ? ChartColor::CHBLK : ChartColor::LANDF;
        for (QPointF center : {QPointF(0, -10), QPointF(-3.5, -4), QPointF(3.5, -4)})
            stroke(s, circle(center, 3.7), ink);
        return;
    }
    if (special && cats.contains("18")) {
        QPainterPath sign;
        sign.addRect(-4, -13, 9, 6);
        sign.moveTo(0, -7);
        sign.lineTo(0, 0);
        sign.moveTo(-2, 0);
        sign.lineTo(2, 0);
        stroke(s, sign, ChartColor::CHBLK, 1.4);
        return;
    }
    const bool minor = !cats.contains("44") && (shape == 1 || shape == 2 || shape == 7 || (special && !shape));
    const double w = minor ? 4 : 6;
    const double h = minor ? 14 : 12;
    QPainterPath path;
    path.addRect(QRectF(-w / 2, -h / 2, w, h));
    ChartColor ink = ChartColor::CHGRD;
    if (special)
        ink = cats.contains("52") ? ChartColor::CHGRD : ChartColor::CHYLW;
    else if (f.objectClass == "BCNSAW")
        ink = ChartColor::CHBLK;
    else {
        const auto colours = attribute(f, "COLOUR");
        if (colours == "3" || colours == "3,4,3")
            ink = ChartColor::CHRED;
        else if (colours == "4" || colours == "4,3,4")
            ink = ChartColor::CHGRN;
    }
    body(s, path, ink);
    if (ink == ChartColor::CHGRD)
        question(s, {10, 0});
}

// Simplified 表的普通顶标采用空指令，仅两个扫帚形顶标带有独立图形。
void addTopmark(NavSymbol& s, int shape)
{
    const QPointF joint(0, shape == 15 ? -26 : -18);
    const double openingY = shape == 15 ? -18 : -26;
    QPainterPath broom;
    for (int x : {-4, 0, 4}) {
        broom.moveTo(joint);
        broom.lineTo(x, openingY);
    }
    stroke(s, broom, ChartColor::CHBLK, 1.4);
}

// Simplified 日标以真实标位为支架底端。缺省和矩形 TOPSHP 都由方框表示。
void addDaymark(NavSymbol& s, int shape)
{
    const bool triangle = shape == 24 || shape == 25;
    QPainterPath mark;
    if (triangle) {
        const bool up = shape == 24;
        mark = polygon({{0, up ? -12. : 0.}, {-6.5, up ? 0. : -12.}, {6.5, up ? 0. : -12.}});
    } else {
        mark.addRect(-5.5, -12, 11, 11);
    }
    stroke(s, mark, triangle ? ChartColor::LITRD : ChartColor::LITGN, 1.5);
    QPainterPath support;
    support.moveTo(0, -1);
    support.lineTo(0, 5);
    stroke(s, support, triangle ? ChartColor::LITRD : ChartColor::LITGN, 1.2);
}

// 编译真实 OBJNAM 或灯质的字形轮廓；后台线程无须创建窗口或像素位图。
double addLabel(NavSymbol& s, const QString& text, QPointF baseline, bool alignRight = false, int group = 21)
{
    if (!text.isEmpty())
        s.label += (s.label.isEmpty() ? QString() : QStringLiteral(" ")) + text;
    if (text.isEmpty() || !qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        return 0;
    QFont font(QStringLiteral("Sans Serif"));
    font.setPixelSize(12);
    QPainterPath label;
    label.addText({}, font, text);
    if (label.isEmpty()) return 0;
    if (alignRight)
        baseline.rx() -= label.boundingRect().right();
    label.translate(baseline);
    fill(s, label, ChartColor::CHBLK);
    s.parts.back().textGroup = group;
    return label.boundingRect().width() + 4;
}
}

namespace enc::qt {
NavSymbol compileNavSymbol(const FeatureInfo& f, int lightIndex)
{
    using namespace nav;
    NavSymbol symbol;
    const bool floating = f.objectClass.compare(0, 3, "BOY") == 0;
    const bool rigid = f.objectClass.compare(0, 3, "BCN") == 0;
    const QString name = QString::fromStdString(f.name);
    if (f.objectClass == "LIGHTS") {
        symbol.priority = 8;
        // 单独编译图标时先保留候选灯质外框，真正显示的行号由首次可见序列求值。
        LightSequence initial{{0,std::numeric_limits<double>::quiet_NaN()},{}};
        const auto rule=evaluateLight(f,{},initial);
        addLight(symbol,rule.graphic);
        const auto text=QString::fromStdString(rule.text);
        const double y = 13.0 + 15 * lightIndex;
        if (lightIndex >= 0) {
            addLabel(symbol, text, {17, y}, false, 23);
            if (!text.isEmpty()) {
                // 固定版 LIGHTS06 对首盏灯与同位的其它灯分别选基线；LITDSN01 由源灯质求值。
                if (lightIndex > 0) symbol.lightDescriptionCommand = "TX(LITDSN01,3,2,3,'15110',2,1,CHBLK,23)";
                else symbol.lightDescriptionCommand = "TX(LITDSN01,3,2,3,'15110',2,0,CHBLK,23)";
            }
        }
    } else if (f.objectClass == "TOPMAR") {
        const int shape = attribute(f, "TOPSHP").toInt();
        if (shape == 15 || shape == 16) {
            symbol.priority = 5;
            addTopmark(symbol, shape);
            addLabel(symbol, name, {10, -19});
        }
    } else if (f.objectClass == "DAYMAR") {
        symbol.priority = 7;
        addDaymark(symbol, attribute(f, "TOPSHP").toInt());
        addLabel(symbol, name, {-8, -10}, true);
    } else if (floating || rigid) {
        symbol.priority = 8;
        if (f.objectClass == "BOYLAT")
            lateralBuoy(symbol, f);
        else if (f.objectClass == "BCNCAR" || f.objectClass == "BOYCAR" || f.objectClass == "BCNISD" ||
                 f.objectClass == "BOYISD")
            pairedMark(symbol, f, floating);
        else if (rigid)
            beacon(symbol, f);
        else if (f.objectClass == "BOYINB") {
            fill(symbol, polygon({{-10, 5}, {-8, -1}, {-2, -1}, {-1, -5}, {1, -5}, {2, -1}, {8, -1}, {10, 5}}),
                 ChartColor::CHBLK);
        } else if (f.objectClass == "BOYSPP")
            specialBuoy(symbol, f);
        else if (f.objectClass == "BOYSAW")
            body(symbol, circle({}, 6), ChartColor::CHRED);
        // 有 OUTLW 外轮廓的简化航标以同色标位；单色航标保留原有的 CHBLK 定位点。
        const bool outlined = std::any_of(symbol.parts.begin(), symbol.parts.end(),
                                          [](const NavSymbol::Part& part) { return part.color == ChartColor::OUTLW; });
        fill(symbol, circle({}, 0.85), outlined ? ChartColor::OUTLW : ChartColor::CHBLK);
        addLabel(symbol, name, {-8, -10}, true);
    }
    return symbol;
}

void drawNavSymbol(QPainter& painter, const NavSymbol& symbol, QPointF anchor, double dpi, ColorScheme scheme,
                   const std::set<int>* groups, double physicalPixelsPerMm, bool labelsOnly,double symbolScale)
{
    if (symbol.parts.empty() || dpi <= 0)
        return;
    painter.save();
    painter.translate(anchor);
    const double scale = dpi / 96., ratio = painter.device()->devicePixelRatioF();
    const auto flare = !labelsOnly && painter.paintEngine()->type() == QPaintEngine::OpenGL2
        ? lightFlareTexture(symbol, (physicalPixelsPerMm > 0 ? physicalPixelsPerMm : dpi*ratio/25.4)*symbolScale, scheme) : FlareTexture{};
    if (!labelsOnly && !symbol.lightSymbolCommand.isEmpty()) {
        const QRectF bounds(symbol.bounds.topLeft()*scale,symbol.bounds.size()*scale);
        QTransform rotation;
        rotation.rotate(symbol.vectorLightRotation);
        painter.save();
        painter.rotate(symbol.vectorLightRotation);
        const auto clip=rotation.inverted().mapRect(bounds.adjusted(-2,-2,2,2));
        lookupEngine().draw(painter,symbol.lightSymbolCommand,{},{},{},clip,dpi*symbolScale,scheme,{});
        painter.restore();
    }
    bool submitted = false;
    painter.scale(scale,scale);
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& part : symbol.parts) {
        if (!part.visible(groups) || (!part.textGroup && (labelsOnly || !symbol.lightSymbolCommand.isEmpty()))) continue;
        if (part.lightFlare && flare.active) {
            if (!submitted && !flare.image.isNull()) {
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                drawStraightImage(painter,QRectF(QPointF{},QSizeF(flare.image.size())/(ratio*scale)),
                                  flare.image,ImageInk::VectorSymbol);
            }
            submitted=true;
            continue;
        }
        auto color = chartColor(scheme, part.color);
        color.setAlphaF((4 - part.transparency) / 4.);
        painter.fillPath(!part.textGroup && symbolScale!=1 ? QTransform::fromScale(symbolScale,symbolScale).map(part.shape) : part.shape, color);
    }
    painter.restore();
}

bool hitNavSymbol(const NavSymbol& symbol, QPointF offset, double dpi, double tolerancePx, const std::set<int>* groups,
                  double physicalPixelsPerMm, double ratio,double symbolScale)
{
    if (symbol.parts.empty() || dpi <= 0)
        return false;
    const auto p = offset * (96. / dpi);
    const double tolerance = std::max(0., tolerancePx) * 96. / dpi;
    const auto flare = lightFlareTexture(symbol,physicalPixelsPerMm*symbolScale,ColorScheme::Day);
    // 标位也是可点击的，便于列出同一实际坐标上的航标、灯及顶标。
    if (p.x() * p.x() + p.y() * p.y() <= tolerance * tolerance)
        return true;
    if (flare.active) {
        QPainterPath sample;
        const auto physical = offset*ratio;
        sample.addEllipse(physical,tolerancePx*ratio,tolerancePx*ratio);
        if (flare.ink.contains(physical) || flare.ink.intersects(sample)) return true;
    }
    if (!symbol.bounds.adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(p))
        return false;
    QPainterPath probe;
    if (tolerance > 0)
        probe.addEllipse(p, tolerance, tolerance);
    for (const auto& part : symbol.parts) {
        if (!part.visible(groups)) continue;
        if (part.lightFlare && flare.active) continue;
        const auto shape=part.textGroup || symbolScale==1 ? part.shape : QTransform::fromScale(symbolScale,symbolScale).map(part.shape);
        if (shape.contains(p) || (tolerance > 0 && shape.intersects(probe)))
            return true;
    }
    return false;
}

std::size_t navSymbolBytes(const NavSymbol& s)
{
    std::size_t size = s.parts.capacity() * sizeof(NavSymbol::Part) +
                       (s.label.capacity() + s.lightDescriptionCommand.capacity() + s.flareName.capacity()+s.lightSymbolCommand.capacity()) * sizeof(QChar);
    for (const auto& part : s.parts)
        size += sizeof(QPainterPath::Element) * part.shape.capacity() + 128;
    return size;
}
}
