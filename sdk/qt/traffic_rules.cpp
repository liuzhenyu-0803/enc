// 将共用航行限制指令交给 Qt 图示解释器。
#include "traffic_rules.h"
#include <enc/area_procedure.h>
namespace enc::qt {
std::optional<QString> trafficProcedure(const QString& name,const FeatureInfo& feature,
                                        const DepthDisplaySettings& settings,int& priority)
{
    if (!name.startsWith("RESARE") && name!="RESTRN01") return std::nullopt;
    const auto command=chartAreaProcedure(name.toStdString(),feature,settings,priority);
    return command ? std::make_optional(QString::fromStdString(*command)) : std::nullopt;
}
}
