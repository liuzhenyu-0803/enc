// 将 S-57 要素和整数枚举交给 OpenCPN 原条件过程，返回其桌面解释器接受的显示指令。
#include <enc/area_procedure.h>
#include <enc/depth_portrayal.h>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace enc {
namespace {
// 原函数只对 ASCII 指令和逗号分隔的枚举调用以下几个字符串操作。
class wxString {
public:
    wxString() = default;
    wxString(const char* value, int = 0) : value_(value) {}
    explicit wxString(std::string_view value) : value_(value) {}
    std::size_t Len() const { return value_.size(); }
    const char* mb_str() const { return value_.c_str(); }
    void Append(const wxString& value) { value_ += value.value_; }
    void Append(char value) { value_ += value; }
private:
    std::string value_;
};

// 原过程读取对象属性和图元类型。显示设置属于本次调用，可在多个图幅线程中独立使用。
struct S57Obj {
    const FeatureInfo& feature;
    const char* FeatureName;
    int Primitive_type;
    int pointQuality;
};
struct ObjRazRules {
    S57Obj* obj;
    bool symbolizedBoundaries;
};
constexpr int GEO_POINT=1, GEO_LINE=2, GEO_AREA=3, wxConvUTF8=0;

// o_senc.cpp 只把点空间记录的精度追加为对象属性，且精度 10 不写入 SENC。
bool GetIntAttr(S57Obj* obj,const char* name,int& value)
{
    const auto text=obj->feature.attribute(name);
    if (!text.empty()) {
        const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
        return parsed.ec==std::errc{} && parsed.ptr==text.data()+text.size();
    }
    if (std::strcmp(name,"QUAPOS")==0 && obj->Primitive_type==GEO_POINT &&
        obj->pointQuality!=0 && obj->pointQuality!=10) {
        value=obj->pointQuality;
        return true;
    }
    return false;
}

// SENC 省略空字符串。上游调用者拥有返回值并负责 delete。
wxString* GetStringAttrWXS(S57Obj* obj,const char* name)
{
    const auto text=obj->feature.attribute(name);
    return text.empty() ? nullptr : new wxString(text);
}

// RESARE02 唯一读取的航海员参数是本次调用的边界样式。
#define S52_getMarinerParam(key) (rzRules->symbolizedBoundaries)
#define _T(s) s
#define TRUE 1
#define FALSE 0
#include "../../third_party/opencpn/s52/area_conditions.inc"
#undef FALSE
#undef TRUE
#undef _T
#undef S52_getMarinerParam
#undef LISTSIZE

// 桌面 StringToRules 不识别 OP；RESARE02 发出的 OP(6---) 不改变图层优先级。
std::string drawInstructions(const char* source)
{
    if (!source) return {};
    std::string_view commands(source);
    if (const auto end=commands.find('\037'); end!=commands.npos) commands=commands.substr(0,end);
    if (!commands.empty() && commands.front()==';') commands.remove_prefix(1);
    constexpr std::string_view priority="OP(6---);";
    if (commands.substr(0,priority.size())==priority) commands.remove_prefix(priority.size());
    if (!commands.empty() && commands.back()==';') commands.remove_suffix(1);
    return std::string(commands);
}
}

// 使用 5.14.2 的条件过程跳转表；未知 CS 和缺少入口的 RESARE01 都不生成绘制指令。
std::optional<std::string> chartAreaProcedure(std::string_view name,const FeatureInfo& feature,
                                              const DepthDisplaySettings& display,int&,int primitive,int quality)
{
    if (name=="DEPARE01" || name=="DEPARE02")
        return depthAreaCommands(feature,display.safetyContour);
    if (name=="RESARE01") return std::string{};
    using Entry=void*(*)(void*);
    struct Condition { std::string_view name; Entry run; };
    static constexpr Condition conditions[]={
        {"RESARE02",RESARE02}, {"RESTRN01",RESTRN01}, {"SLCONS03",SLCONS03}, {"QUAPOS01",QUAPOS01}
    };
    for (const auto& condition:conditions) {
        if (condition.name!=name) continue;
        S57Obj object{feature,feature.objectClass.c_str(),primitive,quality};
        ObjRazRules rules{&object,display.symbolizedBoundaries};
        std::unique_ptr<char,decltype(&std::free)> result(static_cast<char*>(condition.run(&rules)),&std::free);
        return drawInstructions(result.get());
    }
    return std::nullopt;
}
}
