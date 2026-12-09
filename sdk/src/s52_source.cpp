// 为固定源码提供所需的属性、关联水域、字符串与查找表接口。规则执行不依赖图形系统。
#include "s52_source.h"
#include "portrayal_number.h"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <list>
#include <memory>
#include <stdexcept>

namespace enc::s52 {
namespace {
// 仅暴露原函数使用的字符串操作；UTF-8 文本长度按字节，返回的条件指令为 ASCII。
struct wxString : std::string {
    using std::string::string;
    using std::string::operator=;
    wxString() = default;
    wxString(const char* s,int) : std::string(s) {}
    void Append(const std::string& s) { append(s); }
    void Append(char c) { push_back(c); }
    size_t Len() const { return size(); }
    const char* mb_str() const { return c_str(); }
    bool ToLong(long* out) const {
        const auto end=data()+size();
        long parsed=0;
        const auto result=std::from_chars(data(),end,parsed);
        if (result.ec!=std::errc{} || result.ptr!=end) return false;
        *out=parsed;
        return true;
    }
};
constexpr int wxConvUTF8=0;
constexpr int GEO_POINT=1,GEO_LINE=2,GEO_AREA=3,DISPLAYBASE='D',PLAIN_BOUNDARIES=0;
enum MarinerParam { S52_MAR_SAFETY_CONTOUR,S52_MAR_SAFETY_DEPTH,S52_MAR_SHALLOW_CONTOUR,
                    S52_MAR_DEEP_CONTOUR,S52_MAR_TWO_SHADES };
struct S57Obj;
// 浮动航标索引已按同位坐标筛选，取值对应原版 GetChartFloatingATONArray 的候选子集。
struct wxArrayPtrVoid {
    S57Obj* atPosition=nullptr;
    unsigned GetCount() const { return atPosition ? 1 : 0; }
    S57Obj* Item(unsigned) const { return atPosition; }
};
// 解码器选中的首个关联水域，同时适配旧 SDK 输入汇总后的有效浅限。
struct s57chart {
    S57Obj* water=nullptr;
    std::list<S57Obj*>* associated(S57Obj*) {
        return water ? new std::list<S57Obj*>{water} : new std::list<S57Obj*>{};
    }
};
// 所有设置与状态均随对象传递，各图幅和并发帧相互独立。
struct chart_context {
    s57chart* chart=nullptr;
    decltype(&s57chart::associated) pt2GetAssociatedObjects=&s57chart::associated;
    wxArrayPtrVoid* pFloatingATONArray=nullptr;
    double safety_contour=1e6;
};
struct S57Obj {
    const char* FeatureName="";
    int Primitive_type=GEO_POINT,m_DisplayCat=0;
    double Scamin=0,x=0,y=0;
    chart_context* m_chart_context=nullptr;
    std::optional<double> lower,upper,contour,depth;
    std::optional<int> shape;
    int category=0,level=0,exposure=0,quality=0;
    bool swept=false,unreliable=false,clearance=false,named=false;
    std::string_view encoded;
};
struct LUPrec { const char* OBCL=""; wxString INST; };
struct ObjRazRules { S57Obj* obj; LUPrec* LUP=nullptr; };
// 固定版五表均无 SAFECD / SAFECN 伪对象行，原函数自行选取默认线样式。
struct DisplayLibrary {
    int m_nDepthUnitDisplay=1;
    LUPrec* S52_LUPLookup(int,const char*,S57Obj*,bool) const { return nullptr; }
};

// 未编码的属性保持原函数传入的哨兵值。零米有效，不能按布尔值丢弃。
bool GetDoubleAttr(S57Obj* obj,std::string_view key,double& value) {
    if (key!="DRVAL1" && key!="DRVAL2" && key!="VALDCO" && key!="VALSOU") return false;
    const auto& v=key=="DRVAL1" ? obj->lower : key=="DRVAL2" ? obj->upper :
                  key=="VALDCO" ? obj->contour : obj->depth;
    if (!v) return false;
    value=*v;
    return true;
}
bool GetIntAttr(S57Obj* obj,std::string_view key,int& value) {
    if (key=="TOPSHP") {
        if (!obj->shape) return false;
        value=*obj->shape;
        return true;
    }
    if (key!="QUAPOS" && key!="WATLEV" && key!="EXPSOU" && key!="CATOBS" && key!="CATWRK") return false;
    const int v=key=="QUAPOS" ? obj->quality : key=="WATLEV" ? obj->level :
                key=="EXPSOU" ? obj->exposure : obj->category;
    if (!v) return false;
    value=v;
    return true;
}
// 只把原过程会查询的枚举传回去，保留 QUASOU 的不可靠与净空同时成立的情况。
wxString* GetStringAttrWXS(S57Obj* obj,std::string_view key) {
    if (key=="QUASOU" && (obj->unreliable || obj->clearance))
        return new wxString(obj->unreliable ? (obj->clearance ? "3,7":"3") : "7");
    if (key=="TECSOU" && obj->swept) return new wxString("6");
    if (key=="OBJNAM" && obj->named) return new wxString("OBJNAM");
    return nullptr;
}
bool GetStringAttr(S57Obj* obj,const char*,char* dest,int limit) {
    const auto n=std::min(obj->encoded.size(),size_t(limit));
    if (n) std::memcpy(dest,obj->encoded.data(),n);
    dest[n]=0;
    return n!=0;
}
// 保留上游函数体。实例内参数取代进程全局变量，不依赖 wxWidgets。
struct Run {
    double contour,depth,shallow=2.,deep=30.;
    bool twoShades=false;
    DisplayLibrary library;

