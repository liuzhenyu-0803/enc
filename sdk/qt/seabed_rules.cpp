// 由原始水深和航海员参数生成 AC、AP、LS 及可选的限制说明。
#include "seabed_rules.h"
#include "traffic_rules.h"
#include <algorithm>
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
    const auto above = [&](double level) { return lower >= level && upper > level; };
    const auto safety = settings.safetyContour;
    QString commands;
    if (above(std::max(30., safety))) commands = QStringLiteral("AC(DEPDW)");
    else if (above(safety)) commands = QStringLiteral("AC(DEPMD)");
    else if (above(std::min(2., safety))) commands = QStringLiteral("AC(DEPMS)");
    else if (above(0)) commands = QStringLiteral("AC(DEPVS)");
    else commands = QStringLiteral("AC(DEPIT)");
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
