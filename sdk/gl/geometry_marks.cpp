// 依源几何编译水域、岸工、航道等线面指令。UV 与虚线起点以宿主物理像素定位。
#include "../src/rule_program.h"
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
#include <cstdlib>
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
                 const std::vector<XY>& source,int from,int to,double& currentWidth,double symbolScale) {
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
                return XY{anchor.x+std::trunc(x*cs-y*sn)*density*symbolScale/100,anchor.y+std::trunc(x*sn+y*cs)*density*symbolScale/100};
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
    if (rule.instruction.find("CS(")==std::string::npos) return parsePointCommands(rule.instruction);
    return parsePointCommands(s52::expandRuleSource(rule.instruction,[&](std::string_view id) {
        auto result=chartAreaProcedure(id,object,d,priority,geom.primitive,quality);
        if (!result) result=pointCondition(id,object,geom.primitive,quality,false);
        return result.value_or("");
    }));
}
}

// 相连的 SENC 边共享简化序列，每个保留段从起点重新排布矢量符号。
void appendComplexPath(ChartBaseMesh& mesh,const ChartBase& base,const ChartBaseView& v,const AreaGraphics& styles,
                       const LineGraphic& graphic,const std::vector<ScreenPoint>& complexPath,double density,
                       int object,int priority,int primitive,bool externalBuoyage,double symbolScale) {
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
                    object,priority,primitive,externalBuoyage,complexPath,a,b,currentWidth,symbolScale);
    }
}

GeometryMarks::GeometryMarks(const DayChart& chart):origin_(senc::cellOrigin(chart)),compilationScale_(chart.compilationScale) {
    for (const auto& geom:chart.lookupFeatures) {
        if (geom.primitive<=1 || geom.objectIndex<0 || std::size_t(geom.objectIndex)>=chart.objects.size()) continue;
        Object row{geom,chart.objects[geom.objectIndex],1e20,1e20,-1e20,-1e20,FeaturePeriod::from(chart.objects[geom.objectIndex])};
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
                           const DepthDisplaySettings& display,double dpi,const HazardSymbols& symbols,const senc::ConnectorDirections& connectors,bool connectorsChanged,const senc::EdgePriorities& owners) const {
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
        if (!rule || !feature.period.allows(display.visibility)) continue;
        const auto scale=featureScale(display,obj.objectClass,rule->category,rule->priority,rule->category,
                                      src.scaleMinimum,v.scaleDenominator,compilationScale_,rule->instruction.rfind("AC(",0)==0);
        if (!scale) continue;
        int priority=rule->priority;
        const auto instructions=commands(*rule,obj,src,display,priority,src.positionQuality);
        for (const auto& cmd:instructions) {
            const auto mask=[&](std::size_t i) -> unsigned {
                return i<src.visibleEdgeIds.size() ? owners.mask(src.visibleEdgeIds[i],
                    i<src.visibleEdgeReversed.size() && src.visibleEdgeReversed[i],priority) : unsigned(senc::Full);
            };
            const auto& args=cmd.args;
            if (args.empty()) continue;
            if ((cmd.op=="AC" || cmd.op=="AP") && !src.areas.empty()) {
                if (cmd.op=="AC" && obj.objectClass=="LNDARE" && args[0]=="LANDA") continue;
                const auto c=cmd.op=="AC" ? styles.instructionColor(args[0]) : Color{255,255,255};
                std::shared_ptr<const SymbolAtlas> tile;
                if (cmd.op=="AP") {
                    tile=styles.tile(args[0],density,symbols.atlas());
                    if (!tile) continue;
                }
                // RenderToGLAC_GLSL 固定颜色 alpha 为 1；TRFCF,3 仍以实色覆盖面内部。
                appendChartArea(mesh,base,v,src.areas,src.objectIndex,priority,shader(c),1.f,tile,origin_,(feature.y1+feature.y2)*.5);
                continue;
            }
            const auto* complex=cmd.op=="LC" ? styles.instructionLine(args[0]) : nullptr;
            const bool simple=cmd.op=="LS" && args.size()==3;
            if (!simple && !complex) continue;
            const auto color=simple ? styles.instructionColor(args[2]) : Color{};
            const bool dash=simple && args[0]=="DASH",dot=simple && args[0]=="DOTT";
            const double width=simple ? cartographicLineWidth(std::strtol(args[1].c_str(),nullptr,10),density) : 0;
            // RenderLC 连续简化首尾相接的 FSPT 边，再从保留下来的每个端点起排符号。
            std::vector<XY> complexPath;
            const auto flushComplex=[&] {
                if (complex) appendComplexPath(mesh,base,v,styles,*complex,complexPath,density,src.objectIndex,priority,
                                               src.primitive,obj.objectClass=="M_NSYS",scale);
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
                    stroke(extends?outside:inside,v,a,b,width,shader(color),dash?3*density:dot?density:0,dash?.66:.5);
                }
                if (!(simple && origin_ && dash && obj.objectClass=="FAIRWY" && !src.visibleEdges.empty() &&
                      src.visibleEdges.size()==src.visibleEdgeReversed.size()))
                    emitInk(mesh,base,v,inside,src.objectIndex,priority,src.primitive);
                emitInk(mesh,base,v,outside,src.objectIndex,priority,src.primitive,true);
            };
            const auto mappedEdge=[&](std::size_t i) {
                const auto& points=src.visibleEdges[i];
                const bool reversed=i<src.visibleEdgeReversed.size() && src.visibleEdgeReversed[i];
                const auto bits=mask(i);
                if (bits==senc::Full) { line(points,reversed);return; }
                if (points.size()<2) return;
                senc::visibleRuns(0,points.size()-1,bits,[&](auto a,auto b) {
                    line(Ring(points.begin()+a,points.begin()+b+1),reversed);
                });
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
                    const auto bits=mask(i);
                    if (!bits) continue;
                    const auto& path=feature.simple[i];
                    for (const auto& segment:path.segments) {
                        const auto last=path.vertices.size()-1;
                        const auto bit=segment.first==0 ? senc::Start : segment.second==last ? senc::End : senc::Middle;
                        if (!(bits&bit)) continue;
                        const auto& a=path.vertices[segment.first];
                        const auto& b=path.vertices[segment.second];
                        stroke(ink,v,place(a.world),place(b.world),width,shader(color),dash?3*density:dot?density:0,
                               dash?.66:.5,1,&a.meters,&b.meters);
                    }
                }
                emitInk(mesh,base,v,ink,src.objectIndex,priority,src.primitive);
                if (!dash || obj.objectClass!="FAIRWY") continue;
                // 图幅外缘的虚线依真实 FSPT 定相，图内笔迹已由 SENC 绘制。
                for (std::size_t i=0;i<src.visibleEdges.size();++i)
                    mappedEdge(i);
            } else if (src.separateBoundary || !src.visibleEdges.empty()) {
                for (std::size_t i=0;i<src.visibleEdges.size();++i)
                    mappedEdge(i);
            } else {
                for (const auto& part:src.lines) line(part,false);
                for (const auto& area:src.areas) { line(area.outer,false); for (const auto& hole:area.holes) line(hole,false); }
            }
            if (complex) flushComplex();
        }
    }
}
}
