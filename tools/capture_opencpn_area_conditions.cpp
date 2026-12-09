// 用固定版上游原函数与实际 wxString 生成独立规则证据，仅在重采样时编译。
#include <wx/string.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace {
// 探针输入是已写入 SENC 的对象属性，缺项保持缺项。
struct S57Obj {
    std::string className;
    const char* FeatureName;
    int Primitive_type;
    std::map<std::string,std::string> attributes;
};
struct ObjRazRules { S57Obj* obj; };
enum { GEO_POINT=1, GEO_LINE=2, GEO_AREA=3, S52_MAR_SYMBOLIZED_BND=0 };
int symbolized;
int S52_getMarinerParam(int) { return symbolized; }
bool GetIntAttr(S57Obj* obj,const char* key,int& out) {
    const auto found=obj->attributes.find(key);
    if (found==obj->attributes.end()) return false;
    out=std::stoi(found->second);
    return true;
}
wxString* GetStringAttrWXS(S57Obj* obj,const char* key) {
    const auto found=obj->attributes.find(key);
    return found==obj->attributes.end()?nullptr:new wxString(found->second.c_str(),wxConvUTF8);
}
#include "upstream_area.inc"
}

// 每行一个输入，保留 OP 与记录分隔符，供脚本单独核对上游解释器的有效指令。
int main() {
    std::string row;
    while (std::getline(std::cin,row)) {
        std::istringstream fields(row);
        std::string proc,attribute;
        S57Obj obj{};
        fields>>proc>>obj.className>>obj.Primitive_type>>symbolized;
        obj.FeatureName=obj.className.c_str();
        while (fields>>attribute) {
            const auto pos=attribute.find('=');
            if (pos==std::string::npos) return 2;
            obj.attributes.emplace(attribute.substr(0,pos),attribute.substr(pos+1));
        }
        ObjRazRules rules{&obj};
        void* result=nullptr;
        if (proc=="QUAPOS01") result=QUAPOS01(&rules);
        else if (proc=="SLCONS03") result=SLCONS03(&rules);
        else if (proc=="RESARE02") result=RESARE02(&rules);
        else if (proc=="RESTRN01") result=RESTRN01(&rules);
        else if (proc!="RESARE01") return 2;
        if (result) std::cout<<static_cast<char*>(result);
        std::free(result);
        std::cout<<'\n';
    }
}
