// SPDX-License-Identifier: GPL-2.0-or-later
// OpenCPN 5.14.2 的 LITDSN01，保留图面灯质的分组、空格和米制单位。
#include "light_parts.h"
#include "../src/portrayal_number.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace enc::gl::lights {
std::optional<double> number(const FeatureInfo& info,std::string_view key)
{
    return portrayalNumber(info.attribute(key));
}
std::vector<int> codes(const FeatureInfo& info,std::string_view key)
{
    auto text=info.attribute(key);
    std::vector<int> out;
    while (!text.empty()) {
        const auto split=text.find(',');
        const auto token=text.substr(0,split);
        int v=0;
        const auto r=std::from_chars(token.data(),token.data()+token.size(),v);
        if (r.ec==std::errc{} && r.ptr==token.data()+token.size()) out.push_back(v);
        if (split==text.npos) break;
        text.remove_prefix(split+1);
    }
    return out;
}
std::string description(const FeatureInfo& info)
{
    static constexpr const char* terms[]={"","F","Fl","LFl","Q","VQ","UQ","Iso","Occ","IQ","IVQ","IUQ","Mo",
        "F + Fl","Fl + LFl","Occ + Fl","F + LFl","Al Occ","Al LFl","Al Fl","Al Grp","F","F","F","F",
        "Q + LFl","VQ + LFl","UQ + LFl","Alt","F + Alt"};
    const int code=int(number(info,"LITCHR").value_or(0));
    std::string out=code>0 && code<int(std::size(terms)) ? terms[code] : "";
    const auto group=info.attribute("SIGGRP");
    auto plus=out.find(" + ");
    if (plus==out.npos) {
        if (group!="(1)") out+=group;
    } else {
        out.insert(plus,"(?)");
        auto rest=group;
        for(int i=0;i<2 && !rest.empty();++i) {
            auto open=rest.find('('),end=rest.find(')');
            if(open==rest.npos || end==rest.npos || end<=open+1) break;
            auto term=rest.substr(open+1,end-open-1);
            if (!i) out[plus+1]=term.front();
            else if(term!="1") out+="("+std::string(term)+")";
            rest.remove_prefix(end+1);
        }
    }
    const bool sector=bool(number(info,"SECTR1"));
    const auto colors=codes(info,"COLOUR");
    if (!sector && !colors.empty()) {
        out+=' ';
        for(const int c:colors) {
            if (c==1) out+='W'; else if(c==3) out+='R'; else if(c==4) out+='G'; else if(c==6) out+='Y';
        }
    }
    const auto measurement=[&](std::string_view key,const char* suffix,bool decimal) {
        if(auto v=number(info,key)) {
            std::ostringstream s;
            s.imbue(std::locale::classic());
            s<<' '<<std::fixed<<std::setprecision(decimal && std::abs(std::round(*v)-*v)>.01?1:0)<<*v<<suffix;
            out+=s.str();
        }
    };
    measurement("SIGPER","s",true);
    measurement("HEIGHT","m",false);
    if (!sector) measurement("VALNMR","Nm",false);
    if (code==21 || code==23) out+=" (vert)";
    if (code==22 || code==24) out+=" (horz)";
    return out;
}
}
