// 从固定版本的桌面数据目录载入五张查找表和原始图形，保留同一对象类内的源次序。
#include "lookup_graphics.h"
#include <enc/qt/native_resources.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <algorithm>

namespace enc::qt {
namespace {
using namespace lookup;
// 每个配色读取自己的令牌值与含 alpha 的图集。缺少任一配色时不发布部分库。
void readColors(QXmlStreamReader& xml, const QDir& directory, std::array<Palette,3>& palettes)
{
    static const QStringList names{"DAY_BRIGHT","DUSK","NIGHT"};
    while (xml.readNextStartElement()) {
        const int index = names.indexOf(xml.attributes().value("name").toString());
        if (index < 0) { xml.skipCurrentElement(); continue; }
        auto& palette = palettes[std::size_t(index)];
        while (xml.readNextStartElement()) {
            const auto attrs = xml.attributes();
            if (xml.name() == QLatin1String("graphics-file")) {
                const auto name = attrs.value("name").toString();
                if (QFileInfo(name).fileName() == name) palette.atlas.load(directory.filePath(name));
            } else if (xml.name() == QLatin1String("color")) {
                palette.colors.insert(attrs.value("name").toString(), QColor(attrs.value("r").toInt(),
                                      attrs.value("g").toInt(), attrs.value("b").toInt()));
            }
            xml.skipCurrentElement();
        }
    }
}

// 既可将资源随应用放入 s57data，也可在启动时指定一份自己有权使用的桌面目录。
QString defaultDirectory()
{
    const auto selected = qEnvironmentVariable("ENC_S52_DATA_DIR");
    if (!selected.isEmpty()) return selected;
    const auto local = QDir(QCoreApplication::applicationDirPath()).filePath("s57data");
    if (QFileInfo::exists(QDir(local).filePath("chartsymbols.xml"))) return local;
#ifdef ENC_S52_DEFAULT_DATA_DIR
    return QString::fromUtf8(ENC_S52_DEFAULT_DATA_DIR);
#else
    return local;
#endif
}
}

std::filesystem::path portrayalDataDirectory()
{
    return std::filesystem::u8path(defaultDirectory().toUtf8().constData());
}

LookupEngine::LookupEngine(const QString& dataDirectory) : data_(std::make_unique<Data>())
{
    const QDir directory(dataDirectory);
    QFile file(directory.filePath("chartsymbols.xml"));
    if (dataDirectory.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        data_->error = QStringLiteral("无法打开显示资源 %1").arg(file.fileName());
        return;
    }
    QXmlStreamReader xml(&file);
    if (!xml.readNextStartElement() || xml.name() != QLatin1String("chartsymbols")) {
        data_->error = QStringLiteral("显示资源根节点无效：%1").arg(file.fileName());
        return;
    }
    while (xml.readNextStartElement()) {
        const QString section = xml.name().toString();
        if (section == "color-tables") readColors(xml, directory, data_->palettes);
        else if (section == "symbols" || section == "patterns" || section == "line-styles") {
            auto& bank = section == "symbols" ? data_->symbols : section == "patterns" ? data_->patterns : data_->lines;
            while (xml.readNextStartElement()) {
                lookup::Graphic graphic;
                const auto key = lookup::readGraphic(xml, graphic, &data_->missingLine);
                // BuildSymbol 将同名点符号替换为最后发布的定义。
                if (!key.isEmpty())
                    bank.insert(key, std::move(graphic));
            }
        } else xml.skipCurrentElement();
    }
    if (xml.hasError()) data_->error = xml.errorString();
    else if (std::any_of(data_->palettes.begin(), data_->palettes.end(), [](const auto& palette) {
            return palette.atlas.isNull() || palette.colors.isEmpty();
        })) data_->error = QStringLiteral("显示资源缺少日间、黄昏或夜间的色表或图集：%1").arg(directory.path());
    else if (data_->symbols.isEmpty() || data_->lines.isEmpty() || data_->patterns.isEmpty())
        data_->error = QStringLiteral("显示资源缺少查找表、点符号、线型或图案：%1").arg(file.fileName());
    if (!ready()) return;
    try {
        data_->rules=std::make_unique<enc::LookupRules>(std::filesystem::u8path(file.fileName().toUtf8().constData()));
    } catch (const std::exception& error) {
        data_->error=QString::fromUtf8(error.what());
        return;
    }
    for (const auto& rule:data_->rules->records())
        data_->qtRules.push_back({rule.rcid,rule.priority,rule.category,QString::fromStdString(rule.instruction)});
}

LookupEngine::~LookupEngine() = default;
bool LookupEngine::ready() const { return data_->error.isEmpty(); }
QString LookupEngine::error() const { return data_->error; }

const lookup::Graphic* LookupEngine::symbolGraphic(const QString& name) const
{
    const auto symbol = data_->symbols.constFind(name);
    return symbol == data_->symbols.cend() ? nullptr : &symbol.value();
}

const lookup::Graphic* LookupEngine::displayGraphic(const QString& name, bool line) const
{
    const auto key=name.left(8);
    if (line) {
        const auto it=data_->lines.constFind(key);
        return it!=data_->lines.cend() ? &it.value() : &data_->missingLine;
    }
    const auto* symbol=symbolGraphic(key);
    return symbol ? symbol : symbolGraphic(QStringLiteral("QUESMRK1"));
}

// 返回实际装载的公共查找表，供空间边优先级与原版保持一致。
const enc::LookupRules* LookupEngine::sourceRules() const { return data_->rules.get(); }

const LookupRule* LookupEngine::find(const FeatureInfo& feature, LookupTable table, bool fallback) const
{
    if (!ready()) return nullptr;
    const auto* rule=data_->rules->find(feature,static_cast<enc::LookupTable>(table),fallback);
    return rule ? &data_->qtRules.at(std::size_t(rule-data_->rules->records().data())) : nullptr;
}

const LookupEngine& lookupEngine()
{
    static const LookupEngine shared(defaultDirectory());
    return shared;
}

QString expandLookupInstructions(const QString& input, const std::function<QString(QString)>& resolve)
{
    if (!input.contains("CS(")) return input;
    QStringList expanded;
    for (const auto& command : input.split(';',Qt::SkipEmptyParts)) {
        const auto op = command.trimmed();
        if (!op.startsWith("CS(")) expanded.append(op);
        else {
            // 桌面表少数历史记录缺闭括号，保留下一条以分号分隔的指令。
            const QString procedure = op.mid(3).section(')',0,0).trimmed();
            const auto replacement = resolve(procedure);
            if (!replacement.isEmpty()) expanded.append(replacement);
        }
    }
    return expanded.join(';');
}
}
