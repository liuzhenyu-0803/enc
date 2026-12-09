// Qt 和原生图层共用固定版的顶标、覆盖边界及虚拟物标条件过程。
#include "lookup_conditions.h"
#include "../src/s52_source.h"

namespace enc::qt {
std::optional<QString> lookupCondition(const QString& procedure,const FeatureInfo& feature,bool floating,int)
{
    if (procedure=="TOPMAR01") return QString::fromStdString(s52::topmark(feature,floating));
    if (procedure=="DATCVR01") return QString::fromStdString(s52::coverage());
    if (procedure=="SYMINS01") return QString::fromStdString(s52::symbolInstructions(feature));
    return std::nullopt;
}
}
