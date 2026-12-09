// 同一 FSPT 内部点按空间记录方向简化，两个连接节点独立保留。返回交给绘制器的折线。
#pragma once
#include <enc/day_chart.h>
#include <enc/lookup_rules.h>
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include <algorithm>
#include <map>
#include <tuple>
namespace enc::senc {
// AssembleLineGeometry 按查找表优先级、表号和原始顺序建立 CE/EC。闭合边两端节点编号相同。
using ConnectorDirections=std::map<int,bool>;
template<class Rules>
ConnectorDirections connectorDirections(const std::vector<SencEdgeUse>& uses,const std::vector<FeatureInfo>& objects,
                                         const Rules& rules,bool symbolized) {
    using Order=std::tuple<int,int,std::int64_t>;
    std::map<int,Order> first;
    ConnectorDirections owners;
    for (const auto& use:uses) {
        if (!use.closed) continue;
        const auto table=use.primitive==2 ? LookupTable::Lines : symbolized ? LookupTable::Symbolized : LookupTable::Plain;
        const auto& object=objects.at(use.object);
        const auto rule=rules.find(object,table);
        if (!rule) continue;
        const Order order{rule->priority,int(table),object.drawOrder()};
        const auto found=first.find(use.edge);
        if (found!=first.end() && found->second<=order) continue;
        first[use.edge]=order;
        owners[use.edge]=use.reversed;
    }
    return owners;
}
inline bool connectorReversed(const ConnectorDirections& directions,int id,bool reversed) {
    const auto found=directions.find(id);
    return found==directions.end() ? reversed : found->second;
}
template<class PointAt,class Emit>
void edgeRuns(std::size_t first,const LineEdgeEnd& edge,bool connectorReversed,double tolerance,PointAt point,Emit addRun) {
    const auto last=edge.end;
    const auto count=last-first-1;
    if (!count) { addRun(std::vector<std::size_t>{first,last}); return; }
    std::vector<std::size_t> source;
    std::vector<double> coords;
    for (std::size_t j=0;j<count;j+=count/1000+1) {
        const auto i=edge.reversed ? last-1-j : first+1+j;
        source.push_back(i);
        const auto p=point(i); coords.push_back(p.first);coords.push_back(p.second);
    }
    std::vector<std::size_t> indices;
    if (source.size()>5 && tolerance>.01) {
        std::vector<int> keep{0,int(source.size()-1)};
        DouglasPeucker(coords.data(),0,keep.back(),tolerance,&keep);
        std::sort(keep.begin(),keep.end());
        for (int i:keep) indices.push_back(source[i]);
    } else indices=std::move(source);
    addRun(std::vector<std::size_t>{first,connectorReversed?indices.back():indices.front()});
    addRun(indices);
    addRun(std::vector<std::size_t>{connectorReversed?indices.front():indices.back(),last});
}
}
