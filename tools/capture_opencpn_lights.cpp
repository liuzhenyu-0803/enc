// 将灯属性与地理标位传给固定版本的原始条件过程；输出 SY、CA 和 TX，保留同进程遍历顺序。
#include <wx/string.h>
#include <wx/tokenzr.h>
#include <wx/math.h>
#include <wx/log.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <map>
#include <iomanip>
#include <sstream>

namespace {
// 原版函数需要的 SENC 属性值与点记录，数值缺失时保留调用方给定的哨兵。
class LLBBox {
public:
    void Set(double,double,double,double);
    void Expand(const LLBBox&);
    void Invalidate(){m_valid=false;}
    bool GetValid() const {return m_valid;}
    double GetMinLon() const{return m_minlon;} double GetMaxLon() const{return m_maxlon;}
    double GetMinLat() const{return m_minlat;} double GetMaxLat() const{return m_maxlat;}
private:
    bool m_valid=false;
    double m_minlat=0,m_maxlat=0,m_minlon=0,m_maxlon=0;
};
constexpr int PRIO_NUM=1,GEO_POINT=1;
struct S57Obj {
    double m_lat=0,m_lon=0;
    std::map<std::string,std::string> attributes;
    LLBBox BBObj;
    bool geoPtMulti=false;
    int Primitive_type=GEO_POINT;
    void initial();
};
struct ObjRazRules { S57Obj* obj; ObjRazRules* next=nullptr; };
struct Settings { int m_nHeightUnitDisplay = 0; } units;
Settings* ps52plib=&units;
bool GetIntAttr(S57Obj* obj,const char* key,int& value) {
    const auto it=obj->attributes.find(key);
    if (it==obj->attributes.end()) return false;
    value=std::stoi(it->second); return true;
}
bool GetDoubleAttr(S57Obj* obj,const char* key,double& value) {
    const auto it=obj->attributes.find(key);
    if (it==obj->attributes.end()) return false;
    value=std::stod(it->second); return true;
}
bool GetStringAttr(S57Obj* obj,const char* key,char* out,int n) {
    const auto it=obj->attributes.find(key);
    if (it==obj->attributes.end()) return false;
    std::strncpy(out,it->second.c_str(),n); return true;
}
#include "upstream_lights.inc"
#include "capture_opencpn_light_bounds.h"
}

// 每行是一盏灯，整份样本共用原版 lastLat、lastLon、lastDescription 的实际状态。
int main(int argc,char** argv) {
    if (argc==2) return boundsTrace(argv[1]);
    for (std::string line;std::getline(std::cin,line);) {
        std::istringstream input(line);
        S57Obj obj{};
        input>>obj.m_lon>>obj.m_lat;
        for (std::string field;input>>field;) {
            const auto eq=field.find('=');
            if (eq==field.npos) return 2;
            obj.attributes[field.substr(0,eq)]=field.substr(eq+1);
        }
        ObjRazRules rules{&obj};
        auto result=static_cast<char*>(LIGHTS05(&rules));
        std::cout<<result<<'\n';
        std::free(result);
    }
}
