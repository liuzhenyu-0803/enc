// 依源几何编译水域、岸工、航道等线面指令。UV 与虚线起点以宿主物理像素定位。
#include "frame_profile.h"
#include "geometry_marks.h"
#include "chart_memory.h"
#include "area_fill.h"
#include "chart_complex_line.h"
#include "point_instructions.h"
#include "../../third_party/opencpn/geoprim/LOD_reduce.h"
#include <enc/area_procedure.h>
#include <enc/gl/area_graphics.h>
#include <enc/gl/color.h>
#include <enc/gl/line_style.h>
#include "../src/senc_coordinates.h"
#include <algorithm>
#include <cmath>

namespace enc::gl {
namespace {
constexpr double rad=3.14159265358979323846/180.;
using XY=ScreenPoint;
using Color=std::array<std::uint8_t,3>;
XY world(GeoPoint p) {
    return {.5+p.lon/360,.5-std::asinh(std::tan(std::clamp(p.lat,-85.05112878,85.05112878)*rad))/(360*rad)};
}
XY screen(XY p,const ChartBaseView& v) {
    return {v.width/2+(p.x-v.centerX)*v.worldPixels,v.height/2+(p.y-v.centerY)*v.worldPixels};
}
XY worldAt(XY screen,const ChartBaseView& v) {
    return {v.centerX+(screen.x-v.width/2)/v.worldPixels,v.centerY+(screen.y-v.height/2)/v.worldPixels};
}
Color shader(Color c) {for (auto& channel:c) channel=shaderColorByte(channel); return c;}

// 按零宽原始边两侧的实际覆盖区辨认跨界笔迹，在孔洞内侧也使用同一判定。
bool onBoundary(const ChartBase& base,const ChartBaseView& view,XY p,XY normal) {
    const auto a=worldAt({p.x-normal.x*.03,p.y-normal.y*.03},view);
    const auto b=worldAt({p.x+normal.x*.03,p.y+normal.y*.03},view);
    return base.covers(a.x,a.y)!=base.covers(b.x,b.y);
}
// MARSYS51 的字样和线身来自同一复合线，只有锚定在有效覆盖外缘的字样可跨界。
void complexEdge(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,const AreaGraphics& styles,
                 const LineGraphic& graphic,XY a,XY b,double density,int object,int priority,int primitive,bool boundary,
                 const std::vector<XY>& source,int from,int to,double& currentWidth) {
    const auto originalA=a,originalB=b;
    a={std::round(a.x),std::round(a.y)}; b={std::round(b.x),std::round(b.y)};
    const double dx=b.x-a.x,dy=b.y-a.y,length=std::hypot(dx,dy),period=graphic.periodMm*density;
    if (length<=0 || !(period>0) || graphic.ink.empty()) return;
    const XY unit{dx/length,dy/length},normal{-unit.y,unit.x};
    const double mid=(v.width*.5-a.x)*unit.x+(v.height*.5-a.y)*unit.y;
    const double half=std::abs(unit.x)*v.width*.5+std::abs(unit.y)*v.height*.5+std::max(period,graphic.reachMm*density);
    // 用周期编号限定完整图案，反复加浮点步长在末端会多送出一个图案。
    const double first=std::max(0.,std::floor((mid-half)/period));
    const double count=std::max(0.,std::ceil(length/period)-1);
    const double end=count*period;
    const double angle=std::atan2(float(dy),float(dx)),cs=std::cos(angle),sn=std::sin(angle);
    StrokeList ordinary,exterior;
    for (double repeat=first;repeat<count && repeat*period<=mid+half;++repeat) {
        const double d=repeat*period;
        XY anchor{a.x+unit.x*d,a.y+unit.y*d};
        for (const auto& ink:graphic.ink) {
            const auto c=styles.color(ink.color);
            if (!c) continue;
            const auto place=[&](HpglPoint p) {
                const auto x=std::round(p.x*100),y=std::round(p.y*100);
                return XY{anchor.x+std::trunc(x*cs-y*sn)*density/100,anchor.y+std::trunc(x*sn+y*cs)*density/100};
            };
            bool extends=false;
            if (boundary && ink.boundaryMarkX) {
                const auto t=(d+*ink.boundaryMarkX*density)/length;
                const XY mark{originalA.x+(originalB.x-originalA.x)*t,originalA.y+(originalB.y-originalA.y)*t};
                double best=std::numeric_limits<double>::infinity();
                XY closest=mark;
                for (int i=from+1;i<=to;++i) {
                    const auto p=source[i-1],q=source[i];
                    const double vx=q.x-p.x,vy=q.y-p.y,l2=vx*vx+vy*vy;
                    const double f=l2 ? std::clamp(((mark.x-p.x)*vx+(mark.y-p.y)*vy)/l2,0.,1.) : 0.;
                    const XY point{p.x+vx*f,p.y+vy*f};
                    const auto dist=std::hypot(mark.x-point.x,mark.y-point.y);
                    if (dist<best) {best=dist;closest=point;}
                }
                const auto worldPoint=worldAt(closest,v);
                extends=base.covers(worldPoint.x,worldPoint.y) || onBoundary(base,v,closest,normal);
            }
            auto& vertices=extends ? exterior : ordinary;
            for (const auto& path:ink.paths) {
                for (std::size_t i=1;i<path.size();++i)
                    stroke(vertices,v,place(path[i-1]),place(path[i]),ink.penWidth*std::max(1.,std::floor(density/5.)),
                           shader(*c),0,1,std::min(255,64*(4-ink.transparency))/256.f);
            }
        }
    }
    // HPGL 的最后一笔会改写 GL 线宽；上游用该笔宽接续不足一个图案周期的尾段。
    if (end>0) currentWidth=graphic.ink.back().penWidth*std::max(1.,std::floor(density/5.));
    const auto color=styles.color(graphic.ink.front().color);
    if (color && mid+half>=end) stroke(ordinary,v,{a.x+unit.x*end,a.y+unit.y*end},b,currentWidth,shader(*color));
    emitInk(mesh,base,v,ordinary,object,priority,primitive);
    emitInk(mesh,base,v,exterior,object,priority,primitive,true);
}

std::vector<PointCommand> commands(const LookupRule& rule,const FeatureInfo& object,const ChartGeometry& geom,
                                   const DepthDisplaySettings& d,int& priority,int quality) {
    std::vector<PointCommand> output;
    for (auto& cmd:parsePointCommands(rule.instruction)) {
        if (cmd.op!="CS" || cmd.args.empty()) { output.push_back(std::move(cmd)); continue; }
        auto source=chartAreaProcedure(cmd.args.front(),object,d,priority,geom.primitive,quality);
        if (!source) source=pointCondition(cmd.args.front(),object,geom.primitive,quality,false);
        if (source) {
            auto expanded=parsePointCommands(*source);
            output.insert(output.end(),expanded.begin(),expanded.end());
        }
    }
    return output;
}
}

// 相连的 SENC 边共享简化序列，每个保留段从起点重新排布矢量符号。
void appendComplexPath(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,const AreaGraphics& styles,
                       const LineGraphic& graphic,const std::vector<ScreenPoint>& complexPath,double density,
                       int object,int priority,int primitive,bool externalBuoyage) {
    const int n=int(complexPath.size());
    if (n<2) return;
    std::vector<int> indices;
    if (n<=5) {
        for (int i=0;i<n;++i) indices.push_back(i);
    } else {
        std::vector<double> xy;
        xy.reserve(2*n);
        for (auto p:complexPath) {xy.push_back(p.x);xy.push_back(p.y);}
        indices={0,n-2,n-1};
        DouglasPeucker(xy.data(),0,n-2,2.,&indices);
        std::sort(indices.begin(),indices.end());
    }
    double currentWidth=1.5;
    for (std::size_t i=1;i<indices.size();++i) {
        const int a=indices[i-1],b=indices[i];
        complexEdge(mesh,base,v,styles,graphic,complexPath[a],complexPath[b],density,
                    object,priority,primitive,externalBuoyage,complexPath,a,b,currentWidth);
    }
}

GeometryMarks::GeometryMarks(const DayChart& chart):origin_(senc::cellOrigin(chart)),compilationScale_(chart.compilationScale) {
    for (const auto& geom:chart.lookupFeatures) {
        if (geom.primitive<=1 || geom.objectIndex<0 || std::size_t(geom.objectIndex)>=chart.objects.size()) continue;
        Object row{geom,chart.objects[geom.objectIndex],1e20,1e20,-1e20,-1e20};
        const double near=.5+geom.anchor.lon/360;
        const auto add=[&](const Ring& ring) {
            for (auto p:ring) {
                auto w=world(p); w.x=near+std::remainder(w.x-near,1.);
                row.x1=std::min(row.x1,w.x);row.x2=std::max(row.x2,w.x);
                row.y1=std::min(row.y1,w.y);row.y2=std::max(row.y2,w.y);
            }
        };
        for (const auto& area:geom.areas) add(area.outer);
        for (const auto& line:geom.lines) add(line);
        if (row.x1<=row.x2) objects_.push_back(std::move(row));
    }
}

void GeometryMarks::append(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,
                           const DepthDisplaySettings& display,double dpi,const HazardSymbols& symbols,const senc::ConnectorDirections& connectors,bool connectorsChanged,const senc::CoverageBlockers& coverage) const {
    profile::Timer frameTimer(profile::Geometry);
    const auto density=display.displayPixelsPerMm>0 ? display.displayPixelsPerMm : dpi/25.4;
    const auto margin=40*density/v.worldPixels;
    const auto& styles=symbols.areas();
    for (const auto& feature:objects_) {
        if (connectorsChanged) feature.density=0;
        const auto& src=feature.source;
        const auto& obj=feature.info;
        if (feature.y2<v.centerY-v.height/2/v.worldPixels-margin || feature.y1>v.centerY+v.height/2/v.worldPixels+margin ||
            !display.showsAnchorClass(obj.objectClass)) continue;
        const double turn=std::round(v.centerX-(feature.x1+feature.x2)*.5);
        if (feature.x2+turn<v.centerX-v.width/2/v.worldPixels-margin || feature.x1+turn>v.centerX+v.width/2/v.worldPixels+margin) continue;
        const auto mode=src.primitive==2 ? LookupTable::Lines : display.symbolizedBoundaries ? LookupTable::Symbolized : LookupTable::Plain;
        const auto* rule=symbols.rules().find(obj,mode);
        if (!rule || rule->category>display.displayCategory || !display.showsMetadata(obj.objectClass, rule->category) ||
            (rule->category>0 && src.scaleMinimum>0 && v.scaleDenominator>src.scaleMinimum)) continue;
        int priority=rule->priority;
        auto instructions=commands(*rule,obj,src,display,priority,src.positionQuality);
        const auto ordinaryCount=instructions.size();
        // 同一要素的空间边可有不同 QUAPOS。只对受影响的边替换线型，面色和中心符号仍只画一次。
        const auto inaccurate=[](int q){return q>=2 && q<=9;};
        if (std::any_of(src.visibleEdgeQualities.begin(),src.visibleEdgeQualities.end(),inaccurate) &&
            (rule->instruction.find("CS(SLCONS03)")!=std::string::npos ||
             rule->instruction.find("CS(QUAPOS01)")!=std::string::npos)) {
            int lowPriority=priority;
            for (auto& op:commands(*rule,obj,src,display,lowPriority,4))
                if (op.op=="LS" || op.op=="LC") instructions.push_back(std::move(op));
        }
        for (std::size_t step=0;step<instructions.size();++step) {
            const auto& cmd=instructions[step];
            const auto includeEdge=[&](std::size_t edge) {
                if ((obj.objectClass=="M_COVR" || obj.objectClass=="M_CSCL") && edge<src.visibleEdgeIds.size()) {
                    const auto found=coverage.find(src.visibleEdgeIds[edge]);
                    if (found!=coverage.end() && senc::coverageBlocked(found->second,display)) return false;
                }
                if (ordinaryCount==instructions.size()) return true;
                const bool low=edge<src.visibleEdgeQualities.size() && inaccurate(src.visibleEdgeQualities[edge]);
                return low==(step>=ordinaryCount);
            };
            const auto& args=cmd.args;
            if (args.empty()) continue;
            if ((cmd.op=="AC" || cmd.op=="AP") && !src.areas.empty()) {
                if (cmd.op=="AC" && obj.objectClass=="LNDARE" && args[0]=="LANDA") continue;
                const auto c=cmd.op=="AC" ? styles.color(args[0]) : std::optional<Color>{Color{255,255,255}};
                if (!c) continue;
                std::shared_ptr<const SymbolAtlas> tile;
                if (cmd.op=="AP") {
                    tile=styles.tile(args[0],density,symbols.atlas());
                    if (!tile) continue;
                }
                const float alpha=args.size()>1 && args[1].size()==1 && args[1][0]>='0' && args[1][0]<='4'
                    ? float(1.-(args[1][0]-'0')*.25) : 1.f;
                appendChartArea(mesh,base,v,src.areas,src.objectIndex,priority,shader(*c),alpha,tile,origin_,(feature.y1+feature.y2)*.5);
                continue;
            }
            const auto* complex=cmd.op=="LC" ? styles.instructionLine(args[0]) : nullptr;
            const bool simple=cmd.op=="LS" && args.size()==3;
            if (!simple && !complex) continue;
            const auto color=simple ? styles.color(args[2]) : std::optional<Color>{};
            if (simple && (!color || args[1].empty() || args[1][0]<'1' || args[1][0]>'9')) continue;
            const bool dash=simple && args[0]=="DASH",dot=simple && args[0]=="DOTT";
            const double width=simple ? cartographicLineWidth(args[1][0]-'0',density) : 0;
            // RenderLC 连续简化首尾相接的 FSPT 边，再从保留下来的每个端点起排符号。
            std::vector<XY> complexPath;
            const auto flushComplex=[&] {
                if (complex) appendComplexPath(mesh,base,v,styles,*complex,complexPath,density,src.objectIndex,priority,
                                               src.primitive,obj.objectClass=="M_NSYS");
                complexPath.clear();
            };
            const auto line=[&](const Ring& ring,bool reversed) {
                if (ring.size()<2) return;
                const auto xy=[&](GeoPoint point){
                    auto w=world(point);w.x=v.centerX+std::remainder(w.x-v.centerX,1.); return screen(w,v);
                };
                if (complex) {
                    for (std::size_t i=0;i<ring.size();++i) {
                        const auto p=xy(ring[i]);
                        if (!complexPath.empty() && std::round(complexPath.back().x)==std::round(p.x) &&
                            std::round(complexPath.back().y)==std::round(p.y)) continue;
                        if (!i && !complexPath.empty()) flushComplex();
                        complexPath.push_back(p);
                    }
                    return;
                }
                StrokeList inside,outside;
                for (std::size_t i=1;i<ring.size();++i) {
                    auto a=xy(ring[i-1]),b=xy(ring[i]);
                    if (std::max(a.x,b.x)<-margin*v.worldPixels || std::max(a.y,b.y)<-margin*v.worldPixels ||
                        std::min(a.x,b.x)>v.width+margin*v.worldPixels || std::min(a.y,b.y)>v.height+margin*v.worldPixels) continue;
                    if ((dash || dot) && reversed && i>1 && i+1<ring.size()) std::swap(a,b);
                    bool extends=false;
                    if (dash && obj.objectClass=="FAIRWY") {
                        const double length=std::hypot(b.x-a.x,b.y-a.y);
                        if (length>0) extends=onBoundary(base,v,{(a.x+b.x)*.5,(a.y+b.y)*.5},{(a.y-b.y)/length,(b.x-a.x)/length});
                    }
                    stroke(extends?outside:inside,v,a,b,width,shader(*color),dash?3*density:dot?density:0,dash?.66:.5);
                }
                if (!(simple && origin_ && dash && obj.objectClass=="FAIRWY" && !src.visibleEdges.empty() &&
                      src.visibleEdges.size()==src.visibleEdgeReversed.size()))
                    emitInk(mesh,base,v,inside,src.objectIndex,priority,src.primitive);
                emitInk(mesh,base,v,outside,src.objectIndex,priority,src.primitive,true);
            };
            if (simple && origin_ && !src.visibleEdges.empty() && src.visibleEdges.size()==src.visibleEdgeReversed.size()) {
                if (feature.density!=density) {
                    const auto bytes=[](const std::vector<SencStrokePath>& paths) {
                        auto sum=memory::storage(paths);
                        for (const auto& p:paths) sum+=memory::storage(p.vertices)+memory::storage(p.segments);
                        return sum;
                    };
                    std::vector<SencStrokePath> paths;
                    paths.reserve(src.visibleEdges.size());
                    for (std::size_t i=0;i<src.visibleEdges.size();++i)
                        paths.push_back(prepareSencEdge(src.visibleEdges[i],src.visibleEdgeReversed[i],
                            senc::connectorReversed(connectors,i<src.visibleEdgeIds.size()?src.visibleEdgeIds[i]:0,src.visibleEdgeReversed[i]),*origin_,
                                                                 compilationScale_*.25/(1000*density)));
                    cachedStrokeBytes_=cachedStrokeBytes_-bytes(feature.simple)+bytes(paths);
                    feature.simple=std::move(paths);
                    feature.density=density;
                }
                StrokeList ink;
                const auto place=[&](XY w) {
                    w.x=v.centerX+std::remainder(w.x-v.centerX,1.);
                    return screen(w,v);
                };
                for (std::size_t i=0;i<feature.simple.size();++i) {
                    if (!includeEdge(i)) continue;
                    const auto& path=feature.simple[i];
                    for (const auto& segment:path.segments) {
                        const auto& a=path.vertices[segment.first];
                        const auto& b=path.vertices[segment.second];
                        stroke(ink,v,place(a.world),place(b.world),width,shader(*color),dash?3*density:dot?density:0,
                               dash?.66:.5,1,&a.meters,&b.meters);
                    }
                }
                emitInk(mesh,base,v,ink,src.objectIndex,priority,src.primitive);
                if (!dash || obj.objectClass!="FAIRWY") continue;
                // 图幅外缘的虚线依真实 FSPT 定相，图内笔迹已由 SENC 绘制。
                for (std::size_t i=0;i<src.visibleEdges.size();++i)
                    if (includeEdge(i)) line(src.visibleEdges[i],src.visibleEdgeReversed[i]);
            } else if (src.separateBoundary || !src.visibleEdges.empty()) {
                for (std::size_t i=0;i<src.visibleEdges.size();++i)
                    if (includeEdge(i)) line(src.visibleEdges[i],i<src.visibleEdgeReversed.size() && src.visibleEdgeReversed[i]);
            } else {
                for (const auto& part:src.lines) line(part,false);
                for (const auto& area:src.areas) { line(area.outer,false); for (const auto& hole:area.holes) line(hole,false); }
            }
            if (complex) flushComplex();
        }
    }
}
}
