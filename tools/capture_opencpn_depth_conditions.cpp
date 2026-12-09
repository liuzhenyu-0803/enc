// x86 对照驱动。计算颜色、线型和类别的函数直接来自指定 OpenCPN 提交。
#include <wx/string.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>

namespace {
// 只实现 DEPARE01/DEPCNT02 使用的原版接口，缺少属性时保持引用参数的原值。
enum { GEO_LINE = 2, GEO_AREA = 3, DISPLAYBASE = 'D', PLAIN_BOUNDARIES = 3 };
enum Parameter { S52_MAR_TWO_SHADES, S52_MAR_SHALLOW_CONTOUR, S52_MAR_SAFETY_CONTOUR, S52_MAR_DEEP_CONTOUR };
struct Context { double safety_contour; };
struct S57Obj {
    const char* FeatureName = nullptr;
    int Primitive_type = 0;
    Context* m_chart_context = nullptr;
    std::map<std::string, std::string> values;
    double Scamin = 0;
    int m_DisplayCat = 'S';
};
struct LUPrec { const char* OBCL; wxString INST; };
struct ObjRazRules { S57Obj* obj; LUPrec* LUP; };
// 编译前由脚本验证固定 XML 中无 SAFECD 和 SAFECN 记录，原版使用函数内的回退指令。
struct Library {
    LUPrec* S52_LUPLookup(int, const char*, S57Obj*, bool) { return nullptr; }
};
Library library;
Library* ps52plib = &library;
double parameters[]{0, 2, 10, 30};
double S52_getMarinerParam(Parameter p) { return parameters[p]; }
bool GetIntAttr(S57Obj* obj, const char* name, int& result) {
    const auto it = obj->values.find(name);
    if (it == obj->values.end()) return false;
    result = std::stoi(it->second);
    return true;
}
bool GetDoubleAttr(S57Obj* obj, const char* name, double& result) {
    const auto it = obj->values.find(name);
    if (it == obj->values.end()) return false;
    result = std::stod(it->second);
    return true;
}
#include "upstream_depth.inc"
}

// 每个独立进程接收一个物标及独立的请求深度、单元候选，输出原始类别和指令串。
int main(int argc, char** argv)
{
    if (argc < 5) return 2;
    S57Obj obj;
    obj.FeatureName = argv[1];
    obj.Primitive_type = std::string(argv[2]) == "area" ? GEO_AREA : GEO_LINE;
    parameters[S52_MAR_SAFETY_CONTOUR] = std::stod(argv[3]);
    Context context{std::stod(argv[4])};
    obj.m_chart_context = &context;
    for (int i=5; i<argc; ++i) {
        const std::string field = argv[i];
        const auto split = field.find('=');
        if (split == std::string::npos) return 2;
        const auto key = field.substr(0,split);
        const auto value = field.substr(split+1);
        if (key == "TWO") parameters[S52_MAR_TWO_SHADES] = std::stoi(value);
        else if (key == "SHALLOW") parameters[S52_MAR_SHALLOW_CONTOUR] = std::stod(value);
        else if (key == "DEEP") parameters[S52_MAR_DEEP_CONTOUR] = std::stod(value);
        else obj.values[key] = value;
    }
    LUPrec lookup{obj.FeatureName, {}};
    ObjRazRules rules{&obj, &lookup};
    auto* drawn = static_cast<char*>(obj.Primitive_type == GEO_AREA ? DEPARE01(&rules) : DEPCNT02(&rules));
    if (!drawn) return 1;
    std::cout << char(obj.m_DisplayCat) << '\n' << drawn;
    std::free(drawn);
}
