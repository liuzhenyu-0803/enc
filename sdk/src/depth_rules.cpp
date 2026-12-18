// 航线直检、格网搜索及候选复查共用的图载水深判断。单位为米。
#include "route_check_internal.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace enc::nav::detail {
namespace {
// 空属性表示未提供。保留损坏属性与缺少可选上限的区别。
std::optional<double> field(std::string_view text)
{
    if (text.empty()) return {};
    double value=0;
    const auto end=text.data()+text.size();
    const auto parsed=std::from_chars(text.data(),end,value);
    if (parsed.ec!=std::errc{} || parsed.ptr!=end) return std::numeric_limits<double>::quiet_NaN();
    return value;
}

// 仅用于显示，比较始终使用未舍入的数值。
std::string metres(double value)
{
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text<<std::fixed<<std::setprecision(2)<<value;
    return text.str();
}
} // namespace

// 吃水加预留可能比十进制阈值小一个浮点单位，等于阈值时仍按未超过处理。
bool exceedsDepth(double value,double limit)
{
    const double epsilon=8*std::numeric_limits<double>::epsilon()*std::max(1.,std::abs(limit));
    return std::isfinite(value) && value-limit>epsilon;
}

// 只有完整区间上限也未超过阈值才确认过浅。单个下限不足以推断所在点的水深。
DepthRange assessDepth(std::optional<double> lower,std::optional<double> upper,double limit)
{
    if ((lower && !std::isfinite(*lower)) || (upper && !std::isfinite(*upper)) ||
        (lower && upper && *upper<*lower)) return {DepthState::Invalid,{},{}};
    if (!lower) return {DepthState::Missing,{},upper};
    if (exceedsDepth(*lower,limit)) return {DepthState::Sufficient,lower,upper};
    if (upper && !exceedsDepth(*upper,limit)) return {DepthState::Insufficient,lower,upper};
    return {DepthState::Uncertain,lower,upper};
}

// 疏浚区可只有一个深度，也可能同时给出较浅处深度和设计疏浚深度。
DepthRange dredgedDepth(const FeatureInfo& info,double limit)
{
    return assessDepth(field(info.attribute("DRVAL1")),field(info.attribute("DRVAL2")),limit);
}

// 报告保留可查询的数值和来源类别，不把水深面下限标成某个航点的实测值。
void describeDepth(RiskItem& item,DepthRange range,double limit,bool dredged)
{
    item.depth=range.lower;
    item.depthMax=range.upper;
    if (range.state==DepthState::Sufficient) {
        item.level=RiskLevel::Clear;
        item.blocksPlanning=false;
        return;
    }
    item.note=dredged?"DRGARE · 疏浚区":"DEPARE · 水深区";
    if (range.state==DepthState::Missing || range.state==DepthState::Invalid) {
        item.kind=RiskKind::NoDepth;
        item.level=RiskLevel::Unknown;
        item.title=range.state==DepthState::Missing?"缺少水深下限":"水深范围异常";
        item.note+=range.state==DepthState::Missing?"缺少下限":"深度属性无效或上下限倒置";
        if (range.upper) item.note+="，仅有上限 "+metres(*range.upper)+" m";
        item.note+="。需核实水深大于 "+metres(limit)+" m。";
        return;
    }
    const bool shallow=range.state==DepthState::Insufficient;
    item.level=shallow?RiskLevel::Danger:RiskLevel::Unknown;
    item.title=shallow?"图载水深不足":"水深范围待核实";
    item.note+=range.upper?" "+metres(*range.lower)+"–"+metres(*range.upper)+" m":
                           "下限 "+metres(*range.lower)+" m，未给出上限";
    item.note+="\n要求大于 "+metres(limit)+(shallow?" m，图载上限未达标。":" m，无法确认此处水深达标。");
}

// 只说明该测点，不向周围水域推算。
void describeSounding(RiskItem& item,double value,double limit)
{
    if (!std::isfinite(value)) {
        item.kind=RiskKind::NoDepth;
        item.level=RiskLevel::Unknown;
        item.title="测深值无效";
        item.note="SOUNDG · 测深值无效，需核实原图。";
        return;
    }
    item.depth=value;
    item.title="测深点过浅";
    item.note="SOUNDG · 图载测深 "+metres(value)+" m，要求大于 "+metres(limit)+" m。";
}
} // namespace enc::nav::detail
