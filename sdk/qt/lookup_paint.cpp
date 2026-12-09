// 执行被选查找表行的显示指令。画布、离屏命中缓冲共用同一套真实墨迹。
#include "straight_image.h"
#include "lookup_graphics.h"
#include "../src/lookup_symbol_angle.h"
#include <enc/raster_symbol.h>
#include "gl_chart_color.h"
#include "gl_area_pattern.h"
#include "gl_line_style.h"
#include "lookup_text.h"
#include "../gl/point_instructions.h"
#include "../gl/chart_arc.h"
#include <QGuiApplication>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace enc::qt {

namespace {
struct Command {
    gl::PointCommand source;
    QString op;
    QStringList args;
};

// 参数中的带引号文本允许包含逗号。源库的少数记录额外含有一个闭括号。
const QVector<Command>& parse(const QString& input)
{
    thread_local QHash<QString,QVector<Command>> cache;
    const auto existing = cache.constFind(input);
    if (existing != cache.cend()) return existing.value();
    if (cache.size() >= 2048) cache.clear();
    QVector<Command> commands;
    for (auto source : gl::parsePointCommands(input.toStdString())) {
        Command command{std::move(source),{},{}};
        command.op=QString::fromStdString(command.source.op);
        for (const auto& arg:command.source.args) command.args.append(QString::fromStdString(arg));
        commands.append(std::move(command));
    }
    return cache.insert(input, std::move(commands)).value();
}

// TX/TE 的文字、单位、原生名称、偏移和字体均由 SDK 的同一个规则解释器求值。
QRectF paintText(QPainter* painter, const Command& command, const FeatureInfo& feature,
                 QPointF anchor, double pixelsPerMm, const lookup::Palette& palette, const QSet<int>& groups,
                 ChartTextSettings settings = {}, const QRectF* clip = nullptr, double measureRatio = 1., bool collision = false)
{
    const auto request=gl::pointText(command.source,feature,settings);
    if (!request || (!groups.contains(-1) && !groups.contains(request->group))) return {};
    const auto color=palette.colors.value(QString::fromStdString(request->colorName).left(5),QColor(Qt::black));
    if (!color.isValid()) return {};
    const LookupTextSpec spec{request->bodyPoints,request->weight,request->horizontal,request->vertical,
                              request->xOffset,request->yOffset};
    const double ratio = painter ? painter->device()->devicePixelRatioF() : measureRatio;
    const auto localClip = clip ? clip->translated(-anchor) : QRectF{};
    const auto run = lookupTextImage(QString::fromStdString(request->text),spec,color,pixelsPerMm*25.4,ratio,
                                     painter!=nullptr,clip ? &localClip : nullptr);
    const auto target = run.bounds.translated(anchor);
    if (painter && !run.image.isNull()) {
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        drawStraightImage(*painter,target,run.image,ImageInk::Text,{},run.textureExtent);
        painter->restore();
    }
    return collision ? run.collisionBounds.translated(anchor) : target;
}

// 按原版着色器在物理像素中心计算两层弧的透明度。点选复用同一入口，保留空心和扇区缺口。
void paintArc(QPainter& painter,const gl::lights::ArcLayout& arc,QPointF anchor,QRectF clip,QColor ink)
{
    const double ratio=painter.device()->devicePixelRatioF();
    const QPointF center=anchor*ratio;
    const QRectF physical(clip.topLeft()*ratio,clip.size()*ratio);
    const double reach=arc.radius+20.;
    const QRect bounds=physical.intersected(QRectF(center.x()-reach,center.y()-reach,2*reach,2*reach)).toAlignedRect();
    QImage ring(bounds.size(),QImage::Format_ARGB32_Premultiplied);
    constexpr double pi=3.14159265358979323846;
    const double start=arc.start*pi/180.,end=(arc.start+arc.sweep)*pi/180.;
    const auto opacity=[&](double d,double width) {
        const double outer=arc.radius+width*.5,inner=arc.radius-width*.5;
        if (d>outer || d<=inner-.9) return 0.;
        const double t=std::clamp((d>arc.radius ? outer-d : d-inner+.9)/.9,0.,1.);
        return t*t*(3.-2.*t);
    };
    for (int y=0;y<ring.height();++y) {
        auto* row=reinterpret_cast<QRgb*>(ring.scanLine(y));
        for (int x=0;x<ring.width();++x) {
            const auto delta=QPointF(bounds.left()+x+.5,bounds.top()+y+.5)-center;
            double angle=std::atan2(delta.x(),-delta.y());
            if (angle<0) angle+=2*pi;
            row[x]=0;
            if (!((angle>start && angle<end) || (end>2*pi && angle<end-2*pi))) continue;
            const double d=std::hypot(delta.x(),delta.y());
            const double color=opacity(d,arc.width),border=opacity(d,arc.border);
            row[x]=qRgba(qRound(color*ink.red()*255./256.),qRound(color*ink.green()*255./256.),
                         qRound(color*ink.blue()*255./256.),qRound((color+border*(1-color))*255));
        }
    }
    if (!ring.isNull()) {
        ring.setDevicePixelRatio(ratio);
        painter.drawImage(QPointF(bounds.topLeft())/ratio,ring);
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing,false);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    const auto relative=physical.translated(-center);
    gl::lights::arcDashes(arc,{relative.left(),relative.top(),relative.right(),relative.bottom()},
        [&](double x,double y,double from,double to) {
            const auto p=[&](double distance,double side) {
                return anchor+QPointF(x*distance-y*side,y*distance+x*side)/ratio;
            };
            const QPointF points[]{p(from,-1),p(to,-1),p(to,1),p(from,1)};
            painter.drawPolygon(points,4);
        });
    painter.restore();
}

// S-52 简单线的笔宽以 0.32 毫米为单位；虚线/点线段长与笔宽独立。
void paintLine(QPainter& painter, const QStringList& args, const QPainterPath& path,
               const lookup::Palette& palette, double pixelsPerMm, double displayPixelsPerMm, const GlLinePlacement* placement)
{
    if (args.size() < 3) return;
    const auto color = palette.colors.value(args[2],QColor(Qt::black));
    const double width = .32 * std::max(1.,args[1].toDouble());
    if (!color.isValid() || width <= 0) return;
    if (painter.paintEngine()->type() == QPaintEngine::OpenGL2) {
        Qt::PenStyle style = Qt::SolidLine;
        if (args[0] == "DASH") style = Qt::DashLine;
        else if (args[0] == "DOTT") style = Qt::DotLine;
        else if (args[0] != "SOLD") return;
        strokeGlCartographicLine(painter,path,glChartColor(painter,color),args[1].toDouble(),style,displayPixelsPerMm,nullptr,placement);
        return;
    }
    QPen pen(glChartColor(painter,color),width*pixelsPerMm,Qt::SolidLine,Qt::FlatCap,Qt::RoundJoin);
    if (args[0] == "DASH") pen.setDashPattern({3.6/width,1.8/width});
    else if (args[0] == "DOTT") pen.setDashPattern({.6/width,1.2/width});
    else if (args[0] != "SOLD") return;
    painter.strokePath(path,pen);
}
}

