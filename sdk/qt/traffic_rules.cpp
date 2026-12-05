// 按 RESTRN / CATREA 的限制严重程度选择一个中心符号和对应边界。
#include "traffic_rules.h"
#include <enc/depth_display.h>
#include <enc/feature_info.h>
#include <QStringList>
#include <algorithm>
#include <initializer_list>

namespace enc::qt {
namespace {

// 列表保留完整枚举值，如 17 和 7 对应不同分支。
QStringList codes(std::string_view value)
{
    return QString::fromUtf8(value.data(), qsizetype(value.size())).split(',', Qt::SkipEmptyParts);
}

// 将列表中的完整数值与指定枚举集合逐项比较。
bool containsAny(const QStringList& values, std::initializer_list<int> wanted)
{
    return std::any_of(values.begin(), values.end(), [&](const QString& value) {
        bool ok = false;
        const int code = value.toInt(&ok);
        return ok && std::find(wanted.begin(), wanted.end(), code) != wanted.end();
    });
}

// 当前对象中最高级限制的标记、边界，以及该限制是否提升显示优先级。
struct Restriction {
    QString symbol;
    QString boundary;
    bool raisePriority = false;
};

// RESARE 同时使用类别和限制。其他对象上的 RESTRN 仅使用航行限制。
Restriction restriction(const QStringList& restrictions, const QStringList& categories, bool area)
{
    const bool entry = containsAny(restrictions, {7, 8, 14});
    const bool anchoring = containsAny(restrictions, {1, 2});
    const bool fishing = containsAny(restrictions, {3, 4, 5, 6, 24});
    const bool ship = containsAny(restrictions, {13, 16, 17, 23, 25, 26, 27});
    const bool detail = containsAny(restrictions, {9, 10, 11, 12, 15, 18, 19, 20, 21, 22});
    const bool cautionArea = containsAny(categories, {1, 8, 9, 12, 14, 18, 19, 21, 24, 25, 26});
    const bool informationArea = containsAny(categories, {4, 5, 6, 7, 10, 20, 22, 23});

    if (entry || anchoring || fishing) {
        const QString base = entry ? "ENTRES" : (anchoring ? "ACHRES" : "FSHRES");
        const bool additional = (entry && anchoring) || ((entry || anchoring) && fishing) ||
                                ship || cautionArea || (area && containsAny(restrictions, {24}));
        const QString suffix = additional ? "61" : (detail || informationArea ? "71" : "51");
        return {base + suffix, base + "51", true};
    }
    if (ship || (restrictions.isEmpty() && cautionArea))
        return {detail || informationArea ? "CTYARE71" : "CTYARE51", "CTYARE51", ship};
    if (detail || (restrictions.isEmpty() && informationArea))
        return {"INFARE51", "CTYARE51"};
    return {"RSRDEF51", "CTYARE51"};
}
}

std::optional<QString> trafficProcedure(const QString& name, const FeatureInfo& feature,
                                        const DepthDisplaySettings& settings, int& priority)
{
    const bool area = name == "RESARE02" || name == "RESARE03" || name == "RESARE04";
    const bool restrictionsOnly = name == "RESTRN01" || name == "RESARE01";
    if (!area && !restrictionsOnly)
        return std::nullopt;
    const auto restrictions = codes(feature.attribute("RESTRN"));
    const bool anchorage = feature.objectClass == "ACHARE";
    if (restrictionsOnly && restrictions.isEmpty())
        return QString();

    const bool restrictedArea = area && !anchorage;
    const auto rule = restriction(restrictions, restrictedArea ? codes(feature.attribute("CATREA")) : QStringList{},
                                  restrictedArea);
    QStringList result;
    if (area) {
        if (anchorage) {
            result << (settings.symbolizedBoundaries ? "LC(ACHARE51)" : "LS(DASH,2,CHMGF)");
        } else {
            result << (settings.symbolizedBoundaries ? QString("LC(%1)").arg(rule.boundary)
                                                     : QString("LS(DASH,2,CHMGD)"));
            if (rule.raisePriority)
                priority = 6;
        }
    }
    // 锚地查找表自带中心锚符号。只有编码了限制才另外绘制限制标志。
    if (!anchorage || !restrictions.isEmpty())
        result << QString("SY(%1)").arg(rule.symbol);
    return result.join(';');
}
}
