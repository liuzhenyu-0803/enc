// OpenCPN AssembleLineGeometry、SetLinePriorities、SetLineFeaturePriority 的边段身份和仲裁。
#pragma once
#include <enc/hazard_portrayal.h>
#include <enc/depth_portrayal.h>
#include <enc/lookup_rules.h>
#include <array>
#include <memory>
#include <mutex>

namespace enc::senc {
enum EdgeMask : unsigned { Start=1, Middle=2, End=4, Full=7 };
struct EdgePriorities {
    std::map<std::pair<int,bool>,std::array<int,3>> owners;
    unsigned mask(int edge,bool reversed,int priority) const;
};
class EdgePriorityIndex {
public:
    explicit EdgePriorityIndex(const DayChart&);
    std::shared_ptr<const EdgePriorities> get(const std::vector<FeatureInfo>&,const LookupRules&,
                                              const DepthDisplaySettings&) const;
    std::size_t bytes() const;
private:
    std::vector<SencEdgeUse> uses_;
    std::map<int,int> qualities_;
    std::map<int,HazardRules> hazards_;
    std::map<int,DepthContourRules> contours_;
    std::vector<double> levels_;
    mutable std::mutex mutex_;
    using State=std::tuple<const LookupRules*,int,bool,bool,bool,double,double>;
    mutable State key_{};
    mutable std::shared_ptr<const EdgePriorities> cached_;
};

// 按要素方向切分 CE、EE、EC；连续可见段合并，避免复合线重复起相。
template<class Emit> void visibleRuns(std::size_t first,std::size_t last,unsigned mask,Emit emit) {
    if (last<=first || !mask) return;
    if (mask==Full || last==first+1) { emit(first,last);return; }
    std::size_t start=first;
    bool active=false;
    for (auto i=first+1;i<=last;++i) {
        const bool visible=(mask & (i==first+1 ? Start : i==last ? End : Middle))!=0;
        if (visible && !active) start=i-1;
        if (!visible && active) emit(start,i-1);
        active=visible;
    }
    if (active) emit(start,last);
}
}
