// 上游显示过程的可移植调用入口。每次调用独占对象、海员参数和图幅上下文。
#pragma once
#include <enc/depth_portrayal.h>
#include <enc/hazard_portrayal.h>
#include <enc/feature_info.h>

namespace enc::s52 {
// 指令保留源次序，类别提升独立于是否产生可见的孤立危险符号。
struct Commands {
    std::string text;
    bool displayBase = false;
};
Commands hazardCommands(const HazardRules&,const DepthDisplaySettings&,bool named=false);
std::string soundings(double depth,double safetyDepth,bool swept,bool unreliable,DepthUnit unit);
std::string topmark(const FeatureInfo&,bool floating);
std::string symbolInstructions(const FeatureInfo&);
const std::string& coverage();
// OBSTRN04 为具名的碍航物或岩礁返回的最后一条 TX。
const std::string& obstructionName();
std::string depthArea(std::optional<double> lower,std::optional<double> upper,
                      const DepthDisplaySettings& display,bool dredged);
Commands depthContour(const DepthContourRules&,double requested,std::optional<double> selected);
}
