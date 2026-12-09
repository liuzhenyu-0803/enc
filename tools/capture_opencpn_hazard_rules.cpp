// 单独调用 OpenCPN 5.14.2 的条件过程，读取安全等深线和安全水深可分别传入时的原始绘制指令。
#include <wx/string.h>
#include <wx/log.h>
#include <wx/math.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <list>
#include <map>
#include <string>

namespace {
// 驱动只提供固定点要素的属性接口、关联水域列表、显示类别以及海员参数。
struct S57Obj;
struct s57chart {
    S57Obj* water;
    // 与固定点相交的 DEPARE 对象由采集脚本从输入单元查询。
    std::list<S57Obj*>* associated(S57Obj*) {
        return water ? new std::list<S57Obj*>{water} : new std::list<S57Obj*>{};
    }
};
struct chart_context {
    s57chart* chart;
    decltype(&s57chart::associated) pt2GetAssociatedObjects = &s57chart::associated;
};
enum { GEO_POINT = 1, GEO_LINE = 2, GEO_AREA = 3, DISPLAYBASE = 'D' };
struct S57Obj {
    const char* FeatureName;
    int Primitive_type;
    chart_context* m_chart_context;
    std::map<std::string,std::string> attributes;
    int m_DisplayCat = 'S';
};
struct ObjRazRules { S57Obj* obj; };
struct DisplayUnits { int m_nDepthUnitDisplay = 1; };
DisplayUnits metres;
DisplayUnits* ps52plib = &metres;
enum MarinerParameter { S52_MAR_SAFETY_CONTOUR, S52_MAR_SAFETY_DEPTH };
double contour, depth;
// 从命令行传给真正条件过程的两个独立双精度值。OpenCPN 的桌面菜单只提供一个开关。
double S52_getMarinerParam(MarinerParameter param) { return param == S52_MAR_SAFETY_DEPTH ? depth : contour; }
// 保留上游属性访问约定，字段不存在时保留调用方的哨兵值。
bool GetIntAttr(S57Obj* obj, const char* name, int& value) {
    const auto p = obj->attributes.find(name);
    if (p == obj->attributes.end()) return false;
    value = std::stoi(p->second);
    return true;
}
bool GetDoubleAttr(S57Obj* obj, const char* name, double& value) {
    const auto p = obj->attributes.find(name);
    if (p == obj->attributes.end()) return false;
    value = std::stod(p->second);
    return true;
}
wxString* GetStringAttrWXS(S57Obj* obj, const char* name) {
    const auto p = obj->attributes.find(name);
    return p == obj->attributes.end() ? nullptr : new wxString(p->second.c_str(),wxConvUTF8);
}

// 由采集脚本从固定提交生成；危险物判断、指令次序与测深格式都在原函数中执行。
#include "upstream_hazards.inc"
}

// 每次进程只计算一个真实点和一组设置，以 ASCII 指令输出，分隔符由调用方按原协议拆解。
int main(int argc, char** argv) {
    if (argc < 6) return 2;
    contour = std::stod(argv[1]);
    depth = std::stod(argv[2]);
    S57Obj water{"DEPARE",GEO_AREA,nullptr,{}};
    s57chart chart{std::string(argv[4]) == "none" ? nullptr : &water};
    chart_context context{&chart};
    S57Obj point{argv[3],GEO_POINT,&context,{}};
    if (std::string(argv[4]) != "missing") water.attributes["DRVAL1"] = argv[4];
    water.attributes["DRVAL2"] = argv[5];
    bool reportCategory = false;
    for (int i=6; i<argc; ++i) {
        const std::string attribute(argv[i]);
        if (attribute == "--area") { point.Primitive_type = GEO_AREA; continue; }
        if (attribute == "--line") { point.Primitive_type = GEO_LINE; continue; }
        if (attribute == "--category") { reportCategory = true; continue; }
        const auto split = attribute.find('=');
        if (split == std::string::npos) return 2;
        if (attribute.substr(0,split) == "UNIT")
            ps52plib->m_nDepthUnitDisplay = std::stoi(attribute.substr(split+1));
        else point.attributes[attribute.substr(0,split)] = attribute.substr(split+1);
    }
    if (std::string(point.FeatureName) == "SOUNDG") {
        std::cout << SNDFRM02(&point, std::stod(point.attributes.at("VALSOU"))).mb_str();
        return 0;
    }
    ObjRazRules rules{&point};
    auto* drawn = static_cast<char*>(point.FeatureName == std::string("WRECKS") ? WRECKS02(&rules) : OBSTRN04(&rules));
    if (!drawn) return 1;
    if (reportCategory) std::cout << char(point.m_DisplayCat) << '\n';
    std::cout << drawn;
    std::free(drawn);
}
