// 在串行准备队列中共用一个字节预算保留已解码源图和编译图层。活动帧独立持有自己的图层。
#pragma once
#include <enc/gl/chart_quilt_layer.h>
#include "chart_memory.h"
#include "../src/cell_cache_policy.h"
#include <list>
#include <map>

namespace enc::gl::quilt {
// 递归统计一个已解码单元使用的几何、源属性、索引与条件符号输入。
inline std::size_t decodedBytes(const DayChart& c) {
    using namespace memory;
    auto b=sizeof(c)+c.error.capacity()+storage(c.features)+storage(c.soundings)+records(c.objects)+storage(c.navPoints)+
           storage(c.wrecks)+storage(c.obstructions)+storage(c.lookupFeatures)+storage(c.seabedEdges)+storage(c.sencEdgeUses);
    for (const auto& f:c.features) {
        b+=polygons(f.areas)+rings(f.lines)+storage(f.lineEdges);
        for(const auto& edges:f.lineEdges) b+=storage(edges);
    }
    for (const auto& s:c.soundings) b+=storage(s.points)+storage(s.quality)+storage(s.technique)+storage(s.status);
    const auto hazards=[&](const auto& list) {
        for (const auto& h:list) {
            b+=polygons(h.areas)+storage(h.edges)+storage(h.quality)+storage(h.technique)+storage(h.status)+storage(h.waters);
            for (const auto& e:h.edges) b+=storage(e.points);
            for (const auto& w:h.waters) b+=w.objectClass.capacity();
            if (h.portrayalWaters) {
                b+=storage(*h.portrayalWaters);
                for (const auto& w:*h.portrayalWaters) b+=w.objectClass.capacity();
            }
        }
    };
    hazards(c.wrecks); hazards(c.obstructions);
    for (const auto& f:c.lookupFeatures) b+=geometry(f);
    for (const auto& edge:c.seabedEdges) b+=storage(edge.points);
    return b;
}

// 目录快照不可变。新目录由新图层实例发布，旧帧独立持有上一版编译结果。
class Cache {
    struct Key {
        std::size_t id;
        bool compiled;
        std::vector<std::size_t> cutters;
        bool operator<(const Key& other) const {
            return std::tie(id,compiled,cutters)<std::tie(other.id,other.compiled,other.cutters);
        }
    };
    struct Entry {
        std::shared_ptr<const DayChart> chart;
        std::shared_ptr<ChartLayer> layer;
        std::size_t bytes;
        std::list<Key>::iterator position;
    };
    std::list<Key> recent_;
    const SencBuildSettings build_;
    std::map<Key,Entry> entries_;
    void trim(std::size_t reserve) {
        while (stats.bytes>stats.budgetBytes-reserve) {
            auto old=entries_.find(recent_.back());
            // 轮到编译图层时，先回收最久未用且已有编译图层的源副本；独立的预读源图维持原有顺序。
            if (old->second.layer) {
                for (auto key=recent_.rbegin();key!=recent_.rend();++key) {
                    if (key->compiled) continue;
                    const auto layer=entries_.lower_bound({key->id,true,{}});
                    if (layer!=entries_.end() && layer->first.id==key->id) {
                        old=entries_.find(*key);
                        break;
                    }
                }
            }
            stats.bytes-=old->second.bytes;
            if (old->second.layer) --stats.compiledEntries; else --stats.entries;
            recent_.erase(old->second.position);
            entries_.erase(old);
            ++stats.evictions;
        }
    }
    void insert(Key key,std::shared_ptr<const DayChart> chart,std::shared_ptr<ChartLayer> layer,std::size_t bytes) {
        if (bytes>stats.budgetBytes) return;
        trim(bytes);
        if (layer) ++stats.compiledEntries; else ++stats.entries;
        recent_.push_front(key);
        entries_.emplace(std::move(key),Entry{std::move(chart),std::move(layer),bytes,recent_.begin()});
        stats.bytes+=bytes;
    }
public:
    QuiltCacheStats stats;
    Cache(std::size_t budget,SencBuildSettings build) : build_(build) { stats.budgetBytes=budget; }
    // GL 线程发布已完成的容量快照。工作队列只读原子字节数，淘汰仅移除缓存对图层的持有。
    void refresh() {
        for (auto& pair:entries_) {
            auto& e=pair.second;
            if (!e.layer) continue;
            stats.bytes-=e.bytes;
            e.bytes=e.layer->estimatedCpuBytes();
            stats.bytes+=e.bytes;
        }
        trim(0);
    }
    void retain(std::size_t id,const std::vector<std::size_t>& cutters,const std::shared_ptr<ChartLayer>& layer) {
        Key key{id,true,cutters};
        const auto it=entries_.find(key);
        if (it!=entries_.end()) recent_.splice(recent_.begin(),recent_,it->second.position);
        else insert(std::move(key),{},layer,layer->estimatedCpuBytes());
    }
    std::shared_ptr<const DayChart> load(std::size_t index,const Cell& cell,bool prefetch,const std::function<bool()>& cancel) {
        const Key key{index,false,{}};
        const auto cached=entries_.find(key);
        if (cached!=entries_.end()) {
            if (!prefetch) { ++stats.hits; recent_.splice(recent_.begin(),recent_,cached->second.position); }
            return cached->second.chart;
        }
        if (prefetch) {
            const auto free=stats.budgetBytes-stats.bytes;
            if (!prefetchFits(cell,free)) return {};
            ++stats.prefetchDecodes;
        }
        ++stats.decodes;
        auto value=std::make_shared<DayChart>(readDayChart(cell,cancel,build_));
        if (!value->error.empty() || (cancel && cancel())) return value;
        const auto bytes=decodedBytes(*value);
        if (bytes>stats.budgetBytes || (prefetch && bytes>stats.budgetBytes-stats.bytes)) return value;
        insert(key,value,{},bytes);
        return value;
    }
};
}
