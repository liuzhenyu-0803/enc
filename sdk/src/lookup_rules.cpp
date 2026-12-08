// 保留 BuildLookup 与 FindBestLUP 的选择顺序，直接读取同版 chartsymbols.xml。
#include <enc/lookup_rules.h>
#include "portrayal_number.h"
#include <cpl_minixml.h>
#include <algorithm>
#include <stdexcept>

namespace enc {
namespace {
// 名称位置即固定版显示类别或优先级编号。
template<std::size_t N>
int indexOf(const char* const (&names)[N],std::string_view value) {
    const auto found=std::find(std::begin(names),std::end(names),value);
    return found==std::end(names) ? -1 : int(found-std::begin(names));
}
bool match(const FeatureInfo& feature,const std::pair<std::string,std::string>& predicate) {
    const auto& expected=predicate.second;
    if (!expected.empty() && expected.front()=='?') return false;
    const auto actual=feature.attribute(predicate.first);
    if (!actual.data()) return false;
    if (expected.empty() || expected.front()==' ') return true;
    if (predicate.first=="BURDEP") {
        const auto value=portrayalNumber(actual);
        const auto reference=portrayalNumber<float>(expected);
        return value && reference && *value==*reference;
    }
    return actual==expected;
}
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
        } else if (std::all_of(row.predicates.begin(),row.predicates.end(),[&](const auto& p){return match(feature,p);}))
            return &records_[row.index];
    }
    return def ? def : &records_[group->second.front().index];
}
}
