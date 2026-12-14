// SPDX-License-Identifier: GPL-2.0-or-later
// 依据固定版 LIGHTS06 选择普通灯芒、特殊点符号、全周灯圈或扇区灯弧，再按源次序生成灯质。
#include "light_parts.h"
#include <enc/light_procedure.h>
#include "frame_profile.h"
#include "../src/senc_coordinates.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>


namespace enc::gl {
namespace {
// 地理框的经度合并直接复用固定版 LLBBox::Expand，包括 ±180° 对称情形的取舍。
#include "../../third_party/opencpn/geoprim/light_bounds.inc"
// 与 s52plib::GetLLFromPix 使用相同的经度范围。
double canonicalLon(double lon) {return lon>180. ? lon-360. : lon< -180. ? lon+360. : lon;}
// GenerateStateHash 纳入航海员参数及全局显示开关。换相机和配色均可复用 CS。
auto stateKey(const DepthDisplaySettings& d)
{
    return std::tie(d.safetyContour,d.safetyDepth,d.displayCategory,d.simplifiedPoints,
        d.symbolizedBoundaries,d.showSoundings,d.showAtonText,d.showLightDescriptions,d.declutterText,
        d.showAnchorInfo,d.shallowContour,d.deepContour,d.twoDepthShades,d.depthUnit,
        d.text.heightInFeet,d.text.nationalNames,d.visibility);
}
// 原版 BBox 按经纬度（含日期线副本）比较，未绘过的点由 SetPointGeometry 给出一分余量。
double latitude(double y) { return std::atan(std::sinh((.5-y)*360.*senc::radians))/senc::radians; }
double worldY(double lat) { return .5-senc::northing(lat)/(360.*senc::radius*senc::radians); }

// 未通过源图类和 SCAMIN 的灯不触发条件过程。
const LookupRule* visibleRule(const FeatureInfo& object,int scamin,double scale,const DepthDisplaySettings& settings,
                                const LookupRules& source,LookupTable table,const FeaturePeriod& period,int compilationScale,
                                double* symbolScale=nullptr)
{
    const auto* rule=source.find(object,table);
    if (!rule || !period.allows(settings.visibility)) return nullptr;
    const auto factor=featureScale(settings,object.objectClass,rule->category,rule->priority,rule->category,
                                   scamin,scale,compilationScale);
    if (!factor) return nullptr;
    if (symbolScale) *symbolScale=factor;
    return rule;
}
// 真实灯芒纹理从定位点延伸到完整 POT 边界，保留末端半个纹素的环绕采样。
void texturedFlare(PointMark& mark,std::shared_ptr<const SymbolAtlas> image)
{
    if (!image) return;
    const auto vertex=[&](float u,float v)->Vertex {
        return {mark.localX,mark.localY,u*image->width,v*image->height,1,1,1,1,u,v};
    };
    const auto a=vertex(0,0),b=vertex(1,0),c=vertex(0,1),d=vertex(1,1);
    mark.graphics.vertices.insert(mark.graphics.vertices.end(),{a,b,c,c,b,d});
    mark.graphicsAtlas=std::move(image);
}
// 只执行条件过程已经选出的 SY 或 CA，每帧按宿主物理密度生成对应图元。
void populate(PointMark& mark,const LightGraphic& graphic,int scamin,const ChartBaseView& view,
              const HazardSymbols& symbols,double dpi,double density,double displayMm)
{
    if (graphic.symbol) {
        if (!graphic.flare)
            symbols.appendSymbol(mark.graphics.vertices,mark.localX,mark.localY,graphic.name,dpi,graphic.bearing);
        else
            texturedFlare(mark,lights::flare(symbols,graphic.name,density,graphic.bearing));
        return;
    }
    lights::lightArc(mark,symbols,view,density,displayMm,scamin,graphic);
}

// 同位扇区按左闭右开区间比较，相邻扇区共享端点时仍可拼成同一条弧。
bool overlaps(const LightGraphic& a,const LightGraphic& b)
{
    const auto contains=[](const LightGraphic& g,double angle) {
        return g.start<g.end ? g.start<=angle && angle<g.end : g.start<=angle || angle<g.end;
    };
    return contains(a,b.start) || contains(b,a.start);
}

// 每组只包含当前比例尺和日期可见的弧，源次序用于等长重叠扇区的稳定排序。
struct GroupArc {
    LightGraphic* graphic;
    std::int64_t order;
    int scamin;
};

// 全周灯沿用原始内外次序。宽扇区先占内层，窄扇区只在方位相交时移到下一层。
double arrangeArcs(std::vector<GroupArc>& group)
{
    std::stable_sort(group.begin(),group.end(),[](const GroupArc& a,const GroupArc& b) {
        const auto& x=*a.graphic;
        const auto& y=*b.graphic;
        if (x.sweep()!=y.sweep()) return x.sweep()>y.sweep();
        if (x.nominalRadiusMm!=y.nominalRadiusMm) return x.nominalRadiusMm<y.nominalRadiusMm;
        return a.order<b.order;
    });
    bool hasScamin=false,narrow=false;
    double base=0,outer=0;
    for (const auto& item:group) {
        const auto& g=*item.graphic;
        if (g.legsMm>0) base=std::max(base,g.nominalRadiusMm);
        hasScamin|=item.scamin>0 && item.scamin<=1e8;
        narrow|=g.sweep()<=1.;
    }
    constexpr double spacing=5.; // 毫米，为两条色带和轮廓保留间距。
    std::vector<std::vector<const LightGraphic*>> layers;
    for (auto& item:group) {
        auto& g=*item.graphic;
        if (g.legsMm==0) {
            g.radiusMm=outer>0 ? std::max(g.nominalRadiusMm,outer+spacing) : g.nominalRadiusMm;
            base=std::max(base,g.radiusMm+spacing);
        } else {
            std::size_t layer=0;
            while (layer<layers.size() && std::any_of(layers[layer].begin(),layers[layer].end(),
                   [&](const LightGraphic* other){ return overlaps(g,*other); })) ++layer;
            if (layer==layers.size()) layers.emplace_back();
            layers[layer].push_back(&g);
            g.radiusMm=base+spacing*layer;
        }
        outer=std::max(outer,g.radiusMm);
    }
    for (auto& item:group) {
        auto& g=*item.graphic;
        g.groupRadiusMm=outer;
        g.groupInnerMm=group.front().graphic->radiusMm;
        g.groupHasScamin=hasScamin;
        g.groupNarrow=narrow;
    }
    return outer;
}
}

LightMarks::LightMarks(const DayChart& chart,std::shared_ptr<LightRulesCache> cache)
    : compilationScale_(chart.compilationScale),cache_(cache ? std::move(cache) : std::make_shared<LightRulesCache>())
{
    const auto origin=senc::cellOrigin(chart);
    const double north=origin?senc::northing(origin->lat):0;
    for (std::size_t i=0; i<chart.navPoints.size(); ++i) {
        const auto& nav=chart.navPoints[i];
        if(nav.objectIndex<0 || std::size_t(nav.objectIndex)>=chart.objects.size()) continue;
        const auto& info=chart.objects[nav.objectIndex];
        if(info.objectClass!="LIGHTS") continue;
        const auto xy=origin?senc::projectedPoint(nav.position,*origin,north):
            std::make_pair(nav.position.lon,-senc::northing(nav.position.lat)/(senc::radius*senc::radians));
        if (!std::isfinite(xy.first+xy.second)) continue;
        maxProjectionOffsetY_=std::max(maxProjectionOffsetY_,std::abs(worldY(nav.position.lat)-(.5+xy.second/360.)));
        slotByObject_.emplace(nav.objectIndex,lights_.size());
        lights_.push_back({info,nav.objectIndex,nav.scaleMinimum,lights_.size(),nav.position,
                           .5+xy.first/360.,.5+xy.second/360.,FeaturePeriod::from(info)});
    }
    std::stable_sort(lights_.begin(),lights_.end(),[](const Light& a,const Light& b){return a.position.lat>b.position.lat;});
}
// 图幅、原生拼图和 Qt 查询共用首次可见筛选。读取缓存不会改变宿主的灯状态。
const LightRule* LightMarks::ruleForObject(int index) const
{
    const auto i=slotByObject_.find(index);
    if (i==slotByObject_.end() || i->second>=cache_->rules.size()) return nullptr;
    const auto& result=cache_->rules[i->second];
    return result.graphic.name.empty() ? nullptr : &result;
}

// RenderCachedVectorSymbol 只提交纹理，没有写回 BBObj。只有位图和 CA 产生图形范围。
std::optional<LightPixelBox> lightGraphicBounds(const LightGraphic& g,const RasterSymbolBox* bitmap,
                                                double worldPixels,int scamin,double density,double displayMm)
{
    if (!g.symbol) {
        const double radius=lights::layoutLightArc(g,density,displayMm,worldPixels,scamin).radius;
        return LightPixelBox{-radius,-radius,radius,radius};
    }
    if (!bitmap) return {};
    return LightPixelBox{double(bitmap->left),double(bitmap->top),double(bitmap->left+bitmap->width),double(bitmap->top+bitmap->height)};
}

ChartTextRequest lightTextRequest(const LightRule& rule) { return {rule.text,"CHBLK",10,5,3,2,2,rule.row,23}; }

void LightMarks::prepareVisible(double centerLon,double widthDegrees,double south,double north,double worldPixels,
                                double scale,const DepthDisplaySettings& settings,const LookupRules& source,
                                const LightMeasurement& measure,bool renderGlSymbols) const
{
    auto& cache=*cache_;
    const auto displayDate=settings.visibility.effectiveDateKey();
    const bool changed=cache.display && (stateKey(*cache.display)!=stateKey(settings) ||
        cache.display->textGroups.empty()!=settings.textGroups.empty() || cache.displayDate!=displayDate);
    if (cache.lastWorldPixels>0 && (changed || cache.lastWorldPixels!=worldPixels)) {
        // ResetPointBBoxes 只缩放有效框，再标为无效。ObjectRenderCheckPos 仍检查原有坐标。
        const double ratio=cache.lastWorldPixels/worldPixels;
        cache.latitudeReach=0;
        const auto reset=[&](LightBounds& b) {
            if (b.valid) {
                b.west*=ratio; b.east*=ratio; b.south*=ratio; b.north*=ratio;
                b.valid=false;
            }
            cache.latitudeReach=std::max({cache.latitudeReach,-b.south,b.north});
        };
        reset(cache.initial);
        for (auto& entry:cache.drawnBounds) reset(entry.second);
    }
    cache.lastWorldPixels=worldPixels;
    if (!cache.display || changed) {
        cache.rules.assign(lights_.size(),{});
        cache.ready=0;
        cache.maxTextWidth96=0;
        cache.maxArcRadiusMm=0;
        cache.groupedScale=0;
        cache.display=settings;
        cache.displayDate=displayDate;
        cache.bytes.store(cache.rules.capacity()*sizeof(LightRule)+cache.drawnBounds.size()*
                          (sizeof(std::pair<const std::size_t,LightBounds>)+3*sizeof(void*)),std::memory_order_relaxed);
    }
    if (!measure && cache.ready==lights_.size() && cache.groupedScale==scale) return;
    const auto table=settings.simplifiedPoints?LookupTable::Simplified:LookupTable::Paper;
    const auto first=std::lower_bound(lights_.begin(),lights_.end(),north+cache.latitudeReach,
                                      [](const Light& l,double lat){return l.position.lat>lat;});
    std::vector<const Light*> pending,visible;
    for (auto it=first;it!=lights_.end() && it->position.lat>=south-cache.latitudeReach;++it) {
        const auto drawn=cache.drawnBounds.find(it->slot);
        const auto& b=drawn==cache.drawnBounds.end() ? cache.initial : drawn->second;
        const double x=std::remainder(it->position.lon+(b.west+b.east)*.5-centerLon,360.);
        if (it->position.lat+b.south>north || it->position.lat+b.north<south ||
            std::abs(x)>(widthDegrees+b.east-b.west)*.5 || !visibleRule(it->info,it->scamin,scale,settings,source,table,it->period,compilationScale_))
            continue;
        if (cache.rules[it->slot].graphic.name.empty()) pending.push_back(&*it);
        if (measure) visible.push_back(&*it);
    }
    std::stable_sort(pending.begin(),pending.end(),[](const Light* a,const Light* b) {
        return a->info.drawOrder()<b->info.drawOrder();
    });
    bool regroup=cache.groupedScale!=scale;
    for (auto light:pending) {
        auto& result=cache.rules[light->slot];
        result=evaluateLight(light->info,light->position,*cache.sequence,settings.text);
        regroup|=!result.graphic.symbol;
        cache.maxTextWidth96=std::max(cache.maxTextWidth96,double(result.text.size())*20.);
        cache.bytes.fetch_add(result.graphic.name.capacity()+result.text.capacity(),std::memory_order_relaxed);
        ++cache.ready;
    }
    if (regroup) {
        // 依据原始经纬度归组，避免平移时受各段不同的包围框影响。灯质游标仍只由 pending 推进。
        std::map<std::pair<double,double>,std::vector<GroupArc>> groups;
        for (const auto& light:lights_) {
            auto& graphic=cache.rules[light.slot].graphic;
            if (graphic.symbol || !visibleRule(light.info,light.scamin,scale,settings,source,table,light.period,compilationScale_))
                continue;
            groups[{light.position.lon,light.position.lat}].push_back({&graphic,light.info.drawOrder(),light.scamin});
        }
        cache.maxArcRadiusMm=0;
        for (auto& entry:groups) cache.maxArcRadiusMm=std::max(cache.maxArcRadiusMm,arrangeArcs(entry.second));
        cache.groupedScale=scale;
    }
    // RenderCachedVectorSymbol 在首个绘制对象上生成有方向的纹理。同一查找行按 SENC 顺序绘制。
    if (renderGlSymbols) {
        std::stable_sort(visible.begin(),visible.end(),[](const Light* a,const Light* b) {
            return a->info.drawOrder()<b->info.drawOrder();
        });
        for (auto light:visible) {
            const auto& symbol=cache.rules[light->slot].graphic;
            if (symbol.flare || symbol.name=="LIGHTS82")
                glBearing(source.find(light->info,table)->rcid,symbol,true);
        }
    }
    for (auto light:visible) {
        const auto& rule=cache.rules[light->slot];
        const auto boxes=measure(rule,{(light->x-.5)*360.,latitude(light->y)},light->index,light->scamin);
        if (!boxes.graphic && !boxes.text) continue;
        const auto inserted=cache.drawnBounds.try_emplace(light->slot,cache.initial);
        if (inserted.second) cache.bytes.fetch_add(sizeof(std::pair<const std::size_t,LightBounds>)+3*sizeof(void*),std::memory_order_relaxed);
        auto& b=inserted.first->second;
        const auto lon=light->position.lon,lat=light->position.lat;
        LightBounds absolute{lon+b.west,lat+b.south,lon+b.east,lat+b.north,b.valid};
        const auto add=[&](const std::optional<HazardExtent>& box) {
            if (!box) return;
            const double west=canonicalLon(box->west),east=canonicalLon(box->east);
            expandLightBounds(absolute,{west,box->south,east,box->north,west<=east && box->south<=box->north});
        };
        add(boxes.graphic); add(boxes.text);
        b={absolute.west-lon,absolute.south-lat,absolute.east-lon,absolute.north-lat,absolute.valid};
        cache.latitudeReach=std::max({cache.latitudeReach,-b.south,b.north});
    }
}

std::vector<PointMark> LightMarks::layout(const ChartBaseView& view,const DepthDisplaySettings& settings,
                                         double dpi,const HazardSymbols& symbols,const ChartTextRasterizer& text) const
{
    profile::Timer lightTimer(profile::Lights);
    if(!(dpi>0 && view.width>0 && view.height>0 && view.worldPixels>=1 && view.scaleDenominator>0) ||
       !std::isfinite(view.centerX+view.centerY+view.width+view.height+view.worldPixels+view.scaleDenominator+dpi))
        throw std::invalid_argument("Invalid light camera");
    const double density=settings.displayPixelsPerMm>0?settings.displayPixelsPerMm:dpi/25.4;
    const double displayMm=settings.displayWidthMm>0?settings.displayWidthMm:view.width/density;
    const double verticalSpan=view.height*.5/view.worldPixels;
    const auto& groups=settings.navigationTextGroups("LIGHTS");
    const bool descriptions=groups.count(-1) || groups.count(23);
    const auto measure=[&](const LightRule& rule,GeoPoint point,int,int scamin)->LightDrawnBounds {
        std::optional<RasterSymbolBox> raster;
        if (rule.graphic.symbol && !rule.graphic.flare) {
            if (const auto* bitmap=symbols.selectedRaster(rule.graphic.name))
                raster=rasterSymbolBox(bitmap->source.width,bitmap->source.height,bitmap->pivotX,bitmap->pivotY,dpi/96.);
        }
        const auto graphic=lightGraphicBounds(rule.graphic,raster ? &*raster : nullptr,view.worldPixels,scamin,density,displayMm);
        std::optional<LightPixelBox> label;
        if (text && descriptions && rule.row>=0 && !rule.text.empty()) {
            if (auto g=text(lightTextRequest(rule),symbols.scheme(),dpi))
                label=LightPixelBox{g->left,g->top,g->left+(g->collisionWidth>0?g->collisionWidth:g->image.width),
                                   g->top+(g->collisionHeight>0?g->collisionHeight:g->image.height)};
        }
        if (!graphic && !label) return {};
        // GetDoublePointPixSingle 的半个窗口是整数除法，逆投影 GetLLFromPix 使用浮点半宽。
        const double x=std::remainder(.5+point.lon/360.-view.centerX,1.)*view.worldPixels+std::trunc(view.width*.5);
        const double y=(worldY(point.lat)-view.centerY)*view.worldPixels+std::trunc(view.height*.5);
        // GetPixPointSingleNoRotate 的像素形参为 int，含负数时也向零截断。
        const auto lon=[&](double px){return ((std::trunc(x+px)-view.width*.5)/view.worldPixels+view.centerX-.5)*360.;};
        const auto lat=[&](double py){return latitude((std::trunc(y+py)-view.height*.5)/view.worldPixels+view.centerY);};
        const auto bounds=[&](const std::optional<LightPixelBox>& box)->std::optional<HazardExtent>{
            if (!box) return {};
            return HazardExtent{lon(box->left),lat(box->bottom),lon(box->right),lat(box->top)};
        };
        return {bounds(graphic),bounds(label)};
    };
    prepareVisible((view.centerX-.5)*360.,view.width*360./view.worldPixels,latitude(view.centerY+verticalSpan),
                   latitude(view.centerY-verticalSpan),view.worldPixels,view.scaleDenominator,settings,symbols.rules(),measure,true);
    const auto& cache=*cache_;
    const auto table=settings.simplifiedPoints?LookupTable::Simplified:LookupTable::Paper;
    const auto lower=[&](double lat) {
        return std::lower_bound(lights_.begin(),lights_.end(),lat,[](const Light& light,double limit){return light.position.lat>limit;});
    };
    const double reach=std::max({512.*std::pow(density/10.,2),std::max(32.,cache.maxArcRadiusMm+5.)*density,cache.maxTextWidth96*dpi/96.});
    const double rx=(view.width*.5+reach)/view.worldPixels,ry=(view.height*.5+reach)/view.worldPixels;
    std::vector<PointMark> out;
    const double top=latitude(view.centerY-ry-maxProjectionOffsetY_),bottom=latitude(view.centerY+ry+maxProjectionOffsetY_);
    for(auto it=lower(top);it!=lights_.end() && it->position.lat>=bottom;++it) {
        const auto& condition=cache.rules[it->slot];
        if (condition.graphic.name.empty()) continue;
        double symbolScale=1;
        const auto* rule=visibleRule(it->info,it->scamin,view.scaleDenominator,settings,symbols.rules(),table,
                                     it->period,compilationScale_,&symbolScale);
        if (!rule) continue;
        const double nx=std::remainder(it->x-view.centerX,1.),dy=it->y-view.centerY;
        for(double copy=std::ceil(-rx-nx);copy<=std::floor(rx-nx);++copy) {
            PointMark mark;
            mark.lightPosition=it->position;
            mark.localX=float(nx+copy); mark.localY=float(dy);
            auto& obj=mark.graphics;
            obj.anchor=it->position;
            obj.objectIndex=it->index;obj.order=it->info.drawOrder();obj.priority=rule->priority;
            obj.screenX=view.width*.5+(nx+copy)*view.worldPixels;obj.screenY=view.height*.5+dy*view.worldPixels;
            auto graphic=condition.graphic;
            graphic.bearing=glBearing(rule->rcid,graphic,false);
            populate(mark,graphic,it->scamin,view,symbols,dpi*symbolScale,condition.graphic.symbol ? density*symbolScale : density,displayMm);
            if (condition.row>=0 && !condition.text.empty() && (groups.count(-1) || groups.count(23)))
                mark.labels.push_back(lightTextRequest(condition));
            if (!obj.vertices.empty() || !mark.labels.empty()) out.push_back(std::move(mark));
        }
    }
    return out;
}
}
