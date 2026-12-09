// 以有效覆盖分配图幅归属，在工作队列编译图层，GL 线程只使用已发布的帧。
#include <enc/gl/chart_quilt_layer.h>
#include <enc/gl/light_marks.h>
#include "chart_geometry.h"
#include "frame_profile.h"
#include "chart_quilt_cache.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace enc::gl {
namespace {
using namespace geo;
// 缓存目录覆盖所在的连续世界副本，不在目录扫描阶段打开详细要素。
struct Coverage {
    Geometry shape;
    OGREnvelope extent;
    double reference=.5;
    explicit Coverage(const Cell& cell) {
        for (const auto& area:cell.coverage)
            if (!area.outer.empty()) { reference=(area.outer[0].lon+180.)/360.; break; }
        shape=coverageOf(cell,reference);
        if (!shape->IsEmpty()) shape->getEnvelope(&extent);
    }
};
// 孔洞内、边界相切及完全被优先图遮盖的面不会消耗可见图额度。
bool overlapsArea(const OGRGeometry& geometry,const OGRGeometry& other) {
    Geometry overlap(geometry.Intersection(&other));
    if (!overlap) throw std::runtime_error("Cannot intersect chart coverage");
    bool found=false;
    eachGeometry(*overlap,wkbPolygon,[&](const OGRGeometry& p){found|=p.toPolygon()->get_Area()>0;});
    return found;
}
// 视口可能跨日期线或显示多份世界，逐一对齐到源图的世界坐标。
bool inRegion(const OGRGeometry& mask,const OGREnvelope& bounds,const OGREnvelope& query) {
    if (query.MaxY<=bounds.MinY || query.MinY>=bounds.MaxY) return false;
    const double first=std::ceil(query.MinX-bounds.MaxX),last=std::floor(query.MaxX-bounds.MinX);
    for (double copy=first; copy<=last; ++copy) {
        auto box=query;
        box.MinX-=copy; box.MaxX-=copy;
        if (box.Contains(bounds)) return true;
        OGRPoint center((box.MinX+box.MaxX)*.5,(box.MinY+box.MaxY)*.5);
        if (mask.Contains(&center)) return true;
        auto rect=rectangle(box);
        if (overlapsArea(mask,rect)) return true;
    }
    return false;
}
// 主图与拼图共用 ChartLayer 的覆盖裁剪，反投影保留分配后的各分片及内环。
std::vector<Polygon> chartPolygons(const OGRGeometry& geometry) {
    const auto ring=[](const OGRLinearRing& r) {
        Ring path;
        for (int i=0;i<r.getNumPoints();++i)
            path.push_back({r.getX(i)*360.-180.,std::atan(std::sinh((1.-2.*r.getY(i))*pi))*180./pi});
        return path;
    };
    std::vector<Polygon> out;
    eachGeometry(geometry,wkbPolygon,[&](const OGRGeometry& g) {
        const auto* poly=g.toPolygon();
        if (poly->get_Area()<=0) return;
        Polygon part{ring(*poly->getExteriorRing()),{}};
        for (int h=0;h<poly->getNumInteriorRings();++h) part.holes.push_back(ring(*poly->getInteriorRing(h)));
        out.push_back(std::move(part));
    });
    return out;
}
}

struct ChartQuiltLayer::Impl {
    Catalog catalog;
    std::shared_ptr<const char> identity=std::make_shared<const char>(0);
    std::vector<Coverage> footprints;
    std::shared_ptr<LightSequence> lightSequence=std::make_shared<LightSequence>();
    std::vector<std::weak_ptr<LightRulesCache>> lightCaches;
    quilt::Cache cache;
    // 同一单元只有被哪些高优先图遮盖发生改变时才需要另一份已编译几何。
    using Key=std::pair<std::size_t,std::vector<std::size_t>>;
    std::map<Key,std::weak_ptr<ChartLayer>> prepared;
    // 归属取决于参与接边的优先单元；相同组合的平移无需每帧重新做面差集。
    struct Mask {std::vector<std::size_t> preceding,cutters; Geometry clipped;};
    std::map<std::size_t,Mask> masks;
    std::vector<std::size_t> unionIds;
    std::shared_ptr<const Cell> unionCell;
    // 下列上下文和帧仅由宿主 GL 线程访问。
    ResolveProc resolve;
    ChartTextRasterizer rasterizer;
    SoundingFontProvider soundings;
    bool es=false;
    std::set<std::shared_ptr<ChartLayer>> initialized;
    std::shared_ptr<const ChartQuiltFrame> drawn;

