// 静态通行规则。原图直检、格网搜索和最终复查共享判断，保留可供人核对的来源信息。
#include "route_check_internal.h"
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace enc::nav::detail {

// 新增字段未填只影响桥孔判断。非数、越界和任意负数不能退化成未填。
bool validOptions(RiskOptions p)
{
    return p.draft>=.01 && p.draft<=100 && p.allowance>=0 && p.allowance<=100 &&
           p.corridor>=0 && p.corridor<=5000 &&
           (p.beam==0 || (p.beam>=.01 && p.beam<=200)) &&
           (p.airDraft==0 || (p.airDraft>=.01 && p.airDraft<=300)) &&
           (p.overheadMargin==-.01 || (p.overheadMargin>=0 && p.overheadMargin<=100));
}

namespace {
// 枚举列表逐项完整解析，遇到未知值继续检查后续明确的禁入项。
int code(std::string_view text)
{
    if (text.empty()) return 0;
    int value=0;
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,value);
    return result.ec==std::errc{} && result.ptr==end ? value : 0;
}

// 只有明确限制其他活动的枚举可以作为通过提示。多个适用条件保留最严格的一项。
void restrictions(const FeatureInfo& info,RiskItem& item)
{
    auto list=info.attribute("RESTRN");
    static constexpr const char* activities[]={"","禁止锚泊","限制锚泊","禁止捕鱼","限制捕鱼",
        "禁止拖网","限制拖网","","","禁止疏浚","限制疏浚","禁止潜水","限制潜水",
        "禁止造波","","禁止施工","禁止排放","限制排放","禁止工业或矿产勘探开发"};
    bool prohibited=false,restricted=false,avoid=false,unknown=false,noWake=false;
    std::string other;
    while (true) {
        const auto comma=list.find(',');
        const int value=code(list.substr(0,comma));
        if (value==7) prohibited=true;
        else if (value==8) restricted=true;
        else if (value==14) avoid=true;
        else if (value>0 && value<int(std::size(activities))) {
            noWake|=value==13;
            if (!other.empty()) other+="、";
            other+=activities[value];
        } else unknown=true;
        if (comma==list.npos) break;
        list.remove_prefix(comma+1);
    }
    item.kind=RiskKind::Restriction;
    if (prohibited) {
        item.level=RiskLevel::Danger;
        item.title="禁止进入区";
        item.note="禁止进入，自动规划绕行";
    } else if (avoid || restricted || unknown) {
        item.title=avoid?"应避让区":restricted?"限制进入区":"限制条件不明";
        item.note="适用条件或时段未核实，规划时避开此区";
    } else {
        item.title=other;
        item.level=RiskLevel::Caution;
        item.blocksPlanning=false;
        item.note=other+"，仅检查航行经过，不评估作业";
        if (noWake) item.note+="，未核实航速及造波情况";
    }
    if (item.blocksPlanning && !other.empty()) item.note+="。另有"+other;
    if (unknown && (restricted || avoid)) item.note+="，还有未识别的限制";
    if (!info.attribute("RESTRN").empty()) item.note+=" · RESTRN="+std::string(info.attribute("RESTRN"));
}

// 未知或空值不参与数值比较。S-57 本地海图的净空单位为米。
std::optional<double> number(std::string_view text)
{
    if (text.empty()) return {};
    double value=0;
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,value);
    if (result.ec!=std::errc{} || result.ptr!=end || !std::isfinite(value) || value<0) return {};
    return value;
}

// 净空提示保留小数，未填写的船况和图载未知均不显示成 0 米。
std::string meters(std::optional<double> value)
{
    if (!value) return "未知";
    std::ostringstream out;
    out<<std::fixed<<std::setprecision(2)<<*value<<" m";
    return out.str();
}

// S-57 UOC 2.1.2 表 2.1。物标覆盖局部区域，局部区域覆盖图幅，不套用测深基准。
int bridgeDatum(const DayChart& chart,const ChartGeometry& feature,const FeatureInfo& info)
{
    auto datum=chart.verticalDatum;
    if (auto field=info.attribute("VERDAT"); !field.empty()) datum=code(field);
    else if (auto field=areaDatum(chart,feature)) datum=code(*field);
    switch (datum) {
    case 3: case 16: case 17: case 18: case 19: case 20: case 21:
    case 24: case 25: case 26: case 28: case 29: case 30: return datum;
    default: return 0;
    }
}

// 图载精度为可选项。若有标注则按不利一侧扣减，异常标注不得当成零。
std::optional<double> accuracy(std::string_view text)
{
    return text.empty()?std::optional<double>{0.}:number(text);
}

