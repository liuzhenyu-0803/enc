// 编译固定版的实际 TX、TE 与 S57Obj 属性读取函数，逐输入输出文字和布局参数。
#include <wx/string.h>
#include <wx/tokenzr.h>
#include <wx/utils.h>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>

namespace {
enum { OGR_STR, OGR_REAL, OGR_INT };
struct S57attVal { int valType; void* value; };
struct AttArray {
    std::deque<S57attVal> entries;
    S57attVal* Item(int index) { return &entries.at(index); }
};
struct S57Obj {
    char* att_array;
    int n_attr;
    AttArray* attVal;
    int GetAttributeIndex(const char*);
    wxString GetAttrValueAsString(const char*);
};
struct ObjRazRules { S57Obj* obj; };
struct Rules { const char* INSTstr; };
struct S52_TextC {
    char hjust=0,vjust=0,space=0,style=0,weight=0,width=0;
    int bsize=0,xoffs=0,yoffs=0,dis=0;
    bool bnat=false,bspecial_char=false;
    wxString frmtd;
    std::string pcol;
};
struct s52plib {
    int m_nHeightUnitDisplay;
    bool m_bShowNationalTexts;
    std::unordered_map<int,std::string> m_natsur_hash;
    std::string getColor(const char* key) { return key; }
    void InitializeNatsurHash();
    char* _getParamVal(ObjRazRules*,char*,char*,int);
    char* _parseTEXT(ObjRazRules*,S52_TextC*,char*);
    S52_TextC* S52_PL_parseTX(ObjRazRules*,Rules*,char*);
    S52_TextC* S52_PL_parseTE(ObjRazRules*,Rules*,char*);
};
#define MAXL 512
#define APOS 39
#include "upstream_text.inc"
}

int main()
{
    s52plib library{};
    library.InitializeNatsurHash();
    std::string row;
    while (std::getline(std::cin,row)) {
        std::istringstream input(row);
        std::string flags,command,pair,names;
        std::getline(input,flags,'\t');
        std::getline(input,command,'\t');
        library.m_nHeightUnitDisplay=flags.at(0)-'0';
        library.m_bShowNationalTexts=flags.at(1)=='1';
        AttArray values;
        std::deque<double> reals;
        std::deque<int> integers;
        std::deque<std::string> strings;
        while (std::getline(input,pair,'\t')) {
            if (pair.empty()) continue;
            const auto key=pair.substr(1,6),raw=pair.substr(8);
            names+=key;
            if (pair.front()=='F') {
                reals.push_back(std::stod(raw));
                values.entries.push_back({OGR_REAL,&reals.back()});
            } else if (pair.front()=='I' || pair.front()=='E') {
                integers.push_back(std::stoi(raw));
                values.entries.push_back({OGR_INT,&integers.back()});
            } else {
                strings.push_back(raw);
                values.entries.push_back({OGR_STR,strings.back().data()});
            }
        }
        S57Obj obj{names.data(),int(values.entries.size()),&values};
        ObjRazRules rz{&obj};
        Rules rules{command.c_str()+3};
        std::unique_ptr<S52_TextC> result(command.substr(0,2)=="TX" ? library.S52_PL_parseTX(&rz,&rules,nullptr) :
                                                                     library.S52_PL_parseTE(&rz,&rules,nullptr));
        if (result && !result->frmtd.empty()) {
            std::cout<<result->frmtd.ToUTF8().data()<<'\t'<<result->pcol<<'\t'<<result->bsize<<'\t'<<result->weight
                     <<'\t'<<result->hjust<<'\t'<<result->vjust<<'\t'<<result->xoffs<<'\t'<<result->yoffs<<'\t'<<result->dis;
        }
        std::cout<<'\n';
    }
}