double LookupEngine::boundaryMarkReach(double pixelsPerMm) const
{
    const auto* graphic=displayGraphic(QStringLiteral("MARSYS51"),true);
    if (!graphic || pixelsPerMm<=0) return 0;
    double radius=0;
    for (const auto& ink : graphic->ink) if (ink.boundaryMarkX) {
        const auto box=ink.path.boundingRect();
        radius=std::max(radius,std::hypot(std::max(std::abs(box.left()-*ink.boundaryMarkX),
                                                   std::abs(box.right()-*ink.boundaryMarkX)),
                                          std::max(std::abs(box.top()),std::abs(box.bottom()))));
    }
    return radius>0 ? radius*pixelsPerMm+2 : 0;
}

void LookupEngine::drawBoundaryMarks(QPainter& painter, const QPainterPath& edges, const QPainterPath& visibleSource,
                                     const QRectF& screen, ColorScheme scheme, double pixelsPerMm) const
{
    if (const auto* graphic=displayGraphic(QStringLiteral("MARSYS51"),true))
        lookup::paintComplexLine(painter,*graphic,data_->palettes.at(std::size_t(scheme)),edges,screen,
                                 pixelsPerMm,&visibleSource);
}

void LookupEngine::drawBoundaryDashes(QPainter& painter, const QString& command, const QPainterPath& edges,
                                      const QPainterPath& owned, ColorScheme scheme,
                                      double displayPixelsPerMm) const
{
    for (const auto& op : parse(command)) {
        if (op.op != "LS" || op.args.size() != 3 || op.args[0] != "DASH") continue;
        const auto color = data_->palettes.at(std::size_t(scheme)).colors.value(op.args[2]);
        if (color.isValid())
            strokeGlCartographicLine(painter,edges,glChartColor(painter,color),op.args[1].toDouble(),
                                     Qt::DashLine,displayPixelsPerMm,&owned);
    }
}

