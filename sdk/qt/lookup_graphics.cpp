// 解析显示库原有的 HPGL 笔迹、图集定位点和图案间距，供符号与边界共用。
#include "lookup_graphics.h"
#include "hazard_portrayal.h"
#include <QLineF>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace enc::qt {
// 返回未预乘的 RGBA，保留源图自身的半透明混色与各配色的独立 RGB。
QImage LookupEngine::symbolBitmap(const QString& name, ColorScheme scheme) const
{
    const auto* graphic = symbolGraphic(name);
    if (!graphic || graphic->raster.isEmpty()) return {};
    const auto& atlas = data_->palettes.at(static_cast<std::size_t>(scheme)).atlas;
    if (!atlas.rect().contains(graphic->raster)) return {};
    return atlas.copy(graphic->raster).convertToFormat(QImage::Format_RGBA8888);
}
}

namespace enc::qt::lookup {
namespace {
// XML 中位图和矢量定义可各自规定一套定位点。
struct Geometry {
    QSize size;
    QPoint pivot, origin, location;
    int spacing = 0;
    QString hpgl;
};

// 读取宽高、定位点、左上角、图集矩形及可选内嵌指令。
Geometry readGeometry(QXmlStreamReader& xml)
{
    Geometry result;
    const auto attrs = xml.attributes();
    result.size = {attrs.value("width").toInt(), attrs.value("height").toInt()};
    while (xml.readNextStartElement()) {
        const auto name = xml.name();
        const auto values = xml.attributes();
        const QPoint p(values.value("x").toInt(), values.value("y").toInt());
        if (name == QLatin1String("HPGL")) {
            result.hpgl = xml.readElementText();
            continue;
        }
        if (name == QLatin1String("origin")) result.origin = p;
        else if (name == QLatin1String("pivot")) result.pivot = p;
        else if (name == QLatin1String("graphics-location")) result.location = p;
        else if (name == QLatin1String("distance")) result.spacing = values.value("min").toInt();
        xml.skipCurrentElement();
    }
    return result;
}

// 按米制笔宽将线转换为填充轮廓。点画笔不依赖平台的零长度线段处理。
void compileHpgl(const QString& hpgl, const QString& colorRef, QPoint pivot, Graphic& graphic)
{
    QHash<QChar,QString> colors;
    for (int i = 0; i + 6 <= colorRef.size(); i += 6)
        colors.insert(colorRef[i], colorRef.mid(i + 1, 5));
    QString color = colorRef.mid(1, 5);
    double width = .30;
    int transparency = 0;
    QPointF cursor;
    QPainterPath strokes, polygon;
    bool polygonMode = false;
    const auto addInk = [&](const QPainterPath& path) {
        if (!path.isEmpty()) graphic.ink.append({path, color, transparency});
    };
    const auto flush = [&] {
        if (strokes.isEmpty()) return;
        QPainterPathStroker pen;
        pen.setWidth(width);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        addInk(pen.createStroke(strokes));
        strokes = QPainterPath();
    };
    for (const auto& op : hpgl.split(';', Qt::SkipEmptyParts)) {
        const QString verb = op.left(2), arg = op.mid(2);
        if (verb == "SP" || verb == "SW" || verb == "ST") {
            flush();
            if (verb == "SP" && !arg.isEmpty()) color = colors.value(arg[0]);
            if (verb == "SW") width = .30 * std::max(1, arg.toInt());
            if (verb == "ST") transparency = std::clamp(arg.toInt(), 0, 4);
        } else if (verb == "PM") {
            flush();
            polygonMode = arg == "0";
            if (polygonMode) { polygon = QPainterPath(cursor); }
            else polygon.closeSubpath();
        } else if (verb == "FP") {
            addInk(polygon);
        } else if (verb == "CI") {
            auto& path = polygonMode ? polygon : strokes;
            path.addEllipse(cursor, arg.toDouble() * .01, arg.toDouble() * .01);
        } else if (verb == "PU" || verb == "PD") {
            auto& path = polygonMode ? polygon : strokes;
            if (verb == "PD" && arg.isEmpty()) {
                QPainterPath dot;
                dot.addEllipse(cursor, width * .5, width * .5);
                addInk(dot);
                continue;
            }
            const auto coordinates = arg.split(',');
            for (int i = 0; i + 1 < coordinates.size(); i += 2) {
                const QPointF next((coordinates[i].toDouble() - pivot.x()) * .01,
                                   (coordinates[i + 1].toDouble() - pivot.y()) * .01);
                if (verb == "PU") path.moveTo(next);
                else {
                    if (path.isEmpty() || path.currentPosition() != cursor) path.moveTo(cursor);
                    path.lineTo(next);
                }
                cursor = next;
            }
        }
    }
    flush();
}
}

QString readGraphic(QXmlStreamReader& xml, Graphic& graphic)
{
    const bool isPattern = xml.name() == QLatin1String("pattern");
    Geometry vector, bitmap;
    QString id, outerHpgl, colors, definition;
    while (xml.readNextStartElement()) {
        const auto tag = xml.name();
        if (tag == QLatin1String("name")) id = xml.readElementText();
        else if (tag == QLatin1String("definition")) definition = xml.readElementText();
        else if (tag == QLatin1String("color-ref")) colors = xml.readElementText();
        else if (tag == QLatin1String("HPGL")) outerHpgl = xml.readElementText();
        else if (tag == QLatin1String("bitmap")) bitmap = readGeometry(xml);
        else if (tag == QLatin1String("vector")) vector = readGeometry(xml);
        else if (tag == QLatin1String("filltype")) graphic.staggered = xml.readElementText() == "S";
        else xml.skipCurrentElement();
    }
    const auto hpgl = vector.hpgl.isEmpty() ? outerHpgl : vector.hpgl;
    const bool useVector = !hpgl.isEmpty() && (definition != "R" || bitmap.size.isEmpty());
    const auto& geo = useVector ? vector : bitmap;
    const double factor = useVector ? .01 : .32;
    graphic.bounds = QRectF(QPointF(geo.origin - geo.pivot) * factor, QSizeF(geo.size) * factor);
    if (isPattern && useVector) {
        // 图案原点可在笔迹框外以预留重复间距。定位点是 (0,0)，即使宽或高为零也须纳入。
        const auto box = graphic.bounds;
        graphic.bounds = QRectF(QPointF(std::min(0.,box.left()),std::min(0.,box.top())),
                                QPointF(std::max(0.,box.right()),std::max(0.,box.bottom())));
        // 固定桌面文件只编码了竖线宽度 0；IHO 4.0(.3) 附册 RN461 给出完整 9×4 mm 框。
        if (id=="OVERSC01" && geo.size==QSize(0,400) && geo.pivot-geo.origin==QPoint(800,400))
            graphic.bounds.setWidth(9.);
    }
    graphic.spacing = geo.spacing * factor;
    if (useVector) {
        compileHpgl(hpgl, colors, geo.pivot, graphic);
        for (const auto& part : graphic.ink)
            graphic.inkBounds = graphic.inkBounds.united(part.path.controlPointRect());
    } else if (!bitmap.size.isEmpty()) {
        graphic.raster = QRect(bitmap.location, bitmap.size);
        graphic.rasterPivot = bitmap.pivot;
        graphic.inkBounds = graphic.bounds;
    }
    return id;
}

namespace {
// 从毫米制笔画生成固定线宽、圆端的符号实体。
QPainterPath outline(const QPainterPath& path, double width)
{
    QPainterPathStroker stroker;
    stroker.setWidth(width);
    stroker.setJoinStyle(Qt::RoundJoin);
    stroker.setCapStyle(Qt::RoundCap);
    return stroker.createStroke(path);
}

// NEWOBJ01 按圆内矩形和圆点留空。底层海图色应能穿过感叹号。
QPainterPath newObject()
{
    QPainterPath circle, hollow;
    circle.addEllipse(QPointF(),3,3);
    hollow.addRect(-.35,-2.3,.7,2.5);
    hollow.addEllipse(QPointF(0,1.7),.45,.45);
    return circle.subtracted(hollow);
}

// ESSA / PSSA 四个字母以海图笔画绘制。这里的中心十字为标位，不属于图上的墨迹。
QPainterPath sensitiveArea(bool particularlySensitive)
{
    QPainterPath letters;
    const auto stroke = [&](std::initializer_list<QPointF> points) {
        auto p = points.begin();
        letters.moveTo(*p++);
        while (p != points.end()) letters.lineTo(*p++);
    };
    if (particularlySensitive) {
        stroke({{0,5},{0,0},{1.8,0},{2.1,.35},{2.1,2.1},{1.8,2.5},{0,2.5}});
    } else {
        stroke({{2.1,0},{0,0},{0,5},{2.1,5}});
        stroke({{0,2.5},{2.1,2.5}});
    }
    for (double x : {3.4,6.8}) {
        stroke({{x+2.1,.45},{x+1.7,0},{x+.4,0},{x,.4},{x,2.1},{x+.4,2.5},
                {x+1.7,2.5},{x+2.1,2.9},{x+2.1,4.6},{x+1.7,5},{x+.4,5},{x,4.55}});
    }
    stroke({{9.9,5},{11.3,0},{12.7,5}});
    stroke({{10.46,3.1},{12.14,3.1}});
    return QTransform::fromTranslate(-6.35,-2.5).map(outline(letters,.6));
}

// DGPS 基准站的圆与字母是一个物理符号，显示文字组关闭后仍应可见。
QPainterPath differentialStation()
{
    QPainterPath path;
    path.addEllipse(QPointF(),2.95,2.95);
    const auto glyph = [&](double x, std::initializer_list<QPointF> points) {
        auto p = points.begin();
        const QPointF offset(x,1.2);
        path.moveTo(offset + *p++);
        while (p != points.end()) path.lineTo(offset + *p++);
    };
    glyph(3.25,{{0,1.75},{0,0},{.55,0},{.8,.25},{.8,1.5},{.55,1.75},{0,1.75}});
    glyph(4.55,{{.8,.25},{.55,0},{.25,0},{0,.25},{0,1.5},{.25,1.75},{.6,1.75},{.8,1.55},{.8,.95},{.5,.95}});
    glyph(5.8,{{0,1.75},{0,0},{.55,0},{.8,.25},{.8,.55},{.55,.85},{0,.85}});
    glyph(7.,{{.75,.25},{.5,0},{.25,0},{0,.25},{0,.65},{.25,.9},{.5,.9},{.75,1.15},{.75,1.55},{.55,1.75},{.2,1.75},{0,1.5}});
    return outline(path,.3);
}

// 两条 DAYMAR 表行的形状、图案及定位相同，绿/红/绿与红/绿/红互换。
// 从另一条同形图示读取每个有墨迹像素；透明像素保持透明，夜间按色名重新着色。
void addGreenDaymark(QHash<QString,Graphic>& symbols, const Palette& day)
{
    const auto base = symbols.constFind("TOPSHP29");
    if (symbols.contains("TOPSHP33") || base == symbols.cend() || base->raster.isEmpty()) return;
    const auto source = day.atlas.copy(base->raster);
    const auto red = day.colors.value("CHRED"), green = day.colors.value("CHGRN");
    const auto black = day.colors.value("CHBLK");
    QPainterPath parts[3];
    for (auto& path : parts) path.setFillRule(Qt::WindingFill);
    for (int y=0; y<source.height(); ++y) {
        for (int x=0; x<source.width(); ++x) {
            const auto color = source.pixelColor(x,y);
            if (color.alpha()==0) continue;
            const int index = color==red ? 0 : color==green ? 1 : color==black ? 2 : -1;
            if (index<0) return; // 不对未知的调色板或另一版本推断颜色。
            parts[index].addRect(x,y,1,1);
        }
    }
    if (parts[0].isEmpty() || parts[1].isEmpty()) return;
    Graphic reversed;
    reversed.bounds = base->bounds;
    QTransform transform;
    transform.translate(reversed.bounds.left(),reversed.bounds.top());
    transform.scale(reversed.bounds.width()/source.width(),reversed.bounds.height()/source.height());
    const QStringList tokens{"CHGRN","CHRED","CHBLK"};
    for (int i=0; i<3; ++i) {
        const auto ink = transform.map(parts[i].simplified());
        reversed.ink.append({ink,tokens[i],0});
        reversed.inkBounds = reversed.inkBounds.united(ink.controlPointRect());
    }
    symbols.insert("TOPSHP33",std::move(reversed));
}
}

void supplementGraphics(QHash<QString,Graphic>& symbols, QHash<QString,Graphic>& lines, const Palette& day)
{
    const auto add = [](auto& bank, const QString& id, const QString& color, const QPainterPath& ink, QRectF bounds) {
        if (bank.contains(id)) return;
        Graphic graphic;
        graphic.bounds = bounds;
        graphic.inkBounds = ink.controlPointRect();
        graphic.ink.append({ink,color,0});
        bank.insert(id,std::move(graphic));
    };
    const auto newMark = newObject();
    add(symbols,"NEWOBJ01","CHMGD",newMark,{-3,-3,6,6});
    add(symbols,"ESSARE01","CHMGF",sensitiveArea(false),{-6.35,-2.5,12.7,5});
    add(symbols,"PSSARE01","CHMGF",sensitiveArea(true),{-6.35,-2.5,12.7,5});
    add(symbols,"DRFSTA01","CHMGD",differentialStation(),{-3,-3,10.75,6});
    if (!symbols.contains("FLTHAZ02")) {
        const auto& existing = hazardSymbol(HazardGlyph::FLTHAZ02);
        QPainterPath mark;
        mark.setFillRule(Qt::WindingFill);
        for (const auto& part : existing.parts) mark.addPath(part.shape);
        const auto mm = QTransform::fromScale(25.4/96,25.4/96).map(mark);
        add(symbols,"FLTHAZ02","CHMGD",mm,mm.controlPointRect());
    }
    QPainterPath triangle, bar;
    triangle.moveTo(3.35,0);
    triangle.lineTo(5,1.62);
    triangle.lineTo(6.65,0);
    triangle.closeSubpath();
    bar.moveTo(2,0);
    bar.lineTo(8,0);
    add(lines,"ARCSLN01","CHMGF",triangle.united(outline(bar,.30)),{2,0,6,1.62});
    QPainterPath dashes;
    for (double start : {2.,12.,17.}) {
        dashes.moveTo(start,0);
        dashes.lineTo(start + 3.1,0);
    }
    QTransform position;
    position.translate(8.5,0);
    position.scale(2./3.,2./3.);
    const auto repeated = outline(dashes,.6).united(position.map(newMark));
    add(lines,"NEWOBJ01","CHMGD",repeated,{0,-2,20,4});
    addGreenDaymark(symbols,day);
}

void paintGraphic(QPainter& painter, const Graphic& graphic, const Palette& palette,
                  QPointF anchor, double pixelsPerMm, double rotation)
{
    painter.save();
    painter.translate(anchor);
    painter.rotate(rotation);
    painter.scale(pixelsPerMm, pixelsPerMm);
    if (!graphic.raster.isEmpty()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(graphic.bounds, palette.atlas, graphic.raster);
    } else {
        painter.setRenderHint(QPainter::Antialiasing);
        for (const auto& part : graphic.ink) {
            QColor color = palette.colors.value(part.color);
            if (!color.isValid()) continue;
            color.setAlphaF(1.0 - part.transparency * .25);
            painter.fillPath(part.path, color);
        }
    }
    painter.restore();
}

void restoreEmptyTiles(const QHash<QString,Graphic>& bank, const QStringList& ids, std::array<Palette,3>& palettes)
{
    const QHash<QRgb,QString> tokens{{qRgb(7,7,7),"CHBLK"},{qRgb(34,31,31),"CHBLK"},
        {qRgb(249,56,56),"CHRED"},{qRgb(123,227,85),"CHGRN"},
        {qRgb(255,255,255),"CHWHT"},{qRgb(212,234,238),"CHWHT"},{qRgb(177,145,57),"CHBRN"}};
    for (const auto& id : ids) {
        const auto graphic = bank.constFind(id);
        if (graphic==bank.cend() || graphic->raster.isEmpty()) continue;
        const auto rect = graphic->raster;
        const auto day = palettes[0].atlas.copy(rect).convertToFormat(QImage::Format_ARGB32);
        for (std::size_t i=1; i<palettes.size(); ++i) {
            auto& palette = palettes[i];
            QImage tile(day.size(),QImage::Format_ARGB32);
            bool recoverable = true;
            for (int y=0; y<day.height() && recoverable; ++y) {
                auto* destination = reinterpret_cast<QRgb*>(tile.scanLine(y));
                for (int x=0; x<day.width(); ++x) {
                    const auto pixel = day.pixelColor(x,y);
                    const auto color = palette.colors.value(tokens.value(pixel.rgb()));
                    if (qAlpha(palette.atlas.pixel(rect.x()+x,rect.y()+y)) || (pixel.alpha() && !color.isValid())) {
                        recoverable = false;
                        break;
                    }
                    destination[x] = pixel.alpha() ? qRgba(color.red(),color.green(),color.blue(),pixel.alpha()) : 0;
                }
            }
            if (recoverable) {
                QPainter painter(&palette.atlas);
                painter.setCompositionMode(QPainter::CompositionMode_Source);
                painter.drawImage(rect.topLeft(),tile);
            }
        }
    }
}

void paintPattern(QPainter& painter, const Graphic& graphic, const Palette& palette,
                  const QPainterPath& path, const QRectF& clip, double pixelsPerMm)
{
    const auto bounds = path.boundingRect();
    const auto visible = clip.intersected(bounds);
    const double dx = (graphic.bounds.width() + graphic.spacing) * pixelsPerMm;
    const double dy = (graphic.bounds.height() + graphic.spacing) * pixelsPerMm;
    if (visible.isEmpty() || dx < 1 || dy < 1) return;
    painter.save();
    painter.setClipPath(path, Qt::IntersectClip);
    const QPointF pivot = -graphic.bounds.topLeft() * pixelsPerMm;
    const auto ink = graphic.inkBounds.translated(-graphic.bounds.topLeft());
    // 裁剪边缘须包含笔宽与抗锯齿的外伸；仅按重复原点可漏掉跨视口最后一列的墨迹。
    const auto firstRow = qint64(std::ceil((visible.top() - 1 - bounds.top() - ink.bottom()*pixelsPerMm) / dy));
    const auto lastRow = qint64(std::floor((visible.bottom() + 1 - bounds.top() - ink.top()*pixelsPerMm) / dy));
    for (auto row = firstRow; row <= lastRow; ++row) {
        const double y = bounds.top() + row * dy;
        const double start = bounds.left() + (graphic.staggered && row % 2 ? dx * .5 : 0);
        const auto first = std::ceil((visible.left() - 1 - start - ink.right()*pixelsPerMm) / dx);
        const auto last = visible.right() + 1 - ink.left()*pixelsPerMm;
        for (double x = start + first * dx; x <= last; x += dx)
            paintGraphic(painter, graphic, palette, QPointF(x, y) + pivot, pixelsPerMm);
    }
    painter.restore();
}

void paintComplexLine(QPainter& painter, const Graphic& graphic, const Palette& palette,
                      const QPainterPath& path, const QRectF& clip, double pixelsPerMm)
{
    const double step = graphic.bounds.width() * pixelsPerMm;
    if (step < 1 || graphic.ink.isEmpty()) return;
    const double reach = (graphic.bounds.height() + std::abs(graphic.bounds.top())) * pixelsPerMm + 2;
    const auto visible = clip.adjusted(-reach, -reach, reach, reach);
    for (int i = 1; i < path.elementCount(); ++i) {
        const auto element = path.elementAt(i);
        if (!element.isLineTo()) continue;
        const QLineF edge(path.elementAt(i - 1), element);
        const double length = edge.length();
        if (length == 0) continue;
        const QPointF u = (edge.p2() - edge.p1()) / length;
        // 在直边参数上裁出可见区间，即使极长的边横贯一个像素窗口也不遍历整条边。
        const double mid = QPointF::dotProduct(visible.center() - edge.p1(), u);
        const double half = .5 * (std::abs(u.x()) * visible.width() + std::abs(u.y()) * visible.height());
        const double first = std::max(0., std::floor((mid - half) / step) * step);
        const double last = std::min(length, mid + half);
        if (first > last) continue;
        const double angle = std::atan2(u.y(), u.x()) * 180.0 / 3.141592653589793;
        const double full = std::floor(length / step) * step;
        for (double d = first; d < full && d <= last; d += step)
            paintGraphic(painter, graphic, palette, edge.p1() + u * (d - graphic.bounds.left()*pixelsPerMm),
                         pixelsPerMm, angle);
        if (last >= full && length > full) {
            const auto color = palette.colors.value(graphic.ink.front().color);
            painter.save();
            painter.setPen(QPen(color, .32 * pixelsPerMm, Qt::SolidLine, Qt::FlatCap));
            painter.drawLine(edge.p1() + u * full, edge.p2());
            painter.restore();
        }
    }
}
}
