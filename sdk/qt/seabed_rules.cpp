// Qt 使用与原生图层相同的水深区及疏浚区条件过程。
#include "seabed_rules.h"
#include <enc/area_procedure.h>
namespace enc::qt {
std::optional<QString> seabedProcedure(const QString& name,const FeatureInfo& feature,const DepthDisplaySettings& settings)
{
    if (name!="DEPARE01" && name!="DEPARE03") return std::nullopt;
    int priority=0;
    const auto command=chartAreaProcedure(name.toStdString(),feature,settings,priority);
    return command ? std::make_optional(QString::fromStdString(*command)) : std::nullopt;
}
}