// 固定桥按图载静态净空比对，位置必须能独立核实。活动桥的开放状态不由高度推断。
void bridgeRule(const DayChart& chart,const ChartGeometry& feature,const FeatureInfo& info,
                RiskOptions p,Passage& rule)
{
    auto& item=rule.item;
    item.kind=RiskKind::Bridge;
    const auto height=number(info.attribute("VERCLR")),width=number(info.attribute("HORCLR"));
    const auto vertical=accuracy(info.attribute("VERACC")),horizontal=accuracy(info.attribute("HORACC"));
    const auto datum=bridgeDatum(chart,feature,info);
    const bool specified=p.airDraft>0 && p.overheadMargin>=0;
    const auto needHeight=p.airDraft+p.overheadMargin,needWidth=2*p.halfWidth();
    const auto type=info.attribute("CATBRG");
    const bool fixed=type=="1" || type=="1,9" || type=="1,10" || type=="1,11" || type=="1,12";
    std::string dims=fixed?"图载净高 "+meters(height):
        "闭合净高 "+meters(number(info.attribute("VERCCL")))+"，开启净高 "+meters(number(info.attribute("VERCOP")));
    dims+="，净宽 "+meters(width)+"\n所需净高 "+(specified?meters(needHeight):"未填")+
          "，净宽 "+(p.beam>0?meters(needWidth):"未填");
    if (!info.attribute("VERACC").empty() || !info.attribute("HORACC").empty())
        dims+="\n精度扣减 · 高 "+meters(vertical)+"，宽 "+meters(horizontal);
    if (!fixed) item.title="活动桥或桥型未核实";
    else if (specified && datum && height && vertical && *height-*vertical<=needHeight) {
        item.level=RiskLevel::Danger;
        item.title="桥下净高不足";
    } else if (p.beam>0 && width && horizontal && *width-*horizontal<=needWidth) {
        item.level=RiskLevel::Danger;
        item.title="桥孔净宽不足";
    } else if (!specified || !p.beam) item.title="过桥船况未填全";
    else if (!height || !width || !vertical || !horizontal || !datum) item.title="桥梁净空或基准待核实";
    else if (!info.attribute("CONDTN").empty() ||
               (!info.attribute("STATUS").empty() && info.attribute("STATUS")!="1") ||
               !info.attribute("DATSTA").empty() || !info.attribute("DATEND").empty() ||
               !info.attribute("PERSTA").empty() || !info.attribute("PEREND").empty()) {
        item.title="桥梁状态待核实";
    } else {
        rule.opening=bridgeOpening(chart,feature,*width-*horizontal);
        item.title=rule.opening?"检查范围超出桥孔":"桥孔位置待核实";
    }
    item.note=dims+"\n垂直基准 "+(datum?std::to_string(datum):"未知")+"，未计水位变化";
}
} // namespace

// 同一物标存在多条规则时不得用较宽松的作业提示放行桥墩或其他构筑物。
std::optional<Passage> passageFor(const DayChart& chart,const ChartGeometry& geometry,RiskOptions p)
{
    const auto& info=chart.objects.at(geometry.objectIndex);
    const auto& type=info.objectClass;
    Passage result;
    auto& item=result.item;
    const bool restriction=type=="RESARE" || !info.attribute("RESTRN").empty();
    if (restriction) restrictions(info,item);
    if (type=="PYLONS") {
        item.kind=RiskKind::Pier;
        item.title="桥墩或支柱";
        item.level=RiskLevel::Danger;
        item.blocksPlanning=true;
        item.note="检查范围与支撑结构相交";
    } else if (type=="PONTON" || type=="SLCONS" || type=="CAUSWY" ||
               type=="DAMCON" || type=="GATCON" || type=="FLODOC") {
        item.kind=RiskKind::Barrier;
        item.level=RiskLevel::Danger;
        item.blocksPlanning=true;
        item.title=type=="PONTON"?"浮桥":type=="SLCONS"?"岸工构筑物":type=="CAUSWY"?"堤道":
                   type=="DAMCON"?"水坝":type=="GATCON"?"闸门":"浮船坞";
        item.note="检查范围与"+item.title+"相交";
    } else if (type=="BRIDGE" && (!restriction || !item.blocksPlanning)) {
        const auto notice=item.note;
        item=RiskItem{};
        bridgeRule(chart,geometry,info,p,result);
        if (!notice.empty()) item.note+="\n"+notice;
    } else if (!restriction) return {};
    item.recordId=info.recordId;
    item.note=type+(info.name.empty()?"":" · "+info.name)+"\n"+item.note;
    for (const auto key:{"INFORM","TXTDSC"}) {
        const auto value=info.attribute(key);
        if (!value.empty()) item.note+="\n"+std::string(value);
    }
    return result;
}
} // namespace enc::nav::detail
