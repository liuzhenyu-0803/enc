// 危险物查找行保留原表中的完整指令，包括 CS 后的直接指令。
#pragma once
#include <enc/hazard_portrayal.h>
#include <string_view>

namespace enc {
struct HazardLookup { std::string_view program; bool base; };
HazardLookup hazardLookup(const HazardRules&, const DepthDisplaySettings&);
}
