// TX/TE 参数中的带引号字段可包含逗号。所有数值直接转换，格式模板不交给 printf。
#include "point_instructions.h"
#include <enc/area_procedure.h>
#include "../src/portrayal_number.h"
#include "../src/symins.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <regex>
#include <sstream>

namespace enc::gl {
namespace {
// 只移除规则字段两端的空白，保留引号内的名称间隔。
std::string trim(std::string_view text)
{
    const auto a=text.find_first_not_of(" \r\n\t"),b=text.find_last_not_of(" \r\n\t");
    return a==text.npos ? std::string{} : std::string(text.substr(a,b-a+1));
}
// 枚举与格式宽度都必须是完整整数字段。
template<typename T> std::optional<T> number(std::string_view text)
{
    if (text.empty()) return {};
    T value{};
    const auto r=std::from_chars(text.data(),text.data()+text.size(),value);
    return (r.ec==std::errc{} && r.ptr==text.data()+text.size()) ? std::optional<T>(value) : std::nullopt;
}
// TE 属性名和 S-57 枚举值都按逗号依次读取。
std::vector<std::string> list(std::string text)
{
    std::istringstream stream(text);
    std::vector<std::string> result;
    while (std::getline(stream,text,',')) result.push_back(trim(text));
    return result;
}
// 解析常量、属性及缺省表达式；底质使用显示库指定的英文短名。
std::string attribute(const FeatureInfo& feature,const std::string& key)
{
    if (key.size()>=2 && key.front()==39 && key.back()==39) return key.substr(1,key.size()-2);
    const auto split=key.find('=');
    const auto name=key.substr(0,split);
    std::string value(feature.attribute(name));
    if (value.empty() && name=="OBJNAM") value=feature.name.empty() ? std::string(feature.attribute("NOBJNM")) : feature.name;
    if (value.empty() && split!=key.npos) value=key.substr(split+1);
    if (name!="NATSUR") return value;
    static const std::map<int,std::string> names{{1,"mud"},{2,"clay"},{3,"silt"},{4,"sand"},{5,"stone"},{6,"gravel"},
        {7,"pebbles"},{8,"cobbles"},{9,"rock"},{11,"lava"},{14,"coral"},{17,"shells"},{18,"boulder"},{51,"Wd"},{56,"Bo"}};
    std::string result;
    for (const auto& entry:list(value)) {
        const auto it=names.find(number<int>(entry).value_or(-1));
        if (!result.empty()) result+=',';
        result+=it==names.end()?"unk":it->second;
    }
    return result;
}
// 把 TE 的模板占位符依次与实际属性配对，任一必需属性缺失便省略该项。
std::string formatted(const PointCommand& cmd,const FeatureInfo& obj)
{
    if (cmd.op=="TX") return attribute(obj,cmd.args[0]);
    const auto pattern=attribute(obj,cmd.args[0]);
    const auto keys=list(attribute(obj,cmd.args[1]));
    static const std::regex conversion("%(0?)([0-9]*)(?:\\.([0-9]+))?l?([sdf])");
    std::size_t cursor=0,index=0;
    std::string result;
    for (std::sregex_iterator it(pattern.begin(),pattern.end(),conversion),end;it!=end;++it) {
        if (index>=keys.size()) return {};
        const auto& match=*it;
        auto val=attribute(obj,keys[index++]);
        // S52_PL_parseTE 省略带 GDAL 空数值标记的整条注记，避免显示虚假的净空或水深。
        if (val.empty() || val=="2147483641") return {};
        if (match[4]=="f") {
            const auto v=portrayalNumber(val);
            if (!v) return {};
            std::ostringstream out;
            out.imbue(std::locale::classic());
            out<<std::fixed<<std::setprecision(std::clamp(number<int>(match[3].str()).value_or(0),0,12))<<*v;
            val=out.str();
        } else if (match[4]=="d") {
            const auto v=number<long long>(val);
            if (!v) return {};
            val=std::to_string(*v);
        }
        const auto width=std::size_t(std::clamp(number<int>(match[2].str()).value_or(0),0,64));
        if (width>val.size()) val.insert(0,width-val.size(),match[1].length()?'0':' ');
        result+=pattern.substr(cursor,match.position()-cursor)+val;
        cursor=match.position()+match.length();
    }
    return index==keys.size()?result+pattern.substr(cursor):std::string{};
}
}

// 拆分一行显示指令，引号内的逗号保留为参数内容。
std::vector<PointCommand> parsePointCommands(std::string_view str)
{
    std::vector<PointCommand> out;
    std::size_t i=0;
    while (i<str.size()) {
        const auto end=str.find(';',i);
        const auto part=trim(str.substr(i,end==str.npos ? str.size()-i : end-i));
        i=end==str.npos?str.size():end+1;
        if (part.size()<4 || part[2]!='(') continue;
        PointCommand cmd{part.substr(0,2),{}};
        bool quoted=false;
        std::string field;
        for (std::size_t j=3;j<part.size();++j) {
            const char c=part[j];
            if (c==39) quoted=!quoted;
            if (!quoted && c==')') break;
            if (!quoted && c==',') { cmd.args.push_back(trim(field)); field.clear(); }
            else field+=c;
        }
        cmd.args.push_back(trim(field));
        if (cmd.op=="SY" || cmd.op=="LC" || cmd.op=="AP") cmd.args[0]=part.substr(3,8);
        out.push_back(std::move(cmd));
    }
    return out;
}

// 将 S-52 字体规格、偏移和显示组与真实源文字一起交给宿主字体服务。
std::optional<ChartTextRequest> pointText(const PointCommand& cmd,const FeatureInfo& feature)
{
    const std::size_t pos=cmd.op=="TE"?2:1;
    if ((cmd.op!="TE" && cmd.op!="TX") || cmd.args.size()<pos+8) return {};
    const auto n=[&](std::size_t i,int fallback) {
        const auto& key=cmd.args[pos+i];
        return number<int>(key).value_or(number<int>(attribute(feature,key)).value_or(fallback));
    };
    const auto face=attribute(feature,cmd.args[pos+3]);
    if (face.size()<4) return {};
    ChartTextRequest text;
    text.text=formatted(cmd,feature);
    if (text.text.empty()) return {};
    text.bodyPoints=std::clamp(number<int>(face.substr(3)).value_or(0),1,100);
    text.weight=face[1]-'0';
    text.horizontal=n(0,3); text.vertical=n(1,1); text.xOffset=n(4,0); text.yOffset=n(5,0);
    text.group=n(7,0); text.colorName=cmd.args[pos+6];
    return text;
}

// 按空间质量、浮动平台和新增物标的属性展开条件指令。
std::optional<std::string> pointCondition(std::string_view procedure,const FeatureInfo& f,int primitive,
                                         int quality,bool floating)
{
    if (procedure=="QUAPOS01") {
        const bool inaccurate=quality>=2 && quality<=9;
        if (primitive==2) return inaccurate?"LC(LOWACC21)":"LS(SOLD,1,CSTLN)";
        if (!inaccurate) return "";
        if (quality==4) return "SY(QUAPOS01)";
        if (quality==5) return "SY(QUAPOS02)";
        return quality==7 || quality==8?"SY(QUAPOS03)":"SY(LOWACC01)";
    }
    if (procedure=="DATCVR01") return dataCoverageLine;
    if (procedure=="TOPMAR01") {
        constexpr std::array<int,34> floats{0,2,4,10,12,13,14,65,17,16,8,7,14,5,6,0,0,0,10,13,14,13,14,14,2,4,10,17,18,2,17,14,10,0};
        constexpr std::array<int,34> fixed{0,22,24,30,32,33,34,85,86,36,28,27,14,25,26,88,87,0,30,33,34,33,34,34,22,24,30,86,89,22,86,14,30,0};
        const auto raw=f.attribute("TOPSHP");
        if (raw.empty()) return "SY(QUESMRK1)";
        const auto index=number<int>(raw).value_or(0);
        const int id=index>0 && index<int(fixed.size()) ? (floating?floats:fixed)[index] : 0;
        if (!id) return floating?"SY(TMARDEF2)":"SY(TMARDEF1)";
        return std::string("SY(TOPMAR")+(id<10?"0":"")+std::to_string(id)+")";
    }
    if (procedure=="SYMINS01") return std::string(encodedSymbolInstructions(f));
    return {};
}
}