    Impl(Catalog data,std::size_t budget,SencBuildSettings build):catalog(std::move(data)),cache(budget,build) {
        if (!OGRGeometryFactory::haveGEOS()) throw std::runtime_error("Chart quilting requires GDAL with GEOS");
        for (const auto& cell:catalog.cells) footprints.emplace_back(cell);
        lightCaches.resize(catalog.cells.size());
    }
    // 联合成功采用的有效覆盖。每个单元先扣自身孔洞，再将相邻世界副本对齐到同一经度域。
    std::shared_ptr<const Cell> quiltCoverage(std::vector<std::size_t> ids) {
        if (ids.size()<2) return {};
        std::sort(ids.begin(),ids.end());
        if (ids==unionIds) return unionCell;
        const auto reference=footprints[ids.front()].reference;
        Geometry total;
        for (auto i:ids) {
            auto footprint=coverageOf(catalog.cells[i],reference);
            if (total) total.reset(total->Union(footprint.get()));
            else total=std::move(footprint);
            if (!total) throw std::runtime_error("Cannot combine visible chart coverage");
        }
        auto cell=std::make_shared<Cell>();
        cell->coverage=chartPolygons(*total);
        unionIds=std::move(ids);
        unionCell=std::move(cell);
        return unionCell;
    }
    // 两倍编图比例尺及不足 32 屏幕像素的港图策略与 PC 多幅视口一致。
    std::vector<std::size_t> nearby(const ChartBaseView& v,const OGREnvelope& region) const {
        std::vector<std::size_t> order;
        const auto fit=[&](std::size_t i){return v.scaleDenominator<=2.*catalog.cells[i].scale;};
        for (std::size_t i=0;i<footprints.size();++i) {
            const auto& f=footprints[i];
            const auto& b=f.extent;
            if (f.shape->IsEmpty() || b.MaxY<=region.MinY || b.MinY>=region.MaxY ||
                std::ceil(region.MinX-b.MaxX)>std::floor(region.MaxX-b.MinX)) continue;
            if (fit(i) || std::max(b.MaxX-b.MinX,b.MaxY-b.MinY)*v.worldPixels>=32.) order.push_back(i);
        }
        std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){
            const auto& l=catalog.cells[a]; const auto& r=catalog.cells[b];
            if (fit(a)!=fit(b)) return fit(a);
            if (fit(a) && l.usage!=r.usage) return l.usage>r.usage;
            if (l.scale!=r.scale) return fit(a)?l.scale<r.scale:l.scale>r.scale;
            if (l.usage!=r.usage) return l.usage>r.usage;
            return l.id<r.id;
        });
        return order;
    }
    // 在一份连续世界上从完整覆盖扣掉优先单元的有效覆盖。跨接缝平移时可复用相同图层。
    const Mask& allocation(std::size_t which,const std::vector<std::size_t>& priority) {
        const auto found=masks.find(which);
        if (found!=masks.end() && found->second.preceding==priority) return found->second;
        Mask result{priority,{},{}};
        const auto& f=footprints[which];
        for (auto higher:priority) {
            const auto& h=footprints[higher];
            if (h.extent.MaxY<=f.extent.MinY || h.extent.MinY>=f.extent.MaxY) continue;
            bool changed=false;
            for (double shift=std::ceil(f.extent.MinX-h.extent.MaxX);shift<=std::floor(f.extent.MaxX-h.extent.MinX);++shift) {
                auto shifted=shift ? coverageOf(catalog.cells[higher],h.reference+shift) : Geometry{};
                const auto& clip=shifted?*shifted:*h.shape;
                const auto& current=result.clipped?*result.clipped:*f.shape;
                if (!overlapsArea(current,clip)) continue;
                result.clipped.reset(current.Difference(&clip));
                if (!result.clipped) throw std::runtime_error("Cannot allocate quilt coverage");
                changed=true;
                if (result.clipped->IsEmpty()) break;
            }
            if (changed) result.cutters.push_back(higher);
            if (result.clipped && result.clipped->IsEmpty()) break;
        }
        return masks.insert_or_assign(which,std::move(result)).first->second;
    }
};

