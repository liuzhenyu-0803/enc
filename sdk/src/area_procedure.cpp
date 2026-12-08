// 移植同版水域、限制区和岸工条件规则，输出具名显示指令；优先级随限制类型更新。
#include <enc/area_procedure.h>
#include "portrayal_number.h"
#include <enc/depth_portrayal.h>
#include <algorithm>
#include <charconv>
#include <cmath>

namespace enc {
namespace {
// S-57 列表逐个解析完整整数，避免将 17 与 7 混同。
std::vector<int> codes(std::string_view text) {
    std::vector<int> result;
    for (std::size_t pos=0;pos<text.size();) {
        const auto end=text.find(',',pos);
        auto field=text.substr(pos,end==text.npos ? text.npos : end-pos);
        int n=0;
        auto value=std::from_chars(field.data(),field.data()+field.size(),n);
        if (value.ec==std::errc{} && value.ptr==field.data()+field.size()) result.push_back(n);
        if (end==text.npos) break;
        pos=end+1;
    }
    return result;
}
bool containsAny(const std::vector<int>& values,std::initializer_list<int> wanted) {
    return std::any_of(values.begin(),values.end(),[&](int v){return std::find(wanted.begin(),wanted.end(),v)!=wanted.end();});
}
double depth(const FeatureInfo& feature,const char* key,double fallback) {
    return portrayalNumber(feature.attribute(key)).value_or(fallback);
}
// 当前对象中最高级限制的标记、边界，以及该限制是否提升显示优先级。
struct Restriction {
    std::string symbol;
    std::string boundary;
    bool raisePriority = false;
};

// RESARE 同时使用类别和限制。其他对象上的 RESTRN 仅使用航行限制。
Restriction restriction(const std::vector<int>& restrictions, const std::vector<int>& categories, bool area)
{
    const bool entry = containsAny(restrictions, {7, 8, 14});
    const bool anchoring = containsAny(restrictions, {1, 2});
    const bool fishing = containsAny(restrictions, {3, 4, 5, 6, 24});
    const bool ship = containsAny(restrictions, {13, 16, 17, 23, 25, 26, 27});
    const bool detail = containsAny(restrictions, {9, 10, 11, 12, 15, 18, 19, 20, 21, 22});
    const bool cautionArea = containsAny(categories, {1, 8, 9, 12, 14, 18, 19, 21, 24, 25, 26});
    const bool informationArea = containsAny(categories, {4, 5, 6, 7, 10, 20, 22, 23});

    if (entry || anchoring || fishing) {
        const std::string base = entry ? "ENTRES" : (anchoring ? "ACHRES" : "FSHRES");
        const bool additional = (entry && anchoring) || ((entry || anchoring) && fishing) ||
                                ship || cautionArea || (area && containsAny(restrictions, {24}));
        const std::string suffix = additional ? "61" : (detail || informationArea ? "71" : "51");
        return {base + suffix, base + "51", true};
    }
    if (ship || (restrictions.empty() && cautionArea))
        return {detail || informationArea ? "CTYARE71" : "CTYARE51", "CTYARE51", ship};
    if (detail || (restrictions.empty() && informationArea))
        return {"INFARE51", "CTYARE51"};
    return {"RSRDEF51", "CTYARE51"};
}

std::optional<std::string> traffic(std::string_view name, const FeatureInfo& feature,
                                        const DepthDisplaySettings& settings, int& priority)
{
    const bool area = name == "RESARE02" || name == "RESARE03" || name == "RESARE04";
    const bool restrictionsOnly = name == "RESTRN01" || name == "RESARE01";
    if (!area && !restrictionsOnly)
        return std::nullopt;
    const auto restrictions = codes(feature.attribute("RESTRN"));
    const bool anchorage = feature.objectClass == "ACHARE";
    if (restrictionsOnly && restrictions.empty())
        return std::string{};

    const bool restrictedArea = area && !anchorage;
    const auto rule = restriction(restrictions, restrictedArea ? codes(feature.attribute("CATREA")) : std::vector<int>{},
                                  restrictedArea);
    std::string result;
    if (area) {
        if (anchorage) {
            result = (settings.symbolizedBoundaries ? "LC(ACHARE51)" : "LS(DASH,2,CHMGF)");
        } else {
            result = (settings.symbolizedBoundaries ? "LC("+rule.boundary+")"
                                                     : std::string("LS(DASH,2,CHMGD)"));
            if (rule.raisePriority)
                priority = 6;
        }
    }
    // 锚地查找表自带中心锚符号。只有编码了限制才另外绘制限制标志。
    if (!anchorage || !restrictions.empty())
        result += (result.empty() ? "" : ";") + std::string("SY(")+rule.symbol+")";
    return result;
}
}

std::optional<std::string> chartAreaProcedure(std::string_view name,const FeatureInfo& f,
                                              const DepthDisplaySettings& display,int& priority,int primitive,int quality) {
    if (name=="SLCONS03") {
        const bool low=quality>=2 && quality<=9;
        if (primitive==1) return low ? "SY(LOWACC01)" : "";
        std::string result=primitive==3 ? "AP(CROSSX01);" : "";
        if (low) return result+"LC(LOWACC21)";
        const auto condition=f.attribute("CONDTN"),kind=f.attribute("CATSLC"),water=f.attribute("WATLEV");
        if (condition=="1" || condition=="2") return result+"LS(DASH,1,CSTLN)";
        if (kind=="6" || kind=="15" || kind=="16") return result+"LS(SOLD,4,CSTLN)";
        return result+(water=="3" || water=="4" ? "LS(DASH,2,CSTLN)" : "LS(SOLD,2,CSTLN)");
    }
    if (name!="DEPARE01" && name!="DEPARE03") return traffic(name,f,display,priority);
    if (f.objectClass!="DEPARE" && f.objectClass!="DRGARE") return std::nullopt;
    const auto lower=depth(f,"DRVAL1",-1);
    std::string commands=depthAreaStyle(lower,depth(f,"DRVAL2",lower+.01),display.safetyContour).fillInstruction;
    if (f.objectClass=="DRGARE") {
        commands+=";AP(DRGARE01);LS(DASH,1,CHGRF)";
        int unused=1;
        if (auto restriction=traffic("RESTRN01",f,display,unused); restriction && !restriction->empty())
            commands+=";"+*restriction;
    }
    return commands;
}
}
