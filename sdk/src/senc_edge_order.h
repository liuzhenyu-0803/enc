// 同一 FSPT 内部点按空间记录方向简化，两个连接节点独立保留。返回交给绘制器的折线。
#pragma once
#include <enc/day_chart.h>
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include <algorithm>
namespace enc::senc {
template<class PointAt,class Emit>
void edgeRuns(std::size_t first,const LineEdgeEnd& edge,double tolerance,PointAt point,Emit addRun) {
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
    addRun(std::vector<std::size_t>{first,edge.reversed?indices.back():indices.front()});
    addRun(indices);
    addRun(std::vector<std::size_t>{edge.reversed?indices.front():indices.back(),last});
}
}