ChartQuiltLayer::ChartQuiltLayer(Catalog c,std::size_t budget):ChartQuiltLayer(std::move(c),budget,{}) {}
ChartQuiltLayer::ChartQuiltLayer(Catalog c,std::size_t budget,SencBuildSettings build)
    :impl_(std::make_unique<Impl>(std::move(c),budget,build)) {}
ChartQuiltLayer::~ChartQuiltLayer()=default;

std::shared_ptr<const ChartQuiltFrame> ChartQuiltLayer::prepare(const ChartBaseView& v,const std::function<bool()>& cancel) {
    auto& s=*impl_;
    if (!(v.width>0 && v.height>0 && v.worldPixels>=1 && v.scaleDenominator>0) ||
        !std::isfinite(v.centerX) || !std::isfinite(v.centerY) || !std::isfinite(v.width+v.height+v.worldPixels+v.scaleDenominator))
        throw std::invalid_argument("Invalid quilt camera");
    for (auto it=s.prepared.begin();it!=s.prepared.end();) {
        if (it->second.expired()) it=s.prepared.erase(it); else ++it;
    }
    s.cache.refresh();
    auto frame=std::make_shared<ChartQuiltFrame>();
    frame->view_=v; frame->owner_=s.identity;
    const auto screen=[&](double factor){
        OGREnvelope b;
        b.MinX=v.centerX-factor*v.width/v.worldPixels; b.MaxX=2*v.centerX-b.MinX;
        b.MinY=v.centerY-factor*v.height/v.worldPixels; b.MaxY=2*v.centerY-b.MinY;
        return b;
    };
    const auto visible=screen(.5),buffered=screen(.625);
    std::vector<std::size_t> assigned;
    bool hasCentralReference=false;
    const auto nearby=s.nearby(v,buffered);
    for (auto it=s.masks.begin();it!=s.masks.end();)
        if (std::find(nearby.begin(),nearby.end(),it->first)==nearby.end()) it=s.masks.erase(it); else ++it;
    for (auto index:nearby) {
        if (cancel && cancel()) return {};
        const auto& mask=s.allocation(index,assigned);
        const auto& owned=mask.clipped?*mask.clipped:*s.footprints[index].shape;
        if (owned.IsEmpty()) continue;
        const auto& extent=s.footprints[index].extent;
        if (!inRegion(owned,extent,visible)) {
            if (frame->prefetch_.size()<2 && inRegion(owned,extent,buffered)) frame->prefetch_.push_back(index);
            continue;
        }
        auto& weak=s.prepared[{index,mask.cutters}];
        auto layer=weak.lock();
        const auto& cell=s.catalog.cells[index];
        if (!layer) {
            const auto chart=s.cache.load(index,cell,false,cancel);
            if (cancel && cancel()) return {};
            if (!chart->error.empty()) { frame->errors_.push_back(cell.id+": "+chart->error); continue; }
            auto lights=s.lightCaches[index].lock();
            if (!lights) {
                lights=std::make_shared<LightRulesCache>(s.lightSequence);
                s.lightCaches[index]=lights;
            }
            if (!mask.clipped) layer=std::make_shared<ChartLayer>(cell,*chart,lights);
            else {
                auto assignedCell=cell;
                assignedCell.coverage=chartPolygons(owned);
                assignedCell.exclusions.clear();
                layer=std::make_shared<ChartLayer>(assignedCell,*chart,lights);
            }
            weak=layer;
            ++s.cache.stats.preparedLayers;
        } else ++s.cache.stats.hits;
        s.cache.retain(index,mask.cutters,layer);
        // 使用发布成功且拥有屏幕中心的单元。中心无覆盖时采用可见列表中最高优先级的单元。
        if (!hasCentralReference) {
            const double copy = std::round(v.centerX - (extent.MinX + extent.MaxX) * .5);
            const OGRPoint center(v.centerX - copy, v.centerY);
            hasCentralReference = owned.Intersects(&center);
            if (frame->visible_.empty() || hasCentralReference) frame->referenceScale_ = cell.scale;
        }
        frame->visible_.push_back(cell.id);
        frame->layers_.push_back(std::move(layer));
        assigned.push_back(index);
    }
    if (cancel && cancel()) return {};
    frame->quiltCoverage_=s.quiltCoverage(std::move(assigned));
    return frame;
}

