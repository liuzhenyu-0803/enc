// 海图顶标、覆盖边界和新对象的条件过程。自船、避险线等航海员叠加有独立数据来源。
#include "lookup_conditions.h"
#include "lookup_engine.h"
#include <array>

namespace enc::qt {
namespace {
// 两表为固定桌面显示过程 TOPMAR01 的形状对应关系。0 对应该平台的通用顶标。
QString topmark(const FeatureInfo& feature, bool floating)
{
    static constexpr std::array<int,34> floatingMarks{
        0,2,4,10,12,13,14,65,17,16,8,7,14,5,6,0,0,0,10,13,14,13,14,14,2,4,10,17,18,2,17,14,10,0};
    static constexpr std::array<int,34> fixedMarks{
        0,22,24,30,32,33,34,85,86,36,28,27,14,25,26,88,87,0,30,33,34,33,34,34,22,24,30,86,89,22,86,14,30,0};
    const auto raw = feature.attribute("TOPSHP");
    if (raw.empty()) return "SY(QUESMRK1)";
    const auto shape = QString::fromLatin1(raw.data(),int(raw.size())).toInt();
    const auto& table = floating ? floatingMarks : fixedMarks;
    const auto id = shape>0 && shape<int(table.size()) ? table[std::size_t(shape)] : 0;
    if (!id) return floating ? "SY(TMARDEF2)" : "SY(TMARDEF1)";
    return QStringLiteral("SY(TOPMAR%1)").arg(id,2,10,QChar('0'));
}
}

std::optional<QString> lookupCondition(const QString& procedure, const FeatureInfo& feature,
                                       bool floatingPlatform, int primitive)
{
    if (procedure=="TOPMAR01") return topmark(feature,floatingPlatform);
    if (procedure=="DATCVR01") {
        // 合成地图决定有效覆盖、航用等级接边和超比例区，局部环不能决定最终边线。
        return QString();
    }
    if (procedure=="SYMINS01") {
        const auto raw = feature.attribute("SYMINS");
        if (raw.size()<=2048) {
            const auto instructions = QString::fromUtf8(raw.data(),int(raw.size())).trimmed();
            if (lookupEngine().acceptsEncodedInstructions(instructions)) return instructions;
        }
        if (primitive==2) return QStringLiteral("LC(NEWOBJ01)");
        if (primitive==3) return QStringLiteral("SY(NEWOBJ01);LS(DASH,2,CHMGD)");
        return QStringLiteral("SY(NEWOBJ01)");
    }
    return std::nullopt;
}
}
