// 查找表中与水域及通航限制有关的条件过程。Qt 和原生图层共用同一组显示决定。
#pragma once
#include <enc/depth_display.h>
#include <enc/feature_info.h>
#include <optional>

namespace enc {
std::optional<std::string> chartAreaProcedure(std::string_view name,const FeatureInfo& feature,
                                              const DepthDisplaySettings&,int& priority,int primitive=3,int quality=0);
}
