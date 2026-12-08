// 从固定版本的桌面数据目录载入五张查找表和原始图形，保留同一对象类内的源次序。
#include "lookup_graphics.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <algorithm>

namespace enc::qt {
namespace {
using namespace lookup;
using Tables = std::array<QHash<QString,QVector<RuleEntry>>,5>;

// 严格区分分类表及几何，空指令同样是一条有效查找结果。
void readLookups(QXmlStreamReader& xml, Tables& tables)
{
    static const QStringList names{"Simplified","Paper","Lines","Plain","Symbolized"};
    static const QStringList priorities{"No data","Group 1","Area 1","Area 2","Point Symbol",
                                        "Line Symbol","Area Symbol","Routing","Hazards","Mariners"};
    static const QStringList categories{"Displaybase","Standard","Other","Mariners"};
    std::array<QHash<int,QString>,5> owners;
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("lookup")) { xml.skipCurrentElement(); continue; }
        const auto key = xml.attributes().value("name").toString();
        RuleEntry entry;
        entry.rule.rcid = xml.attributes().value("RCID").toInt();
        entry.sequence = xml.attributes().value("id").toInt();
        int table = -1;
        while (xml.readNextStartElement()) {
            const QString field = xml.name().toString();
            const auto value = xml.readElementText();
            if (field == "table-name") table = names.indexOf(value);
            else if (field == "disp-prio") entry.rule.priority = priorities.indexOf(value);
            else if (field == "display-cat") {
                const int category = categories.indexOf(value);
                entry.rule.category = category < 0 ? 2 : category;
            } else if (field == "instruction") entry.rule.instruction = value;
            else if (field == "attrib-code" && value.size() >= 6) {
                entry.predicates.append(qMakePair(value.left(6).toStdString(), value.mid(6)));
            }
        }
        if (table >= 0 && !key.isEmpty() && entry.rule.priority >= 0) {
            auto& groups = tables[std::size_t(table)];
            auto& owner = owners[std::size_t(table)];
            // BuildLookup 在整张表内以 RCID 替换，桌面扩展有跨对象类覆盖的实例。
            const auto previous = owner.constFind(entry.rule.rcid);
            if (previous != owner.cend()) {
                auto bucket = groups.find(previous.value());
                auto& old = bucket.value();
                old.erase(std::find_if(old.begin(), old.end(), [&](const RuleEntry& r) {
                    return r.rule.rcid == entry.rule.rcid;
                }));
                if (old.isEmpty()) groups.erase(bucket);
            }
            owner.insert(entry.rule.rcid, key);
            auto& records = groups[key];
            // wxSortedArray::Add 以 lower_bound 插入，相同属性数与 id 时后定义行在先。
            auto position = std::lower_bound(records.begin(), records.end(), entry, [](const auto& a, const auto& b) {
                if (a.predicates.size() != b.predicates.size()) return a.predicates.size() > b.predicates.size();
                return a.sequence < b.sequence;
            });
            records.insert(position, std::move(entry));
        }
    }
}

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

