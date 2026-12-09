// 解析显示库原有的 HPGL 笔迹、图集定位点和图案间距，供符号与边界共用。
#include "lookup_graphics.h"
#include "straight_image.h"
#include "gl_chart_color.h"
#include "gl_line_style.h"
#include "gl_chart_primitives.h"
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include <QLineF>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <limits>

namespace enc::qt {
// 返回未预乘的 RGBA，保留源图自身的半透明混色与各配色的独立 RGB。
const QImage& LookupEngine::symbolAtlas(ColorScheme scheme) const
{
    return data_->palettes.at(static_cast<std::size_t>(scheme)).atlas;
}

QImage LookupEngine::symbolBitmap(const QString& name, ColorScheme scheme) const
{
    const auto* graphic = symbolGraphic(name);
    if (!graphic || graphic->raster.isEmpty()) return {};
    const auto& atlas = symbolAtlas(scheme);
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
void compileHpgl(const QString& hpgl, const QString& colorRef, QPoint pivot, Graphic& graphic, bool lineStyle)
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
        const auto shape = pen.createStroke(strokes);
        if (!shape.isEmpty()) {
            addInk(shape);
            if (lineStyle) {
                graphic.ink.last().centerline = strokes;
                graphic.ink.last().penWidth = qRound(width/.30);
            }
        }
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
                graphic.ink.last().patternDot = cursor;
                graphic.ink.last().penWidth = qRound(width/.30);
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

QString readGraphic(QXmlStreamReader& xml, Graphic& graphic, Graphic* missingLine)
{
    const bool isSymbol = xml.name() == QLatin1String("symbol");
    bool preferBitmap = true;
    const bool isPattern = xml.name() == QLatin1String("pattern");
    const bool lineStyle = xml.name() == QLatin1String("line-style");
    Geometry vector, bitmap;
    QString id, outerHpgl, colors, definition;
    while (xml.readNextStartElement()) {
        const auto tag = xml.name();
        if (tag == QLatin1String("name")) id = xml.readElementText();
        else if (tag == QLatin1String("definition")) definition = xml.readElementText();
        else if (tag == QLatin1String("prefer-bitmap")) {
            const auto value = xml.readElementText();
            preferBitmap = value != "no" && value != "false";
        }
        else if (tag == QLatin1String("color-ref")) colors = xml.readElementText();
        else if (tag == QLatin1String("HPGL")) outerHpgl = xml.readElementText();
        else if (tag == QLatin1String("bitmap")) bitmap = readGeometry(xml);
        else if (tag == QLatin1String("vector")) vector = readGeometry(xml);
        else if (tag == QLatin1String("filltype")) graphic.staggered = xml.readElementText() == "S";
        else xml.skipCurrentElement();
    }
    const auto hpgl = vector.hpgl.isEmpty() ? outerHpgl : vector.hpgl;
    // 固定版的 ProcessSymbols 记录 hasBitmap，ProcessPatterns 仅读取位图尺寸。
    const bool useVector = !hpgl.isEmpty() && (isSymbol
        ? bitmap.size.isEmpty() || !preferBitmap
        : definition != "R" || bitmap.size.isEmpty());
    const auto& geo = useVector ? vector : bitmap;
    const bool flare = isSymbol && useVector && (id == "LIGHTS11" || id == "LIGHTS12" ||
                                                  id == "LIGHTS13" || id == "LITDEF11");
    if (flare) {
        graphic.vectorOrigin = geo.origin;
        graphic.vectorPivot = geo.pivot;
    }
    const double factor = useVector ? .01 : .32;
    graphic.bounds = QRectF(QPointF(geo.origin - geo.pivot) * factor, QSizeF(geo.size) * factor);
    if (isPattern && useVector) {
        // 图案原点可在笔迹框外以预留重复间距。定位点是 (0,0)，即使宽或高为零也须纳入。
        const auto box = graphic.bounds;
        graphic.bounds = QRectF(QPointF(std::min(0.,box.left()),std::min(0.,box.top())),
                                QPointF(std::max(0.,box.right()),std::max(0.,box.bottom())));
    }
    graphic.spacing = geo.spacing * factor;
    if (useVector) {
        compileHpgl(hpgl, colors, geo.pivot, graphic, lineStyle || isPattern || flare);
        if (lineStyle && id == QLatin1String("MARSYS51")) {
            // 按 HPGL 元素的横向笔迹区间合并字形。上下伸出的组是 A/B；
            // 与这些组不相连的共线短划仍属于中心线，保持单元覆盖裁剪。
            std::vector<std::pair<QRectF,int>> parts;
            for (int i=0;i<graphic.ink.size();++i)
                parts.emplace_back(graphic.ink[i].path.boundingRect(),i);
            std::sort(parts.begin(),parts.end(),[](const auto& a,const auto& b){return a.first.left()<b.first.left();});
            for (std::size_t first=0; first<parts.size();) {
                auto box=parts[first].first;
                std::size_t end=first+1;
                while (end<parts.size() && parts[end].first.left()<=box.right())
                    box=box.united(parts[end++].first);
                if (box.top()<0 && box.bottom()>0 && box.height()>graphic.bounds.height()/2)
                    for (auto k=first;k<end;++k) graphic.ink[parts[k].second].boundaryMarkX=box.center().x();
                first=end;
            }
        }
        for (const auto& part : graphic.ink)
            graphic.inkBounds = graphic.inkBounds.united(part.path.controlPointRect());
    } else if (!bitmap.size.isEmpty()) {
        graphic.raster = QRect(bitmap.location, bitmap.size);
        graphic.rasterPivot = bitmap.pivot;
        graphic.inkBounds = graphic.bounds;
    }
    // StringToRules 的 LC 缺名会把点 Rule 传给 RenderLC。笔迹属于 vector，框和 pivot 属于实际选中的定义。
    if (missingLine && isSymbol && id=="QUESMRK1" && !hpgl.isEmpty()) {
        *missingLine = Graphic{};
        missingLine->bounds = QRectF(QPointF(geo.origin-geo.pivot)*.01,QSizeF(geo.size)*.01);
        compileHpgl(hpgl,colors,geo.pivot,*missingLine,true);
        for (const auto& ink:missingLine->ink)
            missingLine->inkBounds=missingLine->inkBounds.united(ink.path.controlPointRect());
    }
    return id;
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
        drawStraightImage(painter,graphic.bounds,palette.atlas,ImageInk::Symbol,graphic.raster);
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

// 对相接的 FSPT 空间边连续简化。reduceLOD 保留倒数第二个节点，最后一段单独保留。
static QPainterPath complexLineLod(const QPainterPath& source, double ratio, std::vector<int>* sourceIndices)
{
    if (source.elementCount() <= 5) return source;
    QPainterPath reduced;
    std::vector<double> points;
    std::vector<int> indices;
    QPoint lastPixel;
    const auto flush = [&] {
        const int n = int(points.size()/2);
        if (n >= 2) {
            std::vector<int> keep;
            if (n > 5) {
                keep = {0,n-2,n-1};
                DouglasPeucker(points.data(),0,n-2,2./ratio,&keep);
                std::sort(keep.begin(),keep.end());
            } else {
                for (int i=0; i<n; ++i) keep.push_back(i);
            }
            reduced.moveTo(points[0],points[1]);
            if (sourceIndices)
                sourceIndices->push_back(indices[0]);
            for (std::size_t i=1; i<keep.size(); ++i) {
                reduced.lineTo(points[2*keep[i]],points[2*keep[i]+1]);
                if (sourceIndices)
                    sourceIndices->push_back(indices[keep[i]]);
            }
        }
        points.clear();
        indices.clear();
    };
    for (int i=0; i<source.elementCount(); ++i) {
        const auto e = source.elementAt(i);
        const QPoint pixel(qRound(e.x*ratio),qRound(e.y*ratio));
        if (!points.empty() && pixel == lastPixel) continue;
        if (e.isMoveTo()) flush();
        if (!e.isMoveTo() && !e.isLineTo()) continue;
        points.push_back(e.x);
        points.push_back(e.y);
        if (sourceIndices)
            indices.push_back(i);
        lastPixel = pixel;
    }
    flush();
    return reduced;
}

// 在画法保留的两个端点之间找实际 FSPT 线上的标位。曲边简化可能使显示线偏离所属图幅。
static bool ownsBoundaryMark(const QPainterPath& coverage, const QPainterPath& source, int from, int to, QPointF mark)
{
    QPointF nearest = mark;
    double best = std::numeric_limits<double>::max();
    for (int i = from + 1; i <= to; ++i) {
        if (!source.elementAt(i).isLineTo())
            continue;
        const QPointF a = source.elementAt(i - 1), b = source.elementAt(i);
        const auto delta = b - a;
        const double lengthSquared = QPointF::dotProduct(delta, delta);
        const double t = lengthSquared > 0 ? std::clamp(QPointF::dotProduct(mark - a, delta) / lengthSquared, 0., 1.) : 0.;
        const auto candidate = a + delta * t;
        const auto difference = candidate - mark;
        const double distance = QPointF::dotProduct(difference, difference);
        if (distance < best) {
            best = distance;
            nearest = candidate;
        }
    }
    // 两个方向都测试，避免多边形恰好将数学边界判在外面。
    constexpr double epsilon = 1.e-5;
    return coverage.contains(nearest) || coverage.contains(nearest + QPointF(epsilon, 0)) ||
           coverage.contains(nearest - QPointF(epsilon, 0)) || coverage.contains(nearest + QPointF(0, epsilon)) ||
           coverage.contains(nearest - QPointF(0, epsilon));
}

// RenderFromHPGL 按整数百分之一毫米旋转折线，再按物理尺寸映射到像素。
// 圆弧由单独的 CI 操作生成，保留其曲线控制点。
static QPainterPath glHpglStroke(const QPainterPath& line, const QTransform& placement,
                                QPointF anchor, double radians, double pixelsPerMm)
{
    const auto cosine = std::cos(radians), sine = std::sin(radians);
    QPainterPath result;
    for (int k = 0; k < line.elementCount(); ++k) {
        const auto p = line.elementAt(k);
        if (!p.isLineTo() && !p.isMoveTo()) return placement.map(line);
        const auto x = std::round(p.x * 100.), y = std::round(p.y * 100.);
        const QPointF rotated(std::trunc(x*cosine - y*sine),std::trunc(x*sine + y*cosine));
        const auto vertex = anchor + rotated * (pixelsPerMm / 100.);
        if (p.isMoveTo()) result.moveTo(vertex);
        else result.lineTo(vertex);
    }
    return result;
}

void paintComplexLine(QPainter& painter, const Graphic& graphic, const Palette& palette,
                      const QPainterPath& source, const QRectF& clip, double pixelsPerMm, const QPainterPath* visibleSource,double symbolScale)
{
    // RenderLC 从 pivot 起排，周期是宽度加 origin.x - pivot.x。
    const double step = graphic.bounds.right() * pixelsPerMm;
    if (!(step > 0) || graphic.ink.isEmpty()) return;
    const auto ratio = painter.device()->devicePixelRatioF();
    std::vector<int> indices;
    const auto path = complexLineLod(source,ratio,visibleSource ? &indices : nullptr);
    const bool gl = painter.paintEngine()->type() == QPaintEngine::OpenGL2;
    const auto submit = [&](const QPainterPath& line, QColor color, double physicalWidth) {
        if (gl) {
            // RenderFromHPGL::Line 使用 GL_LINES，线端和斜笔画按设备的菱形覆盖规则取样。
            if (drawChartGlLines(painter,line,color,physicalWidth,0,1)) return;
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing,false);
            fillGlLineStrips(painter,line,color,physicalWidth/ratio);
            painter.restore();
        } else painter.strokePath(line,QPen(color,physicalWidth/ratio,Qt::SolidLine,Qt::FlatCap));
    };
    // 连续同色实线一次提交 GL_LINES。遇到填充、透明笔迹或线宽变化时先完成前面的绘制。
    QPainterPath pending;
    QColor pendingColor;
    double pendingWidth = 0;
    const auto flush = [&] {
        if (!pending.isEmpty()) submit(pending,pendingColor,pendingWidth);
        pending = QPainterPath{};
    };
    const auto stroke = [&](const QPainterPath& line, QColor color, double width, bool batchable = true) {
        if (!gl) { submit(line,color,width); return; }
        if (pendingColor != color || pendingWidth != width || !batchable) flush();
        if (!batchable) { submit(line,color,width); return; }
        pendingColor = color;
        pendingWidth = width;
        pending.addPath(line);
    };
    const auto box=graphic.inkBounds;
    double tailWidth=1.5; // draw_lc_poly 的初始 GL 线宽，完整图案会将其改为最后一笔的宽度。
    const double reach=std::hypot(std::max(std::abs(box.left()),std::abs(box.right())),
                                  std::max(std::abs(box.top()),std::abs(box.bottom()))) * pixelsPerMm + 2;
    const auto visible = clip.adjusted(-reach, -reach, reach, reach);
    for (int i = 1; i < path.elementCount(); ++i) {
        const auto element = path.elementAt(i);
        if (!element.isLineTo()) continue;
        const auto roundPixel = [ratio](QPointF p) {
            return QPointF(qRound(p.x()*ratio)/ratio,qRound(p.y()*ratio)/ratio);
        };
        const QLineF edge(roundPixel(path.elementAt(i-1)),roundPixel(element));
        const double length = edge.length();
        if (length == 0) continue;
        const int from = indices.empty() ? i-1 : indices[i-1], to = indices.empty() ? i : indices[i];
        const QPointF u = (edge.p2() - edge.p1()) / length;
        // 在直边参数上裁出可见区间，即使极长的边横贯一个像素窗口也不遍历整条边。
        const double mid = QPointF::dotProduct(visible.center() - edge.p1(), u);
        const double half = .5 * (std::abs(u.x()) * visible.width() + std::abs(u.y()) * visible.height());
        const double first = std::max(0., std::floor((mid - half) / step));
        const double last = std::min(length, mid + half);
        if (first * step > last) continue;
        const double radians = gl ? std::atan2(float(edge.dy()),float(edge.dx())) : std::atan2(u.y(),u.x());
        const double angle = radians * 180.0 / 3.141592653589793;
        // draw_lc_poly 的条件为 s + sym_len < seg_len，恰好一个周期也只画短线。
        const double count = std::max(0.,std::ceil(length / step)-1.);
        const double full = count * step;
        for (double repeat = first; repeat < count && repeat * step <= last; ++repeat) {
            const double d = repeat * step;
            const auto anchor = edge.p1() + u*d;
            QTransform placement;
            placement.translate(anchor.x(),anchor.y());
            placement.rotate(angle);
            placement.scale(pixelsPerMm*symbolScale,pixelsPerMm*symbolScale);
            for (const auto& ink : graphic.ink) {
                if (visibleSource) {
                    if (!ink.boundaryMarkX) continue;
                    const QLineF original(path.elementAt(i-1),element);
                    const auto mark = original.pointAt((d+*ink.boundaryMarkX*pixelsPerMm)/length);
                    if (!ownsBoundaryMark(*visibleSource,source,from,to,mark)) continue;
                }
                auto color = palette.colors.value(ink.color);
                if (!color.isValid()) continue;
                color.setAlphaF(1. - ink.transparency*.25);
                if (ink.centerline.isEmpty()) {
                    flush();
                    painter.fillPath(placement.map(ink.path),glChartColor(painter,color));
                }
                else {
                    const double pixelWidth = ink.penWidth * std::max(1.,std::floor(pixelsPerMm*ratio/5.));
                    if (gl) {
                        // RenderFromHPGL 以 256 归一化笔刷的 alpha，ST0 对应 255/256。
                        if (ink.transparency == 0) {
                            color = glChartColor(painter,color);
                            color.setAlphaF(255./256.);
                        } else color = QColor::fromRgbF(color.red()/256.,color.green()/256.,color.blue()/256.,
                                                       (4-ink.transparency)/4.);
                        stroke(glHpglStroke(ink.centerline,placement,anchor,radians,pixelsPerMm*symbolScale),color,pixelWidth,
                               ink.transparency == 0);
                    } else {
                        stroke(placement.map(ink.centerline),color,pixelWidth);
                    }
                }
            }
        }
        if (gl && full>0) tailWidth=graphic.ink.back().penWidth*std::max(1.,std::floor(pixelsPerMm*ratio/5.));
        if (!visibleSource && last >= full && length > full) {
            const auto color = palette.colors.value(graphic.ink.front().color);
            QPainterPath tail(edge.p1() + u * full);
            tail.lineTo(edge.p2());
            stroke(tail,gl ? glChartColor(painter,color) : color,gl ? tailWidth : 1.);
        }
    }
    flush();
}
}
