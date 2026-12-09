// TX/TE 参数求值和格式化；上游产品字典与字体请求独立于窗口系统。
#include "point_instructions.h"
#include "../src/rule_program.h"
#include <enc/area_procedure.h>
#include "../src/portrayal_number.h"
#include "../src/s52_source.h"
#include <algorithm>
#include <enc/light_procedure.h>
#include <cpl_string.h>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <iomanip>
#include <locale>
#include <regex>
#include <sstream>
#include <unordered_map>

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
#include "../../third_party/opencpn/portrayal/text_numeric_attributes.inc"

struct s52plib {
    std::unordered_map<int,std::string> m_natsur_hash;
    void InitializeNatsurHash();
};
#include "../../third_party/opencpn/portrayal/text_natsur.inc"
// S57Obj::GetAttrValueAsString 以 %g 输出 SENC double，保留六个有效数。GDAL 的源属性继续供查询使用。
std::string numericText(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::defaultfloat << std::setprecision(6) << value;
    return stream.str();
}

// _getParamVal 复制最多 511 字节；若截断多字节字符，随后的 wxString(UTF8) 转换失败。
std::string clippedText(std::string_view value)
{
    constexpr std::size_t limit=511;
    const auto end=std::min(value.size(),limit);
    if (end<value.size() && (static_cast<unsigned char>(value[end])&0xc0)==0x80) return {};
    return std::string(value.substr(0,end));
}

// 固定版 _getParamVal 将六字符字段解释为源属性，短项为常量，缺省值按相同规则再次解析。
std::string attribute(const FeatureInfo& feature, std::string_view key, ChartTextSettings settings)
{
    if (key.size()>=2 && key.front()==39 && key.back()==39) return clippedText(key.substr(1,key.size()-2));
    if (key.size()<6) return std::string(key);
    if (key=="LITDSN01" && feature.objectClass=="LIGHTS") return lightChartDescription(feature,settings);
    const bool hasDefault=key.size()>6 && key[6]=='=';
    const auto name=key.substr(0,6); // GetAttributeIndex 只比较前六个字节。
    const auto raw=feature.attribute(name);
    if (raw.empty()) return hasDefault ? attribute(feature,key.substr(7),settings) : std::string{};
    if (name=="NATSUR") {
        static const auto names=[] {
            s52plib library;
            library.InitializeNatsurHash();
            return std::move(library.m_natsur_hash);
        }();
        std::string result;
        for (const auto& entry:list(std::string(raw))) {
            const auto it=names.find(number<int>(entry).value_or(-1));
            if (!result.empty()) result+=',';
            result+=it==names.end()?"unk":it->second;
        }
        return clippedText(result);
    }
    if (raw=="2147483641") return std::string(raw);
    if (std::binary_search(std::begin(textRealKeys),std::end(textRealKeys),name)) {
        const auto numeric=portrayalNumber(raw);
        if (!numeric) return {};
        const auto value=numericText(*numeric);
        // VERCSA 是安全垂直净空；原版只对下列五种高度转换到英尺。
        if (settings.heightInFeet && (name=="VERCLR" || name=="VERCCL" || name=="VERCOP" || name=="ELEVAT" || name=="HEIGHT")) {
            const auto metres=portrayalNumber(value);
            if (!metres) return {};
            std::ostringstream feet;
            feet.imbue(std::locale::classic());
            feet << std::fixed << std::setw(4) << std::setprecision(1) << *metres*3.280839895013123;
            return feet.str();
        }
        return value;
    }
    if (std::binary_search(std::begin(textIntegerKeys),std::end(textIntegerKeys),name)) {
        const auto numeric=number<int>(raw);
        return numeric ? std::to_string(*numeric) : std::string{};
    }
    return clippedText(raw);
}

