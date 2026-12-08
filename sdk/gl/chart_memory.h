// 只统计实际保留的容器容量。每个字符串都按容量保守计算，允许计入短字符串的内联存储。
#pragma once
#include <enc/day_chart.h>

namespace enc::gl::memory {
template<class T> std::size_t storage(const std::vector<T>& value) { return value.capacity()*sizeof(T); }
inline std::size_t storage(const std::vector<bool>& value) { return (value.capacity()+7)/8; }
inline std::size_t rings(const std::vector<Ring>& paths) {
    auto bytes=storage(paths);
    for (const auto& path:paths) bytes+=storage(path);
    return bytes;
}
inline std::size_t polygons(const std::vector<Polygon>& areas) {
    auto bytes=storage(areas);
    for (const auto& p:areas) bytes+=storage(p.outer)+rings(p.holes);
    return bytes;
}
inline std::size_t record(const FeatureInfo& info) {
    auto bytes=info.name.capacity()+info.objectClass.capacity()+storage(info.attributes);
    for (const auto& a:info.attributes) bytes+=a.first.capacity()+a.second.capacity();
    return bytes;
}
inline std::size_t records(const std::vector<FeatureInfo>& objects) {
    auto bytes=storage(objects);
    for (const auto& info:objects) bytes+=record(info);
    return bytes;
}
inline std::size_t geometry(const ChartGeometry& g) {
    return polygons(g.areas)+rings(g.lines)+rings(g.visibleEdges)+storage(g.visibleEdgeQualities)+
           storage(g.visibleEdgeReversed)+storage(g.visibleEdgeIds);
}
}
