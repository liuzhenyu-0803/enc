// 执行被选查找表行的显示指令。画布、离屏命中缓冲共用同一套真实墨迹。
#include "lookup_graphics.h"
#include <QFontMetricsF>
#include "gpu_text.h"
#include <QGuiApplication>
#include <QPaintEngine>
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
        static const QStringList codes{"","M","Cy","Si","S","St","G","P","Cb","R","","R","","","Co","","","Sh","R"};
        QStringList values;
        for (const auto& item : result.split(',',Qt::SkipEmptyParts)) {
            const auto abbreviation = codes.value(item.toInt());
            if (!abbreviation.isEmpty()) values.append(abbreviation);
        }
        return values.join(' ');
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

// SPACE=3 每行以八个字符为限，单个完整词不会被拆开。
QStringList linesOf(const QString& value, bool wrap)
{
    if (!wrap) return value.split('\n');
    QStringList lines;
    for (const auto& source : value.split('\n')) {
        QString current;
        for (const auto& word : source.split(' ', Qt::SkipEmptyParts)) {
            if (!current.isEmpty() && current.size() + word.size() + 1 > 8) {
                lines.append(current);
                current.clear();
            }
            if (!current.isEmpty()) current += ' ';
            current += word;
        }
        lines.append(current);
    }
    return lines;
}

// 字体指定的是大写字母高度，使用实际字体度量校正 Qt 的 em 字号。
QRectF paintText(QPainter* painter, const Command& command, const FeatureInfo& feature,
                 QPointF anchor, double pixelsPerMm, const lookup::Palette& palette, const QSet<int>& groups,
                 const QRectF* clip = nullptr)
{
    const auto& args = command.args;
    const int pos = command.op == "TE" ? 2 : 1;
    if (args.size() < pos + 8 || (!groups.contains(-1) && !groups.contains(args[pos+7].toInt()))) return {};
    const auto text = formatText(command,feature);
    const auto color = palette.colors.value(args[pos+6]);
    if (text.isEmpty() || !color.isValid()) return {};
    const auto chars = attribute(feature,args[pos+3]);
    if (chars.size() < 4) return {};
    const auto body = std::clamp(chars.mid(3).toInt(),1,100) * .351 * pixelsPerMm;
    QFont font("Arial");
    font.setWeight(chars[1] == '6' ? QFont::Bold : chars[1] == '4' ? QFont::Light : QFont::Normal);
    font.setItalic(chars[2]=='2');
    font.setPixelSize(100);
    const auto cap = QFontMetricsF(font).capHeight();
    font.setPixelSize(std::max(1,qRound(body * 100 / std::max(1.,cap))));
    const QFontMetricsF metrics(font);
    const auto lines = linesOf(text, int(number(feature,args[pos+2],2)) == 3);
    const auto horizontal = int(number(feature,args[pos],3)), vertical = int(number(feature,args[pos+1],1));
    anchor += QPointF(number(feature,args[pos+4]), number(feature,args[pos+5])) * body;
    const double height = metrics.capHeight() + (lines.size()-1) * metrics.lineSpacing();
    double baseline = anchor.y() + metrics.capHeight() - (vertical == 1 ? height : vertical == 2 ? height/2 : 0);
    QRectF bounds;
    // 避免为屏外标签生成 OpenGL 纹理。普通绘制和点选缓冲直接使用 Qt 原有的裁剪。
    const bool clipLabels = painter && clip && painter->paintEngine()->type() == QPaintEngine::OpenGL2 &&
                            painter->worldTransform().type() <= QTransform::TxTranslate;
    const qreal padding = clipLabels ? 3. + 1. / painter->device()->devicePixelRatioF() : 0.;
    if (painter) {
        painter->save();
        painter->setFont(font);
        painter->setPen(color);
    }
    for (const auto& line : lines) {
        const double width = metrics.horizontalAdvance(line);
        const double x = anchor.x() - (horizontal == 2 ? width : horizontal == 1 ? width/2 : 0);
        const QPointF origin(x,baseline);
        if (!painter) {
            bounds = bounds.united(metrics.boundingRect(line).translated(origin));
        } else if (!clipLabels || clip->contains(origin) ||
                   clip->intersects(metrics.boundingRect(line).translated(origin)
                                    .adjusted(-padding,-padding,padding,padding))) {
            // 锚点的候选范围包含四个方向；排字后只提交伸入视口的行，留出取整和字形纹理边距。
            drawChartLabel(*painter, origin, line);
        }
        baseline += metrics.lineSpacing();
    }
    if (painter) painter->restore();
    return bounds;
}

// S-52 简单线的笔宽以 0.32 毫米为单位；虚线/点线段长与笔宽独立。
void paintLine(QPainter& painter, const QStringList& args, const QPainterPath& path,
               const lookup::Palette& palette, double pixelsPerMm)
{
    if (args.size() < 3) return;
    const auto color = palette.colors.value(args[2]);
    const double width = .32 * args[1].toDouble();
    if (!color.isValid() || width <= 0) return;
    QPen pen(color,width*pixelsPerMm,Qt::SolidLine,Qt::FlatCap,Qt::RoundJoin);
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

void LookupEngine::draw(QPainter& painter, const QString& instructions, const FeatureInfo& feature,
                        const QPainterPath& path, QPointF anchor, const QRectF& clip, double dpi,
                        ColorScheme scheme, const QSet<int>& groups, const QPainterPath* visibleEdges) const
{
    if (!ready() || !std::isfinite(dpi) || dpi <= 0 || clip.isEmpty() || instructions.isEmpty()) return;
    const double scale = dpi / 25.4;
    const auto& palette = data_->palettes.at(std::size_t(scheme));
    const auto& edges = visibleEdges ? *visibleEdges : path;
    painter.save();
    painter.setClipRect(clip,Qt::IntersectClip);
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& cmd : parse(instructions)) {
        const auto& name = cmd.args.front();
        if (cmd.op == "AC") {
            auto color = palette.colors.value(name);
            if (!color.isValid()) continue;
            color.setAlphaF(1 - .25*std::clamp(cmd.args.value(1).toInt(),0,4));
            painter.fillPath(path,color);
        } else if (cmd.op == "AP") {
            const auto it = data_->patterns.constFind(name);
            if (it != data_->patterns.cend()) lookup::paintPattern(painter,it.value(),palette,path,clip,scale);
        } else if (cmd.op == "LS") paintLine(painter,cmd.args,edges,palette,scale);
        else if (cmd.op == "LC") {
            if (const auto* graphic = displayGraphic(name,true))
                lookup::paintComplexLine(painter,*graphic,palette,edges,clip,scale);
        } else if (cmd.op == "SY") {
            if (const auto* graphic = displayGraphic(name,false))
                lookup::paintGraphic(painter,*graphic,palette,anchor,scale,number(feature,cmd.args.value(1)));
        } else if (cmd.op == "TX" || cmd.op == "TE") paintText(&painter,cmd,feature,anchor,scale,palette,groups,&clip);
    }
    painter.restore();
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
