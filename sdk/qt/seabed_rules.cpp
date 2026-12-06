// 由原始水深和航海员参数生成 AC、AP、LS 及可选的限制说明。
#include "seabed_rules.h"
#include "traffic_rules.h"
#include <enc/depth_portrayal.h>
#include <charconv>
#include <cmath>

namespace enc::qt {
namespace {
// 保留零米和未知深度之间的区别。
double depth(const FeatureInfo& object, const char* key, double fallback)
{
    const auto raw = object.attribute(key);
    if (raw.empty()) return fallback;
    double value = 0;
    const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size() && std::isfinite(value)
        ? value : fallback;
}
}

std::optional<QString> seabedProcedure(const QString& name, const FeatureInfo& object,
                                       const DepthDisplaySettings& settings)
{
    if (name != "DEPARE01" && name != "DEPARE03") return std::nullopt;
    if (object.objectClass != "DRGARE" && object.objectClass != "DEPARE") return std::nullopt;
    const double lower = depth(object, "DRVAL1", -1.);
    const double upper = depth(object, "DRVAL2", lower + .01);
    QString commands = QString::fromLatin1(depthAreaStyle(lower, upper, settings.safetyContour).fillInstruction);
    if (object.objectClass == "DRGARE") {
        commands += QStringLiteral(";AP(DRGARE01);LS(DASH,1,CHGRF)");
        if (!object.attribute("RESTRN").empty()) {
            int priority = 1;
            const auto restriction = trafficProcedure(QStringLiteral("RESTRN01"), object, settings, priority);
            if (restriction && !restriction->isEmpty()) commands += QLatin1Char(';') + *restriction;
        }
    }
    return commands;
}
}
