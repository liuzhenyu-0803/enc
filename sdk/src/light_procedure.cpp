// 消费 OpenCPN 原版 LIGHTS05/06 的 SY、CA 与 TX。各图幅独占遍历状态，渲染线程只读产物。
#include <enc/light_procedure.h>
#include "portrayal_number.h"
#include "lookup_symbol_angle.h"
#include <cpl_string.h>
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace enc {
namespace {
// 灯规则只使用这些 wxString 操作，Unicode 灯组首字与数字格式均与区域设置无关。
struct wxString : std::string {
    using std::string::string;
    using std::string::operator=;
    wxString() = default;
    wxString(const char* value, int) : std::string(value) {}
    wxString(std::string value) : std::string(std::move(value)) {}
    void Append(const std::string& text) { append(text); }
    void Append(char text) { push_back(text); }
    void Prepend(const char* text) { insert(0,text); }
    void Trim(bool) { erase(0,find_first_not_of(' ')); }
    int Find(const char* key) const { const auto i=find(key); return i==npos ? -1 : int(i); }
    std::size_t Len() const { return size(); }
    wxString Mid(std::size_t first,std::size_t count=npos) const { return substr(first,count); }
    std::size_t firstCharBytes() const {
        std::size_t n=1;
        while (n<size() && (static_cast<unsigned char>((*this)[n])&0xc0)==0x80) ++n;
        return n;
    }
    void Printf(const char* format,int value) { *this=CPLOPrintf(format,value).c_str(); }
    // 原版 wx DLL 对真正的十进制半数向远离零方向取整。例如高度 8.5 m 为 9 m。
    // 一位小数的半数只有 .25、.75 能用二进制浮点精确表示，不能对相邻值加 epsilon。
    void Printf(const char* format,double value) {
        double integer;
        const double frac=std::modf(std::abs(value),&integer);
        const bool halfway=std::strstr(format,".0f") ? frac==.5 : frac==.25 || frac==.75;
        if (halfway)
            value=std::nextafter(value,std::copysign(std::numeric_limits<double>::infinity(),value));
        *this=CPLOPrintf(format,value).c_str();
    }
};
// wxStringTokenizer 的非空 token 按括号两侧分割，_LITDSN01 本身跳过空 token。
class wxStringTokenizer {
public:
    wxStringTokenizer(const wxString& text,const char* delimiters)
        : text_(text), delimiters_(delimiters), first_(text_.find_first_not_of(delimiters_)) {}
    bool HasMoreTokens() const { return first_!=text_.npos; }
    wxString GetNextToken() {
        const auto end=text_.find_first_of(delimiters_,first_);
        const auto value=text_.substr(first_,end-first_);
        first_=text_.find_first_not_of(delimiters_,end);
        return value;
    }
private:
    const wxString& text_;
    const char* delimiters_;
    std::size_t first_;
};
// 只适配原版灯图用到的点标位、属性和高度单位。
struct S57Obj { const FeatureInfo& feature; double m_lat,m_lon; int m_nHeightUnitDisplay; };
struct ObjRazRules { S57Obj* obj; };
constexpr int wxNOT_FOUND=-1, wxConvUTF8=0;
bool GetIntAttr(S57Obj* obj,const char* key,int& value) {
    const auto text=obj->feature.attribute(key);
    if (text.empty()) return false;
    int parsed=0;
    const auto result=std::from_chars(text.data(),text.data()+text.size(),parsed);
    if (result.ec!=std::errc{} || result.ptr!=text.data()+text.size()) return false;
    value=parsed;
    return true;
}
bool GetDoubleAttr(S57Obj* obj,const char* key,double& value) {
    const auto number=portrayalNumber(obj->feature.attribute(key));
    if (!number) return false;
    value=*number;
    return true;
}
bool GetStringAttr(S57Obj* obj,const char* key,char* output,int maxBytes) {
    const auto text=obj->feature.attribute(key).substr(0,maxBytes);
    if (text.empty()) return false;
    std::memcpy(output,text.data(),text.size());
    output[text.size()]=0;
    return true;
}
// 上游把上一个标位和文字保存在函数静态变量；这里每次建单元有一个独立的等价初态。
struct LightRun {
    explicit LightRun(LightSequence& sequence) : lastLat(sequence.previous.lat),
        lastLon(sequence.previous.lon),lastDescription(sequence.lastDescription) {}
    double& lastLat;
    double& lastLon;
    std::string& lastDescription;
#define _T(x) x
#define wxRound std::lround
// 原函数从 ps52plib 读取高度单位；从本次求值对象读取以隔离并发宿主。
#define ps52plib obj
#include "../../third_party/opencpn/portrayal/lights.inc"
#undef _T
#undef ps52plib
#undef wxRound
#undef LISTSIZE
#undef UNKNOWN_DOUBLE
#undef UNKNOWN
};

// 每次计算只产生一个 SY 或 CA。原版有意省略 CA 结尾括号，分号仍然分隔下一条 TX。
LightRule evaluate(LightRun& run,const FeatureInfo& feature,GeoPoint pos, ChartTextSettings settings) {
    S57Obj object{feature,pos.lat,pos.lon,int(settings.heightInFeet)};
    ObjRazRules rules{&object};
    auto text=run.LIGHTS05(&rules);
    text.pop_back(); // 原版 \037 结束符。
    std::string_view commands(text);
    commands.remove_prefix(1);
    const auto split=commands.find(";TX('");
    auto drawing=commands.substr(0,split);
    LightRule result;
    auto& graphic=result.graphic;
    graphic.symbol=drawing.substr(0,3)=="SY(";
    if (graphic.symbol) drawing.remove_suffix(1);
    drawing.remove_prefix(3);
    const auto next=[&]() {
        const auto comma=drawing.find(',');
        auto part=drawing.substr(0,comma);
        drawing.remove_prefix(comma==drawing.npos ? drawing.size() : comma+1);
        part.remove_prefix(std::min(part.find_first_not_of(' '),part.size()));
        return part;
    };
    const auto number=[&]() {
        return portrayalNumber(next()).value();
    };
    if (graphic.symbol) {
        graphic.name=next();
        // LIGHTS06 仅给四个灯芒附字面方位；所有 SY 仍由 RenderSY 从 ORIENT 取最终旋角。
        graphic.flare=!drawing.empty();
        graphic.bearing=lookupSymbolAngle(feature,graphic.flare ? next() : std::string_view{});
    } else {
        next(); next(); // 源 GL 着色器固定黑色轮廓，两类 CA 线宽均为 4。
        graphic.name=next();
        graphic.faint=number()==1;
        graphic.start=number();
        graphic.end=number();
        graphic.radiusMm=number();
        graphic.legsMm=number();
    }
    if (split!=commands.npos) {
        const auto label=commands.substr(split+5);
        const auto end=label.rfind("',3,");
        result.text=label.substr(0,end);
        result.row=label.substr(end).find(",2,1,CHBLK,23)")!=label.npos ? 1 : 0;
    }
    return result;
}
}

// 保持引入的源程序及其输出不变，供原版指令逐条验证。
LightRule evaluateOpenCpnLight(const FeatureInfo& feature,GeoPoint position,LightSequence& sequence,ChartTextSettings settings) {
    LightRun run(sequence);
    return evaluate(run,feature,position,settings);
}

// 原生宿主和 Qt 在同一个入口恢复 S-57 浮点扇界，避免上游 CA 的一位小数将两端舍入到同一方位。
LightRule evaluateLight(const FeatureInfo& feature,GeoPoint position,LightSequence& sequence,ChartTextSettings settings) {
    auto rule=evaluateOpenCpnLight(feature,position,sequence,settings);
    auto& g=rule.graphic;
    if (g.symbol) return rule;
    const auto first=portrayalNumber(feature.attribute("SECTR1"));
    const auto last=portrayalNumber(feature.attribute("SECTR2"));
    if (first && last && *first>=0 && *first<=360 && *last>=0 && *last<=360 &&
        *first!=*last && std::abs(*last-*first)<360.) {
        // 从海上看向灯位的方位转为从灯位向外的方位，跨北由布局按顺时针展开。
        const auto bearing=[](double v){ return v>=180. ? v-180. : v+180.; };
        g.start=bearing(*first);
        g.end=bearing(*last);
        if (!g.legsMm) {
            // 5.14.2 将不足 1° 的扇区送入整圈分支。补回 LIGHTS06 的扇腿、射程分档和差异色。
            const double range=portrayalNumber(feature.attribute("VALNMR")).value_or(9.);
            g.radiusMm=range<=0 || range>=30 ? 20. : range<15 ? 10. : 15.;
            g.legsMm=25.;
            const auto colour=feature.attribute("COLOUR");
            if (colour=="11") g.name="LITYW";
            if (colour=="9") g.name="CHMGD";
            char visibility[32]{};
            LightRun::_parseList(std::string(feature.attribute("LITVIS")).c_str(),visibility,sizeof(visibility));
            if (std::strpbrk(visibility,"\003\007\010")) {
                g.name="CHBRN";
                g.faint=true;
            }
        }
    }
    g.nominalRadiusMm=g.radiusMm;
    return rule;
}

// 独立图标或对象面板无需共享状态，_LITDSN01 可直接计算完整的图面说明。
std::string lightChartDescription(const FeatureInfo& light,ChartTextSettings settings) {
    if (light.objectClass!="LIGHTS") return {};
    S57Obj object{light,0,0,int(settings.heightInFeet)};
    return LightRun::_LITDSN01(&object);
}

}
