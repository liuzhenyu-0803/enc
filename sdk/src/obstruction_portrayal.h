// 碍航物和岩礁在通用危险判定之前与之后分别应用的规则。
#pragma once
#include <enc/hazard_portrayal.h>

namespace enc {
// OBSTRN 的特定查找行优先于普通条件符号化。
std::optional<HazardStyle> obstructionLookup(const HazardRules& rules, bool symbolizedBoundaries);
// 在通用危险判定之后补入点、线和面的 OBSTRN07 指令。
void selectObstruction(const HazardRules& rules, const DepthDisplaySettings& settings, HazardStyle& style);
} // namespace enc
