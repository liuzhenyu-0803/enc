// 从同版五张查找表选危险物规则。独立 SDK 调用也能使用相同的源记录。
#include "obstruction_portrayal.h"
#include <enc/lookup_rules.h>

namespace enc {
HazardLookup hazardLookup(const HazardRules& h,const DepthDisplaySettings& settings)
{
    struct Record {
        HazardKind kind;
        LookupTable table;
        int category, water;
        bool requiresDepth, base;
        std::string_view program;
    };
    static constexpr Record records[]{
#include "../../third_party/opencpn/portrayal/hazard_lookups.inc"
    };
    const auto table=h.geometry==HazardGeometry::Line ? LookupTable::Lines :
        h.geometry==HazardGeometry::Point ? (settings.simplifiedPoints ? LookupTable::Simplified : LookupTable::Paper) :
        (settings.symbolizedBoundaries ? LookupTable::Symbolized : LookupTable::Plain);
    for (const auto& r:records) {
        if (r.kind==h.kind && r.table==table && (!r.category || r.category==h.category) &&
            (!r.water || r.water==h.waterLevel) && (!r.requiresDepth || h.depth)) return {r.program,r.base};
    }
    return {{},false};
}
}