void LookupEngine::draw(QPainter& painter, const QString& instructions, const FeatureInfo& feature,
                        const QPainterPath& path, QPointF anchor, const QRectF& clip, double dpi,
                        ColorScheme scheme, const QSet<int>& groups, const QPainterPath* visibleEdges,
                        double displayPixelsPerMm, std::optional<QPointF> patternOrigin, const QPainterPath* glDashEdges,
                        PaintPass pass,const QPainterPath* glSimpleEdges, const GlLinePlacement* placement,double symbolScale,bool sourceArea,
                        double arcWorldPixels,double arcDisplayMm) const
{
    if (!ready() || !std::isfinite(dpi) || dpi <= 0 || clip.isEmpty() || instructions.isEmpty()) return;
    const double scale = dpi / 25.4;
    const auto& palette = data_->palettes.at(std::size_t(scheme));
    const auto& edges = visibleEdges ? *visibleEdges : path;
    painter.save();
    painter.setClipRect(clip,Qt::IntersectClip);
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& cmd : parse(instructions)) {
        if (pass==PaintPass::PointSymbols && cmd.op!="SY") continue;
        const bool fill = cmd.op == "AC" || cmd.op == "AP";
        if ((pass == PaintPass::AreaFill && !fill) || ((pass == PaintPass::Details || pass == PaintPass::DetailsAndText) && fill)) continue;
        const auto& name = cmd.args.front();
        if (cmd.op == "AC") {
            const auto color = palette.colors.value(name,QColor(Qt::black));
            if (!color.isValid()) continue;
            // 固定版 RenderToGLAC 使用完整不透明度，包括实际表行 AC(TRFCF,3)。
            painter.fillPath(path,glChartColor(painter,color));
        } else if (cmd.op == "AP") {
            auto it = data_->patterns.constFind(name);
            if (it==data_->patterns.cend()) it=data_->patterns.constFind(QStringLiteral("QUESMRK1V"));
            if (it == data_->patterns.cend()) continue;
            if (painter.paintEngine()->type() == QPaintEngine::OpenGL2)
                lookup::paintGlAreaPattern(painter, it.value(), palette, path,
                    physicalPixelsPerMm(painter, displayPixelsPerMm), patternOrigin.value_or(QPointF{}));
            else
                lookup::paintPattern(painter,it.value(),palette,path,clip,scale);
        } else if (cmd.op == "CA") {
            if (const auto arc=gl::lights::parseArc(cmd.source.args)) {
                const double ratio=painter.device()->devicePixelRatioF();
                const double density=displayPixelsPerMm>0 ? displayPixelsPerMm : scale*ratio;
                const double widthMm=arcDisplayMm>0 ? arcDisplayMm : clip.width()*ratio/density;
                const int scamin=QString::fromStdString(std::string(feature.attribute("SCAMIN"))).toInt();
                const auto layout=gl::lights::layoutArc(*arc,density,widthMm,arcWorldPixels,scamin);
                paintArc(painter,layout,anchor,clip,palette.colors.value(QString::fromStdString(arc->color),Qt::black));
            }
        } else if (cmd.op == "LS") {
            const bool dash = glDashEdges && (name == "DASH" || name == "DOTT");
            paintLine(painter,cmd.args,glSimpleEdges ? *glSimpleEdges : dash ? *glDashEdges : edges,palette,scale,displayPixelsPerMm,placement);
        }
        else if (cmd.op == "LC") {
            if (const auto* graphic = displayGraphic(name,true))
                lookup::paintComplexLine(painter,*graphic,palette,edges,clip,
                    physicalPixelsPerMm(painter,displayPixelsPerMm)/painter.device()->devicePixelRatioF(),nullptr,symbolScale);
        } else if (cmd.op == "SY") {
            const auto* graphic = displayGraphic(name,false);
            if (!graphic) continue;
            if (!graphic->raster.isEmpty()) {
                const double ratio = painter.device()->devicePixelRatioF();
                const auto box = rasterSymbolBox(graphic->raster.width(),graphic->raster.height(),
                    graphic->rasterPivot.x(),graphic->rasterPivot.y(),dpi*ratio*symbolScale/96.);
                if (sourceArea) {
                    const auto bounds=path.boundingRect();
                    if (!rasterSymbolFitsArea(box,anchor.x()*ratio,anchor.y()*ratio,bounds.left()*ratio,bounds.top()*ratio,
                                              bounds.right()*ratio,bounds.bottom()*ratio)) continue;
                }
                painter.save();
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                drawStraightImage(painter,QRectF(anchor + QPointF(box.left,box.top)/ratio,
                    QSizeF(box.width,box.height)/ratio),palette.atlas,ImageInk::Symbol,graphic->raster);
                painter.restore();
            } else {
                lookup::paintGraphic(painter,*graphic,palette,anchor,scale*symbolScale,lookupSymbolAngle(feature,cmd.args.value(1).toStdString()));
            }
        } else if (cmd.op == "TX" || cmd.op == "TE") paintText(&painter,cmd,feature,anchor,scale,palette,groups,{},&clip);
    }
    painter.restore();
}

