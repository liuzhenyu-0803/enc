// 在宿主帧缓冲中先提交图面，再提交注记。点选逆序检查实际提交的墨迹与纹素。
#include "frame_profile.h"
#include "chart_memory.h"
#include <enc/gl/chart_layer.h>
#include "geometry_marks.h"
#include "stroke_coverage.h"
#include "base_strokes.h"
#include "../src/senc_coordinates.h"
#include <enc/gl/light_marks.h>
#include "hazard_edges.h"
#include "label_placement.h"
#include <enc/chart_palette.h>
#include <enc/gl/color.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <optional>
#include <tuple>

namespace enc::gl {
namespace {
bool inClip(const std::array<int,4>& c,double x,double y) {
    return x>=c[0] && x<double(c[0])+c[2] && y>=c[1] && y<double(c[1])+c[3];
}
// 被裁在图幅或视口之外的注记不能占用避让空间。
bool visibleLabel(const LabelBox& b,const std::shared_ptr<const SymbolAtlas>& mask,const ChartBaseView& view) {
    const auto edge=[](double value,double limit) {return int(std::clamp(std::ceil(value-.5),0.,limit));};
    int left=edge(b.left,view.width),right=edge(b.right,view.width);
    int top=edge(b.top,view.height),bottom=edge(b.bottom,view.height);
    if (mask && mask->clipRectangle) {
        const auto& r=*mask->clipRectangle;
        left=std::max(left,r[0]);right=std::min(right,r[0]+r[2]);
        top=std::max(top,r[1]);bottom=std::min(bottom,r[1]+r[3]);
    }
    if (left>=right || top>=bottom) return false;
    if (!mask || mask->clipRectangle) return true;
    for (int y=top;y<bottom;++y) for (int x=left;x<right;++x)
        if (mask->rgba[(std::size_t(y)*mask->width+x)*4+3]) return true;
    return false;
}
// 一条定位完成、尚未向宿主索取纹理的文字。
struct Annotation {
    int object,priority,primitive;
    float x,y;
    double px,py;
    std::shared_ptr<const WreckLabelImage> glyph;
};
// 图形按原顺序准备，待各单元完成后再统一排字。只在当前帧准备期间保留候选字形。
struct PendingText {
    std::vector<Annotation> labels;
    std::shared_ptr<const SymbolAtlas> mask;
    bool acrossCells;
};
// 一次 VBO 上传包含全部资源。相邻且使用相同纹理的源对象合并为一次 GL 提交。
struct Batch {
    struct Run {
        std::size_t first,count;
        const SymbolAtlas* texture;
        float width;
        std::shared_ptr<const SymbolAtlas> screenMask;
        int stage;
    };
    ChartBaseMesh mesh;
    OverlayRenderer device;
    std::vector<Run> runs;
    std::size_t privateTextureBytes=0;
    std::array<int,4> clip{};
    std::size_t cpuBytes() const {
        return memory::storage(mesh.vertices)+memory::storage(mesh.ranges)+memory::storage(mesh.strokes)+
               memory::storage(runs)+privateTextureBytes;
    }
    void clearFrame() {
        mesh={};
        std::vector<Run>().swap(runs);
        privateTextureBytes=0;
        clip={};
    }
    bool upload(ChartBaseMesh source,std::shared_ptr<const SymbolAtlas> main,std::string& error,
                std::shared_ptr<const SymbolAtlas> mask,std::shared_ptr<const SymbolAtlas> exteriorMask,
                const std::shared_ptr<const SymbolAtlas>& quiltMask,bool splitStages) {
        profile::Timer frameTimer(profile::Upload);
        std::vector<Vertex> packed;
        std::vector<Run> blocks;
        std::vector<const SymbolAtlas*> active;
        packed.reserve(source.vertices.size());
        const auto prepare=[&](const std::shared_ptr<const SymbolAtlas>& texture) {
            if (!texture || texture->clipRectangle || std::find(active.begin(),active.end(),texture.get())!=active.end()) return true;
            if (!device.prepareAtlas(texture,error)) return false;
            active.push_back(texture.get());
            return true;
        };
        for (auto& range:source.ranges) {
            const auto width=device.supportsLineWidth(range.strokeWidth) ? range.strokeWidth : 0.f;
            // 已裁剪面在接缝处沿用同一组 GL 三角形边，避免半像素位置重复裁剪。
            const auto coverage=range.acrossCells ? quiltMask : range.exterior ? exteriorMask :
                                (range.strokeWidth>0 || range.screenCoverage) ? mask : nullptr;
            const int stage=splitStages ? range.stage() : 0;
            const auto texture=range.texture!=main ? range.texture : nullptr;
            const auto* extra=texture.get();
            if (!prepare(texture) || !prepare(coverage)) return false;
            const auto first=packed.size();
            if (width) packed.insert(packed.end(),source.strokes.begin()+range.strokeFirst,source.strokes.begin()+range.strokeEnd);
            else packed.insert(packed.end(),source.vertices.begin()+range.first,source.vertices.begin()+range.end);
            const auto count=packed.size()-first;
            if (!blocks.empty() && blocks.back().stage==stage && blocks.back().texture==extra &&
                blocks.back().width==width && blocks.back().screenMask==coverage) blocks.back().count+=count;
            else blocks.push_back({first,count,extra,width,coverage,stage});
        }
        while (packed.size()%3) packed.push_back({}); // GL_LINES 与三角形共用一个缓冲，尾部不提交。
        if (!device.uploadStraight(packed,error,std::move(main))) return false;
        device.retainAtlases(active);
        std::vector<Vertex>().swap(source.strokes);
        mesh=std::move(source);
        runs=std::move(blocks);
        // 拼图掩膜由图层统一计费，文字批次和图形批次只各自计入私有纹理。
        privateTextureBytes=mask && mask!=quiltMask && std::find(active.begin(),active.end(),mask.get())!=active.end() ?
                            sizeof(SymbolAtlas)+memory::storage(mask->rgba) : 0;
        if (exteriorMask && exteriorMask!=mask && std::find(active.begin(),active.end(),exteriorMask.get())!=active.end())
            privateTextureBytes+=sizeof(SymbolAtlas)+memory::storage(exteriorMask->rgba);
        return true;
    }
    // 仍只上传一份顶点缓冲，阶段切换只改变提交的区间。
    void draw(const Frame& frame,int stage=0) {
        profile::Timer frameTimer(profile::Submit);
        for (const auto& run:runs) if (run.stage==stage)
            device.drawRange(frame,run.first,run.count,&clip,run.texture,run.width,run.screenMask.get());
    }
};
// 文字纹理的透明补边保留在几何中，避让仍用上游的屏幕字体实测框。
std::vector<Vertex> labelQuad(const Annotation& a) {
    const auto& g=*a.glyph;
    const auto vertex=[&](int u,int v) {
        return Vertex{a.x,a.y,float(g.left+u*g.image.width),float(g.top+v*g.image.height),1,1,1,1,float(u),float(v)};
    };
    const auto tl=vertex(0,0),tr=vertex(1,0),bl=vertex(0,1),br=vertex(1,1);
    return {tl,tr,bl,bl,tr,br};
}
}

struct ChartLayer::Impl {
    ChartBase base;
    StrokeCoverage coverage;
    BaseStrokes baseStrokes;
    std::optional<GeoPoint> origin;
    std::shared_ptr<const Cell> quiltCells;
    std::unique_ptr<StrokeCoverage> quiltCoverage;
    std::shared_ptr<const SymbolAtlas> quiltMask;
    bool ownsLightContext;
    LightMarks lights;
    HazardMarks hazards;
    HazardEdges edges;
    GeometryMarks geometry;
    PointMarks points;
    std::vector<SencEdgeUse> edgeUses;
    senc::ConnectorDirections connectors;
    senc::EdgePriorityIndex edgePriorities;
    bool hasSoundings=false,hasWrecks=false,hasCrossingMarks=false;
    Batch graphics,text;
    std::optional<PendingText> pending;
    std::optional<ChartBaseView> view;
    DepthDisplaySettings display;
    std::int64_t displayDate=0;
    double dpi=0;
    ColorScheme scheme=ColorScheme::Day;
    std::shared_ptr<const HazardSymbols> symbols;
    std::shared_ptr<const WreckLabelImage> label;
    ChartTextRasterizer rasterize;
    SoundingFontProvider soundingFont;
    Frame frame;
    std::size_t fixedBytes=0,strokeBytes=0;
    std::atomic<std::size_t> publishedBytes{0};
    void publishBytes() {
        const auto outline=quiltCoverage ? sizeof(StrokeCoverage)+quiltCoverage->estimatedCpuBytes() : 0;
        const auto mask=quiltMask ? sizeof(SymbolAtlas)+memory::storage(quiltMask->rgba) : 0;
        publishedBytes.store(fixedBytes+lights.cachedBytes()+strokeBytes+connectors.size()*(sizeof(void*)*4+sizeof(std::pair<int,bool>))+edgePriorities.bytes()+geometry.cachedStrokeBytes()+graphics.cpuBytes()+text.cpuBytes()+outline+mask,
                             std::memory_order_relaxed);
    }
    void clearFrame() {
        graphics.clearFrame(); text.clearFrame(); pending.reset();
        quiltMask.reset(); quiltCoverage.reset(); quiltCells.reset();
        symbols.reset(); label.reset(); view.reset();
        publishBytes();
    }
    Impl(const Cell& cell,const DayChart& chart,std::shared_ptr<LightRulesCache> lightCache)
        :base(cell,chart),coverage(cell),baseStrokes(chart),origin(senc::cellOrigin(chart)),ownsLightContext(!lightCache),lights(chart,std::move(lightCache)),hazards(chart),edges(chart),geometry(chart),points(chart),edgeUses(chart.sencEdgeUses),edgePriorities(chart) {
        hasSoundings=!chart.soundings.empty();
        hasWrecks=!chart.wrecks.empty();
        fixedBytes=sizeof(ChartLayer)+sizeof(Impl)+base.estimatedCpuBytes()+coverage.estimatedCpuBytes()+
                   lights.estimatedCpuBytes()+hazards.estimatedCpuBytes()+edges.estimatedCpuBytes()+
                   geometry.estimatedCpuBytes()+points.estimatedCpuBytes()+memory::storage(edgeUses);
        strokeBytes=baseStrokes.estimatedCpuBytes();
        publishBytes();
    }
    std::int64_t order(int id) const {
        const auto& objects=points.sourceObjects();
        return id>=0 && std::size_t(id)<objects.size() ? objects[id].drawOrder() : -1;
    }
    // 一次生成图形批次和待排注记。归属只看真实标位，屏幕偏移和世界副本不改变源单元。
    bool prepare(const ChartBaseView& camera,const DepthDisplaySettings& settings,ColorScheme paletteName,double physicalDpi,
                 const std::shared_ptr<const HazardSymbols>& resources,const std::shared_ptr<const WreckLabelImage>& wk,
                 std::string& error,const std::function<bool(GeoPoint)>& ownsMark) {
        profile::Timer buildTimer(profile::FrameBuild);
        pending.reset();
        ChartPalette palette;
        for (std::size_t i=0;i<palette.size();++i) {
            auto rgb=colorRgb(paletteName,static_cast<ChartColor>(i));
            for (auto& channel:rgb) channel=shaderColorByte(channel);
            palette[i]=rgb;
        }
        auto graph=base.mesh(camera,settings,palette,false,AreaClip::Gpu);
        bool connectorsChanged=false;
        if (!symbols || symbols->directory()!=resources->directory() || settings.symbolizedBoundaries!=display.symbolizedBoundaries) {
            const auto& objects=points.sourceObjects();
            auto next=senc::connectorDirections(edgeUses,objects,resources->rules(),settings.symbolizedBoundaries);
            connectorsChanged=next!=connectors;
            connectors=std::move(next);
        }
        const auto owners=edgePriorities.get(points.sourceObjects(),resources->rules(),settings);
        baseStrokes.append(graph,base,camera,settings,physicalDpi,palette,resources->areas(),connectors,connectorsChanged,*owners);
        if (!view || dpi!=physicalDpi || display.displayPixelsPerMm!=settings.displayPixelsPerMm)
            strokeBytes=baseStrokes.estimatedCpuBytes();
        edges.append(graph,base,camera,settings,physicalDpi,palette,*resources,*owners);
        geometry.append(graph,base,camera,settings,physicalDpi,*resources,connectors,connectorsChanged,*owners);
        std::vector<Annotation> labels;
        const auto atlas=std::shared_ptr<const SymbolAtlas>(resources,&resources->atlas());
        const bool acrossCells=quiltCoverage && ownsMark;
        const auto mark=[&](const HazardMark& item,int primitive,const std::vector<Vertex>& vertices,
                            const std::shared_ptr<const SymbolAtlas>& texture,
                            std::optional<double> soundingDepth={}) {
            if (vertices.empty()) return;
            const auto& ink=vertices;
            const auto first=graph.vertices.size();
            graph.vertices.insert(graph.vertices.end(),ink.begin(),ink.end());
            const bool exterior=soundingDepth.has_value() && !acrossCells;
            graph.ranges.push_back({first,graph.vertices.size(),item.objectIndex,item.priority,primitive,false,texture,exterior});
            graph.ranges.back().screenCoverage=true;
            graph.ranges.back().soundingDepth=soundingDepth;
            graph.ranges.back().acrossCells=acrossCells;
        };
        // 移动宿主可使用同一套 TX 字形服务生成 Wk；固定 PC 对照也可直接传入预制字形。
        auto wreckText=wk;
        if (!wreckText && hasWrecks && rasterize && (settings.textGroups.count(-1) || settings.textGroups.count(21)))
            wreckText=rasterize({"Wk","CHBLK",10,5,3,1,2,0,21},paletteName,physicalDpi);
        for (const auto& h:hazards.layout(camera,settings,physicalDpi,*resources,wreckText.get())) {
            if (acrossCells && !ownsMark(h.anchor)) continue;
            mark(h,h.primitive,h.vertices,atlas);
            if (h.wantsWreckLabel && !wreckText) throw std::runtime_error("Wreck labels require a host text rasterizer or a Wk glyph");
            if (!h.labelVertices.empty())
                labels.push_back({h.objectIndex,h.priority,h.primitive,h.labelVertices[0].x,h.labelVertices[0].y,h.screenX,h.screenY,wreckText});
        }
        const auto density=settings.displayPixelsPerMm>0 ? settings.displayPixelsPerMm : physicalDpi/25.4;
        const auto font=soundingFont && settings.showSoundings ? soundingFont(physicalDpi,density) : nullptr;
        if (hasSoundings && settings.showSoundings && !font) {
            error="Sounding display requires a host digit atlas";
            return false;
        }
        const auto appendPoint=[&](const PointMark& p) {
            // 整组测深数字、修饰符和点图示使用同一个标位。单图保留原有的测深外缘规则。
            if (acrossCells || (p.lightPosition && ownsMark)) {
                if (!ownsMark(p.graphics.anchor)) return;
            } else if (p.soundingPosition && !base.covers((*p.soundingPosition)[0],(*p.soundingPosition)[1])) return;
            mark(p.graphics,p.primitive,p.graphics.vertices,p.graphicsAtlas ? p.graphicsAtlas : atlas,p.soundingDepth);
            if (font && font->atlas) mark(p.graphics,p.primitive,p.soundingVertices,font->atlas,p.soundingDepth);
            if (!p.labels.empty() && !rasterize)
                throw std::runtime_error("Chart text display requires a host text rasterizer");
            for (const auto& request:p.labels) {
                profile::Timer glyphTimer(profile::Glyphs);
                if (auto glyph=rasterize(request,paletteName,physicalDpi))
                    labels.push_back({p.graphics.objectIndex,p.graphics.priority,p.primitive,p.localX,p.localY,
                                      p.graphics.screenX,p.graphics.screenY,std::move(glyph)});
            }
        };
        for (const auto& p:points.layout(camera,settings,physicalDpi,*resources,font.get())) appendPoint(p);
        for (const auto& p:lights.layout(camera,settings,physicalDpi,*resources,rasterize)) appendPoint(p);
        const auto rank=[&](const ChartDrawRange& r) {
            return std::make_tuple(r.fill ? 0 : 4-r.primitive,r.priority,order(r.objectIndex));
        };
        std::stable_sort(graph.ranges.begin(),graph.ranges.end(),[&](const auto& a,const auto& b){return rank(a)<rank(b);});
        std::stable_sort(labels.begin(),labels.end(),[&](const auto& a,const auto& b){
            return std::make_tuple(a.priority,-a.primitive,order(a.object))<std::make_tuple(b.priority,-b.primitive,order(b.object));
        });
        const auto mask=coverage.texture(camera);
        std::shared_ptr<const SymbolAtlas> exteriorMask;
        quiltMask.reset();
        hasCrossingMarks=acrossCells && (!labels.empty() ||
            std::any_of(graph.ranges.begin(),graph.ranges.end(),[](const auto& r){return r.acrossCells;}));
        const bool hasExterior=std::any_of(graph.ranges.begin(),graph.ranges.end(),[](const auto& r){return r.exterior;});
        if (quiltCoverage && mask && (hasExterior || hasCrossingMarks)) {
            quiltMask=quiltCoverage->texture(camera);
            if (hasExterior) exteriorMask=exteriorCoverage(mask,quiltMask);
        }
        if (resources!=symbols || physicalDpi!=dpi) graphics.device.discardExtraAtlases();
        if (!graphics.upload(std::move(graph),atlas,error,mask,exteriorMask,quiltMask,acrossCells)) return false;
        pending=PendingText{std::move(labels),acrossCells ? quiltMask : mask,acrossCells};
        return true;
    }
    // 只让上一批真正提交的文字参与碰撞。关闭避让时仍执行归属、孔洞和纹理检查。
    bool uploadText(LabelPlacement& occupied,std::string& error) {
        ChartBaseMesh letters;
        const auto& mask=pending->mask;
        for (const auto& a:pending->labels) {
            const auto& g=*a.glyph;
            const double x=a.px+g.left,y=a.py+g.top;
            const LabelBox box{x,y,x+(g.collisionWidth>0 ? g.collisionWidth : g.image.width),
                                   y+(g.collisionHeight>0 ? g.collisionHeight : g.image.height)};
            if (!visibleLabel({x,y,x+g.image.width,y+g.image.height},mask,*view)) continue;
            if (display.declutterText && occupied.overlaps(box)) continue;
            auto glyphTexture=g.texture ? g.texture() : std::shared_ptr<const SymbolAtlas>(a.glyph,&g.image);
            if (!glyphTexture || glyphTexture->width!=g.image.width || glyphTexture->height!=g.image.height) continue;
            const auto clipped=labelQuad(a);
            if (display.declutterText) occupied.insert(box);
            const auto first=letters.vertices.size();
            letters.vertices.insert(letters.vertices.end(),clipped.begin(),clipped.end());
            letters.ranges.push_back({first,letters.vertices.size(),a.object,a.priority,a.primitive,false,
                                      std::move(glyphTexture)});
            letters.ranges.back().screenCoverage=true;
            letters.ranges.back().acrossCells=pending->acrossCells;
        }
        auto mainText=letters.ranges.empty() ? nullptr : letters.ranges.front().texture;
        profile::TextUploadScope textPass(mask.get());
        return text.upload(std::move(letters),std::move(mainText),error,mask,{},quiltMask,false);
    }
};

ChartLayer::ChartLayer(const Cell& cell,const DayChart& chart):ChartLayer(cell,chart,{}) {}
ChartLayer::ChartLayer(const Cell& cell,const DayChart& chart,std::shared_ptr<LightRulesCache> lights)
    :impl_(std::make_unique<Impl>(cell,chart,std::move(lights))) {}
ChartLayer::~ChartLayer()=default;
std::size_t ChartLayer::estimatedCpuBytes() const {
    return impl_->publishedBytes.load(std::memory_order_relaxed);
}
void ChartLayer::setSoundingFontProvider(SoundingFontProvider provider) {
    impl_->soundingFont=std::move(provider);
    impl_->view.reset();
}
void ChartLayer::setQuiltCoverage(std::shared_ptr<const Cell> cells) {
    auto& s=*impl_;
    if (s.quiltCells==cells) return;
    s.quiltCoverage=cells ? std::make_unique<StrokeCoverage>(*cells) : nullptr;
    s.quiltCells=std::move(cells);
    s.quiltMask.reset();
    s.publishBytes();
    s.view.reset();
}
void ChartLayer::setTextRasterizer(ChartTextRasterizer rasterizer) {
    impl_->rasterize=std::move(rasterizer);
    impl_->view.reset();
}
bool ChartLayer::initialize(const ResolveProc& resolve,bool es,std::string& error) {
    auto& s=*impl_;
    s.view.reset();
    if (!s.graphics.device.initialize(resolve,es,error)) return false;
    if (s.text.device.initialize(resolve,es,error)) return true;
    s.graphics.device.release();
    return false;
}
bool ChartLayer::drawGraphics(const ChartBaseView& view,const std::array<int,4>& scissor,
                              const DepthDisplaySettings& display,ColorScheme scheme,double dpi,
                              std::shared_ptr<const HazardSymbols> symbols,std::shared_ptr<const WreckLabelImage> label,
                              std::string& error) {
    if (!prepareGraphics(view,scissor,display,scheme,dpi,std::move(symbols),std::move(label),error,{},nullptr,true) ||
        !prepareText({this},error)) return false;
    drawStage(0);
    return true;
}
// 缓存只依赖本次视图、资源与已设定的拼图覆盖，不持有帧的归属回调。
bool ChartLayer::prepareGraphics(const ChartBaseView& view,const std::array<int,4>& scissor,
                                 const DepthDisplaySettings& display,ColorScheme scheme,double dpi,
                                 std::shared_ptr<const HazardSymbols> symbols,std::shared_ptr<const WreckLabelImage> label,
                                 std::string& error,const std::function<bool(GeoPoint)>& ownsMark,std::set<int>* stages,bool reuse) {
    auto& s=*impl_;
    error.clear();
    if (!symbols || symbols->scheme()!=scheme || !(dpi>0 && view.width>0 && view.height>0 &&
        view.worldPixels>=1 && view.scaleDenominator>0) || !std::isfinite(view.width+view.height+
        view.worldPixels+view.scaleDenominator+dpi) || !std::isfinite(view.centerX) || !std::isfinite(view.centerY)) {
        error="Invalid chart resources, camera or DPI";
        return false;
    }
    const auto displayDate=display.visibility.effectiveDateKey();
    if (!reuse || !s.view || !(*s.view==view) || s.display!=display || s.displayDate!=displayDate ||
        s.scheme!=scheme || s.dpi!=dpi || s.symbols!=symbols || s.label!=label) {
        try {
            const auto ready=s.prepare(view,display,scheme,dpi,symbols,label,error,ownsMark);
            s.publishBytes();
            if (!ready) {s.view.reset(); return false;}
        } catch (const std::exception& e) { s.view.reset(); s.publishBytes(); error=e.what(); return false; }
        s.view=view;
        s.display=display;
        s.displayDate=displayDate;
        s.scheme=scheme;
        s.dpi=dpi;
        s.symbols=std::move(symbols);
        s.label=std::move(label);
        s.frame.localToClip={float(2*view.worldPixels/view.width),0,0,0,0,float(-2*view.worldPixels/view.height),0,0,
                             0,0,1,0,0,0,0,1};
        s.frame.symbolToClip={float(2/view.width),float(-2/view.height)};
        if (s.origin) {
            const auto unit=senc::radius*360*senc::radians;
            const double ox=.5+s.origin->lon/360,oy=.5-senc::northing(s.origin->lat)/unit;
            const auto halfX=int(view.width)/2,halfY=int(view.height)/2;
            const float px=float(view.width*.5+std::remainder(ox-view.centerX,1.)*view.worldPixels-halfX)+halfX;
            const float py=float(view.height*.5+(oy-view.centerY)*view.worldPixels-halfY)+halfY;
            const auto sx=2.f/float(view.width),sy=-2.f/float(view.height),scale=float(view.worldPixels/unit);
            s.frame.lineModel={scale,0,0,0,0,-scale,0,0,0,0,1,0,px,py,0,1};
            s.frame.lineView={sx,0,0,0,0,sy,0,0,0,0,1,0,sx*(-float(view.width)/2.f),sy*(-float(view.height)/2.f),0,1};
        }
    }
    s.frame.scissor=scissor;
    s.graphics.clip={};
    s.text.clip={};
    if (stages) for (const auto& run:s.graphics.runs) stages->insert(run.stage);
    return true;
}
// 共用一份避让表，先排高优先单元。相同视图复绘时直接沿用整帧的文字批次。
bool ChartLayer::prepareText(const std::vector<ChartLayer*>& layers,std::string& error) {
    LabelPlacement occupied;
    for (auto* layer:layers) {
        auto& s=*layer->impl_;
        if (!s.pending) continue;
        bool ready=false;
        try { ready=s.uploadText(occupied,error); }
        catch (const std::exception& e) { error=e.what(); }
        s.pending.reset();
        s.publishBytes();
        if (!ready) {s.view.reset();return false;}
    }
    return true;
}
// 接缝两侧先画完底色和线，再画对应优先级的符号。
void ChartLayer::drawStage(int stage) {
    impl_->graphics.draw(impl_->frame,stage);
}
void ChartLayer::drawText(const std::array<int,4>& scissor) {
    auto& s=*impl_;
    if (!s.view) return;
    s.frame.scissor=scissor;
    s.text.clip={};
    s.text.draw(s.frame);
}
std::vector<ChartFeatureHit> ChartLayer::featureHitsAt(double x,double y) const {
    const auto& s=*impl_;
    std::vector<ChartFeatureHit> hits;
    if (!s.view) return hits;
    const auto& v=*s.view;
    const double lx=(x-v.width/2)/v.worldPixels,ly=(y-v.height/2)/v.worldPixels;
    const bool covered=s.base.covers(v.centerX+lx,v.centerY+ly);
    const bool adjacent=!covered && s.quiltCoverage && coveragePixel(s.quiltMask,x,y,v);
    if (adjacent && !s.hasCrossingMarks) return hits;
    std::set<int> seen;
    for (const Batch* pass:{&s.text,&s.graphics}) {
        if (!inClip(pass->clip,x,y)) continue;
        const auto& objects=s.points.sourceObjects();
        for (const auto& hit:pass->mesh.objectHitsAt(lx,ly,-1,v.worldPixels,covered,adjacent)) {
            const int id=hit.objectIndex;
            if (id>=0 && std::size_t(id)<objects.size() && seen.insert(id).second)
                hits.push_back({objects[id],hit.soundingDepth,pass==&s.text ? std::numeric_limits<int>::max() : hit.stage});
        }
    }
    return hits;
}
// 保留只查询要素属性的单幅接口。
std::vector<FeatureInfo> ChartLayer::featuresAt(double x,double y) const {
    std::vector<FeatureInfo> features;
    for (auto& hit:featureHitsAt(x,y)) features.push_back(std::move(hit.feature));
    return features;
}
// 侧栏和 GL 共用当前编译单元的安全等深线。
std::optional<double> ChartLayer::effectiveSafetyContour(double safety,double deep) const {
    return impl_->base.effectiveSafetyContour(safety,deep);
}
void ChartLayer::release() {
    auto& s=*impl_; s.graphics.device.release(); s.text.device.release(); s.clearFrame();
    if (s.ownsLightContext) s.lights.clearGlBearings();
}
void ChartLayer::contextLost() {
    auto& s=*impl_; s.graphics.device.contextLost(); s.text.device.contextLost(); s.clearFrame();
    if (s.ownsLightContext) s.lights.clearGlBearings();
}
}
