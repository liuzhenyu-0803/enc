// 解释固定版显示库中具有参数的 SY、TX 和 TE，以及共享的位置质量与顶标条件。
#pragma once
#include <enc/gl/point_marks.h>
#include <enc/chart_text_settings.h>

namespace enc::gl {
// 参数逐个保留引号，便于辨别文字常量、属性名和缺省值。
struct PointCommand { std::string op; std::vector<std::string> args; };
std::vector<PointCommand> parsePointCommands(std::string_view instructions);
std::optional<ChartTextRequest> pointText(const PointCommand& cmd,const FeatureInfo& object,
                                          ChartTextSettings settings = {});
// 未负责的过程返回 nullopt，已知且无需墨迹的过程返回空串。
std::optional<std::string> pointCondition(std::string_view procedure,const FeatureInfo& object,int primitive,
                                         int spatialQuality,bool floatingPlatform);
}