// OpenCPN 的 SENC 把列表与文本都作为字符串比较，编码整数已由 GDAL 转为十进制。
bool matches(const FeatureInfo& feature, const QPair<std::string,QString>& predicate)
{
    const auto& expected = predicate.second;
    // 5.14.2 的问号分支即使缺属性也不增加匹配数。保留这个版本的实际选择。
    if (expected.startsWith('?')) return false;
    const auto raw = feature.attribute(predicate.first);
    if (!raw.data()) return false;
    if (expected.isEmpty() || expected.startsWith(' ')) return true;
    const auto actual = QString::fromUtf8(raw.data(), static_cast<int>(raw.size()));
    // 五张固定表中 BURDEP 是唯一带数值常量的浮点谓词，源程序将表值读作 float。
    if (predicate.first == "BURDEP") {
        bool number = false, constant = false;
        const auto value = actual.toDouble(&number);
        const auto reference = expected.toFloat(&constant);
        return number && constant && value == reference;
    }
    return actual == expected;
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
        if (section == "lookups") readLookups(xml, data_->tables);
        else if (section == "color-tables") readColors(xml, directory, data_->palettes);
        else if (section == "symbols" || section == "patterns" || section == "line-styles") {
            auto& bank = section == "symbols" ? data_->symbols : section == "patterns" ? data_->patterns : data_->lines;
            while (xml.readNextStartElement()) {
                lookup::Graphic graphic;
                const auto key = lookup::readGraphic(xml, graphic);
                const auto duplicate = bank.constFind(key);
                // 同名海上矢量和桌面彩色位图同时存在时，保留带物理尺寸和色名的矢量。
                // 例如 TOWERS01 的位图覆盖会将普通塔误着为显著物标的黑色。
                if (!key.isEmpty() && !(duplicate != bank.cend() && !duplicate->ink.isEmpty() && graphic.ink.isEmpty()))
                    bank.insert(key, std::move(graphic));
            }
        } else xml.skipCurrentElement();
    }
    if (xml.hasError()) data_->error = xml.errorString();
    else if (std::any_of(data_->palettes.begin(), data_->palettes.end(), [](const auto& palette) {
            return palette.atlas.isNull() || palette.colors.isEmpty();
        })) data_->error = QStringLiteral("显示资源缺少日间、黄昏或夜间的色表或图集：%1").arg(directory.path());
    else if (data_->symbols.isEmpty() || data_->lines.isEmpty() || data_->patterns.isEmpty() ||
             std::any_of(data_->tables.begin(), data_->tables.end(), [](const auto& table) { return table.isEmpty(); }))
        data_->error = QStringLiteral("显示资源缺少查找表、点符号、线型或图案：%1").arg(file.fileName());
    if (!ready()) return;
    lookup::supplementGraphics(data_->symbols,data_->lines,data_->palettes[0]);
    lookup::restoreEmptyTiles(data_->symbols,{"BCNSTK82","BCNSTK83","TOPSHPD5"},data_->palettes);
    lookup::restoreEmptyTiles(data_->patterns,{"CROSSX01","CROSSX02"},data_->palettes);
    for (const auto& table : data_->tables)
        for (const auto& records : table)
            for (const auto& row : records)
                for (const auto& word : row.rule.instruction.split(';',Qt::SkipEmptyParts)) {
                    const auto name = word.mid(3).section(',',0,0).section(')',0,0).trimmed();
                    if (word.startsWith("SY(") && !symbolGraphic(name)) data_->unavailableSymbols.insert(name);
                    if (word.startsWith("LC(") && !data_->lines.contains(name)) data_->unavailableLines.insert(name);
                }
}

LookupEngine::~LookupEngine() = default;
bool LookupEngine::ready() const { return data_->error.isEmpty(); }
QString LookupEngine::error() const { return data_->error; }

const lookup::Graphic* LookupEngine::symbolGraphic(const QString& name) const
{
    auto symbol = data_->symbols.constFind(name);
    if (symbol == data_->symbols.cend()) {
        // 固定 XML 中存在 NEWOBJ 01 和 TOWERS74| 等标点差异。仅修复可对到同名资源的记录。
        QString normalized = name.toUpper();
        if (normalized == "NEWOBJ 01") normalized = "NEWOBJ01";
        if (normalized == "TOWERS74|") normalized = "TOWERS74";
        // CATROS=10 是 DGPS 基准站，附册 RN587 明确给出符号 DRFSTA01。
        if (normalized == "DGPS01DRFSTA01") normalized = "DRFSTA01";
        // RCID 93804 指明锥形、水平红上绿下；图集 BOYCON79 的轮廓与上下两色吻合。
        if (normalized == "BOYSPH79") normalized = "BOYCON79";
        symbol = data_->symbols.constFind(normalized);
    }
    return symbol == data_->symbols.cend() ? nullptr : &symbol.value();
}

const lookup::Graphic* LookupEngine::displayGraphic(const QString& name, bool line) const
{
    // 仅对当前库确实引用却没有提供的原图显示问号图示，避免将已知数据问题静默处理成空白。
    if (!line) return symbolGraphic(data_->unavailableSymbols.contains(name) ? QStringLiteral("QUESMRK1") : name);
    const auto found = data_->lines.constFind(data_->unavailableLines.contains(name) ? QStringLiteral("QUESMRK1") : name);
    return found == data_->lines.cend() ? nullptr : &found.value();
}

const LookupRule* LookupEngine::find(const FeatureInfo& feature, LookupTable table, bool fallback) const
{
    if (!ready()) return nullptr;
    const auto& rows = data_->tables.at(std::size_t(table));
    auto it = rows.constFind(QString::fromStdString(feature.objectClass));
    if (it == rows.cend() && fallback) it = rows.constFind("######");
    if (it == rows.cend()) return nullptr;
    const LookupRule* defaultRule = nullptr;
    for (const auto& entry : it.value()) {
        if (entry.predicates.isEmpty()) {
            if (!defaultRule) defaultRule = &entry.rule;
        } else if (std::all_of(entry.predicates.cbegin(), entry.predicates.cend(),
                               [&](const auto& predicate) { return matches(feature, predicate); })) {
            return &entry.rule;
        }
    }
    // FindBestLUP 的非严格模式在缺省行也不存在时保留该类的第一行。
    return defaultRule ? defaultRule : &it.value().front().rule;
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