    explicit Run(double safety=30.,double safetyDepth=30.,DepthUnit unit=DepthUnit::Metres)
        : contour(safety),depth(safetyDepth),library{int(unit)} {}
    explicit Run(const DepthDisplaySettings& display)
        : contour(display.safetyContour),depth(display.safetyDepth),shallow(display.shallowContour),
          deep(display.deepContour),twoShades(display.twoDepthShades),library{int(display.depthUnit)} {}

    double S52_getMarinerParam(MarinerParam p) const {
        switch (p) {
        case S52_MAR_SAFETY_CONTOUR: return contour;
        case S52_MAR_SAFETY_DEPTH: return depth;
        case S52_MAR_SHALLOW_CONTOUR: return shallow;
        case S52_MAR_DEEP_CONTOUR: return deep;
        case S52_MAR_TWO_SHADES: return twoShades;
        }
        return 0.;
    }
#define _T(s) s
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define wxRound std::lround
#define wxLogWarning(s) throw std::length_error(s)
#ifdef _MSC_VER
#define strdup _strdup
#endif
#define ps52plib (&library)
#include "../../third_party/opencpn/portrayal/conditionals.inc"
#undef ps52plib
};
#undef _T
#undef wxRound
#undef wxLogWarning
#ifdef _MSC_VER
#undef strdup
#endif

// 上游分配的返回值立即纳入 RAII，嵌套过程的记录分隔符与分号一样开启下一条指令。
std::string take(void* raw) {
    std::unique_ptr<char,decltype(&std::free)> owner(static_cast<char*>(raw),std::free);
    if (!owner) throw std::bad_alloc();
    std::string_view s(owner.get());
    if (s.size() && s.front()==';') s.remove_prefix(1);
    std::string result;
    while (!s.empty()) {
        const auto end=s.find_first_of(";\x1f");
        if (end) {
            if (!result.empty()) result+=';';
            result.append(s.substr(0,end));
        }
        if (end==s.npos) break;
        s.remove_prefix(end+1);
    }
    return result;
}
}

// 在原始 WRECKS02 / OBSTRN04 内部执行 UDWHAZ03，只传入解析阶段选定的关联水域。
Commands hazardCommands(const HazardRules& h,const DepthDisplaySettings& display,bool named) {
    Run run{display};
    S57Obj obj,water;
    water.Primitive_type=GEO_AREA;
    water.lower=h.deepestWaterMinimum;
    s57chart chart{water.lower ? &water : nullptr};
    chart_context context{&chart};
    obj.m_chart_context=&context;
    obj.FeatureName=h.kind==HazardKind::Wreck ? "WRECKS" : h.kind==HazardKind::Rock ? "UWTROC" : "OBSTRN";
    obj.Primitive_type=h.geometry==HazardGeometry::Point ? GEO_POINT : h.geometry==HazardGeometry::Area ? GEO_AREA : GEO_LINE;
    obj.depth=h.depth;
    obj.category=h.category;
    obj.level=h.waterLevel;
    obj.exposure=h.exposition;
    obj.quality=h.positionQuality;
    obj.swept=h.swept;
    obj.unreliable=h.unreliable;
    obj.clearance=h.safeClearance;
    obj.named=named;
    ObjRazRules rules{&obj};
    auto raw=h.kind==HazardKind::Wreck ? run.WRECKS02(&rules) : run.OBSTRN04(&rules);
    return {take(raw),obj.m_DisplayCat==DISPLAYBASE};
}
// 上游仅根据 OBJNAM 是否存在附加这一条 TX，文字内容留给常规文字解释器。
const std::string& obstructionName() {
    static const std::string command=[] {
        HazardRules input;
        input.kind=HazardKind::Obstruction;
        const auto text=hazardCommands(input,{},true).text;
        const auto offset=text.rfind("TX(OBJNAM,");
        return offset==text.npos ? std::string{} : text.substr(offset);
    }();
    return command;
}
// SOUNDG 多点在解析时逐点拆开，每个标深与危险物调用同一个 SNDFRM02。
std::string soundings(double depth,double safetyDepth,bool swept,bool unreliable,DepthUnit unit) {
    S57Obj obj;
    obj.swept=swept;
    obj.unreliable=unreliable;
    return Run{0,safetyDepth,unit}.SNDFRM02(&obj,depth);
}
// 两种符号样式的浮动平台集合在图幅读取阶段由真实位置确定。
std::string topmark(const FeatureInfo& feature,bool floating) {
    S57Obj obj;
    const auto text=feature.attribute("TOPSHP");
    if (!text.empty()) {
        int shape=0;
        std::from_chars(text.data(),text.data()+text.size(),shape);
        obj.shape=shape;
    }
    wxArrayPtrVoid platforms{floating ? &obj : nullptr};
    chart_context context;
    context.pFloatingATONArray=&platforms;
    obj.m_chart_context=&context;
    ObjRazRules rules{&obj};
    return take(Run{}.TOPMAR01(&rules));
}
// 虚拟物标携带的 SYMINS 按原过程限制字节数。
std::string symbolInstructions(const FeatureInfo& feature) {
    S57Obj obj;
    const auto raw=feature.attribute("SYMINS");
    obj.encoded=raw.substr(0,raw.find_first_of(std::string_view("\x1f\0",2)));
    ObjRazRules rules{&obj};
    std::unique_ptr<char,decltype(&std::free)> result(static_cast<char*>(Run{}.SYMINS01(&rules)),std::free);
    if (!result) throw std::bad_alloc();
    const std::string_view value=result.get();
    return std::string(value.substr(0,value.find('\x1f')));
}
// 完全固定的 DATCVR01 只需执行一次。
const std::string& coverage() {
    static const auto value=take(Run{}.DATCVR01(nullptr));
    return value;
}
// DEPARE01 直接根据浅深限、对象类别和航海员设置生成填充、图案、边线。
std::string depthArea(std::optional<double> lower,std::optional<double> upper,const DepthDisplaySettings& display,bool dredged) {
    S57Obj obj;
    obj.lower=lower;
    obj.upper=upper.value_or(lower.value_or(-1.)+.01);
    LUPrec lookup;
    lookup.OBCL=dredged?"DRGARE":"DEPARE";
    ObjRazRules rules{&obj,&lookup};
    return take(Run{display}.DEPARE01(&rules));
}
// SENC 单元选出的下一条较深安全线与用户输入的深度必须分别传入原过程。
Commands depthContour(const DepthContourRules& inputs,double requested,std::optional<double> selected) {
    S57Obj obj;
    chart_context context;
    context.safety_contour=selected.value_or(1e6);
    obj.m_chart_context=&context;
    obj.FeatureName=inputs.areaLine?"DEPARE":"DEPCNT";
    obj.Primitive_type=GEO_LINE;
    if (inputs.areaLine) { obj.lower=inputs.lower; obj.upper=inputs.upper; }
    else if (std::isfinite(inputs.lower)) obj.contour=inputs.lower;
    obj.quality=inputs.positionQuality ? inputs.positionQuality : inputs.lowAccuracy ? 2 : 0;
    ObjRazRules rules{&obj};
    return {take(Run{requested}.DEPCNT02(&rules)),obj.m_DisplayCat==DISPLAYBASE};
}
}
