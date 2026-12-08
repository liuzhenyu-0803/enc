// 执行被选查找表行的显示指令。画布、离屏命中缓冲共用同一套真实墨迹。
#include "straight_image.h"
#include "lookup_graphics.h"
#include <enc/raster_symbol.h>
#include "gl_chart_color.h"
#include "gl_area_pattern.h"
#include "gl_line_style.h"
#include "lookup_text.h"
#include "nav_parts.h"
#include <QGuiApplication>
#include <QPainter>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace enc::qt {

namespace {
struct Command {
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
    for (auto word : input.split(';', Qt::SkipEmptyParts)) {
        word = word.trimmed();
        if (word.size() < 4 || word[2] != '(') continue;
        Command command{word.left(2), {}};
        bool quoted = false;
        QString field;
        for (int i = 3; i < word.size(); ++i) {
            const auto ch = word[i];
            if (ch == '\'') quoted = !quoted;
            if (!quoted && ch == ')') break;
            if (!quoted && ch == ',') {
                command.args.append(field.trimmed());
                field.clear();
            } else field += ch;
        }
        command.args.append(field.trimmed());
        commands.append(std::move(command));
    }
    return cache.insert(input, std::move(commands)).value();
}

// 引号表示字符串常量；否则读取原始字段。支持显示表内 $JUSTH=3 形式的默认值。
QString attribute(const FeatureInfo& feature, const QString& key)
{
    if (key == "LITDSN01" && feature.objectClass == "LIGHTS") return nav::lightChartText(feature);
    if (key.startsWith('\'') && key.endsWith('\'')) return key.mid(1, key.size() - 2);
    const int separator = key.indexOf('=');
    const auto name = key.left(separator);
    const auto raw = feature.attribute(name.toStdString());
    auto result = QString::fromUtf8(raw.data(), static_cast<int>(raw.size()));
    if (name == "OBJNAM" && result.isEmpty()) {
        if (!feature.name.empty()) result = QString::fromStdString(feature.name);
        else {
            const auto national = feature.attribute("NOBJNM");
            result = QString::fromUtf8(national.data(),int(national.size()));
        }
    }
    if (result.isEmpty() && separator >= 0) return key.mid(separator + 1);
    if (name == "NATSUR") {
        // OpenCPN 5.14.2 的 NATSUR 显示字典保留列表顺序及无法识别的项。
        static const QHash<int,QString> names{{1,"mud"},{2,"clay"},{3,"silt"},{4,"sand"},
            {5,"stone"},{6,"gravel"},{7,"pebbles"},{8,"cobbles"},{9,"rock"},{11,"lava"},
            {14,"coral"},{17,"shells"},{18,"boulder"},{51,"Wd"},{56,"Bo"}};
        QStringList values;
        for (const auto& item : result.split(',',Qt::SkipEmptyParts))
            values.append(names.value(item.toInt(),QStringLiteral("unk")));
        return values.join(',');
    }
    return result;
}

// 数值指令既接受常量也接受要素属性，调用方可选择缺省值。
double number(const FeatureInfo& feature, const QString& input, double fallback = 0)
{
    bool ok = false;
    const auto literal = input.toDouble(&ok);
    if (ok && std::isfinite(literal)) return literal;
    const auto value = attribute(feature, input).toDouble(&ok);
    return ok && std::isfinite(value) ? value : fallback;
}

// 安全解释显示表中的 %s、%d、%n.mlf；缺少任意参数只跳过这一条文字。
QString formatText(const Command& command, const FeatureInfo& feature)
{
    const auto& args = command.args;
    if (command.op == "TX") return attribute(feature, args[0]);
    QString format = attribute(feature, args[0]);
    const auto keys = attribute(feature, args[1]).split(',');
    static const QRegularExpression conversion("%(0?)([0-9]*)(?:\\.([0-9]+))?l?([sdf])");
    auto matches = conversion.globalMatch(format);
    int which = 0, cursor = 0;
    QString result;
    while (matches.hasNext()) {
        const auto m = matches.next();
        if (which >= keys.size()) return {};
        QString value = attribute(feature, keys[which++].trimmed());
        if (value.isEmpty()) return {};
        const auto type = m.captured(4);
        if (type != "s") {
            bool ok = false;
            if (type == "f") {
                const auto numeric = value.toDouble(&ok);
                if (!std::isfinite(numeric)) return {};
                value = QString::number(numeric, 'f', std::min(12,m.captured(3).toInt()));
            } else value = QString::number(value.toLongLong(&ok));
            if (!ok) return {};
        }
        const auto width = std::min(64, m.captured(2).toInt());
        value = value.rightJustified(width, m.captured(1).isEmpty() ? ' ' : '0');
        result += format.mid(cursor, m.capturedStart() - cursor) + value;
        cursor = m.capturedEnd();
    }
    return which == keys.size() ? result + format.mid(cursor) : QString();
}

// OpenCPN 的 RenderT_All 将整条 TX/TE 交给 RenderText，SPACE 不触发重新断行。
QRectF paintText(QPainter* painter, const Command& command, const FeatureInfo& feature,
                 QPointF anchor, double pixelsPerMm, const lookup::Palette& palette, const QSet<int>& groups,
                 const QRectF* clip = nullptr, double measureRatio = 1., bool collision = false)
{
    const auto& args = command.args;
    const int pos = command.op == "TE" ? 2 : 1;
    if (args.size() < pos + 8 || (!groups.contains(-1) && !groups.contains(args[pos+7].toInt()))) return {};
    const auto text = formatText(command,feature);
    const auto color = palette.colors.value(args[pos+6]);
    if (text.isEmpty() || !color.isValid()) return {};
    const auto chars = attribute(feature,args[pos+3]);
    if (chars.size() < 4) return {};
    const LookupTextSpec spec{std::clamp(chars.mid(3).toInt(),1,100),chars[1].digitValue(),
                              int(number(feature,args[pos],3)),int(number(feature,args[pos+1],1)),
                              int(number(feature,args[pos+4])),int(number(feature,args[pos+5]))};
    const double ratio = painter ? painter->device()->devicePixelRatioF() : measureRatio;
    QRectF bounds;
    if (painter) {
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
    }
    for (const auto& line : text.split('\n')) {
        const auto localClip = clip ? clip->translated(-anchor) : QRectF{};
        const auto run = lookupTextImage(line,spec,color,pixelsPerMm*25.4,ratio,painter,clip ? &localClip : nullptr);
        const auto target = run.bounds.translated(anchor);
        bounds = bounds.united(collision ? run.collisionBounds.translated(anchor) : target);
        if (painter && !run.image.isNull()) drawStraightImage(*painter, target, run.image, ImageInk::Text);
        anchor.ry() += run.bounds.height();
    }
    if (painter) painter->restore();
    return bounds;
}

// S-52 简单线的笔宽以 0.32 毫米为单位；虚线/点线段长与笔宽独立。
void paintLine(QPainter& painter, const QStringList& args, const QPainterPath& path,
               const lookup::Palette& palette, double pixelsPerMm, double displayPixelsPerMm, const GlLinePlacement* placement)
{
    if (args.size() < 3) return;
    const auto color = palette.colors.value(args[2]);
    const double width = .32 * args[1].toDouble();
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

bool LookupEngine::acceptsEncodedInstructions(const QString& input) const
{
    if (!ready() || input.isEmpty() || input.size()>2048) return false;
    // 有界文字语法允许引号内的单个参数组，命令段完整关闭；不会将源文本传给脚本或 printf。
    static const QRegularExpression word("^(SY|LC|LS|AC|AP|TX|TE)\\((?:[A-Za-z0-9_$., =+%-]|'[^'();\\x00-\\x1f]{0,128}')+\\)$");
    const auto words = input.split(';',Qt::SkipEmptyParts);
    if (words.isEmpty() || words.size()>24) return false;
    for (const auto& part : words)
        if (!word.match(part.trimmed()).hasMatch()) return false;
    const auto& colors = data_->palettes[0].colors;
    for (const auto& cmd : parse(input)) {
        const auto& args = cmd.args;
        const auto& id = args.front();
        if (cmd.op == "SY") {
            if (args.size()>2 || !symbolGraphic(id)) return false;
            if (args.size()==2) {
                bool numeric = false;
                const auto angle = args[1].toDouble(&numeric);
                if (!(numeric && std::isfinite(angle)) && args[1] != "ORIENT") return false;
            }
        } else if (cmd.op == "LC") {
            if (args.size()!=1 || !data_->lines.contains(id)) return false;
        } else if (cmd.op == "AP") {
            if (args.size()!=1 || !data_->patterns.contains(id)) return false;
        } else if (cmd.op == "AC") {
            if (args.size()>2 || !colors.contains(id)) return false;
            if (args.size()==2 && (args[1].size()!=1 || !QString("01234").contains(args[1]))) return false;
        } else if (cmd.op == "LS") {
            if (args.size()!=3 || (id!="SOLD" && id!="DASH" && id!="DOTT") || !colors.contains(args[2])
                || args[1].size()!=1 || !QString("123456789").contains(args[1])) return false;
        } else {
            const int pos = cmd.op == "TX" ? 1 : 2;
            if (args.size()!=pos+8 || !colors.contains(args[pos+6])) return false;
            static const QRegularExpression chars("^'[12][456][12][0-9]{1,2}'$");
            if (!chars.match(args[pos+3]).hasMatch()) return false;
            for (int i : {0,1,2,4,5,7}) {
                bool valid = false;
                const int n = args[pos+i].toInt(&valid);
                if (!valid || std::abs(double(n))>99) return false;
            }
        }
    }
    return true;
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
                        PaintPass pass,const QPainterPath* glSimpleEdges, const GlLinePlacement* placement) const
{
    if (!ready() || !std::isfinite(dpi) || dpi <= 0 || clip.isEmpty() || instructions.isEmpty()) return;
    const double scale = dpi / 25.4;
    const auto& palette = data_->palettes.at(std::size_t(scheme));
    const auto& edges = visibleEdges ? *visibleEdges : path;
    painter.save();
    painter.setClipRect(clip,Qt::IntersectClip);
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& cmd : parse(instructions)) {
        const bool fill = cmd.op == "AC" || cmd.op == "AP";
        if ((pass == PaintPass::AreaFill && !fill) || (pass == PaintPass::Details && fill)) continue;
        const auto& name = cmd.args.front();
        if (cmd.op == "AC") {
            auto color = palette.colors.value(name);
            if (!color.isValid()) continue;
            color.setAlphaF(1 - .25*std::clamp(cmd.args.value(1).toInt(),0,4));
            painter.fillPath(path,glChartColor(painter,color));
        } else if (cmd.op == "AP") {
            const auto it = data_->patterns.constFind(name);
            if (it == data_->patterns.cend()) continue;
            if (painter.paintEngine()->type() == QPaintEngine::OpenGL2)
                lookup::paintGlAreaPattern(painter, it.value(), palette, path,
                    physicalPixelsPerMm(painter, displayPixelsPerMm), patternOrigin.value_or(QPointF{}));
            else
                lookup::paintPattern(painter,it.value(),palette,path,clip,scale);
        } else if (cmd.op == "LS") {
            const bool dash = glDashEdges && (name == "DASH" || name == "DOTT");
            paintLine(painter,cmd.args,glSimpleEdges ? *glSimpleEdges : dash ? *glDashEdges : edges,palette,scale,displayPixelsPerMm,placement);
        }
        else if (cmd.op == "LC") {
            if (const auto* graphic = displayGraphic(name,true))
                lookup::paintComplexLine(painter,*graphic,palette,edges,clip,
                    physicalPixelsPerMm(painter,displayPixelsPerMm)/painter.device()->devicePixelRatioF());
        } else if (cmd.op == "SY") {
            const auto* graphic = displayGraphic(name,false);
            if (!graphic) continue;
            if (!graphic->raster.isEmpty()) {
                const double ratio = painter.device()->devicePixelRatioF();
                const auto box = rasterSymbolBox(graphic->raster.width(),graphic->raster.height(),
                    graphic->rasterPivot.x(),graphic->rasterPivot.y(),dpi*ratio/96.);
                painter.save();
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                drawStraightImage(painter,QRectF(anchor + QPointF(box.left,box.top)/ratio,
                    QSizeF(box.width,box.height)/ratio),palette.atlas,ImageInk::Symbol,graphic->raster);
                painter.restore();
            } else {
                lookup::paintGraphic(painter,*graphic,palette,anchor,scale,number(feature,cmd.args.value(1)));
            }
        } else if (cmd.op == "TX" || cmd.op == "TE") paintText(&painter,cmd,feature,anchor,scale,palette,groups,&clip);
    }
    painter.restore();
}

QRectF LookupEngine::textBounds(const QString& instruction, const FeatureInfo& feature, QPointF anchor,
                                double dpi, double ratio, const QSet<int>& groups) const
{
    const auto& commands = parse(instruction);
    if (!ready() || commands.size() != 1) return {};
    return paintText(nullptr,commands.front(),feature,anchor,dpi/25.4,data_->palettes[0],groups,nullptr,ratio,true);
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
        } else if (cmd.op == "LS") mm = .16 * args.value(1).toDouble();
        else if (cmd.op == "TX" || cmd.op == "TE") {
            const int pos = cmd.op == "TX" ? 1 : 2;
            if (args.size() < pos + 8) continue;
            if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
                static const QSet<int> allGroups{-1};
                const auto box = paintText(nullptr,cmd,feature,{},96./25.4,data_->palettes[0],allGroups);
                // 添加字号取整和字形 hinting 在设备 DPI 改变时的余量。
                margin = std::max(margin,1.15 * std::max({std::abs(box.left()),std::abs(box.right()),
                                                           std::abs(box.top()),std::abs(box.bottom())}) + 2);
                continue;
            }
            const auto text = formatText(cmd,feature);
            if (text.isEmpty()) continue;
            const auto body = attribute(feature,args[pos+3]).mid(3).toInt() * .351;
            // 索引在非 GUI 线程也能建立。保守计入宽字符、换行、体宽和偏移，不依赖活动字体设备。
            mm = body * (2.5*(text.size()+1) + std::max(std::abs(number(feature,args[pos+4])),
                                                         std::abs(number(feature,args[pos+5]))));
        }
        margin = std::max(margin, mm * 96 / 25.4);
    }
    return std::ceil(margin) + 1;
}
}
