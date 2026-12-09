// 保留 BuildLookup 与 FindBestLUP 的选择顺序，直接读取同版 chartsymbols.xml。
#include <enc/lookup_rules.h>
#include "portrayal_number.h"
#include <cpl_minixml.h>
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <stdexcept>

namespace enc {
namespace {
#include "../../third_party/opencpn/portrayal/lookup_numeric_attributes.inc"
// 名称位置即固定版显示类别或优先级编号。
template<std::size_t N>
int indexOf(const char* const (&names)[N],std::string_view value) {
    const auto found=std::find(std::begin(names),std::end(names),value);
    return found==std::end(names) ? -1 : int(found-std::begin(names));
}
}

// BuildLookup 把六字节属性名补成空格通配符。问号在 FindBestLUP 中不会增加匹配数。
LookupRules::Predicate::Predicate(std::string key,std::string value)
    : attribute(std::move(key)),expected(std::move(value)),kind(Kind::Text)
{
    if (expected.empty() || expected.front()==' ') kind=Kind::Exists;
    else if (expected.front()=='?') kind=Kind::Undefined;
    else if (std::binary_search(std::begin(integerAttributes),std::end(integerAttributes),attribute)) kind=Kind::Integer;
    else if (std::binary_search(std::begin(realAttributes),std::end(realAttributes),attribute)) kind=Kind::Real;
}

// FindBestLUP 按 SENC 类型比较。COLOUR 等列表按原始字节，单值枚举和实数按数值。
bool LookupRules::Predicate::matches(const FeatureInfo& feature) const {
    const auto actual=feature.attribute(attribute);
    if (actual.empty() || kind==Kind::Undefined) return false;
    if (kind==Kind::Exists) return true;
    if (kind==Kind::Text) return actual==expected;
    if (kind==Kind::Real) {
        const auto objValue=portrayalNumber(actual);
        const auto lookupValue=portrayalNumber<float>(expected);
        return objValue && lookupValue && *objValue==*lookupValue;
    }
    if (actual==expected) return true;
    int number=0;
    const auto first=actual.data()+(actual.front()=='+');
    const auto end=actual.data()+actual.size();
    const auto result=std::from_chars(first,end,number);
    return result.ec==std::errc{} && result.ptr==end && number==std::atoi(expected.c_str());
}

LookupRules::LookupRules(const std::filesystem::path& path) {
    CPLXMLTreeCloser tree(CPLParseXMLFile(path.u8string().c_str()));
    const auto* root=tree ? CPLGetXMLNode(tree.get(),"=chartsymbols.lookups") : nullptr;
    if (!root) throw std::runtime_error("Cannot load chart lookups: "+path.u8string());
    constexpr const char* names[]{"Simplified","Paper","Lines","Plain","Symbolized"};
    constexpr const char* priorities[]{"No data","Group 1","Area 1","Area 2","Point Symbol","Line Symbol",
                                       "Area Symbol","Routing","Hazards","Mariners"};
    constexpr const char* categories[]{"Displaybase","Standard","Other","Mariners"};
    std::array<std::map<int,std::string>,5> owners;
    for (const auto* n=root->psChild;n;n=n->psNext) {
        if (n->eType!=CXT_Element || std::string_view(n->pszValue)!="lookup") continue;
        const auto field=[&](const char* key){return CPLGetXMLValue(n,key,"");};
        const int table=indexOf(names,field("table-name")),priority=indexOf(priorities,field("disp-prio"));
        const std::string object=field("name");
        if (table<0 || priority<0 || object.empty()) continue;
        const int rcid=std::stoi(field("RCID")),category=indexOf(categories,field("display-cat"));
        const auto sequenceText=field("id");
        Row row{records_.size(),*sequenceText ? std::stoi(sequenceText) : 0,{}};
        for (const auto* p=n->psChild;p;p=p->psNext) {
            if (p->eType!=CXT_Element || std::string_view(p->pszValue)!="attrib-code") continue;
            const std::string code=CPLGetXMLValue(p,nullptr,"");
            if (code.size()>=6) row.predicates.emplace_back(code.substr(0,6),code.substr(6));
        }
        auto& groups=tables_[table];
        auto& ids=owners[table];
        const auto previous=ids.find(rcid);
        if (previous!=ids.end()) {
            auto bucket=groups.find(previous->second);
            auto& rows=bucket->second;
            const auto replaced=std::find_if(rows.begin(),rows.end(),[&](const Row& r){return records_[r.index].rcid==rcid;});
            row.index=replaced->index;
            rows.erase(replaced);
            if (rows.empty()) groups.erase(bucket);
        }
        ids[rcid]=object;
        LookupRule rule{rcid,priority,category<0?2:category,field("instruction")};
        if (row.index==records_.size()) records_.push_back(std::move(rule));
        else records_[row.index]=std::move(rule);
        auto& rows=groups[object];
        // 同样的谓词数与 id，后定义行按 wxSortedArray 的 lower_bound 插在前面。
        const auto place=std::lower_bound(rows.begin(),rows.end(),row,[](const Row& a,const Row& b){
            if (a.predicates.size()!=b.predicates.size()) return a.predicates.size()>b.predicates.size();
            return a.sequence<b.sequence;
        });
        rows.insert(place,std::move(row));
    }
    if (std::any_of(tables_.begin(),tables_.end(),[](const auto& t){return t.empty();}))
        throw std::runtime_error("Incomplete chart lookup tables: "+path.u8string());
}

const LookupRule* LookupRules::find(const FeatureInfo& feature,LookupTable table,bool fallback) const {
    const auto& rows=tables_.at(static_cast<std::size_t>(table));
    auto group=rows.find(feature.objectClass);
    if (group==rows.end() && fallback) group=rows.find("######");
    if (group==rows.end()) return nullptr;
    const LookupRule* def=nullptr;
    for (const auto& row:group->second) {
        if (row.predicates.empty()) {
            if (!def) def=&records_[row.index];
        } else if (std::all_of(row.predicates.begin(),row.predicates.end(),[&](const auto& p){return p.matches(feature);}))
            return &records_[row.index];
    }
    return def ? def : &records_[group->second.front().index];
}
}