void LookupEngine::drawText(QPainter& painter,const QString& instructions,const FeatureInfo& feature,
                            QPointF anchor,const QRectF& clip,double dpi,ColorScheme scheme,
                            const QSet<int>& groups,ChartTextSettings settings) const
{
    if (!ready() || !std::isfinite(dpi) || dpi<=0 || clip.isEmpty()) return;
    painter.save();
    painter.setClipRect(clip,Qt::IntersectClip);
    for (const auto& command:parse(instructions))
        paintText(&painter,command,feature,anchor,dpi/25.4,data_->palettes.at(std::size_t(scheme)),groups,settings,&clip);
    painter.restore();
}

QRectF LookupEngine::textBounds(const QString& instruction, const FeatureInfo& feature, QPointF anchor,
                                double dpi, double ratio, const QSet<int>& groups,ChartTextSettings settings) const
{
    const auto& commands = parse(instruction);
    if (!ready() || commands.size() != 1) return {};
    return paintText(nullptr,commands.front(),feature,anchor,dpi/25.4,data_->palettes[0],groups,settings,nullptr,ratio,true);
}

double LookupEngine::margin96(const QString& instructions, const FeatureInfo& feature) const
{
    if (!ready()) return 0;
    double margin = 0;
    for (const auto& cmd : parse(instructions)) {
        const auto& args = cmd.args;
        double mm = 0;
        if (cmd.op == "SY" || cmd.op == "LC") {
            const auto* graphic = displayGraphic(args.front(),cmd.op=="LC");
            if (!graphic) continue;
            const auto& box = graphic->inkBounds;
            mm = std::hypot(std::max(std::abs(box.left()),std::abs(box.right())),
                            std::max(std::abs(box.top()),std::abs(box.bottom())));
        } else if (cmd.op=="CA") {
            if (const auto arc=gl::lights::parseArc(cmd.source.args)) {
                mm=std::max(arc->legsMm,arc->radiusMm)+.5*std::max(1,arc->width);
                margin=std::max(margin,mm*96./25.4+.5*arc->outlineWidth+2.);
            }
        } else if (cmd.op == "LS") mm = .16 * args.value(1).toDouble();
        else if (cmd.op == "TX" || cmd.op == "TE") {
            // 同一索引在切换单位与名称后继续使用；所有会改变字宽的设置都纳入外框。
            const bool height=std::any_of(args.begin(),args.end(),[](const QString& arg) {
                return arg.contains("HEIGHT") || arg.contains("VERCLR") || arg.contains("VERCCL") ||
                       arg.contains("VERCOP") || arg.contains("ELEVAT") || arg=="LITDSN01";
            });
            const bool national=cmd.op=="TX" && args.value(0)=="OBJNAM" && !feature.attribute("NOBJNM").empty();
            static const QSet<int> allGroups{-1};
            for (int feet=0;feet<=int(height);++feet) for (int local=0;local<=int(national);++local) {
                const ChartTextSettings settings{bool(feet),bool(local)};
                if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
                    const auto box=paintText(nullptr,cmd,feature,{},96./25.4,data_->palettes[0],allGroups,settings);
                    margin=std::max(margin,1.15*std::max({std::abs(box.left()),std::abs(box.right()),
                                                          std::abs(box.top()),std::abs(box.bottom())})+2);
                } else if (const auto request=gl::pointText(cmd.source,feature,settings)) {
                    mm=std::max(mm,request->bodyPoints*.351*(2.5*(request->text.size()+1)+
                        std::max(std::abs(request->xOffset),std::abs(request->yOffset))));
                }
            }
        }
        margin = std::max(margin, mm * 96 / 25.4);
    }
    return std::ceil(margin) + 1;
}
}
