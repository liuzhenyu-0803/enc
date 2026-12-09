// SPDX-License-Identifier: GPL-2.0-or-later
#include "senc_edge_priorities.h"
#include "rule_program.h"
#include "s52_source.h"
#include <enc/area_procedure.h>
#include <algorithm>

namespace enc::senc {
namespace {
// SetLineFeaturePriority 只计入实际解释成 LS 或 LC 的指令节点。
bool hasLineRule(std::string_view program) {
    bool found=false;
    s52::visitRuleSource(program,[&](s52::RuleSlice line) {
        found=found || line.opcode()=="LS" || line.opcode()=="LC";
    });
    return found;
}
}
unsigned EdgePriorities::mask(int id,bool reversed,int priority) const {
    const auto it=owners.find({id,reversed});
    if (it==owners.end()) return Full;
    unsigned mask=0;
    for (int i=0;i<3;++i) if (it->second[i]==priority) mask|=1u<<i;
    return mask;
}
EdgePriorityIndex::EdgePriorityIndex(const DayChart& chart):uses_(chart.sencEdgeUses) {
    if (uses_.empty()) return;
    for (const auto& f:chart.lookupFeatures) if (f.positionQuality && f.primitive!=1) qualities_[f.objectIndex]=f.positionQuality;
    for (const auto& f:chart.features) if (f.positionQuality) qualities_[f.objectIndex]=f.positionQuality;
    for (const auto& f:chart.features) if (f.object==DayObject::DepthContour) {
        contours_.emplace(f.objectIndex,prepareDepthContour(f));
        if (f.contourDepth && !f.lines.empty()) levels_.push_back(*f.contourDepth);
    }
    std::sort(levels_.begin(),levels_.end());
    for (const auto& f:chart.wrecks) if (f.geometry!=HazardGeometry::Point) hazards_.emplace(f.objectIndex,prepareHazard(f));
    for (const auto& f:chart.obstructions) if (f.geometry!=HazardGeometry::Point) hazards_.emplace(f.objectIndex,prepareHazard(f));
}
std::size_t EdgePriorityIndex::bytes() const {
    const std::lock_guard<std::mutex> guard(mutex_);
    return uses_.capacity()*sizeof(SencEdgeUse)+levels_.capacity()*sizeof(double)+
        qualities_.size()*(sizeof(decltype(qualities_)::value_type)+3*sizeof(void*))+
        contours_.size()*(sizeof(decltype(contours_)::value_type)+3*sizeof(void*))+
        hazards_.size()*(sizeof(decltype(hazards_)::value_type)+3*sizeof(void*))+
        (cached_ ? cached_->owners.size()*(sizeof(decltype(EdgePriorities::owners)::value_type)+3*sizeof(void*)) : 0);
}
std::shared_ptr<const EdgePriorities> EdgePriorityIndex::get(const std::vector<FeatureInfo>& objects,
    const LookupRules& rules,const DepthDisplaySettings& s) const {
    const State key{&rules,s.displayCategory,s.symbolizedBoundaries,s.showAnchorInfo,s.showQuality,s.safetyContour,s.deepContour};
    const std::lock_guard<std::mutex> guard(mutex_);
    if (cached_ && key_==key) return cached_;
    auto result=std::make_shared<EdgePriorities>();
    using Key=std::array<int,3>;
    const auto keys=[](const SencEdgeUse& u)->std::array<Key,3> {
        if (u.direct) {
            const Key cc{3,u.startNode,u.endNode};
            return {cc,cc,cc};
        }
        return {Key{0,u.startNode,u.edge},Key{1,u.edge,0},Key{2,u.edge,u.endNode}};
    };
    std::map<Key,int> priorities;
    std::map<int,int> objectsPriorities;
    const auto selected=selectSafetyContour(levels_,s.safetyContour,s.deepContour);
    const auto compute=[&](const SencEdgeUse& u) {
        if (u.object<0 || std::size_t(u.object)>=objects.size()) return -1;
        const auto& object=objects[u.object];
        const auto& name=object.objectClass;
        const auto table=u.primitive==2 ? LookupTable::Lines : s.symbolizedBoundaries ? LookupTable::Symbolized : LookupTable::Plain;
        const auto* rule=rules.find(object,table);
        if (!rule || !s.showsAnchorClass(name) || (name=="M_QUAL" && !s.showQuality)) return -1;
        const bool canPromote=name=="DEPCNT" || name=="OBSTRN" || name=="WRECKS" || name=="UWTROC";
        if (s.displayCategory<2 && rule->category>s.displayCategory && !canPromote) return -1;
        if (rule->instruction.find("CS(")==std::string::npos) return hasLineRule(rule->instruction) ? rule->priority : -1;
        const auto contour=contours_.find(u.object);
        if (contour!=contours_.end()) return depthContourStyle(contour->second,s.safetyContour,selected).visible ? rule->priority : -1;
        const auto hazard=hazards_.find(u.object);
        if (hazard!=hazards_.end()) return hazardStyle(hazard->second,s).showBoundary ? rule->priority : -1;
        const auto quality=qualities_.find(u.object);
        int priority=rule->priority;
        const auto program=s52::expandRuleSource(rule->instruction,[&](std::string_view name) {
            if (name=="DATCVR01") return s52::coverage();
            if (name=="SYMINS01") return s52::symbolInstructions(object);
            return chartAreaProcedure(name,object,s,priority,u.primitive,quality!=qualities_.end()?quality->second:0).value_or("");
        });
        return hasLineRule(program) ? rule->priority : -1;
    };
    for (const auto& u:uses_) {
        auto pos=objectsPriorities.try_emplace(u.object,0);
        if (pos.second) pos.first->second=compute(u);
        if (pos.first->second<0) continue;
        for (const auto& k:keys(u)) priorities[k]=std::max(priorities[k],pos.first->second);
    }
    for (const auto& u:uses_) {
        auto& owner=result->owners[{u.edge,u.reversed}];
        const auto parts=keys(u);
        for (int i=0;i<3;++i) owner[i]=priorities[parts[i]];
    }
    key_=key;
    return cached_=std::move(result);
}
}