void ChartQuiltLayer::prefetch(const ChartQuiltFrame& f,const std::function<bool()>& cancel) {
    auto& s=*impl_;
    if (f.owner_!=s.identity) return;
    s.cache.refresh();
    for (auto i:f.prefetch_) {
        if (cancel && cancel()) break;
        s.cache.load(i,s.catalog.cells[i],true,cancel);
    }
}
QuiltCacheStats ChartQuiltLayer::cacheStats() const {
    impl_->cache.refresh();
    return impl_->cache.stats;
}
void ChartQuiltLayer::setTextRasterizer(ChartTextRasterizer rasterizer) {
    auto& s=*impl_;
    s.rasterizer=std::move(rasterizer);
    for (const auto& layer:s.initialized) layer->setTextRasterizer(s.rasterizer);
    s.drawn.reset();
}
void ChartQuiltLayer::setSoundingFontProvider(SoundingFontProvider provider) {
    auto& s=*impl_;
    s.soundings=std::move(provider);
    for (const auto& layer:s.initialized) layer->setSoundingFontProvider(s.soundings);
    s.drawn.reset();
}
void ChartQuiltLayer::initialize(ResolveProc resolve,bool es) {
    if (!resolve) throw std::invalid_argument("Missing quilt GL resolver");
    if (impl_->resolve) throw std::logic_error("Release the previous quilt context before initializing");
    impl_->resolve=std::move(resolve); impl_->es=es;
}

bool ChartQuiltLayer::drawGraphics(std::shared_ptr<const ChartQuiltFrame> frame,const std::array<int,4>& clip,
                                   const DepthDisplaySettings& display,ColorScheme scheme,double dpi,
                                   std::shared_ptr<const HazardSymbols> symbols,std::shared_ptr<const WreckLabelImage> label,
                                   std::string& error) {
    auto& s=*impl_;
    error.clear(); s.drawn.reset();
    if (!s.resolve || (frame && frame->owner_!=s.identity)) { error="Invalid quilt frame or context"; return false; }
    if (!frame) return true; // 背景准备尚未完成，保留底图并清除上一帧的拾取。
    for (auto it=s.initialized.begin();it!=s.initialized.end();) {
        if (std::find(frame->layers_.begin(),frame->layers_.end(),*it)!=frame->layers_.end()) { ++it; continue; }
        profile::Timer detachTimer(profile::DetachLayer);
        (*it)->release();
        it=s.initialized.erase(it);
    }
    // 先画粗图。归属掩膜已扣除细图，透明孔洞能保留底图或低优先图。
    for (auto it=frame->layers_.rbegin();it!=frame->layers_.rend();++it) {
        (*it)->setQuiltCoverage(frame->quiltCoverage_); // 指针不变时无需重新生成掩膜。
        if (!s.initialized.count(*it)) {
            profile::Timer attachTimer(profile::AttachLayer);
            (*it)->setTextRasterizer(s.rasterizer);
            (*it)->setSoundingFontProvider(s.soundings);
            if (!(*it)->initialize(s.resolve,s.es,error)) return false;
            s.initialized.insert(*it);
        }
        if (!(*it)->drawGraphics(frame->view_,clip,display,scheme,dpi,symbols,label,error)) return false;
    }
    s.drawn=std::move(frame);
    return true;
}

void ChartQuiltLayer::drawText(const std::array<int,4>& clip) {
    const auto& f=impl_->drawn;
    if (f) for (auto it=f->layers_.rbegin();it!=f->layers_.rend();++it) (*it)->drawText(clip);
}
std::vector<QuiltFeature> ChartQuiltLayer::featuresAt(double x,double y) const {
    std::vector<QuiltFeature> result;
    const auto& f=impl_->drawn;
    if (f) for (std::size_t i=0;i<f->layers_.size();++i)
        for (auto& hit:f->layers_[i]->featuresAt(x,y)) result.push_back({f->visible_[i],std::move(hit)});
    return result;
}
void ChartQuiltLayer::release() {
    auto& s=*impl_;
    for (const auto& layer:s.initialized) layer->release();
    s.initialized.clear(); s.drawn.reset(); s.resolve={}; s.lightSequence->glLightBearings.clear();
}
void ChartQuiltLayer::contextLost() {
    auto& s=*impl_;
    for (const auto& layer:s.initialized) layer->contextLost();
    s.initialized.clear(); s.drawn.reset(); s.resolve={}; s.lightSequence->glLightBearings.clear();
}
}
