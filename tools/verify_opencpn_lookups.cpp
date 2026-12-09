// 独立编译固定源码的 FindBestLUP、CompareLUPObjects；读入的整型、实型、字串对应 SENC。
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// 仅提供原函数使用的数组视图，候选行和属性值由输入流按 SENC 类型构造。
struct LUPrec {
    char OBCL[7]{};
    int rcid=0,nSequence=0;
    std::vector<std::string> ATTArray;
};
struct wxArrayOfLUPrec {
    std::vector<LUPrec> rows;
    auto GetCount() const { return rows.size(); }
    LUPrec* Item(std::size_t i) { return &rows.at(i); }
};
enum { OGR_INT,OGR_INT_LST,OGR_REAL,OGR_STR };
struct S57attVal { int valType; const void* value; };
struct Value {
    std::string text;
    int type=OGR_STR, integer=0;
    double real=0;
};
struct Values {
    std::vector<Value> values;
    S57attVal result{};
    S57attVal* Item(std::size_t i) {
        const auto& v=values.at(i);
        result.valType=v.type;
        if (v.type==OGR_INT) result.value=&v.integer;
        else if (v.type==OGR_REAL) result.value=&v.real;
        else result.value=v.text.c_str();
        return &result;
    }
};
struct S57Obj { char* att_array; int n_attr; Values* attVal; };
struct s52plib {
    LUPrec* FindBestLUP(wxArrayOfLUPrec*,unsigned,unsigned,S57Obj*,bool);
};
#include "upstream_lookup.inc"

// 多个字段可以含空格、逗号或 UTF-8 文字，以一个制表符分开。
int main() {
    std::map<std::string,std::map<std::string,wxArrayOfLUPrec>> tables;
    std::map<std::string,std::map<int,std::string>> owners;
    std::string line;
    s52plib library;
    while (std::getline(std::cin,line)) {
        std::istringstream input(line);
        std::string op,table,object,value;
        std::getline(input,op,'\t'); std::getline(input,table,'\t'); std::getline(input,object,'\t');
        if (op=="row") {
            LUPrec r;
            if (object.size()>6) return 2;
            std::memcpy(r.OBCL,object.data(),object.size());
            std::getline(input,value,'\t'); r.rcid=std::stoi(value);
            std::getline(input,value,'\t'); r.nSequence=std::stoi(value);
            while (std::getline(input,value,'\t')) {
                if (value.size()<6) continue;
                if (value.size()==6) value+=' ';
                r.ATTArray.push_back(value);
            }
            auto& ids=owners[table];
            if (const auto previous=ids.find(r.rcid);previous!=ids.end()) {
                auto& rows=tables[table][previous->second].rows;
                rows.erase(std::find_if(rows.begin(),rows.end(),[&](const LUPrec& item){return item.rcid==r.rcid;}));
            }
            ids[r.rcid]=object;
            auto& group=tables[table][object].rows;
            const auto pos=std::lower_bound(group.begin(),group.end(),&r,[](LUPrec& a,LUPrec* b){return CompareLUPObjects(&a,b)<0;});
            group.insert(pos,std::move(r));
        } else if (op=="query") {
            Values attrs;
            std::string packed;
            while (std::getline(input,value,'\t')) {
                if (value.size()<8) continue;
                const char type=value[0];
                auto& v=attrs.values.emplace_back();
                v.text=value.substr(7);
                packed+=value.substr(1,6);
                if (type=='E' || type=='I') {v.type=OGR_INT; v.integer=std::atoi(v.text.c_str());}
                else if (type=='F') {v.type=OGR_REAL; v.real=std::atof(v.text.c_str());}
            }
            S57Obj obj{packed.empty()?nullptr:packed.data(),int(attrs.values.size()),&attrs};
            auto& rows=tables[table][object];
            auto* winner=library.FindBestLUP(&rows,0,unsigned(rows.GetCount()),&obj,false);
            std::cout<<(winner?winner->rcid:-1)<<'\n';
        } else return 2;
    }
}
