// 将外部生成的属性组合送入 SDK 的实际查找入口。期望 RCID 只保留在 Python 端。
#include "../sdk/qt/lookup_engine.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <cstdio>

// 标准输入是一批对象与属性，标准输出按原顺序给出匹配 RCID。图形资源取自指定目录。
int main(int argc, char** argv)
{
    QCoreApplication app(argc,argv);
    if (app.arguments().size() != 2) return 2;
    const enc::qt::LookupEngine engine(app.arguments().at(1));
    if (!engine.ready()) {
        std::fprintf(stderr, "%s\n", qPrintable(engine.error()));
        return 2;
    }
    QFile input, output;
    if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(stdout, QIODevice::WriteOnly)) return 2;
    const auto document = QJsonDocument::fromJson(input.readAll());
    if (!document.isArray()) return 2;
    using enc::qt::LookupTable;
    const QMap<QString,LookupTable> tables{{"Simplified", LookupTable::Simplified}, {"Paper", LookupTable::Paper},
        {"Plain", LookupTable::Plain}, {"Symbolized", LookupTable::Symbolized}, {"Lines", LookupTable::Lines}};
    QJsonArray results;
    for (const auto& item : document.array()) {
        const auto probe = item.toObject();
        const auto table = tables.constFind(probe.value("table").toString());
        if (table == tables.cend()) return 2;
        enc::FeatureInfo feature;
        feature.objectClass = probe.value("object").toString().toStdString();
        const auto attributes = probe.value("attributes").toObject();
        for (auto it = attributes.begin(); it != attributes.end(); ++it)
            feature.attributes.emplace_back(it.key().toStdString(), it.value().toString().toStdString());
        const auto* match = engine.find(feature,table.value(),false);
        results.append(match ? match->rcid : -1);
    }
    const auto json = QJsonDocument(results).toJson(QJsonDocument::Compact);
    return output.write(json) == json.size() ? 0 : 1;
}
