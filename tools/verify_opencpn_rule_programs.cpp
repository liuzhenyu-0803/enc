// 将固定源代码的三个绘制循环重定向到指令记录器。完全不渲染或读取画面。
#include "../sdk/src/rule_program.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace std;
struct Rule { int index; };
enum RuleType { RUL_NONE, RUL_ARC_2C, RUL_MUL_SG, RUL_TXT_TX, RUL_TXT_TE, RUL_SYM_PT,
                RUL_SIM_LN, RUL_COM_LN, RUL_ARE_CO, RUL_ARE_PA, RUL_CND_SY };
struct Rules { Rules* next; char *INST0,*INSTstr; Rule* razRule; int ruleType,n_sequence; bool b_private_razRule; };
struct wxCharBuffer { const char* bytes; const char* data() const {return bytes;} };
struct wxString : string {
    using string::string;
    wxString(const char* s,int):string(s) {}
    wxCharBuffer ToUTF8() const {return {c_str()};}
};
constexpr int wxConvUTF8=0;
#define _T(x) x
struct Object { bool bCS_Added; Rules* CSrules; const char* FeatureName; };
struct Lookup { Rules* ruleList; };
struct ObjRazRules {Object* obj; Lookup* LUP;};
struct s52plib {
    using Registry=map<string,Rule*>;
    map<string,Rule> entries;
    Registry points,lines,patterns,procedures;
    Registry *_symb_sym=&points,*_line_sym=&lines,*_patt_sym=&patterns,*_cond_sym=&procedures;
    Registry* registry(string_view op) {
        if (op=="SY") return &points;
        if (op=="LC") return &lines;
        if (op=="AP") return &patterns;
        return op=="CS" ? &procedures : nullptr;
    }
    Rule* resolved(string_view op,string_view key) {
        auto* table=registry(op);
        if (!table) return nullptr;
        const auto exact=table->find(string(key));
        if (exact!=table->end() && exact->second) return exact->second;
        if (op=="LC" || op=="SY") return points["QUESMRK1"];
        return op=="AP" ? patterns["QUESMRK1V"] : procedures["QUESMRK1"];
    }
    Rules* StringToRules(const wxString&);
    bool m_pdc=false;
    string condition;
    vector<string> trace;
    void object(ObjRazRules*),area(ObjRazRules*),labels(ObjRazRules*);
    void GetAndAddCSRules(ObjRazRules* obj,Rules* call) {
        if (call->razRule) obj->obj->CSrules=StringToRules(condition.c_str());
    }
    static string token(const Rules* r) {
        const char* start=r->INSTstr-3;
        return string(start,3+strcspn(r->INSTstr,";\037"));
    }
    // 每个回调记录原函数收到的参数，包括原表遗漏的右括号。
#define RECORD(method) void method(ObjRazRules*,Rules* r) { trace.push_back(token(r)); }
    RECORD(RenderTX) RECORD(RenderTE) RECORD(RenderSY) RECORD(RenderLS) RECORD(RenderGLLS)
    RECORD(RenderLC) RECORD(RenderMPS) RECORD(RenderCARC) RECORD(RenderToGLAC) RECORD(RenderToGLAP)
#undef RECORD
};
#include "upstream_rule_program.inc"

// 按上游自己的存储区所有权释放测试中的每个节点。
void release(Rules* r) {
    if (r) free(r->INST0);
    while (r) {
        auto* next=r->next;
        if (r->b_private_razRule) free(r->razRule);
        free(r); r=next;
    }
}

// 从 stdin 输入 RCID、物标、源指令和 CS 返回，首个差异直接报告源行及整条指令。
int main() {
    string line;
    s52plib plib;
    size_t cases=0;
    while (getline(cin,line)) {
        if (line.rfind("@registry ",0)==0) {
            const auto op=line.substr(10,2),key=line.substr(13);
            auto& record=plib.entries[op+key];
            (*plib.registry(op))[key]=&record;
            continue;
        }
        const auto a=line.find('\t'),b=line.find('\t',a+1),c=line.find('\t',b+1);
        if (c==line.npos) return 2;
        const string name=line.substr(a+1,b-a-1), program=line.substr(b+1,c-b-1)+'\037';
        plib.condition=line.substr(c+1)+'\037';
        Lookup lookup{plib.StringToRules(program.c_str())};
        vector<string> expected,actual;
        for (auto r=lookup.ruleList;r;r=r->next) expected.push_back(plib.token(r));
        auto* original=lookup.ruleList;
        bool keysMatch=true;
        enc::s52::visitRuleSource(program,[&](auto r){
            actual.emplace_back(r.text);
            if (!original) { keysMatch=false; return; }
            if (plib.registry(r.opcode()) && original->razRule!=plib.resolved(r.opcode(),r.key)) keysMatch=false;
            original=original->next;
        });
        if (!keysMatch) { cerr<<"resource "<<line<<endl; return 1; }
        if (actual!=expected) { cerr<<"parse "<<line<<endl; return 1; }
        const auto expanded=enc::s52::expandRuleSource(program,[&](string_view key){
            return plib.resolved("CS",key) ? string_view(plib.condition) : string_view{};
        });
        using Pass=void(s52plib::*)(ObjRazRules*);
        for (const auto pass:{Pass(&s52plib::object),Pass(&s52plib::area),Pass(&s52plib::labels)}) {
            Object obj{false,nullptr,name.c_str()};
            ObjRazRules rz{&obj,&lookup};
            plib.trace.clear();
            (plib.*pass)(&rz);
            actual.clear();
            enc::s52::visitRuleSource(expanded,[&](auto r){
                const auto op=r.opcode();
                const bool fill=op=="AC" || op=="AP";
                const bool text=op=="TX" || op=="TE";
                if (pass==&s52plib::area ? fill : pass==&s52plib::labels ? text : !fill && op!="CS")
                    actual.emplace_back(r.text);
            });
            release(obj.CSrules);
            if (actual!=plib.trace) {
                cerr<<"dispatch "<<line<<"\nOpenCPN: ";
                for (const auto& cmd:plib.trace) cerr<<cmd<<';';
                cerr<<"\nSDK: "<<expanded<<endl;
                return 1;
            }
        }
        release(lookup.ruleList);
        ++cases;
    }
    cout<<cases<<endl;
}