// S52_PL_parseTE 使用 C 的数字格式（包含符号、域宽、精度）。先验证转换再传类型匹配的值。
std::string formatted(const PointCommand& cmd,const FeatureInfo& obj,ChartTextSettings settings)
{
    auto value=attribute(obj,cmd.args[0],settings);
    if (value.empty()) return {};
    if (cmd.op=="TX") {
        if (settings.nationalNames && cmd.args[0].find("OBJNAM")!=std::string::npos) {
            const auto local=obj.attribute("NOBJNM");
            if (!local.empty() && local!="NOBJNM") return clippedText(local);
        }
        return value;
    }
    const auto keys=list(attribute(obj,cmd.args[1],settings));
    static const std::regex conversion("%([-+ #0]*)([0-9]{0,3})(?:\\.([0-9]{0,3}))?l?([sdfi])");
    std::string result;
    auto at=value.cbegin();
    for (std::size_t i=0; at!=value.cend();) {
        const auto start=std::find(at,value.cend(),'%');
        result.append(at,start);
        if (start==value.cend()) break;
        std::smatch match;
        if (!std::regex_search(start,value.cend(),match,conversion,std::regex_constants::match_continuous) ||
            i>=keys.size()) return {};
        auto arg=attribute(obj,keys[i++],settings);
        if (arg.empty() || arg=="2147483641") return {};
        auto spec=match[0].str();
        const auto type=spec.back();
        // 改用 int 的 %d/%i，%s 不允许宽字符串；固定显示表的 l 只出现于 %lf。
        if (spec.size()>2 && spec[spec.size()-2]=='l' && type!='f') return {};
        char buffer[512];
        int written=0;
        if (type=='s') written=CPLsnprintf(buffer,sizeof(buffer),spec.c_str(),arg.c_str());
        else if (type=='f') {
            // 高度转换按 %4.1f 可能有补白；再次格式化时 atof 会跳过它。
            const auto n=portrayalNumber(trim(arg));
            if (!n) return {};
            written=CPLsnprintf(buffer,sizeof(buffer),spec.c_str(),*n);
        } else {
            const auto n=number<int>(arg);
            if (!n) return {};
            written=CPLsnprintf(buffer,sizeof(buffer),spec.c_str(),*n);
        }
        if (written<0 || std::size_t(written)>=sizeof(buffer) || result.size()+written>=sizeof(buffer)) return {};
        result.append(buffer,std::size_t(written));
        at=match[0].second;
    }
    return result;
}
}

// 拆分一行显示指令，引号内的逗号保留为参数内容。
std::vector<PointCommand> parsePointCommands(std::string_view str)
{
    std::vector<PointCommand> out;
    s52::visitRuleSource(str,[&](s52::RuleSlice slice) {
        const auto part=slice.text;
        PointCommand cmd{std::string(slice.opcode()),{}};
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
        const auto operands=part.substr(3);
        if (cmd.op=="AC") {
            cmd.args.front()=operands.substr(0,5);
        } else if (cmd.op=="LS" && operands.size()>=7) {
            // RenderGLLS / RenderLS_Dash_GLSL 读取固定字节偏移，用 atoi 解释宽度。
            const auto prefix=operands.substr(0,4);
            const auto width=std::strtol(std::string(operands.substr(5)).c_str(),nullptr,10);
            cmd.args={prefix=="DASH" || prefix=="DOTT" ? std::string(prefix) : "SOLD",
                      std::to_string(width),std::string(operands.substr(7,5))};
        }
        if (cmd.op=="SY" || cmd.op=="LC" || cmd.op=="AP" || cmd.op=="CS") cmd.args[0]=slice.key;
        out.push_back(std::move(cmd));
    });
    return out;
}

// 将 S-52 字体规格、偏移和显示组与真实源文字一起交给宿主字体服务。
std::optional<ChartTextRequest> pointText(const PointCommand& cmd,const FeatureInfo& feature,ChartTextSettings settings)
{
    const std::size_t pos=cmd.op=="TE"?2:1;
    if ((cmd.op!="TE" && cmd.op!="TX") || cmd.args.size()<pos+8) return {};
    const auto n=[&](std::size_t i,int fallback) {
        const auto& key=cmd.args[pos+i];
        return number<int>(key).value_or(number<int>(attribute(feature,key,settings)).value_or(fallback));
    };
    const auto face=attribute(feature,cmd.args[pos+3],settings);
    if (face.size()<4) return {};
    ChartTextRequest text;
    text.text=formatted(cmd,feature,settings);
    if (text.text.empty()) return {};
    text.bodyPoints=std::clamp(number<int>(face.substr(3)).value_or(0),1,100);
    text.weight=face[1]-'0';
    text.horizontal=n(0,3); text.vertical=n(1,1); text.xOffset=n(4,0); text.yOffset=n(5,0);
    text.group=n(7,0); text.colorName=attribute(feature,cmd.args[pos+6],settings);
    return text;
}

// 按空间质量、浮动平台和新增物标的属性展开条件指令。
std::optional<std::string> pointCondition(std::string_view procedure,const FeatureInfo& f,int primitive,
                                         int quality,bool floating)
{
    if (procedure=="QUAPOS01") {
        int priority=0;
        return chartAreaProcedure(procedure,f,{},priority,primitive,quality);
    }
    if (procedure=="DATCVR01") return s52::coverage();
    if (procedure=="TOPMAR01") return s52::topmark(f,floating);
    if (procedure=="SYMINS01") return s52::symbolInstructions(f);
    return {};
}
}
